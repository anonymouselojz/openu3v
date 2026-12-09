/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
/**
 * u3v_stream.c - Image streaming engine implementation
 */
#include "u3v/u3v_stream.h"
#include "u3v_internal.h"
#include "u3v/u3v_usb.h"
#include "u3v/u3v_pipeline.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* Framing diagnostics for development builds only: compile with
 * -DU3V_FRAMING_DEBUG and set U3V_DEBUG_FRAMING=1 to log every read that
 * failed to produce a leader / trailer (length + first 16 bytes). Compiled
 * out of release builds. */
#ifdef U3V_FRAMING_DEBUG
static int framing_debug_enabled(void) {
    static int state = -1;
    if (state < 0) { const char *e = getenv("U3V_DEBUG_FRAMING"); state = (e && *e && *e != '0') ? 1 : 0; }
    return state;
}
static void framing_debug_dump(const char *what, int attempt, const uint8_t *p, uint32_t len) {
    if (!framing_debug_enabled()) return;
    fprintf(stderr, "u3v-framing: %s attempt=%d len=%u head=", what, attempt, len);
    for (uint32_t i = 0; i < 16 && i < len; i++) fprintf(stderr, "%02x", p[i]);
    fputc('\n', stderr);
}
#define FRAMING_LOG(...) do { if (framing_debug_enabled()) fprintf(stderr, __VA_ARGS__); } while (0)
#else
#define framing_debug_dump(what, attempt, p, len) ((void)0)
#define FRAMING_LOG(...) ((void)0)
#endif

/* Append n bytes to a circular window of `total` bytes at data; *pos is the
 * write index, *acc the number of valid bytes (saturates at total). */
static void window_append(uint8_t *data, uint32_t total, uint32_t *pos, uint32_t *acc,
                          const uint8_t *src, uint32_t n) {
    if (total == 0 || n == 0) return;
    if (n >= total) {                      /* only the newest `total` bytes matter */
        memcpy(data, src + (n - total), total);
        *pos = 0; *acc = total;
        return;
    }
    uint32_t first = total - *pos;
    if (first > n) first = n;
    memcpy(data + *pos, src, first);
    if (n > first) memcpy(data, src + first, n - first);
    *pos = (*pos + n) % total;
    *acc = (*acc + n > total) ? total : *acc + n;
}

/* Locate a plausible image leader inside a read. Offset 0 is the normal case;
 * otherwise scan 4-byte-aligned offsets. Returns UINT32_MAX when none. */
static uint32_t leader_locate(const uint8_t *p, uint32_t len) {
    if (len < sizeof(u3v_image_leader_t)) return UINT32_MAX;
    const u3v_image_leader_t *h = (const u3v_image_leader_t *)p;
    if (h->magic == U3V_LEADER_MAGIC) return 0;
    for (uint32_t off = 4; off + sizeof(u3v_image_leader_t) <= len; off += 4) {
        uint32_t magic;
        memcpy(&magic, p + off, 4);
        if (magic != U3V_LEADER_MAGIC) continue;
        h = (const u3v_image_leader_t *)(p + off);
        if (h->leader_size < sizeof(u3v_image_leader_t) || h->leader_size > 256) continue;
        if (h->payload_type != U3V_PAYLOAD_TYPE_IMAGE && h->payload_type != U3V_PAYLOAD_TYPE_IMAGE_EXT) continue;
        if (h->width == 0 || h->height == 0 || h->width > 16384 || h->height > 16384) continue;
        return off;
    }
    return UINT32_MAX;
}

#define DEFAULT_NUM_BUFFERS   4
#define DEFAULT_TIMEOUT_MS    5000
#define DEFAULT_TRANSFER_SIZE (128 * 1024)  /* 128 KB */

struct u3v_stream {
    u3v_camera_t       *cam;
    u3v_stream_config_t config;
    uint32_t            payload_size;   /* expected image payload size */
    uint8_t            *read_buf;       /* reusable leader/trailer read buffer */
    uint8_t            *rot_buf;        /* scratch for straightening a recovered payload; lazy */
    u3v_pipeline_t     *pipeline;       /* optional; borrowed, not owned */
    u3v_buffer_t        internal_raw;   /* backing storage for u3v_stream_grab_view */
    int                 auto_restart;   /* automatic restart from grab on long silence */
    uint32_t            silent_ms;      /* consecutive wait with no data at all */
    int                 broken_frame;   /* last grab returned a broken frame (-13 / -6) */
    uint32_t            restart_count;  /* automatic restarts performed */
};

