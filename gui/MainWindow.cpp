/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
#include "MainWindow.h"
#include "ImageView.h"
#include "ParameterPanel.h"
#include "CameraController.h"
#include "FrameGrabber.h"

#include <QToolBar>
#include <QDockWidget>
#include <QStatusBar>
#include <QLabel>
#include <QFileDialog>
#include <QMessageBox>
#include <QDir>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>
#include <QCoreApplication>
#include <QPoint>

namespace {

/* Modal "Select Camera" dialog. Always shown on Connect.
 * Returns the selected index into `devices`, or -1 if cancelled.
 * Sized for up to ~4 cameras (USB3 root-hub bandwidth ceiling). */
int selectDeviceDialog(QWidget *parent, const std::vector<DeviceInfo> &devices)
{
    QDialog dlg(parent);
    dlg.setWindowTitle("Select Camera");
    dlg.resize(440, 240);

    auto *layout = new QVBoxLayout(&dlg);

    auto *list = new QListWidget(&dlg);
    for (size_t i = 0; i < devices.size(); ++i) {
        const auto &d = devices[i];
        QString primary = QString::fromStdString(
            d.model.empty() ? std::string("Unknown U3V Camera") : d.model);
        QString meta = QString("SN: %1   •   VID:0x%2 PID:0x%3")
                           .arg(QString::fromStdString(
                               d.serial.empty() ? std::string("(no serial)") : d.serial))
                           .arg(d.vendor_id,  4, 16, QChar('0'))
                           .arg(d.product_id, 4, 16, QChar('0'))
                           .toUpper();
        auto *item = new QListWidgetItem(primary + "\n" + meta, list);
        item->setData(Qt::UserRole, static_cast<int>(i));
    }
    list->setCurrentRow(0);
    layout->addWidget(list);

    auto *btns = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    btns->button(QDialogButtonBox::Ok)->setText("Connect");
    layout->addWidget(btns);

    QObject::connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    QObject::connect(list, &QListWidget::itemDoubleClicked, &dlg, &QDialog::accept);

    if (dlg.exec() != QDialog::Accepted) return -1;
    auto *sel = list->currentItem();
    return sel ? sel->data(Qt::UserRole).toInt() : -1;
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , m_ctrl(std::make_unique<CameraController>())
{
    setWindowTitle("U3V Camera Viewer");
    resize(1024, 768);

    // Central widget
    m_imageView = new ImageView(this);
    setCentralWidget(m_imageView);

    // Toolbar
    auto *toolbar = addToolBar("Main");
    toolbar->setMovable(false);
    m_actConnect    = toolbar->addAction("Connect",    this, &MainWindow::onConnect);
    m_actDisconnect = toolbar->addAction("Disconnect", this, &MainWindow::onDisconnect);
    toolbar->addSeparator();
    m_actStart      = toolbar->addAction("Start",      this, &MainWindow::onStartPreview);
    m_actStop       = toolbar->addAction("Stop",       this, &MainWindow::onStopPreview);
    toolbar->addSeparator();
    m_actScreenshot = toolbar->addAction("Screenshot", this, &MainWindow::onScreenshot);
    m_actRecord     = toolbar->addAction("Record",     this, &MainWindow::onStartRecording);

    // Parameter dock
    m_paramPanel = new ParameterPanel;
    auto *dock = new QDockWidget("Parameters", this);
    dock->setWidget(m_paramPanel);
    dock->setFeatures(QDockWidget::DockWidgetMovable);
    addDockWidget(Qt::RightDockWidgetArea, dock);

    connect(m_paramPanel, &ParameterPanel::applyRequested,
            this, &MainWindow::onApplyParameters);
    connect(m_paramPanel, &ParameterPanel::roiApplyRequested,
            this, &MainWindow::onRoiApply);
    connect(m_paramPanel, &ParameterPanel::resetFramerateRequested,
            this, &MainWindow::onResetFramerate);
    connect(m_paramPanel, &ParameterPanel::triggerConfigChanged,
            this, &MainWindow::onTriggerConfigChanged);
    connect(m_paramPanel, &ParameterPanel::softwareTriggerRequested,
            this, &MainWindow::onSoftwareTrigger);
    connect(m_paramPanel, &ParameterPanel::findMeRequested,
            this, &MainWindow::onFindMe);
    connect(m_paramPanel, &ParameterPanel::temperatureRefreshRequested,
            this, [this]() {
                if (m_ctrl->isOpen())
                    m_paramPanel->setTemperature(m_ctrl->getTemperature());
            });
    connect(m_paramPanel, &ParameterPanel::levelsChanged,
            this, &MainWindow::onLevelsChanged);
    connect(m_paramPanel, &ParameterPanel::autoLevelsRequested,
            this, &MainWindow::onAutoLevels);
    connect(m_paramPanel, &ParameterPanel::displayFpsChanged,
            this, [this](int fps) { if (m_grabber) m_grabber->setDisplayFps(fps); });

    // Status bar
    m_lblFps = new QLabel("FPS: -");
    m_lblFrameCount = new QLabel("Frames: 0");
    m_lblDropped = new QLabel("Dropped: 0");
    m_lblStatus = new QLabel("Disconnected");
    statusBar()->addWidget(m_lblStatus, 1);
    statusBar()->addPermanentWidget(m_lblFrameCount);
    statusBar()->addPermanentWidget(m_lblDropped);
    statusBar()->addPermanentWidget(m_lblFps);

    updateUIState();
}

MainWindow::~MainWindow()
{
    /* Same UAF pattern as onStopPreview: must stop camera acquisition
     * (to unblock USB reads in the grabber) BEFORE waiting on the thread,
     * else the wait times out with the grabber still touching stream
     * memory that m_ctrl->close() is about to free. */
    if (m_grabber)
        m_grabber->requestStop();
    if (m_ctrl->isOpen())
        m_ctrl->stopAcquisition();
    if (m_grabber) {
        m_grabber->wait(3000);
        delete m_grabber;
        m_grabber = nullptr;
    }
    m_ctrl->close();
}

void MainWindow::onConnect()
{
    auto devices = m_ctrl->discover();
    if (devices.empty()) {
        QMessageBox::warning(this, "No Camera", "No U3V cameras found.");
        return;
    }

    int sel = selectDeviceDialog(this, devices);
    if (sel < 0) return;  // user cancelled

    if (!m_ctrl->open(devices[sel].device_index)) {
        QMessageBox::critical(this, "Error", "Failed to open camera.");
        return;
    }

    auto info = m_ctrl->getInfo();
    m_paramPanel->setCameraInfo(
        QString::fromStdString(info.manufacturer),
        QString::fromStdString(info.model),
        QString::fromStdString(info.serial),
        QString::fromStdString(info.firmware_version),
        info.sensor_width, info.sensor_height);

    m_paramPanel->setCurrentValues(m_ctrl->getExposure(), m_ctrl->getGain());
    m_paramPanel->setFrameRateValue(m_ctrl->getFrameRate());
    m_paramPanel->setRoiValues(m_ctrl->getWidth(), m_ctrl->getHeight(),
                                m_ctrl->getOffsetX(), m_ctrl->getOffsetY(),
                                info.sensor_width, info.sensor_height);
    m_paramPanel->setTemperature(m_ctrl->getTemperature());

    m_lblStatus->setText(QString("Connected: %1").arg(QString::fromStdString(info.model)));
    updateUIState();
}

void MainWindow::onDisconnect()
{
    onStopPreview();
    m_ctrl->close();
    m_lblStatus->setText("Disconnected");
    updateUIState();
}

void MainWindow::onStartPreview()
{
    if (!m_ctrl->isOpen()) return;

    /* Apply current trigger config before starting (GenICam order) */
    uint32_t trigMode = m_paramPanel->triggerMode();
    uint32_t trigSrc = m_paramPanel->triggerSource();
    m_ctrl->setTriggerSelector(2); /* FRAME_START */
    if (trigMode != 0 && trigSrc != 0xFFFF) {
        m_ctrl->setTriggerMode(trigMode);
        m_ctrl->setTriggerSource(trigSrc);
        if (trigSrc != 4)
            m_ctrl->setTriggerActivation(m_paramPanel->triggerActivation());
    } else {
        m_ctrl->setTriggerMode(0);
    }

    if (!m_ctrl->startStream()) {
        QMessageBox::critical(this, "Error", "Failed to start stream.");
        return;
    }

    m_frameCount = 0;
    m_lblDropped->setText("Dropped: 0");
    m_grabber = new FrameGrabber(m_ctrl.get(), this);
    m_grabber->setDisplayFps(m_paramPanel->displayFps());  // cap preview rate (display-only)

    connect(m_grabber, &FrameGrabber::frameReady,
            this, &MainWindow::onFrameReady, Qt::QueuedConnection);
    connect(m_grabber, &FrameGrabber::fpsUpdated,
            this, [this](double fps) {
                m_lblFps->setText(QString("FPS: %1").arg(fps, 0, 'f', 1));
                m_paramPanel->setFps(fps);
            }, Qt::QueuedConnection);
    connect(m_grabber, &FrameGrabber::errorOccurred,
            this, [this](const QString &msg) {
                m_lblStatus->setText("Error: " + msg);
            }, Qt::QueuedConnection);
    connect(m_grabber, &FrameGrabber::frameDropDetected,
            this, [this](uint32_t dropped, uint64_t total) {
                m_lblDropped->setText(QString("Dropped: %1").arg(total));
            }, Qt::QueuedConnection);

    /* High priority: the SDK stream is synchronous and unqueued, so the grab
     * thread must re-issue the next read immediately or the camera's buffer
     * overflows and a frame is lost. Under GUI load (the render thread) a
     * normal-priority grab thread gets preempted between frames and drops;
     * raising it keeps the pipe drained. (Effective on Windows; on Linux/Pi it
     * needs scheduler privileges, otherwise a harmless no-op.) */
    m_grabber->start(QThread::HighPriority);
    m_lblStatus->setText("Streaming");
    updateUIState();
}

void MainWindow::onStopPreview()
{
    /* Signal grabber thread to stop first. */
    if (m_grabber)
        m_grabber->requestStop();

    /* Stop acquisition (unblocks blocking USB reads in the grabber thread)
     * but DO NOT destroy the stream yet — the grabber might be mid-way
     * through u3v_pipeline_process reading stream-owned scratch memory.
     * Freeing the stream now is a use-after-free waiting to happen. */
    if (m_ctrl->isOpen())
        m_ctrl->stopAcquisition();

    /* Wait for grabber thread to exit its loop cleanly. */
    if (m_grabber) {
        m_grabber->wait(5000);
        delete m_grabber;
        m_grabber = nullptr;
    }

    /* Grabber is gone — now safe to tear down the stream itself. */
    if (m_ctrl->isStreaming())
        m_ctrl->stopStream();

    if (m_recording)
        onStopRecording();
    m_lblFps->setText("FPS: -");
    if (m_ctrl->isOpen())
        m_lblStatus->setText("Connected");
    updateUIState();
}

void MainWindow::onScreenshot()
{
    /* Save the frame as displayed (view resolution, levels applied). */
    QImage img = m_imageView->grabFramebuffer();
    if (img.isNull()) return;

    QString path = QFileDialog::getSaveFileName(this, "Save Screenshot",
        QDir::homePath() + "/screenshot.png", "PNG (*.png);;BMP (*.bmp)");
    if (!path.isEmpty())
        img.save(path);
}

void MainWindow::onStartRecording()
{
    QString base = QFileDialog::getExistingDirectory(this, "Select Recording Directory",
                                                      QDir::homePath());
    if (base.isEmpty()) return;

    QString ts = QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss");
    m_recordDir = base + "/rec_" + ts;
    QDir().mkpath(m_recordDir);
    m_recording = true;
    m_recordedFrames = 0;
    m_actRecord->setText("Stop Rec");
    disconnect(m_actRecord, nullptr, nullptr, nullptr);
    connect(m_actRecord, &QAction::triggered, this, &MainWindow::onStopRecording);
    m_lblStatus->setText("Recording to " + m_recordDir);
}

void MainWindow::onStopRecording()
{
    m_recording = false;
    m_actRecord->setText("Record");
    disconnect(m_actRecord, nullptr, nullptr, nullptr);
    connect(m_actRecord, &QAction::triggered, this, &MainWindow::onStartRecording);
    QMessageBox::information(this, "Recording Complete",
        QString("Saved %1 frames to:\n%2").arg(m_recordedFrames).arg(m_recordDir));
}

void MainWindow::onFrameReady(const QImage &image, int kind)
{
    FrameKind fk = static_cast<FrameKind>(kind);
    m_imageView->setImage(image, fk);

    ++m_frameCount;
    m_lblFrameCount->setText(QString("Frames: %1").arg(m_frameCount));

    if (m_recording) {
        QString fname = QString("%1/%2.png")
            .arg(m_recordDir)
            .arg(m_recordedFrames, 6, 10, QChar('0'));
        /* Save the frame as displayed (view resolution). */
        m_imageView->grabFramebuffer().save(fname);
        ++m_recordedFrames;
    }

    /* Release the grabber's display back-pressure only now that we are fully
     * done with this frame: setImage() has copied it into the pixmap and any
     * recording save has read it. Until this call the grabber holds the source
     * ring slot stable, so the shallow-view image can't be overwritten while we
     * use it. (m_grabber is nulled on stop; guard against a late queued frame.) */
    if (m_grabber)
        m_grabber->notifyFrameConsumed();
}

void MainWindow::onLevelsChanged()
{
    if (!m_imageView) return;
    m_imageView->setHistogram(m_paramPanel->histEnabled(),
                              m_paramPanel->histDark(), m_paramPanel->histLight());
}

void MainWindow::onAutoLevels()
{
    if (!m_imageView) return;
    QPoint l = m_imageView->computeAutoLevels();
    m_paramPanel->setLevels(l.x(), l.y());  // updates spinboxes + emits levelsChanged
}

void MainWindow::onApplyParameters(uint32_t exposure, uint32_t gain, uint32_t fps)
{
    if (!m_ctrl->isOpen()) return;

    /* Exposure, gain and frame rate are written live, without restarting
     * the stream. */
    m_ctrl->setExposure(exposure);
    m_ctrl->setGain(gain);

    /* Only write the frame rate if it actually changed, so an unchanged
     * value never overrides the exposure-limited rate. */
    uint32_t currentFps = m_ctrl->getFrameRate();
    if (fps != currentFps) m_ctrl->setFrameRate(fps);

    m_paramPanel->setCurrentValues(m_ctrl->getExposure(), m_ctrl->getGain());
}

void MainWindow::onTriggerConfigChanged(uint32_t mode, uint32_t source, uint32_t activation)
{
    if (!m_ctrl->isOpen()) return;

    /* Must stop streaming before changing trigger config */
    bool wasStreaming = m_grabber != nullptr;
    if (wasStreaming)
        onStopPreview();

    /* GenICam order: selector → mode → source → activation */
    m_ctrl->setTriggerSelector(2); /* FRAME_START */
    m_ctrl->setTriggerMode(mode);
    if (mode != 0) {
        m_ctrl->setTriggerSource(source);
        if (source != 4) /* not software */
            m_ctrl->setTriggerActivation(activation);
    }

    /* Restart streaming with new trigger config */
    if (wasStreaming)
        onStartPreview();
}

void MainWindow::onSoftwareTrigger()
{
    if (!m_ctrl->isOpen()) return;
    m_ctrl->sendSoftwareTrigger();
}

void MainWindow::onRoiApply(uint32_t width, uint32_t height, uint32_t offsetX, uint32_t offsetY)
{
    if (!m_ctrl->isOpen()) return;

    bool wasStreaming = m_grabber != nullptr;
    if (wasStreaming)
        onStopPreview();

    m_ctrl->setOffsetX(0);
    m_ctrl->setOffsetY(0);
    m_ctrl->setWidth(width);
    m_ctrl->setHeight(height);
    m_ctrl->setOffsetX(offsetX);
    m_ctrl->setOffsetY(offsetY);

    if (wasStreaming)
        onStartPreview();
}

void MainWindow::onFindMe()
{
    if (m_ctrl->isOpen())
        m_ctrl->findMe();
}

void MainWindow::onResetFramerate()
{
    if (!m_ctrl->isOpen()) return;
    /* Re-apply the current ROI so the camera recomputes its frame period. */
    onRoiApply(m_ctrl->getWidth(), m_ctrl->getHeight(),
               m_ctrl->getOffsetX(), m_ctrl->getOffsetY());
}

void MainWindow::updateUIState()
{
    bool open = m_ctrl->isOpen();
    bool streaming = m_grabber != nullptr;

    m_actConnect->setEnabled(!open);
    m_actDisconnect->setEnabled(open);
    m_actStart->setEnabled(open && !streaming);
    m_actStop->setEnabled(streaming);
    m_actScreenshot->setEnabled(streaming);
    m_actRecord->setEnabled(streaming);
}
