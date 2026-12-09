/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
#include "ParameterPanel.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QFormLayout>
#include <QLabel>
#include <QSpinBox>
#include <QCheckBox>
#include <QComboBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QTimer>

/* Helper: make a QGroupBox collapsible */
static void makeCollapsible(QGroupBox *group, QWidget *content, bool expanded)
{
    group->setCheckable(true);
    group->setChecked(expanded);
    content->setVisible(expanded);
    QObject::connect(group, &QGroupBox::toggled, content, &QWidget::setVisible);
}

ParameterPanel::ParameterPanel(QWidget *parent)
    : QWidget(parent)
{
    /* Baseline width so nested groupboxes don't get squeezed. */
    setMinimumWidth(300);

    auto *outerLayout = new QVBoxLayout(this);
    outerLayout->setContentsMargins(0, 0, 0, 0);

    auto *scrollArea = new QScrollArea;
    scrollArea->setWidgetResizable(true);
    scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto *container = new QWidget;
    auto *layout = new QVBoxLayout(container);
    layout->setContentsMargins(4, 4, 4, 4);

    // Camera Info group (collapsed by default)
    auto *infoGroup = new QGroupBox("Camera Info");
    auto *infoContent = new QWidget;
    auto *infoLayout = new QFormLayout(infoContent);
    m_lblManufacturer = new QLabel("-");
    m_lblModel = new QLabel("-");
    m_lblSerial = new QLabel("-");
    m_lblFirmware = new QLabel("-");
    m_lblSensor = new QLabel("-");
    m_lblFps = new QLabel("-");
    infoLayout->addRow("Manufacturer:", m_lblManufacturer);
    infoLayout->addRow("Model:", m_lblModel);
    infoLayout->addRow("Serial:", m_lblSerial);
    infoLayout->addRow("Firmware:", m_lblFirmware);
    infoLayout->addRow("Sensor:", m_lblSensor);
    infoLayout->addRow("FPS:", m_lblFps);
    auto *infoOuter = new QVBoxLayout(infoGroup);
    infoOuter->setContentsMargins(0, 0, 0, 0);
    infoOuter->addWidget(infoContent);
    makeCollapsible(infoGroup, infoContent, false);
    layout->addWidget(infoGroup);

    // Parameters group (expanded by default)
    auto *paramGroup = new QGroupBox("Parameters");
    auto *paramContent = new QWidget;
    auto *paramLayout = new QFormLayout(paramContent);

    m_spinExposure = new QSpinBox;
    m_spinExposure->setRange(10, 1000000);
    m_spinExposure->setSingleStep(100);
    m_spinExposure->setSuffix(" us");
    paramLayout->addRow("Exposure:", m_spinExposure);

    m_spinGain = new QSpinBox;
    m_spinGain->setRange(0, 480);
    paramLayout->addRow("Gain:", m_spinGain);

    m_spinFrameRate = new QSpinBox;
    m_spinFrameRate->setRange(1, 240);   /* IMX296 max ~60fps; leave headroom
                                            for other sensors on the platform */
    m_spinFrameRate->setSuffix(" fps");
    paramLayout->addRow("Frame Rate:", m_spinFrameRate);

    auto *btnApply = new QPushButton("Apply");
    paramLayout->addRow(btnApply);

    /* Re-applies the current ROI so the camera recomputes its frame period
     * (useful after lowering the exposure on cameras that keep the longer
     * period until the ROI is written again). */
    auto *btnResetFps = new QPushButton("Reset Framerate");
    btnResetFps->setToolTip("Force sensor to recompute frame period. Use if fps stays "
                             "capped at a low value after lowering exposure back down.");
    paramLayout->addRow(btnResetFps);
    auto *paramOuter = new QVBoxLayout(paramGroup);
    paramOuter->setContentsMargins(0, 0, 0, 0);
    paramOuter->addWidget(paramContent);
    makeCollapsible(paramGroup, paramContent, true);
    layout->addWidget(paramGroup);

    // ROI group (collapsed by default)
    auto *roiGroup = new QGroupBox("ROI");
    auto *roiContent = new QWidget;
    auto *roiLayout = new QFormLayout(roiContent);

    m_spinWidth = new QSpinBox;
    m_spinWidth->setRange(1, 1440);
    m_spinWidth->setSuffix(" px");
    roiLayout->addRow("Width:", m_spinWidth);

    m_spinHeight = new QSpinBox;
    m_spinHeight->setRange(1, 1080);
    m_spinHeight->setSuffix(" px");
    roiLayout->addRow("Height:", m_spinHeight);

    m_spinOffsetX = new QSpinBox;
    m_spinOffsetX->setRange(0, 1439);
    m_spinOffsetX->setSuffix(" px");
    roiLayout->addRow("Offset X:", m_spinOffsetX);

    m_spinOffsetY = new QSpinBox;
    m_spinOffsetY->setRange(0, 1079);
    m_spinOffsetY->setSuffix(" px");
    roiLayout->addRow("Offset Y:", m_spinOffsetY);

    auto *btnRoiApply = new QPushButton("Apply ROI");
    roiLayout->addRow(btnRoiApply);
    auto *roiOuter = new QVBoxLayout(roiGroup);
    roiOuter->setContentsMargins(0, 0, 0, 0);
    roiOuter->addWidget(roiContent);
    makeCollapsible(roiGroup, roiContent, false);
    layout->addWidget(roiGroup);

    // Trigger group (collapsed by default)
    auto *trigGroup = new QGroupBox("Trigger");
    auto *trigContent = new QWidget;
    auto *trigLayout = new QFormLayout(trigContent);

    m_cmbTriggerMode = new QComboBox;
    m_cmbTriggerMode->addItem("Off", 0);
    m_cmbTriggerMode->addItem("On", 1);
    trigLayout->addRow("Mode:", m_cmbTriggerMode);

    m_cmbTriggerSource = new QComboBox;
    m_cmbTriggerSource->addItem("-- Select --", 0xFFFF);
    m_cmbTriggerSource->addItem("Software", 4);
    m_cmbTriggerSource->addItem("Line0", 0);
    m_cmbTriggerSource->addItem("Line1", 1);
    m_cmbTriggerSource->addItem("Line2", 2);
    m_cmbTriggerSource->addItem("Line3", 3);
    trigLayout->addRow("Source:", m_cmbTriggerSource);

    m_cmbTriggerActivation = new QComboBox;
    m_cmbTriggerActivation->addItem("Rising Edge", 3);
    m_cmbTriggerActivation->addItem("Falling Edge", 2);
    trigLayout->addRow("Activation:", m_cmbTriggerActivation);

    m_btnSoftwareTrigger = new QPushButton("Software Trigger");
    trigLayout->addRow(m_btnSoftwareTrigger);
    auto *trigOuter = new QVBoxLayout(trigGroup);
    trigOuter->setContentsMargins(0, 0, 0, 0);
    trigOuter->addWidget(trigContent);
    makeCollapsible(trigGroup, trigContent, false);
    layout->addWidget(trigGroup);

    // Levels (display-only contrast stretch)
    buildLevelsControls();
    layout->addWidget(m_levelsGroup);

    // Device group (collapsed by default)
    auto *devGroup = new QGroupBox("Device");
    auto *devContent = new QWidget;
    auto *devLayout = new QFormLayout(devContent);

    m_lblTemperature = new QLabel("-");
    auto *tempRow = new QWidget;
    auto *tempRowL = new QHBoxLayout(tempRow);
    tempRowL->setContentsMargins(0, 0, 0, 0);
    tempRowL->addWidget(m_lblTemperature, 1);
    auto *btnTempRefresh = new QPushButton("Refresh");
    tempRowL->addWidget(btnTempRefresh);
    devLayout->addRow("Temperature:", tempRow);

    auto *btnFindMe = new QPushButton("Find Me (LED)");
    devLayout->addRow(btnFindMe);
    auto *devOuter = new QVBoxLayout(devGroup);
    devOuter->setContentsMargins(0, 0, 0, 0);
    devOuter->addWidget(devContent);
    makeCollapsible(devGroup, devContent, false);
    layout->addWidget(devGroup);

    // --- Preview (display-only, does not affect capture) ---
    auto *prevGroup = new QGroupBox("Preview");
    auto *prevContent = new QWidget;
    auto *prevLayout = new QFormLayout(prevContent);
    m_cmbDisplayFps = new QComboBox;
    m_cmbDisplayFps->addItem("30 fps", 30);
    m_cmbDisplayFps->addItem("25 fps", 25);
    m_cmbDisplayFps->addItem("20 fps", 20);
    m_cmbDisplayFps->addItem("15 fps", 15);
    m_cmbDisplayFps->setCurrentIndex(1);   // 25 fps default
    prevLayout->addRow("Display FPS:", m_cmbDisplayFps);
    auto *prevOuter = new QVBoxLayout(prevGroup);
    prevOuter->setContentsMargins(0, 0, 0, 0);
    prevOuter->addWidget(prevContent);
    makeCollapsible(prevGroup, prevContent, false);
    layout->addWidget(prevGroup);
    connect(m_cmbDisplayFps, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int) { emit displayFpsChanged(displayFps()); });

    layout->addStretch();

    scrollArea->setWidget(container);
    outerLayout->addWidget(scrollArea);

    // Connections
    connect(btnApply, &QPushButton::clicked, this, [this]() {
        emit applyRequested(static_cast<uint32_t>(m_spinExposure->value()),
                            static_cast<uint32_t>(m_spinGain->value()),
                            static_cast<uint32_t>(m_spinFrameRate->value()));
    });

    connect(btnRoiApply, &QPushButton::clicked, this, [this]() {
        emit roiApplyRequested(static_cast<uint32_t>(m_spinWidth->value()),
                               static_cast<uint32_t>(m_spinHeight->value()),
                               static_cast<uint32_t>(m_spinOffsetX->value()),
                               static_cast<uint32_t>(m_spinOffsetY->value()));
    });

    connect(btnResetFps, &QPushButton::clicked,
            this, &ParameterPanel::resetFramerateRequested);

    connect(btnFindMe, &QPushButton::clicked, this, &ParameterPanel::findMeRequested);
    connect(btnTempRefresh, &QPushButton::clicked, this, &ParameterPanel::temperatureRefreshRequested);

    connect(m_cmbTriggerMode, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this]() {
        bool trigOn = m_cmbTriggerMode->currentData().toUInt() != 0;
        if (trigOn) {
            /* Reset source to placeholder when enabling trigger */
            m_cmbTriggerSource->setCurrentIndex(0);
        } else {
            /* Turning off: emit immediately */
            emit triggerConfigChanged(0, 0, 0);
        }
        updateTriggerUI();
    });

    connect(m_cmbTriggerSource, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this]() {
        updateTriggerUI();
        uint32_t src = m_cmbTriggerSource->currentData().toUInt();
        if (src == 0xFFFF) return;  /* placeholder, don't write registers */
        if (m_cmbTriggerMode->currentData().toUInt() != 0)
            emit triggerConfigChanged(
                m_cmbTriggerMode->currentData().toUInt(),
                src,
                m_cmbTriggerActivation->currentData().toUInt());
    });

    connect(m_cmbTriggerActivation, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this]() {
        uint32_t src = m_cmbTriggerSource->currentData().toUInt();
        if (src == 0xFFFF) return;
        if (m_cmbTriggerMode->currentData().toUInt() != 0)
            emit triggerConfigChanged(
                m_cmbTriggerMode->currentData().toUInt(),
                src,
                m_cmbTriggerActivation->currentData().toUInt());
    });

    connect(m_btnSoftwareTrigger, &QPushButton::clicked,
            this, &ParameterPanel::softwareTriggerRequested);

    updateTriggerUI();
}

