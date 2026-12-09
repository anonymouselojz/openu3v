/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
/**
 * u3v_imx296.h - IMX296 camera register addresses
 *
 * Register addresses for U3V cameras with Sony IMX296 sensor.
 * All registers are 32-bit little-endian unless noted otherwise.
 */
#ifndef U3V_IMX296_H
#define U3V_IMX296_H

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Bootstrap register base addresses ---- */
#define IMX296_SBRM_BASE                0x00050000
#define IMX296_SIRM_BASE                0x00062000

/* ---- Device Control ---- */
#define IMX296_REG_FW_VERSION           0x00030024
#define IMX296_REG_DEVICE_UPTIME        0x00030048
#define IMX296_REG_BOARD_TYPE           0x0003004C
#define IMX296_REG_MAX_THROUGHPUT       0x0003006C
#define IMX296_REG_CONNECTION_STATUS    0x000300BC
#define IMX296_REG_LINK_THROUGHPUT_MODE 0x00030100
#define IMX296_REG_LINK_THROUGHPUT      0x00030110
#define IMX296_REG_HEARTBEAT_MODE       0x00030130
#define IMX296_REG_HEARTBEAT_TIMEOUT    0x00030140
#define IMX296_REG_CMD_TIMEOUT          0x00030150
#define IMX296_REG_DEVICE_RESET         0x00030180
#define IMX296_REG_TEMPERATURE          0x000301B0
#define IMX296_REG_FIND_ME              0x000302B0

/* ---- Sensor / Image Format ---- */
#define IMX296_REG_SENSOR_WIDTH         0x00030300
#define IMX296_REG_SENSOR_HEIGHT        0x00030304
#define IMX296_REG_SENSOR_TAPS          0x00030308
#define IMX296_REG_SENSOR_DIGI_TAPS     0x0003030C
#define IMX296_REG_WIDTH_MAX            0x00030310
#define IMX296_REG_HEIGHT_MAX           0x00030314
#define IMX296_REG_REGION_MODE          0x00030318
#define IMX296_REG_REGION_DEST          0x00030320
#define IMX296_REG_WIDTH                0x00030360
#define IMX296_REG_HEIGHT               0x000303A0
#define IMX296_REG_OFFSET_X             0x000303E0
#define IMX296_REG_OFFSET_Y             0x00030420
#define IMX296_REG_LINE_PITCH           0x00030460
#define IMX296_REG_DECIMATION           0x00030600
#define IMX296_REG_REVERSE_X            0x00030608
#define IMX296_REG_REVERSE_Y            0x0003060C
#define IMX296_REG_PIXEL_FORMAT         0x00030610
#define IMX296_REG_PIXEL_CODING         0x00030660
#define IMX296_REG_PIXEL_COLOR_FILTER   0x00030668
#define IMX296_REG_TEST_PATTERN         0x00030680
#define IMX296_REG_DEINTERLACING        0x000306C4
#define IMX296_REG_FRAME_SPEC_INFO      0x000306DC
#define IMX296_REG_VIDEO_MODE           0x000306F0

/* ---- Acquisition Control ---- */
#define IMX296_REG_ACQ_MODE             0x00030800
#define IMX296_REG_ACQ_START            0x00030804
#define IMX296_REG_ACQ_STOP             0x00030808
#define IMX296_REG_ACQ_FRAME_COUNT      0x00030814
#define IMX296_REG_ACQ_BURST_COUNT      0x00030818
#define IMX296_REG_ACQ_FRAME_RATE       0x0003081C
#define IMX296_REG_RESULTING_FRAME_RATE 0x00030824
#define IMX296_REG_ACQ_LINE_RATE        0x0003082C

/* ---- Exposure ---- */
#define IMX296_REG_EXPOSURE_MODE        0x00030B00
#define IMX296_REG_EXPOSURE_TIME        0x00030B04
#define IMX296_REG_EXPOSURE_AUTO        0x00030B08
#define IMX296_REG_RESULTING_LINE_RATE  0x00030B0C
#define IMX296_REG_ACQ_STATUS           0x00030B10
#define IMX296_REG_FRAME_TIMEOUT_EN     0x00030B14
#define IMX296_REG_FRAME_TIMEOUT_TIME   0x00030B18

/* ---- Trigger ---- */
#define IMX296_REG_TRIGGER_SELECTOR     0x00030834
#define IMX296_REG_TRIGGER_MODE         0x00030848
#define IMX296_REG_TRIGGER_SOURCE       0x000308C8
#define IMX296_REG_TRIGGER_ACTIVATION   0x00030854
#define IMX296_REG_TRIGGER_SOFTWARE     0x00030888
#define IMX296_REG_LINE_DEBOUNCE_TIME   0x00030F20
#define IMX296_REG_STROBE_DURATION      0x00030FA0
#define IMX296_REG_STROBE_DELAY         0x00031020
#define IMX296_REG_STROBE_PRE_DELAY     0x000310A0

