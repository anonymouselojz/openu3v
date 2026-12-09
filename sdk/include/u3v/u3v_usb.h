/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
/**
 * u3v_usb.h - USB transport layer for USB3 Vision cameras
 *
 * Windows: WinUSB + SetupAPI
 * Linux:   libusb-1.0
 */
#ifndef U3V_USB_H
#define U3V_USB_H

#include "u3v_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct u3v_usb_handle u3v_usb_handle_t;

/* Initialize / shutdown the USB subsystem */
u3v_status_t u3v_usb_init(void);
void         u3v_usb_shutdown(void);

/* Enumerate USB3 Vision devices. Returns count found, fills info[] up to max_devices. */
int u3v_usb_enumerate(u3v_device_info_t *info, int max_devices);

/* Open / close a device by index (from enumeration) */
u3v_status_t u3v_usb_open(u3v_usb_handle_t **handle, int device_index);
void         u3v_usb_close(u3v_usb_handle_t *handle);

/* USB vendor / product id of an open device. */
u3v_status_t u3v_usb_get_ids(u3v_usb_handle_t *handle, uint16_t *vid, uint16_t *pid);

/* Bulk transfer on control endpoint */
u3v_status_t u3v_usb_control_write(u3v_usb_handle_t *handle,
                                    const uint8_t *data, uint32_t length,
                                    uint32_t timeout_ms);
u3v_status_t u3v_usb_control_read(u3v_usb_handle_t *handle,
                                   uint8_t *data, uint32_t length,
                                   uint32_t *actual_length,
                                   uint32_t timeout_ms);

/* Bulk transfer on stream endpoint */
u3v_status_t u3v_usb_stream_read(u3v_usb_handle_t *handle,
                                  uint8_t *data, uint32_t length,
                                  uint32_t *actual_length,
                                  uint32_t timeout_ms);

/* Bulk transfer on event endpoint (optional) */
u3v_status_t u3v_usb_event_read(u3v_usb_handle_t *handle,
                                 uint8_t *data, uint32_t length,
                                 uint32_t *actual_length,
                                 uint32_t timeout_ms);

/* Get max packet sizes for stream endpoint */
uint32_t u3v_usb_get_stream_max_transfer(u3v_usb_handle_t *handle);
uint32_t u3v_usb_get_stream_packet_size(u3v_usb_handle_t *handle);

/* Flush (discard) any pending data on the stream endpoint */
void u3v_usb_stream_flush(u3v_usb_handle_t *handle);

/* Lightweight re-sync: drain residual stream bytes so the next grab starts on
 * a fresh leader. Unlike the full flush it does NOT clear halt or touch async
 * state, and is a no-op while the async ring is active. Used by the sync grab
 * path to recover from a lost-framing frame without perturbing trigger mode. */
void u3v_usb_stream_resync(u3v_usb_handle_t *handle);

/* Disable async streaming (for trigger mode) */
void u3v_usb_stream_disable_async(u3v_usb_handle_t *handle);

/* Depth of the queued read ring (in reads of u3v_usb_stream_queue_unit()
 * bytes) used the next time the ring is started; 0 = library default.
 * Takes effect at the next acquisition start, not on a running ring. */
void u3v_usb_stream_set_queue_depth(u3v_usb_handle_t *handle, uint32_t num_transfers);

/* Queue the stream reads now (no-op if they are already queued). Called
 * before AcquisitionStart so the host is listening from the first byte. */
void u3v_usb_stream_arm(u3v_usb_handle_t *handle);
/* allow = 0 keeps the next ring start on the driver path (no raw I/O) */
void u3v_usb_stream_allow_raw_io(u3v_usb_handle_t *handle, int allow);
uint32_t u3v_usb_stream_queue_unit(void);

/* Shape the ring as leader / payload / trailer reads, one payload read sized
 * exactly to payload_bytes, for num_frames images. payload_bytes = 0 returns
 * to the uniform ring of u3v_usb_stream_queue_unit() reads. Takes effect at
 * the next acquisition start. */
void u3v_usb_stream_set_frame_queue(u3v_usb_handle_t *handle, uint32_t num_frames,
                                    uint32_t payload_bytes);

#ifdef __cplusplus
}
#endif

#endif /* U3V_USB_H */