void ParameterPanel::setCameraInfo(const QString &manufacturer, const QString &model,
                                    const QString &serial, const QString &firmware,
                                    uint32_t sensorW, uint32_t sensorH)
{
    m_lblManufacturer->setText(manufacturer);
    m_lblModel->setText(model);
    m_lblSerial->setText(serial);
    m_lblFirmware->setText(firmware);
    m_lblSensor->setText(QString("%1 x %2").arg(sensorW).arg(sensorH));
}

void ParameterPanel::setCurrentValues(uint32_t exposure, uint32_t gain)
{
    m_spinExposure->setValue(static_cast<int>(exposure));
    m_spinGain->setValue(static_cast<int>(gain));
}

void ParameterPanel::setFrameRateValue(uint32_t fps)
{
    if (fps == 0) return;   /* camera returned no-value; leave spinbox alone */
    m_spinFrameRate->setValue(static_cast<int>(fps));
}

void ParameterPanel::setFps(double fps)
{
    m_lblFps->setText(QString::number(fps, 'f', 1));
}

void ParameterPanel::setRoiValues(uint32_t width, uint32_t height,
                                   uint32_t offsetX, uint32_t offsetY,
                                   uint32_t maxW, uint32_t maxH)
{
    m_spinWidth->setRange(1, static_cast<int>(maxW));
    m_spinHeight->setRange(1, static_cast<int>(maxH));
    m_spinOffsetX->setRange(0, static_cast<int>(maxW - 1));
    m_spinOffsetY->setRange(0, static_cast<int>(maxH - 1));
    m_spinWidth->setValue(static_cast<int>(width));
    m_spinHeight->setValue(static_cast<int>(height));
    m_spinOffsetX->setValue(static_cast<int>(offsetX));
    m_spinOffsetY->setValue(static_cast<int>(offsetY));
}

