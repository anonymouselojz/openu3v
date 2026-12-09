/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
/**
 * u3v_internal.h - SDK-internal definitions (not part of the public API)
 *
 * Contains the full u3v_camera struct layout and pulls in every internal
 * header needed to describe its members (usb handle, protocol context,
 * sensor register maps).
 *
 * This file lives in sdk/src/ so the packaging script's public-header copy
 * (from sdk/include/u3v/) never touches it. Applications see only the
 * opaque forward declaration `typedef struct u3v_camera u3v_camera_t;`
 * from u3v_types.h and interact through the function API.
 *
 * If you find yourself needing to include this from anywhere outside
 * sdk/src/, that's a sign the public API is missing a getter/setter.
 */
#ifndef U3V_INTERNAL_H
#define U3V_INTERNAL_H

#include "u3v/u3v_types.h"
#include "u3v/u3v_camera.h"      /* brings u3v_cam_info_t + function decls */
#include "u3v/u3v_usb.h"
#include "u3v/u3v_protocol.h"
#include "u3v/u3v_imx296.h"
#include "u3v/u3v_pipeline.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Camera state — internal only. */
typedef enum {
    U3V_CAM_STATE_DISCONNECTED = 0,
    U3V_CAM_STATE_CONNECTED,
    U3V_CAM_STATE_STREAMING,
} u3v_cam_state_t;

/* Dynamic register map, populated from GenICam XML or sensor defaults.
 * Internal only — register addresses are not part of the public API. */
typedef struct {
    uint64_t width;
    uint64_t height;
    uint64_t offset_x;
    uint64_t offset_y;
    uint64_t pixel_format;
    uint64_t payload_size;
    uint64_t sensor_width;
    uint64_t sensor_height;
    uint64_t width_max;
    uint64_t height_max;
    uint64_t acq_mode;
    uint64_t acq_start;
    uint64_t acq_stop;
    uint64_t acq_frame_rate;
    uint64_t acq_frame_count;
    uint64_t exposure_time;
    uint64_t exposure_auto;
    uint64_t gain;
    uint64_t temperature;
    uint64_t device_reset;
    uint64_t fw_version;
    /* Trigger */
    uint64_t trigger_selector;
    uint64_t trigger_mode;
    uint64_t trigger_source;
    uint64_t trigger_activation;
    uint64_t trigger_software;
    uint64_t line_debounce_time;
    /* Strobe */
    uint64_t strobe_duration;
    uint64_t strobe_delay;
    uint64_t strobe_pre_delay;
    /* Value each command feature is executed with (GenICam <CommandValue>).
     * Filled by the sensor defaults and overridden by the camera XML. */
    uint32_t acq_start_value;
    uint32_t acq_stop_value;
    uint32_t trigger_software_value;
    uint32_t device_reset_value;
    /* Register value of each AcquisitionMode entry, indexed by the public
     * U3V_ACQ_MODE_* constant (0 continuous, 1 single frame, 2 multi frame).
     * Filled by the sensor defaults and overridden by the camera XML
     * (<EnumEntry Name="Continuous"><Value>...</Value>). */
    uint32_t acq_mode_values[3];
} u3v_regmap_t;

/* Camera handle — INTERNAL LAYOUT. Never expose in public headers. */
struct u3v_camera {
    u3v_usb_handle_t *usb;
    u3v_protocol_t    proto;
    u3v_cam_state_t   state;
    u3v_cam_info_t    info;
    u3v_regmap_t      regmap;
    /* Last known acquisition settings: written through by the setters and
     * refreshed from the camera at u3v_camera_start(). Lets the stream decide
     * about silence without a control transfer at that moment. */
    uint32_t          trigger_mode_cache;
    uint32_t          acq_mode_cache;
    uint32_t          exposure_us_cache;
    /* u3v_camera_start() in trigger mode: 0 = plain start (default), 1 = one
     * more stop/start cycle before it returns, needed by some cameras
     * (U3V_ARMED_START=1 in the environment sets it for the process). */
    int               armed_start;
};

/* Pipeline <-> stream glue (u3v_pipeline.c). The stream hands the pipeline
 * the camera's identity when it is bound, and the live camera only for the
 * duration of one process call, so neither object ever dereferences the
 * other after the application has destroyed it. */
void         u3v_pipeline_bind_identity_(u3v_pipeline_t *pipe, u3v_camera_t *cam);
u3v_status_t u3v_pipeline_process_with_camera_(u3v_pipeline_t *pipe, u3v_camera_t *cam,
                                               const u3v_buffer_t *in, u3v_buffer_t *out);

#ifdef __cplusplus
}
#endif

#endif /* U3V_INTERNAL_H */
