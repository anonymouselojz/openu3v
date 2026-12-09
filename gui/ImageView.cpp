/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
#include "ImageView.h"

#include <QWheelEvent>
#include <QMouseEvent>
#include <QMatrix4x4>

/* GLES2 / desktop-compatibility shaders: plain texture blit (greyscale or RGB)
 * with an optional levels stretch (u_levels = (0,1) is identity). */
static const char *kVertexShader =
    "attribute highp vec2 a_pos;\n"
    "attribute highp vec2 a_tex;\n"
    "uniform highp mat4 u_mvp;\n"
    "varying highp vec2 v_tex;\n"
    "void main() {\n"
    "    gl_Position = u_mvp * vec4(a_pos, 0.0, 1.0);\n"
    "    v_tex = a_tex;\n"
    "}\n";

static const char *kFragmentShader =
    "#ifdef GL_ES\n"
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
    "precision highp float;\n"
    "#else\n"
    "precision mediump float;\n"
    "#endif\n"
    "#endif\n"
    "uniform sampler2D u_tex;\n"
    "uniform vec2 u_levels;\n"
    "varying highp vec2 v_tex;\n"
    "void main() {\n"
    "    vec3 rgb = texture2D(u_tex, v_tex).rgb;\n"
    "    rgb = (rgb - u_levels.x) / (u_levels.y - u_levels.x);\n"
    "    gl_FragColor = vec4(clamp(rgb, 0.0, 1.0), 1.0);\n"
    "}\n";

ImageView::ImageView(QWidget *parent)
    : QOpenGLWidget(parent)
{
    setMinimumSize(320, 240);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

ImageView::~ImageView()
{
    makeCurrent();
    if (m_texture) {
        glDeleteTextures(1, &m_texture);
        m_texture = 0;
    }
    m_vbo.destroy();
    delete m_program;
    m_program = nullptr;
    doneCurrent();
}

QImage ImageView::currentImage() const { return m_image; }

void ImageView::setImage(const QImage &image, FrameKind kind)
{
    /* Own the frame (deep copy) so it stays valid until paintGL uploads it. */
    m_image = image.copy();
    m_kind = kind;
    m_textureDirty = true;
    update();
}

void ImageView::setHistogram(bool enabled, int dark, int light)
{
    m_histEnabled = enabled;
    m_dark = dark;
    m_light = light;
    update();
}

void ImageView::resetZoom()
{
    m_zoom = 1.0;
    m_offset = QPointF(0, 0);
    update();
}

QPoint ImageView::computeAutoLevels() const
{
    if (m_image.isNull() || m_image.format() != QImage::Format_Grayscale8)
        return QPoint(0, 255);
    const int w = m_image.width();
    const int h = m_image.height();
    if (w < 1 || h < 1) return QPoint(0, 255);

    /* Min/max over the raw single-channel data (Bayer mosaic or mono) — the
     * sensor's actual intensity range. Sub-sampled for speed on large frames. */
    int mn = 255, mx = 0;
    for (int y = 0; y < h; y += 4) {
        const uchar *row = m_image.constScanLine(y);
        for (int x = 0; x < w; x += 4) {
            int v = row[x];
            if (v < mn) mn = v;
            if (v > mx) mx = v;
        }
    }
    if (mx <= mn) return QPoint(0, 255);
    return QPoint(mn, mx);
}

void ImageView::initializeGL()
{
    initializeOpenGLFunctions();
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);

    m_program = new QOpenGLShaderProgram(this);
    m_program->addShaderFromSourceCode(QOpenGLShader::Vertex, kVertexShader);
    m_program->addShaderFromSourceCode(QOpenGLShader::Fragment, kFragmentShader);
    m_program->link();

    m_locPos     = m_program->attributeLocation("a_pos");
    m_locTex     = m_program->attributeLocation("a_tex");
    m_locMvp     = m_program->uniformLocation("u_mvp");
    m_locLevels  = m_program->uniformLocation("u_levels");

    static const GLfloat quad[] = {
        0.0f, 0.0f, 0.0f, 0.0f,
        1.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 1.0f,
        1.0f, 1.0f, 1.0f, 1.0f,
    };
    m_vbo.create();
    m_vbo.bind();
    m_vbo.allocate(quad, sizeof(quad));
    m_vbo.release();
}

void ImageView::resizeGL(int w, int h)
{
    glViewport(0, 0, w, h);
}