/* Automatic restart: when auto_restart is on and a free-running device sends
 * nothing for clearly longer than its frame period, the stream issues
 * AcquisitionStop + AcquisitionStart itself. Never in trigger mode: a quiet endpoint is normal between
 * triggers, and restarting a camera under a running external pulse train
 * only spends pulses. Never in single/multi-frame acquisition either. */
#define AUTO_RESTART_MIN_SILENCE_MS 250
#define AUTO_RESTART_PERIODS        4

static void stream_note_silence(u3v_stream_t *stream, uint32_t waited_ms) {
    u3v_camera_t *cam = stream->cam;
    stream->silent_ms += waited_ms;
    if (!stream->auto_restart || cam->state != U3V_CAM_STATE_STREAMING) return;
    if (stream->silent_ms < AUTO_RESTART_MIN_SILENCE_MS) return;

    if (cam->acq_mode_cache != U3V_ACQ_MODE_CONTINUOUS) {
        stream->silent_ms = 0;              /* finite acquisition ended */
        return;
    }
    if (cam->trigger_mode_cache != 0) {
        stream->silent_ms = 0;              /* waiting for a trigger */
        return;
    }

    /* Expected frame period: at least the exposure, at least the full-ROI period. */
    uint32_t period_ms = cam->exposure_us_cache / 1000;
    if (period_ms < 17) period_ms = 17;
    uint32_t limit_ms = period_ms * AUTO_RESTART_PERIODS;
    if (limit_ms < AUTO_RESTART_MIN_SILENCE_MS) limit_ms = AUTO_RESTART_MIN_SILENCE_MS;
    if (stream->silent_ms < limit_ms) return;

    u3v_camera_stop(cam);
    if (u3v_camera_start(cam) == U3V_OK) stream->restart_count++;
    stream->silent_ms = 0;
    stream->broken_frame = 0;
}

u3v_status_t u3v_stream_create(u3v_stream_t **stream, u3v_camera_t *cam,
                                const u3v_stream_config_t *config)
{
    if (!stream || !cam) return U3V_ERR_INVALID_PARAM;

    u3v_stream_t *s = (u3v_stream_t *)calloc(1, sizeof(u3v_stream_t));
    if (!s) return U3V_ERR_NO_MEMORY;

    s->cam = cam;
    s->auto_restart = 1;

    /* Apply config or defaults */
    if (config) {
        s->config = *config;
    } else {
        s->config.num_buffers   = DEFAULT_NUM_BUFFERS;
        s->config.timeout_ms    = DEFAULT_TIMEOUT_MS;
        s->config.transfer_size = 0;   /* auto */
    }
    if (s->config.num_buffers == 0)   s->config.num_buffers   = DEFAULT_NUM_BUFFERS;
    if (s->config.timeout_ms == 0)    s->config.timeout_ms    = DEFAULT_TIMEOUT_MS;

    /* Pre-allocate reusable read buffer for leader/trailer reads */
    s->read_buf = (uint8_t *)malloc(65536);
    if (!s->read_buf) { free(s); return U3V_ERR_NO_MEMORY; }

    /* Read payload size from camera */
    u3v_camera_get_payload_size(cam, &s->payload_size);
    if (s->payload_size == 0) {
        uint32_t w = 0, h = 0;
        u3v_camera_get_width(cam, &w);
        u3v_camera_get_height(cam, &h);
        s->payload_size = w * h;
    }

    /* Receive queue: room for num_buffers images (plus their headers) while
     * the application is busy. The USB layer floors this at its default.
     * transfer_size 0 (auto) or at least one payload selects whole-image
     * reads: one read per image, the default. A smaller explicit size selects
     * fixed-size reads. */
    if (s->payload_size > 0 &&
        (s->config.transfer_size == 0 || s->config.transfer_size >= s->payload_size)) {
        s->config.transfer_size = s->payload_size;
        u3v_usb_stream_set_frame_queue(cam->usb, s->config.num_buffers + 2, s->payload_size);
    } else {
        if (s->config.transfer_size == 0) s->config.transfer_size = DEFAULT_TRANSFER_SIZE;
        uint32_t unit  = u3v_usb_stream_queue_unit();
        uint64_t bytes = (uint64_t)s->config.num_buffers * ((uint64_t)s->payload_size + 65536);
        uint64_t depth = (bytes + unit - 1) / unit + 2;
        if (depth > 0xFFFFFFFFu) depth = 0xFFFFFFFFu;
        u3v_usb_stream_set_frame_queue(cam->usb, 0, 0);
        u3v_usb_stream_set_queue_depth(cam->usb, (uint32_t)depth);
    }

    *stream = s;
    return U3V_OK;
}

