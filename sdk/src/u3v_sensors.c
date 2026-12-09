/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
/**
 * u3v_sensors.c - Per-sensor regmap initialization + VID/PID dispatch table
 *
 * Splits sensor selection out of u3v_camera.c (was a 2-branch if-else)
 * and out of u3v_xml.c (where _init_defaults and _init_basler historically
 * lived for proximity to the XML fallback path). See u3v_sensors.h for
 * the contract.
 */
#include <stdlib.h>
#include <string.h>
#include "u3v_sensors.h"
#include "u3v/u3v_imx296.h"

/* ============================================================
 *  Per-sensor regmap initializers
 * ============================================================ */

/* ---- IMX296 (InnoMaker U3V1456-60GM and compatible Cypress-FX3 firmware) ---- */
void u3v_regmap_init_imx296(u3v_regmap_t *regmap) {
    if (!regmap) return;
    regmap->width              = IMX296_REG_WIDTH;
    regmap->height             = IMX296_REG_HEIGHT;
    regmap->offset_x           = IMX296_REG_OFFSET_X;
    regmap->offset_y           = IMX296_REG_OFFSET_Y;
    regmap->pixel_format       = IMX296_REG_PIXEL_FORMAT;
    regmap->payload_size       = IMX296_REG_PAYLOAD_SIZE;
    regmap->sensor_width       = IMX296_REG_SENSOR_WIDTH;
    regmap->sensor_height      = IMX296_REG_SENSOR_HEIGHT;
    regmap->width_max          = IMX296_REG_WIDTH_MAX;
    regmap->height_max         = IMX296_REG_HEIGHT_MAX;
    regmap->acq_mode           = IMX296_REG_ACQ_MODE;
    regmap->acq_start          = IMX296_REG_ACQ_START;
    regmap->acq_stop           = IMX296_REG_ACQ_STOP;
    regmap->acq_start_value    = 1;
    regmap->acq_stop_value     = 0;   /* AcquisitionStop executes with 0 */
    regmap->trigger_software_value = 1;
    regmap->device_reset_value = 1;
    /* AcquisitionMode register values (camera XML): Continuous 2, SingleFrame 0, MultiFrame 1 */
    regmap->acq_mode_values[U3V_ACQ_MODE_CONTINUOUS]   = 2;
    regmap->acq_mode_values[U3V_ACQ_MODE_SINGLE_FRAME] = 0;
    regmap->acq_mode_values[U3V_ACQ_MODE_MULTI_FRAME]  = 1;
    regmap->acq_frame_rate     = IMX296_REG_ACQ_FRAME_RATE;
    regmap->acq_frame_count    = IMX296_REG_ACQ_FRAME_COUNT;
    regmap->exposure_time      = IMX296_REG_EXPOSURE_TIME;
    regmap->exposure_auto      = IMX296_REG_EXPOSURE_AUTO;
    regmap->gain               = IMX296_REG_GAIN;
    regmap->temperature        = IMX296_REG_TEMPERATURE;
    regmap->device_reset       = IMX296_REG_DEVICE_RESET;
    regmap->fw_version         = IMX296_REG_FW_VERSION;
    /* Trigger */
    regmap->trigger_selector   = IMX296_REG_TRIGGER_SELECTOR;
    regmap->trigger_mode       = IMX296_REG_TRIGGER_MODE;
    regmap->trigger_source     = IMX296_REG_TRIGGER_SOURCE;
    regmap->trigger_activation = IMX296_REG_TRIGGER_ACTIVATION;
    regmap->trigger_software   = IMX296_REG_TRIGGER_SOFTWARE;
    regmap->line_debounce_time = IMX296_REG_LINE_DEBOUNCE_TIME;
    /* Strobe */
    regmap->strobe_duration    = IMX296_REG_STROBE_DURATION;
    regmap->strobe_delay       = IMX296_REG_STROBE_DELAY;
    regmap->strobe_pre_delay   = IMX296_REG_STROBE_PRE_DELAY;
}

/* ---- OV9281 (InnoMaker U3V1280-144GM) ----
 * Register layout currently identical to IMX296 (confirmed 2026-05-11 by
 * u3v_probe on both production samples — all 29 curated addresses match
 * 1:1). Both run InnoMaker Cypress-FX3 firmware; differences are in the
 * sensor (resolution, fps, temperature availability) not in the bus
 * register map. Kept as a separate symbol so future divergence is local. */
void u3v_regmap_init_ov9281(u3v_regmap_t *regmap) {
    u3v_regmap_init_imx296(regmap);
}

/* ---- Basler USB3 Vision (e.g., daA1280-54um) ----
 * Addresses derived from the device's GenICam XML. Some features (frame
 * rate, exposure time, temperature, trigger/strobe) are not exposed at a
 * stable address; XML discovery overlays them when available. */