void ImageView::uploadTexture()
{
    if (m_image.isNull())
        return;

    QImage src;
    GLenum fmt;
    const bool bayer = (m_kind == FrameKind::Bayer);
    if (m_kind == FrameKind::Rgb) {
        src = (m_image.format() == QImage::Format_RGB888)
                  ? m_image : m_image.convertToFormat(QImage::Format_RGB888);
        fmt = GL_RGB;
    } else {
        src = (m_image.format() == QImage::Format_Grayscale8)
                  ? m_image : m_image.convertToFormat(QImage::Format_Grayscale8);
        fmt = GL_LUMINANCE;
    }

    if (m_texture == 0)
        glGenTextures(1, &m_texture);
    glBindTexture(GL_TEXTURE_2D, m_texture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);

    /* Reuse the texture storage when the size + format are unchanged (the common
     * per-frame case): glTexSubImage2D just re-uploads pixels, avoiding the
     * per-frame reallocation glTexImage2D does — cheaper GUI-thread/driver cost.
     * Reallocate only when the layout actually changes (first frame, ROI change,
     * or a mono<->colour switch). */
    if (m_texture && src.width() == m_texW && src.height() == m_texH && fmt == m_texFmt) {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, src.width(), src.height(),
                        fmt, GL_UNSIGNED_BYTE, src.constBits());
    } else {
        glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(fmt),
                     src.width(), src.height(), 0,
                     fmt, GL_UNSIGNED_BYTE, src.constBits());
        m_texFmt = fmt;
    }
    /* A raw Bayer mosaic is shown with NEAREST so neighbouring sites are not
     * blended; RGB/mono use LINEAR for smooth scaling. */
    const GLint filt = bayer ? GL_NEAREST : GL_LINEAR;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filt);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filt);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    m_texW = src.width();
    m_texH = src.height();
}

void ImageView::paintGL()
{
    glClear(GL_COLOR_BUFFER_BIT);

    if (m_textureDirty) {
        uploadTexture();
        m_textureDirty = false;
    }
    if (m_texture == 0 || m_texW == 0 || m_texH == 0)
        return;

    const double W = width();
    const double H = height();
    const double fit = qMin(W / m_texW, H / m_texH);
    const double scale = fit * m_zoom;
    const double drawW = m_texW * scale;
    const double drawH = m_texH * scale;
    const double x = (W - drawW) / 2.0 + m_offset.x();
    const double y = (H - drawH) / 2.0 + m_offset.y();

    QMatrix4x4 proj;
    proj.ortho(0.0f, float(W), float(H), 0.0f, -1.0f, 1.0f);
    QMatrix4x4 model;
    model.translate(float(x), float(y));
    model.scale(float(drawW), float(drawH));
    const QMatrix4x4 mvp = proj * model;

    m_program->bind();
    m_program->setUniformValue(m_locMvp, mvp);
    // Histogram levels: (0,1) => identity. Guard light>dark to avoid divide-by-0.
    if (m_histEnabled && m_light > m_dark)
        m_program->setUniformValue(m_locLevels, float(m_dark) / 255.0f, float(m_light) / 255.0f);
    else
        m_program->setUniformValue(m_locLevels, 0.0f, 1.0f);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_texture);
    m_program->setUniformValue("u_tex", 0);

    m_vbo.bind();
    m_program->enableAttributeArray(m_locPos);
    m_program->setAttributeBuffer(m_locPos, GL_FLOAT, 0, 2, 4 * sizeof(GLfloat));
    m_program->enableAttributeArray(m_locTex);
    m_program->setAttributeBuffer(m_locTex, GL_FLOAT, 2 * sizeof(GLfloat), 2, 4 * sizeof(GLfloat));

    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    m_program->disableAttributeArray(m_locPos);
    m_program->disableAttributeArray(m_locTex);
    m_vbo.release();
    m_program->release();
}

void ImageView::wheelEvent(QWheelEvent *event)
{
    double delta = event->angleDelta().y() / 120.0;
    double factor = (delta > 0) ? 1.15 : (1.0 / 1.15);
    double newZoom = m_zoom * factor;
    if (newZoom < 0.1) newZoom = 0.1;
    if (newZoom > 20.0) newZoom = 20.0;
    m_zoom = newZoom;
    update();
}

void ImageView::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && m_zoom > 1.0) {
        m_panning = true;
        m_lastMousePos = event->position();
        setCursor(Qt::ClosedHandCursor);
    }
}

void ImageView::mouseMoveEvent(QMouseEvent *event)
{
    if (m_panning) {
        QPointF delta = event->position() - m_lastMousePos;
        m_offset += delta;
        m_lastMousePos = event->position();
        update();
    }
}

void ImageView::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && m_panning) {
        m_panning = false;
        setCursor(Qt::ArrowCursor);
    }
}