u3v_status_t u3v_stream_set_auto_restart(u3v_stream_t *stream, int enable) {
    if (!stream) return U3V_ERR_INVALID_PARAM;
    stream->auto_restart = enable ? 1 : 0;
    if (!enable) { stream->silent_ms = 0; stream->broken_frame = 0; }
    return U3V_OK;
}

int u3v_stream_get_auto_restart(const u3v_stream_t *stream) {
    return stream ? stream->auto_restart : 0;
}

uint32_t u3v_stream_get_restart_count(const u3v_stream_t *stream) {
    return stream ? stream->restart_count : 0;
}

void u3v_stream_destroy(u3v_stream_t *stream) {
    if (stream) {
        free(stream->read_buf);
        free(stream->rot_buf);
        free(stream->internal_raw.data);
        free(stream);
    }
}

u3v_status_t u3v_stream_set_pipeline(u3v_stream_t *stream, u3v_pipeline_t *pipe) {
    if (!stream) return U3V_ERR_INVALID_PARAM;
    stream->pipeline = pipe;
    /* Tell the plugins which camera they work for. Only the pipeline passed
     * in is touched: a previously set one may already be destroyed. */
    if (pipe) u3v_pipeline_bind_identity_(pipe, stream->cam);
    return U3V_OK;
}

u3v_pipeline_t* u3v_stream_get_pipeline(const u3v_stream_t *stream) {
    return stream ? stream->pipeline : NULL;
}

u3v_status_t u3v_stream_grab_view(u3v_stream_t *stream, u3v_buffer_t *out) {
    if (!stream || !out) return U3V_ERR_INVALID_PARAM;

    /* Lazy-allocate the internal raw buffer on first use. Sized to
     * payload_size, which is fixed for the current camera settings. */
    if (!stream->internal_raw.data) {
        uint32_t size = stream->payload_size;
        if (size == 0) return U3V_ERR_PROTOCOL;
        u3v_status_t st = u3v_buffer_alloc(&stream->internal_raw, size);
        if (st != U3V_OK) return st;
    }

    u3v_status_t st = u3v_stream_grab(stream, &stream->internal_raw);
    if (st != U3V_OK) return st;

    if (stream->pipeline) {
        return u3v_pipeline_process_with_camera_(stream->pipeline, stream->cam,
                                                 &stream->internal_raw, out);
    }
    /* No pipeline: alias raw. Caller MUST NOT free out->data. */
    *out = stream->internal_raw;
    return U3V_OK;
}

u3v_status_t u3v_buffer_alloc(u3v_buffer_t *buf, uint32_t size) {
    if (!buf || size == 0) return U3V_ERR_INVALID_PARAM;
    memset(buf, 0, sizeof(*buf));
    buf->data = (uint8_t *)calloc(1, size);
    if (!buf->data) return U3V_ERR_NO_MEMORY;
    buf->size = size;
    return U3V_OK;
}

void u3v_buffer_free(u3v_buffer_t *buf) {
    if (!buf) return;
    free(buf->data);
    memset(buf, 0, sizeof(*buf));
}

/* Grab a single frame: Leader -> Payload(s) -> Trailer
 * Includes resync logic: if we read non-leader data, keep reading
 * until we find a valid leader magic, then proceed normally. */
