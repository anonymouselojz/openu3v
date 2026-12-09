/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
#pragma once

#include <QMainWindow>
#include <memory>

class ImageView;
class ParameterPanel;
class CameraController;
class FrameGrabber;
class QLabel;
class QAction;

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

private slots:
    void onConnect();
    void onDisconnect();
    void onStartPreview();
    void onStopPreview();
    void onScreenshot();
    void onStartRecording();
    void onStopRecording();
    void onFrameReady(const QImage &image, int kind);
    void onApplyParameters(uint32_t exposure, uint32_t gain, uint32_t fps);
    void onRoiApply(uint32_t width, uint32_t height, uint32_t offsetX, uint32_t offsetY);
    void onResetFramerate();
    void onTriggerConfigChanged(uint32_t mode, uint32_t source, uint32_t activation);
    void onSoftwareTrigger();
    void onFindMe();
    void onLevelsChanged();        // panel levels -> ImageView
    void onAutoLevels();           // "Auto" levels button -> min/max -> panel

private:
    void updateUIState();

    ImageView *m_imageView = nullptr;
    ParameterPanel *m_paramPanel = nullptr;
    std::unique_ptr<CameraController> m_ctrl;
    FrameGrabber *m_grabber = nullptr;

    QAction *m_actConnect = nullptr;
    QAction *m_actDisconnect = nullptr;
    QAction *m_actStart = nullptr;
    QAction *m_actStop = nullptr;
    QAction *m_actScreenshot = nullptr;
    QAction *m_actRecord = nullptr;

    QLabel *m_lblFps = nullptr;
    QLabel *m_lblFrameCount = nullptr;
    QLabel *m_lblStatus = nullptr;
    QLabel *m_lblDropped = nullptr;

    bool m_recording = false;
    QString m_recordDir;
    uint64_t m_frameCount = 0;
    uint64_t m_recordedFrames = 0;
};