void u3v_regmap_init_basler(u3v_regmap_t *regmap) {
    if (!regmap) return;
    regmap->width              = 0x1000026CULL;  /* Width */
    regmap->height             = 0x10000294ULL;  /* Height */
    regmap->offset_x           = 0x1000025CULL;  /* OffsetX */
    regmap->offset_y           = 0x10000284ULL;  /* OffsetY */
    regmap->pixel_format       = 0x10000224ULL;  /* PixelFormat */
    regmap->payload_size       = 0x100002E0ULL;  /* PayloadSize */
    regmap->sensor_width       = 0x100002E4ULL;  /* WidthMax (sensor) */
    regmap->sensor_height      = 0x100002E8ULL;  /* HeightMax (sensor) */
    regmap->width_max          = 0x100002E4ULL;
    regmap->height_max         = 0x100002E8ULL;
    regmap->acq_mode           = 0x100000BCULL;  /* AcquisitionMode (n834C) */
    regmap->acq_start          = 0x100000B4ULL;  /* AcquisitionStart (n82CB) */
    regmap->acq_stop           = 0x100000B4ULL;  /* same as start */
    regmap->acq_start_value    = 1;              /* start = 1, stop = 0 in that register */
    regmap->acq_stop_value     = 0;
    regmap->trigger_software_value = 1;
    regmap->device_reset_value = 1;
    regmap->acq_mode_values[U3V_ACQ_MODE_CONTINUOUS]   = 0;   /* overridden by the camera XML */
    regmap->acq_mode_values[U3V_ACQ_MODE_SINGLE_FRAME] = 1;
    regmap->acq_mode_values[U3V_ACQ_MODE_MULTI_FRAME]  = 2;
    regmap->acq_frame_rate     = 0x00000000ULL;  /* Not available — needs XML */
    regmap->acq_frame_count    = 0x00000000ULL;  /* Not available — needs XML */
    regmap->exposure_time      = 0x00000000ULL;  /* Not available — needs XML */
    regmap->exposure_auto      = 0x10000020ULL;
    regmap->gain               = 0x100002A4ULL;  /* GainRaw */
    regmap->temperature        = 0x00000000ULL;
    regmap->device_reset       = 0x00000000ULL;
    regmap->fw_version         = 0xF2F01014ULL;  /* DeviceFirmwareVersion */
    /* Trigger / Strobe — populated by XML discovery if available */
    regmap->trigger_selector   = 0;
    regmap->trigger_mode       = 0;
    regmap->trigger_source     = 0;
    regmap->trigger_activation = 0;
    regmap->trigger_software   = 0;
    regmap->line_debounce_time = 0;
    regmap->strobe_duration    = 0;
    regmap->strobe_delay       = 0;
    regmap->strobe_pre_delay   = 0;
}

/* ---- True generic fallback: zero all fields ----
 * BEHAVIOR CHANGE in SDK 2.1.0: this used to be IMX296-specific (the
 * function was misleadingly named). Callers depending on the historical
 * behavior should switch to u3v_regmap_init_imx296() explicitly. */
void u3v_regmap_init_defaults(u3v_regmap_t *regmap) {
    if (!regmap) return;
    memset(regmap, 0, sizeof(*regmap));
}

/* ============================================================
 *  Dispatch table
 * ============================================================ */

static const u3v_sensor_entry_t SENSOR_TABLE[] = {
    /* Basler — all PIDs */
    { 0x2676, 0x0000, "U3V Camera",                              u3v_regmap_init_basler  },

    /* InnoMaker — verified by u3v_probe 2026-05-11 */
    { 0x04B4, 0x1010, "InnoMaker IMX296 (U3V1456-60GM)",         u3v_regmap_init_imx296  },
    { 0x04B4, 0x1001, "InnoMaker OV9281 (U3V1280-144GM)",        u3v_regmap_init_ov9281  },

    /* InnoMaker — unknown PID, best-effort with IMX296 layout.
     * All InnoMaker firmware variants encountered so far share this. */
    { 0x04B4, 0x0000, "InnoMaker U3V Camera",  u3v_regmap_init_imx296  },

    /* Catch-all — unknown vendor, rely on GenICam XML discovery */
    { 0x0000, 0x0000, "Generic U3V (XML discovery only)",        u3v_regmap_init_defaults },
};
#define SENSOR_TABLE_COUNT (sizeof(SENSOR_TABLE) / sizeof(SENSOR_TABLE[0]))

const u3v_sensor_entry_t *u3v_sensor_lookup(uint16_t vid, uint16_t pid) {
    size_t i;

    /* Pass 1: exact (VID, PID) */
    for (i = 0; i < SENSOR_TABLE_COUNT; i++) {
        if (SENSOR_TABLE[i].vid == vid && SENSOR_TABLE[i].pid == pid)
            return &SENSOR_TABLE[i];
    }
    /* Pass 2: VID match, PID wildcard (0) */
    for (i = 0; i < SENSOR_TABLE_COUNT; i++) {
        if (SENSOR_TABLE[i].vid == vid && SENSOR_TABLE[i].pid == 0)
            return &SENSOR_TABLE[i];
    }
    /* Pass 3: global catch-all (0, 0) */
    for (i = 0; i < SENSOR_TABLE_COUNT; i++) {
        if (SENSOR_TABLE[i].vid == 0 && SENSOR_TABLE[i].pid == 0)
            return &SENSOR_TABLE[i];
    }
    return NULL;
}
