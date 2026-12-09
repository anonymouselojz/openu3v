/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
/**
 * u3v_camera.h - High-level camera control API
 *
 * Provides device discovery, connection management, and feature access
 * for USB3 Vision cameras with dynamic register discovery via GenICam XML.
 */
#ifndef U3V_CAMERA_H
#define U3V_CAMERA_H

#include "u3v_types.h"
#include "u3v_export.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Camera device info returned by u3v_camera_get_info(). */
typedef struct {
    char     manufacturer[64];
    char     model[64];
    char     serial[64];
    char     firmware_version[64];
    uint32_t sensor_width;
    uint32_t sensor_height;
    uint32_t width_max;
    uint32_t height_max;
} u3v_cam_info_t;

/* struct u3v_camera itself is opaque to callers — pass around u3v_camera_t*
 * pointers only. The full layout is an SDK-internal detail. */

/* ---- Lifecycle ---- */

/* SDK version / identity string, e.g. "U3V Camera SDK 3.0.0 (Joe Zou)".
 * Returns a static string owned by the library; do not free. */
U3V_API const char* u3v_get_version(void);

/* Initialize SDK (call once at startup) */
U3V_API u3v_status_t u3v_sdk_init(void);

/* Shutdown SDK (call once at exit) */
U3V_API void u3v_sdk_shutdown(void);

/* Discover cameras. Returns number found, fills info[] */
U3V_API int u3v_discover(u3v_device_info_t *info, int max_devices);

/* Open camera by device index */
U3V_API u3v_status_t u3v_camera_open(u3v_camera_t **cam, int device_index);

/* Close camera and free resources */
U3V_API void u3v_camera_close(u3v_camera_t *cam);

/* Get device info (populated after open) */
U3V_API const u3v_cam_info_t* u3v_camera_get_info(u3v_camera_t *cam);

/* ---- Image Format ---- */

U3V_API u3v_status_t u3v_camera_get_width(u3v_camera_t *cam, uint32_t *width);
U3V_API u3v_status_t u3v_camera_set_width(u3v_camera_t *cam, uint32_t width);
U3V_API u3v_status_t u3v_camera_get_height(u3v_camera_t *cam, uint32_t *height);
U3V_API u3v_status_t u3v_camera_set_height(u3v_camera_t *cam, uint32_t height);
U3V_API u3v_status_t u3v_camera_get_offset_x(u3v_camera_t *cam, uint32_t *offset_x);
U3V_API u3v_status_t u3v_camera_set_offset_x(u3v_camera_t *cam, uint32_t offset_x);
U3V_API u3v_status_t u3v_camera_get_offset_y(u3v_camera_t *cam, uint32_t *offset_y);
U3V_API u3v_status_t u3v_camera_set_offset_y(u3v_camera_t *cam, uint32_t offset_y);
U3V_API u3v_status_t u3v_camera_get_pixel_format(u3v_camera_t *cam, uint32_t *fmt);
U3V_API u3v_status_t u3v_camera_set_pixel_format(u3v_camera_t *cam, uint32_t fmt);
U3V_API u3v_status_t u3v_camera_get_payload_size(u3v_camera_t *cam, uint32_t *size);

/* ---- Acquisition Control ---- */

U3V_API u3v_status_t u3v_camera_set_acq_mode(u3v_camera_t *cam, uint32_t mode);
U3V_API u3v_status_t u3v_camera_start(u3v_camera_t *cam);
U3V_API u3v_status_t u3v_camera_stop(u3v_camera_t *cam);

/* Armed start (default off). When enabled, u3v_camera_start() in trigger
 * mode cycles the acquisition once more before it returns, so that the device
 * is ready for the first trigger it receives; this adds about 200 ms to the
 * start. Most devices do not need it. The environment variable U3V_ARMED_START=1 sets the default for a process. */
U3V_API u3v_status_t u3v_camera_set_armed_start(u3v_camera_t *cam, int enable);
U3V_API int          u3v_camera_get_armed_start(const u3v_camera_t *cam);
U3V_API u3v_status_t u3v_camera_get_frame_rate(u3v_camera_t *cam, uint32_t *fps);
U3V_API u3v_status_t u3v_camera_set_frame_rate(u3v_camera_t *cam, uint32_t fps);
U3V_API u3v_status_t u3v_camera_get_frame_count(u3v_camera_t *cam, uint32_t *count);
U3V_API u3v_status_t u3v_camera_set_frame_count(u3v_camera_t *cam, uint32_t count);

/* ---- Exposure ---- */

U3V_API u3v_status_t u3v_camera_get_exposure(u3v_camera_t *cam, uint32_t *time_us);
U3V_API u3v_status_t u3v_camera_set_exposure(u3v_camera_t *cam, uint32_t time_us);
U3V_API u3v_status_t u3v_camera_set_exposure_auto(u3v_camera_t *cam, uint32_t enable);
U3V_API u3v_status_t u3v_camera_get_exposure_auto(u3v_camera_t *cam, uint32_t *enable);

/* ---- Gain ---- */

U3V_API u3v_status_t u3v_camera_get_gain(u3v_camera_t *cam, uint32_t *gain);
U3V_API u3v_status_t u3v_camera_set_gain(u3v_camera_t *cam, uint32_t gain);

/* ---- Trigger ---- */

U3V_API u3v_status_t u3v_camera_set_trigger_selector(u3v_camera_t *cam, uint32_t selector);
U3V_API u3v_status_t u3v_camera_get_trigger_mode(u3v_camera_t *cam, uint32_t *mode);
U3V_API u3v_status_t u3v_camera_set_trigger_mode(u3v_camera_t *cam, uint32_t mode);
U3V_API u3v_status_t u3v_camera_get_trigger_source(u3v_camera_t *cam, uint32_t *source);
U3V_API u3v_status_t u3v_camera_set_trigger_source(u3v_camera_t *cam, uint32_t source);
U3V_API u3v_status_t u3v_camera_set_trigger_activation(u3v_camera_t *cam, uint32_t activation);
U3V_API u3v_status_t u3v_camera_get_trigger_activation(u3v_camera_t *cam, uint32_t *activation);
U3V_API u3v_status_t u3v_camera_send_software_trigger(u3v_camera_t *cam);
U3V_API u3v_status_t u3v_camera_set_line_debounce(u3v_camera_t *cam, uint32_t time_us);
U3V_API u3v_status_t u3v_camera_get_line_debounce(u3v_camera_t *cam, uint32_t *time_us);
U3V_API u3v_status_t u3v_camera_set_strobe(u3v_camera_t *cam, uint32_t duration,
                                    uint32_t delay, uint32_t pre_delay);
U3V_API u3v_status_t u3v_camera_get_strobe(u3v_camera_t *cam, uint32_t *duration,
                                    uint32_t *delay, uint32_t *pre_delay);

/* ---- Misc ---- */

U3V_API u3v_status_t u3v_camera_get_temperature(u3v_camera_t *cam, uint32_t *temp);
U3V_API u3v_status_t u3v_camera_reset(u3v_camera_t *cam);
U3V_API u3v_status_t u3v_camera_find_me(u3v_camera_t *cam);
U3V_API void u3v_camera_flush_stream(u3v_camera_t *cam);

/* ---- Raw register access ---- */

U3V_API u3v_status_t u3v_camera_read_reg(u3v_camera_t *cam, uint64_t addr, uint32_t *val);
U3V_API u3v_status_t u3v_camera_write_reg(u3v_camera_t *cam, uint64_t addr, uint32_t val);

#ifdef __cplusplus
}
#endif

#endif /* U3V_CAMERA_H */