u3v_status_t u3v_stream_grab(u3v_stream_t *stream, u3v_buffer_t *buf) {
    if (!stream || !buf || !buf->data) return U3V_ERR_INVALID_PARAM;

    u3v_usb_handle_t *usb = stream->cam->usb;
    uint32_t timeout = stream->config.timeout_ms;
    u3v_status_t st;

    /* --- 1. Read Leader packet (with resync) ---
     * Reads that do not start with a leader are not thrown away: they are kept
     * in buf->data as a circular window of the most recent payload_size bytes.
     * If a leader turns up part-way through a read with a full payload already
     * accumulated, that accumulated data is taken as the frame (order
     * [payload][leader][trailer]) and only the trailer is still to come; the
     * trailer's block ID must match. A leader at the start of a read is the
     * normal case. */
    uint32_t payload_total = stream->payload_size;
    if (payload_total > buf->size) return U3V_ERR_BUFFER_TOO_SMALL;

    int resync_attempts = 0;
    int max_attempts = (int)(payload_total / 65536) + 8;   /* one frame of data + margin */
    if (max_attempts < 10) max_attempts = 10;
    u3v_image_leader_t *leader = NULL;
    uint8_t leader_buf[1024];
    uint8_t *read_buf = stream->read_buf;
    uint32_t carry_off = 0, carry_len = 0;   /* bytes after the leader, still in read_buf */
    uint32_t acc_pos = 0, acc_total = 0;     /* circular window of pre-leader data in buf->data */
    int late_leader = 0;

    while (resync_attempts < max_attempts) {
        uint32_t leader_len = 0;

        st = u3v_usb_stream_read(usb, read_buf, 65536, &leader_len, timeout);
        if (st == U3V_ERR_TIMEOUT) stream_note_silence(stream, timeout);
        if (st != U3V_OK) return st;
        stream->silent_ms = 0;

        uint32_t pos = (leader_len >= sizeof(u3v_image_leader_t))
                       ? leader_locate(read_buf, leader_len) : UINT32_MAX;
        if (pos != UINT32_MAX) {
            u3v_image_leader_t *hdr = (u3v_image_leader_t *)(read_buf + pos);
            uint32_t lsize = hdr->leader_size;
            if (lsize < sizeof(u3v_image_leader_t) || lsize > sizeof(leader_buf) ||
                pos + lsize > leader_len)
                lsize = (uint32_t)sizeof(u3v_image_leader_t);
            memcpy(leader_buf, read_buf + pos, lsize);
            leader = (u3v_image_leader_t *)leader_buf;
            if (pos > 0) {
                window_append(buf->data, payload_total, &acc_pos, &acc_total, read_buf, pos);
                if (acc_total >= payload_total) late_leader = 1;
            }
            carry_off = pos + lsize;
            carry_len = leader_len - carry_off;
            if (pos == 0 && carry_len == 0 && acc_total >= payload_total) {
                /* A full payload preceded this leader and the leader starts
                 * its own read (payload size a multiple of the read size).
                 * Either the trailer of that payload follows (late leader) or
                 * this is an ordinary leader whose payload follows. Peek. */
                uint32_t peek_len = 0;
                st = u3v_usb_stream_read(usb, read_buf, 65536, &peek_len, timeout);
                if (st != U3V_OK) return st;
                const u3v_image_trailer_t *tr = (const u3v_image_trailer_t *)read_buf;
                if (peek_len >= sizeof(u3v_image_trailer_t) &&
                    tr->magic == U3V_TRAILER_MAGIC && tr->block_id == leader->block_id)
                    late_leader = 1;             /* read_buf holds the trailer */
                carry_off = 0;                   /* otherwise: first payload bytes */
                carry_len = peek_len;
            }
            if (pos || carry_len)
                FRAMING_LOG("u3v-framing: leader-found pos=%u read=%u carry=%u acc=%u late=%d\n",
                            pos, leader_len, carry_len, acc_total, late_leader);
            break;
        }

        framing_debug_dump("leader-miss", resync_attempts, read_buf, leader_len);
        window_append(buf->data, payload_total, &acc_pos, &acc_total, read_buf, leader_len);
        resync_attempts++;
        leader = NULL;
    }

    if (!leader) {
        /* Framing lost before this frame even started: drain residual so the
         * next grab can re-align to a fresh leader instead of cascading. */
        u3v_usb_stream_resync(usb);
        stream->broken_frame = 1;
        return U3V_ERR_PROTOCOL;
    }

    buf->width        = leader->width;
    buf->height       = leader->height;
    buf->pixel_format = leader->pixel_format;
    buf->timestamp    = leader->timestamp;
    buf->block_id     = leader->block_id;

    /* --- 2. Payload data --- */
    uint32_t offset = 0;

    if (late_leader) {
        /* The payload preceded the leader and already sits in buf->data as a
         * circular window whose oldest byte is at acc_pos: straighten it. */
        if (acc_pos != 0) {
            if (!stream->rot_buf) stream->rot_buf = (uint8_t *)malloc(payload_total);
            if (!stream->rot_buf) return U3V_ERR_NO_MEMORY;
            memcpy(stream->rot_buf, buf->data, acc_pos);
            memmove(buf->data, buf->data + acc_pos, payload_total - acc_pos);
            memcpy(buf->data + payload_total - acc_pos, stream->rot_buf, acc_pos);
        }
        offset = payload_total;
        /* carry_len, if any, is the trailer */
    } else {
        if (carry_len) {
            uint32_t n = carry_len < payload_total ? carry_len : payload_total;
            memcpy(buf->data, read_buf + carry_off, n);
            offset = n;
            carry_off += n;
            carry_len -= n;      /* anything left is the trailer (tiny payloads) */
        }

        while (offset < payload_total) {
            uint32_t remaining = payload_total - offset;
            uint32_t chunk = stream->config.transfer_size;
            if (chunk > remaining) chunk = remaining;

            uint32_t actual = 0;
            st = u3v_usb_stream_read(usb, buf->data + offset, chunk, &actual, timeout);
            if (st == U3V_ERR_TIMEOUT) stream_note_silence(stream, timeout);
            if (st != U3V_OK || actual == 0) break;
            offset += actual;
        }
    }
    buf->received_size = offset;

    /* --- 3. Read Trailer packet + assess frame completeness ---
     * A frame is complete only if a valid trailer is found, its status is 0,
     * and we received the full (or trailer-declared) payload. Anything else is
     * surfaced as U3V_ERR_INCOMPLETE so callers drop it instead of using a
     * torn/short frame. buf fields stay populated for diagnostics. */
    int frame_incomplete = 0;
    int stream_desynced  = 0;
    uint32_t expected    = payload_total;

    uint32_t trailer_len = 0;
    if (carry_len) {
        /* Payload smaller than one read: the trailer already sits in read_buf. */
        memmove(read_buf, read_buf + carry_off, carry_len);
        trailer_len = carry_len;
        st = U3V_OK;
    } else {
        st = u3v_usb_stream_read(usb, read_buf, 65536, &trailer_len, timeout);
        if (st == U3V_ERR_TIMEOUT) stream_note_silence(stream, timeout);
    }
    if (st == U3V_OK && trailer_len >= sizeof(u3v_image_trailer_t) &&
        ((u3v_image_trailer_t *)read_buf)->magic == U3V_TRAILER_MAGIC) {
        u3v_image_trailer_t *trailer = (u3v_image_trailer_t *)read_buf;
        buf->status = trailer->status;
        if (trailer->valid_payload_size > 0)
            expected = (uint32_t)trailer->valid_payload_size;
        if (trailer->status != 0)
            frame_incomplete = 1;
        if (late_leader && trailer->block_id != buf->block_id)
            frame_incomplete = 1;   /* recovered payload must belong to this leader */
    } else {
        /* No valid trailer: this frame's framing is lost. */
        if (st == U3V_OK) framing_debug_dump("trailer-miss", 0, read_buf, trailer_len);
        else FRAMING_LOG("u3v-framing: trailer-read st=%d received=%u\n", (int)st, buf->received_size);
        buf->status      = 0xFFFF;
        frame_incomplete = 1;
        stream_desynced  = 1;
    }

    /* Clamp reported size to the valid payload; a short frame is incomplete. */
    if (expected < buf->received_size)
        buf->received_size = expected;
    else if (buf->received_size < expected)
        frame_incomplete = 1;

    /* Re-sync ONLY when framing was lost (no valid trailer). When a valid
     * trailer was found the pipe is still aligned, so we must not disturb it. */
    if (stream_desynced)
        u3v_usb_stream_resync(usb);

    if (frame_incomplete) {
        stream->broken_frame = 1;
        return U3V_ERR_INCOMPLETE;
    }

    stream->broken_frame = 0;
    return U3V_OK;
}

