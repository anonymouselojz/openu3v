/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
#pragma once

#include <QOpenGLWidget>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLBuffer>
#include <QImage>
#include <QPoint>
#include <QPointF>

#include "FrameKind.h"

/* GPU image view.
 *
 * The frame is uploaded once per update as an OpenGL texture; the GPU does the
 * fit-to-window scaling, an optional levels stretch and the blit, which keeps
 * per-pixel display work off the capture thread.
 *
 * Shaders are the GLES2 / GLSL-ES-compatible subset (attribute/varying/
 * texture2D, no #version, default-precision guard) so the same source runs on
 * GLES stacks (Raspberry Pi) and on desktop compatibility contexts.
 */
class ImageView : public QOpenGLWidget, protected QOpenGLFunctions
{
    Q_OBJECT
public:
    explicit ImageView(QWidget *parent = nullptr);
    ~ImageView() override;

    /* Last frame handed to setImage(), owned (deep copy). */
    QImage currentImage() const;

    void setImage(const QImage &image, FrameKind kind);
    void resetZoom();

    /* Levels stretch: map [dark,light] (0..255) to the full range. Off (or
     * light<=dark) is identity. */
    void setHistogram(bool enabled, int dark, int light);

    /* Auto levels from the current frame: returns (dark, light) 0..255 = the
     * frame's min/max intensity. (0,255) if no frame yet. */
    QPoint computeAutoLevels() const;

protected:
    void initializeGL() override;
    void resizeGL(int w, int h) override;
    void paintGL() override;
    void wheelEvent(QWheelEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    void uploadTexture();   // GL context must be current (called from paintGL)

    QImage m_image;                 // owned copy of the current frame
    FrameKind m_kind = FrameKind::Mono;
    bool m_textureDirty = false;

    bool   m_histEnabled = false;
    int    m_dark = 0, m_light = 255;

    QOpenGLShaderProgram *m_program = nullptr;
    QOpenGLBuffer m_vbo{QOpenGLBuffer::VertexBuffer};
    GLuint m_texture = 0;
    int m_texW = 0;
    int m_texH = 0;
    GLenum m_texFmt = 0;   // last-uploaded GL format; drives glTexSubImage2D reuse

    // Attribute / uniform locations (resolved once the program links).
    int m_locPos = -1;
    int m_locTex = -1;
    int m_locMvp = -1;
    int m_locLevels = -1;    // dark/light in [0,1]; (0,1) = identity

    double m_zoom = 1.0;
    QPointF m_offset{0, 0};
    QPointF m_lastMousePos;
    bool m_panning = false;
};