void ParameterPanel::setTemperature(uint32_t temp)
{
    /* IMX296 temperature register is in 0.1 degree C units */
    double celsius = temp / 10.0;
    m_lblTemperature->setText(QString::number(celsius, 'f', 1) + " C");
}

void ParameterPanel::updateTriggerUI()
{
    bool trigOn = m_cmbTriggerMode->currentData().toUInt() != 0;
    uint32_t src = m_cmbTriggerSource->currentData().toUInt();
    bool validSource = (src != 0xFFFF);
    bool isSoftware = (src == 4);

    m_cmbTriggerSource->setEnabled(trigOn);
    m_cmbTriggerActivation->setEnabled(trigOn && validSource && !isSoftware);
    m_btnSoftwareTrigger->setEnabled(trigOn && validSource && isSoftware);
}

uint32_t ParameterPanel::triggerMode() const {
    return m_cmbTriggerMode->currentData().toUInt();
}

uint32_t ParameterPanel::triggerSource() const {
    return m_cmbTriggerSource->currentData().toUInt();
}

uint32_t ParameterPanel::triggerActivation() const {
    return m_cmbTriggerActivation->currentData().toUInt();
}

/* ---------------- Levels (display-only) ---------------- */

void ParameterPanel::buildLevelsControls()
{
    /* Levels stretch: map [dark,light] to full range. Off by default.
     * "Auto" sets dark/light to the frame's min/max. */
    m_levelsGroup = new QGroupBox("Levels");
    auto *content = new QWidget;
    auto *hForm = new QFormLayout(content);
    hForm->setContentsMargins(4, 4, 4, 4);
    m_histEnable = new QCheckBox("Enabled");
    m_histDark = new QSpinBox;  m_histDark->setRange(0, 255);  m_histDark->setValue(0);
    m_histLight = new QSpinBox; m_histLight->setRange(0, 255); m_histLight->setValue(255);
    m_histAuto = new QPushButton("Auto");
    hForm->addRow(m_histEnable);
    hForm->addRow("Dark Point", m_histDark);
    hForm->addRow("Light Point", m_histLight);
    hForm->addRow(m_histAuto);
    connect(m_histEnable, &QCheckBox::toggled, this, &ParameterPanel::levelsChanged);
    connect(m_histDark,  QOverload<int>::of(&QSpinBox::valueChanged), this, &ParameterPanel::levelsChanged);
    connect(m_histLight, QOverload<int>::of(&QSpinBox::valueChanged), this, &ParameterPanel::levelsChanged);
    connect(m_histAuto, &QPushButton::clicked, this, &ParameterPanel::autoLevelsRequested);

    auto *outer = new QVBoxLayout(m_levelsGroup);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(content);
    makeCollapsible(m_levelsGroup, content, false);
}

int    ParameterPanel::displayFps() const {
    return m_cmbDisplayFps ? m_cmbDisplayFps->currentData().toInt() : 25;
}
bool   ParameterPanel::histEnabled()  const { return m_histEnable && m_histEnable->isChecked(); }
int    ParameterPanel::histDark()     const { return m_histDark  ? m_histDark->value()  : 0; }
int    ParameterPanel::histLight()    const { return m_histLight ? m_histLight->value() : 255; }

void ParameterPanel::setLevels(int dark, int light)
{
    {
        QSignalBlocker bd(m_histDark), bl(m_histLight), be(m_histEnable);
        m_histDark->setValue(dark);
        m_histLight->setValue(light);
        m_histEnable->setChecked(true);
    }
    emit levelsChanged();
}