/* ---- Analog Control (Gain / Black Level / Color) ---- */
#define IMX296_REG_GAIN                 0x00020004  /* GainRawReg (0-480) */
#define IMX296_REG_DIGITAL_SHIFT        0x00031244
#define IMX296_REG_BLACK_LEVEL_CTRL     0x0003124C
#define IMX296_REG_BLACK_LEVEL          0x00031250
#define IMX296_REG_BLACK_LEVEL_AUTO     0x00031270
#define IMX296_REG_NUC_ENABLE           0x000312A0
#define IMX296_REG_BALANCE_RATIO        0x000312C0
#define IMX296_REG_BALANCE_WHITE_AUTO   0x000312E0
#define IMX296_REG_GAMMA                0x00031300
#define IMX296_REG_GAMMA_CTRL           0x00031308
#define IMX296_REG_SHARPNESS            0x00031310
#define IMX296_REG_SHARPNESS_CTRL       0x00031314
#define IMX296_REG_HUE                  0x00031320
#define IMX296_REG_HUE_CTRL             0x00031324
#define IMX296_REG_SATURATION           0x00031330
#define IMX296_REG_SATURATION_CTRL      0x00031334
#define IMX296_REG_BRIGHTNESS           0x0003133C

/* ---- Auto Exposure / Gain Limits ---- */
#define IMX296_REG_AUTO_AOI_WIDTH       0x00031360
#define IMX296_REG_AUTO_AOI_HEIGHT      0x00031380
#define IMX296_REG_AUTO_AOI_OFFSET_X    0x000313A0
#define IMX296_REG_AUTO_AOI_OFFSET_Y    0x000313C0
#define IMX296_REG_AUTO_AOI_USAGE       0x000313F0
#define IMX296_REG_AUTO_EXP_LOWER       0x00031400
#define IMX296_REG_AUTO_EXP_UPPER       0x00031404
#define IMX296_REG_AUTO_GAIN_LOWER      0x00031408
#define IMX296_REG_AUTO_GAIN_UPPER      0x0003140C
#define IMX296_REG_GAIN_SHUT_PRIOR      0x00031430
#define IMX296_REG_HDR_ENABLE           0x00031450
#define IMX296_REG_HDR_SHUTTER          0x00031454

/* ---- Transport / Payload ---- */
#define IMX296_REG_PAYLOAD_SIZE         0x00031900
#define IMX296_REG_USER_SET_CURRENT     0x00031800

/* ---- Chunk Data ---- */
#define IMX296_REG_CHUNK_MODE_ACTIVE    0x00150004
#define IMX296_REG_CHUNK_ENABLE         0x00150024
#define IMX296_REG_CHUNK_SELECTOR       0x00150048

/* ---- LUT / Correction Tables ---- */
#define IMX296_REG_DPC_TABLE            0x00070000
#define IMX296_REG_LUT_TABLE            0x00078000
#define IMX296_REG_FPNC_TABLE           0x00080000
#define IMX296_REG_PRNUC_TABLE          0x00088000
#define IMX296_REG_DPC_SAVE             0x000E1000
#define IMX296_REG_DPC_ENABLE           0x000E1004
#define IMX296_REG_FPNC_SAVE           0x000E1008
#define IMX296_REG_FPNC_ENABLE         0x000E100C
#define IMX296_REG_PRNUC_SAVE          0x000E1010
#define IMX296_REG_PRNUC_ENABLE        0x000E1014

/* ---- Acquisition mode values ---- */
#define IMX296_ACQ_MODE_CONTINUOUS      0
#define IMX296_ACQ_MODE_SINGLE          1
#define IMX296_ACQ_MODE_MULTI           2

/* ---- Exposure mode values ---- */
#define IMX296_EXPOSURE_TIMED           1
#define IMX296_EXPOSURE_TRIGGER_WIDTH   2

/* ---- Trigger selector values ---- */
#define IMX296_TRIGGER_SEL_ACQ_START    1
#define IMX296_TRIGGER_SEL_FRAME_START  2

/* ---- Trigger mode values ---- */
#define IMX296_TRIGGER_MODE_OFF         0
#define IMX296_TRIGGER_MODE_ON          1

/* ---- Trigger source values ---- */
#define IMX296_TRIGGER_SRC_LINE0        0
#define IMX296_TRIGGER_SRC_LINE1        1
#define IMX296_TRIGGER_SRC_LINE2        2
#define IMX296_TRIGGER_SRC_LINE3        3
#define IMX296_TRIGGER_SRC_SOFTWARE     4

/* ---- Trigger activation values ---- */
#define IMX296_TRIGGER_ACT_FALLING_EDGE 2
#define IMX296_TRIGGER_ACT_RISING_EDGE  3

/* ---- IMX296 sensor defaults ---- */
#define IMX296_SENSOR_WIDTH_DEFAULT     1440
#define IMX296_SENSOR_HEIGHT_DEFAULT    1080

#ifdef __cplusplus
}
#endif

#endif /* U3V_IMX296_H */
