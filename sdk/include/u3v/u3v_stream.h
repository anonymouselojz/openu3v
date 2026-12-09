/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
/**
 * u3v_stream.h - Image streaming engine
 *
 * Handles U3V stream protocol: Leader → Payload → Trailer
 * Provides synchronous single-frame grab and async callback-based streaming.
 */
#ifndef U3V_STREAM_H
#define U3V_STREAM_H

#include "u3v_types.h"
#include "u3v_export.h"
#include "u3v_camera.h"
#include "u3v_pipeline.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Stream configuration */
typedef struct {
    uint32_t num_buffers;       /* images the library holds for the application while it
                                   is busy (default: 4; 0 = default). The receive queue is
                                   never shorter than 32 images; larger values extend it. */
    uint32_t timeout_ms;        /* per-grab timeout (default: 5000; 0 = default) */
    uint32_t transfer_size;     /* read request size for image data
                                   (0 = auto: one read per image, recommended) */
} u3v_stream_config_t;

/* Create stream engine for a connected camera */
U3V_API u3v_status_t u3v_stream_create(u3v_stream_t **stream, u3v_camera_t *cam,
                                const u3v_stream_config_t *config);

/* Destroy stream engine and free all buffers */
U3V_API void u3v_stream_destroy(u3v_stream_t *stream);

/* Allocate an image buffer (caller must free with u3v_buffer_free) */
U3V_API u3v_status_t u3v_buffer_alloc(u3v_buffer_t *buf, uint32_t size);

/* Free image buffer data */
U3V_API void u3v_buffer_free(u3v_buffer_t *buf);

/* Grab a single frame (synchronous, blocking).
 * Camera must be in streaming state (u3v_camera_start called).
 * Buffer must be pre-allocated with u3v_buffer_alloc. */
U3V_API u3v_status_t u3v_stream_grab(u3v_stream_t *stream, u3v_buffer_t *buf);

/* Attach an ISP pipeline. The stream borrows the pointer; caller retains
 * ownership and must keep it alive until detach or stream destroy.
 * Pass NULL to detach. Also detached automatically on stream destroy. */
U3V_API u3v_status_t u3v_stream_set_pipeline(u3v_stream_t *stream, u3v_pipeline_t *pipe);

/* Currently attached pipeline (or NULL). */
U3V_API u3v_pipeline_t* u3v_stream_get_pipeline(const u3v_stream_t *stream);

/* Grab a frame using stream-owned raw storage, then run the attached
 * pipeline (if any). `out` receives a VIEW; its data pointer aliases
 * either the stream's internal raw buffer (no pipeline / bypass) or the
 * pipeline's scratch. Caller MUST NOT call u3v_buffer_free on `out`.
 *
 * The view is valid until the next u3v_stream_grab_view / u3v_stream_grab
 * call on the same stream, or until the stream / pipeline is destroyed. */
U3V_API u3v_status_t u3v_stream_grab_view(u3v_stream_t *stream, u3v_buffer_t *out);

/* Automatic recovery of a free-run camera that stops sending. Enabled by
 * default. When nothing arrives for clearly longer than a frame period, the
 * library stops and restarts acquisition on that camera by itself; the grab
 * that detected the silence still returns U3V_ERR_TIMEOUT and the following
 * grabs deliver frames again. Never acts in trigger mode or in single /
 * multi-frame acquisition. */
U3V_API u3v_status_t u3v_stream_set_auto_restart(u3v_stream_t *stream, int enable);
U3V_API int          u3v_stream_get_auto_restart(const u3v_stream_t *stream);

/* Number of automatic restarts performed on this stream since it was created. */
U3V_API uint32_t     u3v_stream_get_restart_count(const u3v_stream_t *stream);

/* Save raw image data to file (PGM for mono8, PPM for RGB8, raw binary otherwise) */
U3V_API u3v_status_t u3v_buffer_save(const u3v_buffer_t *buf, const char *filename);

#ifdef __cplusplus
}
#endif

#endif /* U3V_STREAM_H */
