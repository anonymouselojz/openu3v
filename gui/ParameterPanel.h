/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
#pragma once

#include <QWidget>
#include <cstdint>
#include <vector>
#include <string>

class QLabel;
class QSpinBox;
class QComboBox;
class QPushButton;
class QVBoxLayout;
class QGroupBox;
class QCheckBox;

class ParameterPanel : public QWidget
{
    Q_OBJECT
public:
    explicit ParameterPanel(QWidget *parent = nullptr);

signals:
    void applyRequested(uint32_t exposure, uint32_t gain, uint32_t fps);
    void triggerConfigChanged(uint32_t mode, uint32_t source, uint32_t activation);
    void softwareTriggerRequested();
    void roiApplyRequested(uint32_t width, uint32_t height, uint32_t offsetX, uint32_t offsetY);
    void resetFramerateRequested();
    void findMeRequested();
    void temperatureRefreshRequested();

    /* Levels settings changed; MainWindow reads the getters and pushes them
     * to ImageView. */
    void levelsChanged();
    /* "Auto" histogram button — MainWindow asks ImageView for the frame min/max,
     * then calls setLevels() with the result. */
    void autoLevelsRequested();
    /* Preview display-rate cap changed (fps). Display-only; capture is unaffected. */
    void displayFpsChanged(int fps);

public slots:
    void setCameraInfo(const QString &manufacturer, const QString &model,
                       const QString &serial, const QString &firmware,
                       uint32_t sensorW, uint32_t sensorH);
    void setCurrentValues(uint32_t exposure, uint32_t gain);
    /* Initialize the frame-rate spinbox from the camera (Connect time).
     * Without this the spinbox is stuck at Qt's default (=1 for range
     * 1..N), which the first Apply would then write back into the sensor. */
    void setFrameRateValue(uint32_t fps);
    void setRoiValues(uint32_t width, uint32_t height, uint32_t offsetX, uint32_t offsetY,
                      uint32_t maxW, uint32_t maxH);
    void setTemperature(uint32_t temp);
    void setFps(double fps);

    /* Set the histogram dark/light points from outside (the "Auto" result).
     * Updates the spinboxes, enables levels, and emits levelsChanged(). */
    void setLevels(int dark, int light);

    bool     histEnabled() const;
    int      histDark() const;
    int      histLight() const;

    uint32_t triggerMode() const;
    uint32_t triggerSource() const;
    uint32_t triggerActivation() const;
    /* Selected preview display-rate cap (fps). Default 25. */
    int      displayFps() const;

private:
    void updateTriggerUI();
    void buildLevelsControls();

    QLabel *m_lblManufacturer;
    QLabel *m_lblModel;
    QLabel *m_lblSerial;
    QLabel *m_lblFirmware;
    QLabel *m_lblSensor;
    QLabel *m_lblFps;
    QLabel *m_lblTemperature;
    QSpinBox *m_spinExposure;
    QSpinBox *m_spinGain;
    QSpinBox *m_spinFrameRate;
    QSpinBox *m_spinWidth;
    QSpinBox *m_spinHeight;
    QSpinBox *m_spinOffsetX;
    QSpinBox *m_spinOffsetY;
    QComboBox *m_cmbTriggerMode;
    QComboBox *m_cmbTriggerSource;
    QComboBox *m_cmbTriggerActivation;
    QPushButton *m_btnSoftwareTrigger;
    QComboBox *m_cmbDisplayFps = nullptr;

    QGroupBox      *m_levelsGroup = nullptr;
    QCheckBox      *m_histEnable = nullptr;
    QSpinBox       *m_histDark = nullptr;
    QSpinBox       *m_histLight = nullptr;
    QPushButton    *m_histAuto = nullptr;
};