/* Save image to file */
u3v_status_t u3v_buffer_save(const u3v_buffer_t *buf, const char *filename) {
    if (!buf || !buf->data || !filename) return U3V_ERR_INVALID_PARAM;

    FILE *fp = fopen(filename, "wb");
    if (!fp) return U3V_ERR_USB_IO;

    uint32_t bpp = (buf->pixel_format >> 16) & 0xFF;

    if (buf->pixel_format == PFNC_MONO8) {
        fprintf(fp, "P5\n%u %u\n255\n", buf->width, buf->height);
        fwrite(buf->data, 1, buf->received_size, fp);
    } else if (buf->pixel_format == PFNC_RGB8) {
        fprintf(fp, "P6\n%u %u\n255\n", buf->width, buf->height);
        fwrite(buf->data, 1, buf->received_size, fp);
    } else if (buf->pixel_format == PFNC_MONO10 || buf->pixel_format == PFNC_MONO12 ||
               buf->pixel_format == PFNC_MONO16) {
        fprintf(fp, "P5\n%u %u\n%u\n", buf->width, buf->height, (1 << bpp) - 1);
        fwrite(buf->data, 1, buf->received_size, fp);
    } else {
        fwrite(buf->data, 1, buf->received_size, fp);
    }

    fclose(fp);
    return U3V_OK;
}
