/**
 * u3v_usb.c - USB transport layer implementation (libusb backend)
 *
 * Cross-platform USB3 Vision support using libusb-1.0
 */
#include "u3v/u3v_usb.h"
#include <libusb.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

/* Monotonic milliseconds for timeout accounting. */
static uint64_t mono_ms(void) {
#ifdef _WIN32
    return (uint64_t)GetTickCount64();
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
#endif
}

#define MAX_U3V_DEVICES 8
#define ASYNC_NUM_TRANSFERS 48              /* default queue depth (6 MB) */
#define ASYNC_MAX_TRANSFERS 2048            /* 256 MB ceiling */
#define ASYNC_BUF_SIZE      (128 * 1024)
#define ASYNC_HDR_SIZE      4096            /* leader / trailer read in frame-shaped ring: both
                                               arrive as one short packet (52 / 32 bytes), a
                                               packet-multiple request well above that is enough */
#define ASYNC_MIN_FRAMES    32              /* frame-shaped ring floor: 32 images in flight
                                               (about 0.5 s at 60 fps), whatever num_buffers says */

/* ---- Async stream transfer ---- */

typedef struct {
    struct libusb_transfer *xfer;
    uint8_t  *buffer;
    uint32_t  actual_length;
    uint32_t  consumed;   /* bytes already returned to caller; resubmit when consumed == actual_length */
    uint32_t  size;       /* bytes requested by this transfer */
    volatile int status;  /* 0=pending, 1=completed, -1=error, -2=cancelled */
} async_transfer_t;

typedef struct {
    async_transfer_t *transfers;   /* num_transfers entries */
    int       num_transfers;
    int       head;
    volatile int running;
    uint32_t  buf_size;
} async_stream_t;

/* Per-handle libusb_context (2.1.1): isolates each camera's event loop so a
 * busy 60fps camera can't starve another camera's URB callbacks on the same
 * shared context. Was a regression vector on slower hosts (Pi 5 dwc3) with
 * 144fps OV9281 + 60fps IMX296 streaming concurrently. */
struct u3v_usb_handle {
    libusb_context       *ctx;        /* OWNED: per-handle libusb context */
    libusb_device_handle *dev;
    libusb_device        *device;     /* OWNED ref: from h->ctx's device list */
    uint8_t  ep_control_out;
    uint8_t  ep_control_in;
    uint8_t  ep_stream_in;
    uint8_t  ep_event_in;
    int      iface_control;
    int      iface_event;
    int      iface_stream;
    uint32_t stream_max_transfer;
    uint32_t stream_packet_size;     /* wMaxPacketSize of the stream IN endpoint */
    async_stream_t *async;
    uint32_t async_queue_transfers;  /* ring depth for the next start; 0 = default */
    uint32_t async_frame_bytes;      /* != 0: ring shaped as leader/payload/trailer reads */
    int      raw_io;                 /* 1 while the stream pipe runs in raw-I/O mode */
    int      raw_io_deny;            /* 1: the next ring start stays on the driver path
                                        (set by the camera layer for trigger mode) */
    int      consecutive_timeouts;
    int      async_disabled;  /* Trigger mode detected, use sync */
};

/* Enumeration-only context. NOT used for any I/O — camera handles bring
 * their own ctx. The (bus,address) pair is the stable cross-context identity
 * we hand back to u3v_usb_open() to re-locate the device in its private ctx. */
typedef struct {
    uint8_t bus_number;
    uint8_t device_address;
} u3v_dev_loc_t;

static libusb_context *g_enum_ctx = NULL;
static u3v_dev_loc_t g_dev_locs[MAX_U3V_DEVICES];
static int g_device_count = 0;

u3v_status_t u3v_usb_init(void) {
    int rc = libusb_init(&g_enum_ctx);
    if (rc < 0) {
        fprintf(stderr, "USB init failed: %s\n", libusb_error_name(rc));
        return U3V_ERR_USB_OPEN;
    }
    g_device_count = 0;
    return U3V_OK;
}

void u3v_usb_shutdown(void) {
    if (g_enum_ctx) {
        libusb_exit(g_enum_ctx);
        g_enum_ctx = NULL;
    }
    g_device_count = 0;
}

int u3v_usb_enumerate(u3v_device_info_t *info, int max_devices) {
    g_device_count = 0;

    libusb_device **devlist = NULL;
    ssize_t cnt = libusb_get_device_list(g_enum_ctx, &devlist);
    if (cnt < 0) {
        fprintf(stderr, "USB device enumeration failed: %s\n", libusb_error_name((int)cnt));
        return 0;
    }

    int found = 0;
    for (ssize_t i = 0; i < cnt && found < max_devices && found < MAX_U3V_DEVICES; i++) {
        struct libusb_device_descriptor desc;
        if (libusb_get_device_descriptor(devlist[i], &desc) < 0)
            continue;

        /* Check for U3V device class (0xEF/0x02/0x01 = Miscellaneous/Common Class/IAD) */
        if (desc.bDeviceClass == 0xEF && desc.bDeviceSubClass == 0x02 && desc.bDeviceProtocol == 0x01) {
            /* Further verify by checking for U3V interface class in config descriptor */
            struct libusb_config_descriptor *config;
            if (libusb_get_active_config_descriptor(devlist[i], &config) == 0) {
                int is_u3v = 0;
                for (int j = 0; j < config->bNumInterfaces; j++) {
                    const struct libusb_interface *iface = &config->interface[j];
                    if (iface->num_altsetting > 0) {
                        const struct libusb_interface_descriptor *iface_desc = &iface->altsetting[0];
                        /* U3V Control interface: class 0xEF, subclass 0x05, protocol 0x00 */
                        if (iface_desc->bInterfaceClass == 0xEF &&
                            iface_desc->bInterfaceSubClass == 0x05 &&
                            iface_desc->bInterfaceProtocol == 0x00) {
                            is_u3v = 1;
                            break;
                        }
                    }
                }
                libusb_free_config_descriptor(config);

                if (is_u3v) {
                    g_dev_locs[found].bus_number     = libusb_get_bus_number(devlist[i]);
                    g_dev_locs[found].device_address = libusb_get_device_address(devlist[i]);
                    if (info) {
                        memset(&info[found], 0, sizeof(u3v_device_info_t));
                        info[found].vendor_id = desc.idVendor;
                        info[found].product_id = desc.idProduct;
                        info[found].device_index = found;

                        /* Try to read string descriptors */
                        libusb_device_handle *h;
                        if (libusb_open(devlist[i], &h) == 0) {
                            if (desc.iManufacturer)
                                libusb_get_string_descriptor_ascii(h, desc.iManufacturer,
                                    (unsigned char *)info[found].manufacturer, sizeof(info[found].manufacturer));
                            if (desc.iProduct)
                                libusb_get_string_descriptor_ascii(h, desc.iProduct,
                                    (unsigned char *)info[found].model, sizeof(info[found].model));
                            if (desc.iSerialNumber)
                                libusb_get_string_descriptor_ascii(h, desc.iSerialNumber,
                                    (unsigned char *)info[found].serial, sizeof(info[found].serial));
                            libusb_close(h);
                        }
                    }
                    found++;
                }
            }
        }
    }

    libusb_free_device_list(devlist, 1);
    g_device_count = found;
    return found;
}

/* Internal: discover endpoints from interface descriptors */
static void discover_endpoints(u3v_usb_handle_t *h, struct libusb_config_descriptor *config) {
    /* Interface 0: Control (0xEF/0x05/0x00) */
    for (int i = 0; i < config->bNumInterfaces; i++) {
        const struct libusb_interface *iface = &config->interface[i];
        if (iface->num_altsetting == 0) continue;

        const struct libusb_interface_descriptor *iface_desc = &iface->altsetting[0];

        if (iface_desc->bInterfaceClass == 0xEF &&
            iface_desc->bInterfaceSubClass == 0x05 &&
            iface_desc->bInterfaceProtocol == 0x00) {
            /* Control interface */
            h->iface_control = iface_desc->bInterfaceNumber;
            for (int j = 0; j < iface_desc->bNumEndpoints; j++) {
                const struct libusb_endpoint_descriptor *ep = &iface_desc->endpoint[j];
                if ((ep->bmAttributes & LIBUSB_TRANSFER_TYPE_MASK) == LIBUSB_TRANSFER_TYPE_BULK) {
                    if (ep->bEndpointAddress & LIBUSB_ENDPOINT_IN)
                        h->ep_control_in = ep->bEndpointAddress;
                    else
                        h->ep_control_out = ep->bEndpointAddress;
                }
            }
        }
        else if (iface_desc->bInterfaceClass == 0xEF &&
                 iface_desc->bInterfaceSubClass == 0x05 &&
                 iface_desc->bInterfaceProtocol == 0x01) {
            /* Event interface */
            h->iface_event = iface_desc->bInterfaceNumber;
            for (int j = 0; j < iface_desc->bNumEndpoints; j++) {
                const struct libusb_endpoint_descriptor *ep = &iface_desc->endpoint[j];
                if ((ep->bmAttributes & LIBUSB_TRANSFER_TYPE_MASK) == LIBUSB_TRANSFER_TYPE_BULK &&
                    (ep->bEndpointAddress & LIBUSB_ENDPOINT_IN)) {
                    h->ep_event_in = ep->bEndpointAddress;
                }
            }
        }
        else if (iface_desc->bInterfaceClass == 0xEF &&
                 iface_desc->bInterfaceSubClass == 0x05 &&
                 iface_desc->bInterfaceProtocol == 0x02) {
            /* Stream interface */
            h->iface_stream = iface_desc->bInterfaceNumber;
            for (int j = 0; j < iface_desc->bNumEndpoints; j++) {
                const struct libusb_endpoint_descriptor *ep = &iface_desc->endpoint[j];
                if ((ep->bmAttributes & LIBUSB_TRANSFER_TYPE_MASK) == LIBUSB_TRANSFER_TYPE_BULK &&
                    (ep->bEndpointAddress & LIBUSB_ENDPOINT_IN)) {
                    h->ep_stream_in = ep->bEndpointAddress;
                    h->stream_packet_size  = ep->wMaxPacketSize;
                    /* Largest payload transfer announced to the camera
                     * (SIRM). Larger transfers suit the camera's DMA; 1 MB
                     * is the usual host choice. */
                    h->stream_max_transfer = 1024 * 1024;
                }
            }
        }
    }

    /* Fallback: use event EP for streaming if no dedicated stream interface */
    if (!h->ep_stream_in && h->ep_event_in) {
        h->ep_stream_in = h->ep_event_in;
        h->iface_stream = h->iface_event;
    }
}

u3v_status_t u3v_usb_open(u3v_usb_handle_t **handle, int device_index) {
    if (!handle || device_index < 0 || device_index >= g_device_count)
        return U3V_ERR_INVALID_PARAM;

    u3v_usb_handle_t *h = (u3v_usb_handle_t *)calloc(1, sizeof(u3v_usb_handle_t));
    if (!h) return U3V_ERR_NO_MEMORY;

    h->iface_control = -1;
    h->iface_event = -1;
    h->iface_stream = -1;

    /* Create the per-handle libusb context. All I/O + event dispatch for this
     * camera will run on this context — independent from any other camera's. */
    int rc = libusb_init(&h->ctx);
    if (rc < 0) {
        fprintf(stderr, "USB init failed: %s\n", libusb_error_name(rc));
        free(h);
        return U3V_ERR_USB_OPEN;
    }

    /* Re-enumerate inside our private context and match by (bus,address) —
     * libusb_device pointers from the enum context cannot be opened with our
     * context (each ctx has its own device-pool). */
    libusb_device **devlist = NULL;
    ssize_t cnt = libusb_get_device_list(h->ctx, &devlist);
    if (cnt < 0) {
        libusb_exit(h->ctx);
        free(h);
        return U3V_ERR_USB_OPEN;
    }

    uint8_t want_bus  = g_dev_locs[device_index].bus_number;
    uint8_t want_addr = g_dev_locs[device_index].device_address;
    libusb_device *target = NULL;
    for (ssize_t i = 0; i < cnt; i++) {
        if (libusb_get_bus_number(devlist[i]) == want_bus &&
            libusb_get_device_address(devlist[i]) == want_addr) {
            target = devlist[i];
            break;
        }
    }
    if (!target) {
        libusb_free_device_list(devlist, 1);
        libusb_exit(h->ctx);
        free(h);
        return U3V_ERR_NO_DEVICE;
    }

    /* Hold a ref so freeing the list below doesn't invalidate h->device */
    h->device = libusb_ref_device(target);
    libusb_free_device_list(devlist, 1);

    rc = libusb_open(h->device, &h->dev);
    if (rc < 0) {
        fprintf(stderr, "USB device open failed: %s\n", libusb_error_name(rc));
        libusb_unref_device(h->device);
        libusb_exit(h->ctx);
        free(h);
        return U3V_ERR_USB_OPEN;
    }

    /* Get config descriptor to discover endpoints */
    struct libusb_config_descriptor *config;
    rc = libusb_get_active_config_descriptor(h->device, &config);
    if (rc < 0) {
        libusb_close(h->dev);
        libusb_unref_device(h->device);
        libusb_exit(h->ctx);
        free(h);
        return U3V_ERR_USB_OPEN;
    }

    discover_endpoints(h, config);
    libusb_free_config_descriptor(config);

    /* Claim interfaces */
    if (h->iface_control >= 0) {
        libusb_detach_kernel_driver(h->dev, h->iface_control);
        rc = libusb_claim_interface(h->dev, h->iface_control);
        if (rc < 0) {
            fprintf(stderr, "Failed to claim device: %s\n", libusb_error_name(rc));
            libusb_close(h->dev);
            libusb_unref_device(h->device);
            libusb_exit(h->ctx);
            free(h);
            return U3V_ERR_USB_OPEN;
        }
    }

    if (h->iface_event >= 0 && h->iface_event != h->iface_control) {
        libusb_detach_kernel_driver(h->dev, h->iface_event);
        libusb_claim_interface(h->dev, h->iface_event);
    }

    if (h->iface_stream >= 0 && h->iface_stream != h->iface_control && h->iface_stream != h->iface_event) {
        libusb_detach_kernel_driver(h->dev, h->iface_stream);
        libusb_claim_interface(h->dev, h->iface_stream);
    }

    *handle = h;
    return U3V_OK;
}

/* ---- Async streaming ---- */

static void LIBUSB_CALL stream_transfer_cb(struct libusb_transfer *xfer) {
    async_transfer_t *at = (async_transfer_t *)xfer->user_data;
    if (xfer->status == LIBUSB_TRANSFER_COMPLETED) {
        at->actual_length = xfer->actual_length;
        at->status = 1;
    } else if (xfer->status == LIBUSB_TRANSFER_CANCELLED) {
        at->status = -2;
    } else {
        at->status = -1;
    }
}

u3v_status_t u3v_usb_stream_start_async(u3v_usb_handle_t *handle,
                                         uint32_t num_transfers,
                                         uint32_t transfer_size)
{
    if (!handle || !handle->ep_stream_in) return U3V_ERR_INVALID_PARAM;
    if (handle->async) return U3V_OK;

    /* Frame-shaped ring: one read per image header, one sized exactly to the
     * payload, one for the trailer, repeated for every image slot. */
    uint32_t frame_bytes = handle->async_frame_bytes;
    if (frame_bytes) {
        if (num_transfers == 0) num_transfers = 3;
        if (num_transfers > ASYNC_MAX_TRANSFERS / 3) num_transfers = ASYNC_MAX_TRANSFERS / 3;
        num_transfers *= 3;
        transfer_size = ASYNC_HDR_SIZE;
    } else {
        if (num_transfers == 0) num_transfers = ASYNC_NUM_TRANSFERS;
        if (num_transfers > ASYNC_MAX_TRANSFERS) num_transfers = ASYNC_MAX_TRANSFERS;
        if (transfer_size == 0) transfer_size = ASYNC_BUF_SIZE;
    }

    async_stream_t *as = (async_stream_t *)calloc(1, sizeof(async_stream_t));
    if (!as) return U3V_ERR_NO_MEMORY;
    as->transfers = (async_transfer_t *)calloc(num_transfers, sizeof(async_transfer_t));
    if (!as->transfers) { free(as); return U3V_ERR_NO_MEMORY; }

    as->num_transfers = (int)num_transfers;
    as->buf_size = transfer_size;
    as->head = 0;
    as->running = 1;

    /* Raw I/O (WinUSB): hand the queued reads straight to the host controller
     * instead of going through the driver's own buffering. Every read in the
     * ring must be a multiple of the packet size: the header reads are, and
     * the payload read is rounded up to one (a payload that is not a packet
     * multiple ends with a short packet, which completes the read at the
     * payload size). It is switched off again with the ring so the sync
     * reads stay free.
     * On by default in free-run and trigger mode. Raw I/O keeps the host's
     * reads continuous, which some cameras need to avoid merged/short frames
     * at high frame rates and while the host is in a power-saving state; a
     * small ring is fragile either way, hence ASYNC_MIN_FRAMES.
     * U3V_RAW_IO=0: driver path; =1: raw I/O in free-run only (for cameras
     * whose trigger-mode start misbehaves after a raw free-run session);
     * unset or =2: raw I/O in free-run and trigger mode. */
    handle->raw_io = 0;
    uint32_t payload_read = frame_bytes;
#if defined(LIBUSB_API_VERSION) && (LIBUSB_API_VERSION >= 0x0100010C)
    {
        const char *env = getenv("U3V_RAW_IO");
        int want;
        if (!env || env[0] == '\0' || env[0] == '2') want = 1;
        else if (env[0] == '1')                        want = !handle->raw_io_deny;
        else                                           want = 0;
        if (want && libusb_endpoint_supports_raw_io(handle->dev, handle->ep_stream_in) == 1) {
            int max_sz = libusb_get_max_raw_io_transfer_size(handle->dev, handle->ep_stream_in);
            int pkt    = libusb_get_max_packet_size(handle->device, handle->ep_stream_in);
            if (max_sz > 0 && pkt > 0) {
                uint32_t rounded = frame_bytes;
                if (rounded % (uint32_t)pkt)
                    rounded += (uint32_t)pkt - rounded % (uint32_t)pkt;
                uint32_t largest = rounded > transfer_size ? rounded : transfer_size;
                if (largest <= (uint32_t)max_sz && (transfer_size % (uint32_t)pkt) == 0 &&
                    libusb_endpoint_set_raw_io(handle->dev, handle->ep_stream_in, 1) == 0) {
                    handle->raw_io = 1;
                    payload_read = rounded;
                    fprintf(stderr, "u3v: stream pipe in raw I/O mode\n");
                }
            }
        }
    }
#endif

    for (int i = 0; i < as->num_transfers; i++) {
        async_transfer_t *at = &as->transfers[i];
        at->size = (frame_bytes && (i % 3) == 1) ? payload_read : transfer_size;
        at->buffer = (uint8_t *)malloc(at->size);
        at->xfer = libusb_alloc_transfer(0);
        if (!at->buffer || !at->xfer) {
            for (int j = 0; j <= i; j++) {
                free(as->transfers[j].buffer);
                if (as->transfers[j].xfer) libusb_free_transfer(as->transfers[j].xfer);
            }
            free(as->transfers);
            free(as);
            return U3V_ERR_NO_MEMORY;
        }
        at->status = 0;
        at->actual_length = 0;
        at->consumed = 0;
        libusb_fill_bulk_transfer(at->xfer, handle->dev, handle->ep_stream_in,
                                   at->buffer, (int)at->size,
                                   stream_transfer_cb, at, 0);
        libusb_submit_transfer(at->xfer);
    }

    handle->async = as;
    return U3V_OK;
}

void u3v_usb_stream_stop_async(u3v_usb_handle_t *handle) {
    if (!handle || !handle->async) return;
    async_stream_t *as = handle->async;

    /* Signal stop - the FrameGrabber thread will see this and exit */
    as->running = 0;

    /* Cancel all pending transfers */
    for (int i = 0; i < as->num_transfers; i++) {
        if (as->transfers[i].status == 0)
            libusb_cancel_transfer(as->transfers[i].xfer);
    }

    /* Process cancellation callbacks.
     * NOTE: This is safe because by the time this function is called,
     * the FrameGrabber thread has already exited (V5 flow: requestStop →
     * stopStream → wait → delete). So only this thread calls handle_events. */
    struct timeval tv = {0, 100000};
    for (int retry = 0; retry < 30; retry++) {
        int all_done = 1;
        for (int i = 0; i < as->num_transfers; i++) {
            if (as->transfers[i].status == 0) { all_done = 0; break; }
        }
        if (all_done) break;
        libusb_handle_events_timeout(handle->ctx, &tv);
    }
    int pending = 0;
    for (int i = 0; i < as->num_transfers; i++) if (as->transfers[i].status == 0) pending++;

    /* Reads the host controller already owns may not come back on cancel
     * alone (seen with raw I/O): reset the pipe, which completes them, and
     * wait again. */
    if (pending) {
        libusb_clear_halt(handle->dev, handle->ep_stream_in);
        for (int retry = 0; retry < 30; retry++) {
            pending = 0;
            for (int i = 0; i < as->num_transfers; i++) if (as->transfers[i].status == 0) pending++;
            if (!pending) break;
            libusb_handle_events_timeout(handle->ctx, &tv);
        }
    }

    /* Free what has completed. A transfer still in flight is never freed:
     * its memory stays with libusb until the device handle goes away. */
    for (int i = 0; i < as->num_transfers; i++) {
        if (as->transfers[i].status == 0) continue;
        if (as->transfers[i].xfer) libusb_free_transfer(as->transfers[i].xfer);
        free(as->transfers[i].buffer);
    }
    if (pending) {
        fprintf(stderr, "u3v: %d stream read(s) still in flight at stop; left allocated\n", pending);
    } else {
        free(as->transfers);
        free(as);
    }
    handle->async = NULL;
#if defined(LIBUSB_API_VERSION) && (LIBUSB_API_VERSION >= 0x0100010C)
    if (handle->raw_io) {
        libusb_endpoint_set_raw_io(handle->dev, handle->ep_stream_in, 0);
        handle->raw_io = 0;
    }
#endif
}

void u3v_usb_stream_set_queue_depth(u3v_usb_handle_t *handle, uint32_t num_transfers) {
    if (!handle) return;
    if (num_transfers > ASYNC_MAX_TRANSFERS) num_transfers = ASYNC_MAX_TRANSFERS;
    if (num_transfers < ASYNC_NUM_TRANSFERS) num_transfers = ASYNC_NUM_TRANSFERS;
    handle->async_queue_transfers = num_transfers;
}

void u3v_usb_stream_allow_raw_io(u3v_usb_handle_t *handle, int allow) {
    if (handle) handle->raw_io_deny = allow ? 0 : 1;
}

void u3v_usb_stream_arm(u3v_usb_handle_t *handle) {
    if (!handle || !handle->ep_stream_in) return;
    if (!handle->async && !handle->async_disabled) {
        handle->consecutive_timeouts = 0;
        u3v_usb_stream_start_async(handle, handle->async_queue_transfers, ASYNC_BUF_SIZE);
    }
}

uint32_t u3v_usb_stream_queue_unit(void) {
    return ASYNC_BUF_SIZE;
}

void u3v_usb_stream_set_frame_queue(u3v_usb_handle_t *handle, uint32_t num_frames,
                                    uint32_t payload_bytes) {
    if (!handle) return;
    handle->async_frame_bytes = payload_bytes;
    if (payload_bytes) {
        if (num_frames < ASYNC_MIN_FRAMES) num_frames = ASYNC_MIN_FRAMES;
        if (num_frames > ASYNC_MAX_TRANSFERS / 3) num_frames = ASYNC_MAX_TRANSFERS / 3;
        handle->async_queue_transfers = num_frames;
    }
}

/* Disable async mode - for trigger mode where async causes issues */
void u3v_usb_stream_disable_async(u3v_usb_handle_t *handle) {
    if (!handle) return;
    handle->async_disabled = 1;
}

u3v_status_t u3v_usb_get_ids(u3v_usb_handle_t *handle, uint16_t *vid, uint16_t *pid) {
    if (!handle || !handle->device || !vid || !pid) return U3V_ERR_INVALID_PARAM;
    struct libusb_device_descriptor d;
    if (libusb_get_device_descriptor(handle->device, &d) != 0) return U3V_ERR_USB_IO;
    *vid = d.idVendor;
    *pid = d.idProduct;
    return U3V_OK;
}

void u3v_usb_close(u3v_usb_handle_t *handle) {
    if (!handle) return;
    u3v_usb_stream_stop_async(handle);

    if (handle->dev) {
        /* Release interfaces in reverse order (stream -> event -> control) */
        if (handle->iface_stream >= 0 && handle->iface_stream != handle->iface_control &&
            handle->iface_stream != handle->iface_event) {
            libusb_release_interface(handle->dev, handle->iface_stream);
        }
        if (handle->iface_event >= 0 && handle->iface_event != handle->iface_control) {
            libusb_release_interface(handle->dev, handle->iface_event);
        }
        if (handle->iface_control >= 0) {
            libusb_release_interface(handle->dev, handle->iface_control);
        }

        libusb_close(handle->dev);
    }
    if (handle->device) libusb_unref_device(handle->device);
    if (handle->ctx)    libusb_exit(handle->ctx);
    free(handle);
}

u3v_status_t u3v_usb_control_write(u3v_usb_handle_t *handle,
                                    const uint8_t *data, uint32_t length,
                                    uint32_t timeout_ms)
{
    if (!handle || !data) return U3V_ERR_INVALID_PARAM;

    int transferred = 0;
    int rc = libusb_bulk_transfer(handle->dev, handle->ep_control_out,
                                   (unsigned char *)data, (int)length,
                                   &transferred, timeout_ms);

    if (rc < 0) {
        fprintf(stderr, "USB write failed: %s\n", libusb_error_name(rc));
        return U3V_ERR_USB_IO;
    }

    return (transferred == (int)length) ? U3V_OK : U3V_ERR_USB_IO;
}

u3v_status_t u3v_usb_control_read(u3v_usb_handle_t *handle,
                                   uint8_t *data, uint32_t length,
                                   uint32_t *actual_length,
                                   uint32_t timeout_ms)
{
    if (!handle || !data) return U3V_ERR_INVALID_PARAM;

    int transferred = 0;
    int rc = libusb_bulk_transfer(handle->dev, handle->ep_control_in,
                                   data, (int)length, &transferred, timeout_ms);

    if (rc < 0 && rc != LIBUSB_ERROR_TIMEOUT) {
        fprintf(stderr, "USB read failed: %s\n", libusb_error_name(rc));
        return U3V_ERR_USB_IO;
    }

    if (actual_length) *actual_length = (uint32_t)transferred;
    return U3V_OK;
}

u3v_status_t u3v_usb_stream_read(u3v_usb_handle_t *handle,
                                  uint8_t *data, uint32_t length,
                                  uint32_t *actual_length,
                                  uint32_t timeout_ms)
{
    if (!handle || !data) return U3V_ERR_INVALID_PARAM;
    if (!handle->ep_stream_in) return U3V_ERR_NOT_CONNECTED;

    /* Auto-start async on first stream read (unless disabled) */
    u3v_usb_stream_arm(handle);

    /* ---- Async mode ---- */
    if (handle->async && handle->async->running && !handle->async_disabled) {
        async_stream_t *as = handle->async;
        async_transfer_t *at = &as->transfers[as->head];

        /* Wait for head transfer to complete */
        struct timeval tv = {0, 10000}; /* 10ms poll */
        uint64_t t_start = mono_ms();
        while (at->status == 0 && as->running) {
            libusb_handle_events_timeout(handle->ctx, &tv);
            if (timeout_ms > 0 && mono_ms() - t_start >= timeout_ms) {
                /* Timeout: likely trigger mode or no data.
                 * Track consecutive timeouts and disable async if persistent. */
                /* A quiet endpoint is the normal state between triggers, not
                 * a failure. Tearing the queued ring down here is what left
                 * trigger mode on the single-URB path, with no read outstanding
                 * between transfers. Keep the ring and let the caller retry. */
                handle->consecutive_timeouts++;
                if (actual_length) *actual_length = 0;
                return U3V_ERR_TIMEOUT;
            }
        }

        /* Stopped externally */
        if (!as->running) {
            if (actual_length) *actual_length = 0;
            return U3V_ERR_TIMEOUT;
        }

        /* Error: advance head, don't re-submit (stop will clean up) */
        if (at->status < 0) {
            at->status = 0;
            at->actual_length = 0;
            at->consumed = 0;
            libusb_fill_bulk_transfer(at->xfer, handle->dev, handle->ep_stream_in,
                                       at->buffer, (int)at->size,
                                       stream_transfer_cb, at, 0);
            if (as->running) libusb_submit_transfer(at->xfer);
            as->head = (as->head + 1) % as->num_transfers;
            if (actual_length) *actual_length = 0;
            return U3V_ERR_USB_IO;
        }

        /* Success: copy from consumed offset; resubmit only when fully drained.
         * The kernel may coalesce multiple bulk packets into one URB completion
         * (actual_length > caller's length); the leftover stays in at->buffer
         * for the next call instead of being silently discarded. */
        handle->consecutive_timeouts = 0;
        uint32_t avail = at->actual_length - at->consumed;
        uint32_t copy_len = (length < avail) ? length : avail;
        memcpy(data, at->buffer + at->consumed, copy_len);
        at->consumed += copy_len;
        if (actual_length) *actual_length = copy_len;

        /* Only resubmit & advance head when this URB is fully drained */
        if (at->consumed >= at->actual_length) {
            at->status = 0;
            at->actual_length = 0;
            at->consumed = 0;
            libusb_fill_bulk_transfer(at->xfer, handle->dev, handle->ep_stream_in,
                                       at->buffer, (int)at->size,
                                       stream_transfer_cb, at, 0);
            if (as->running) libusb_submit_transfer(at->xfer);
            as->head = (as->head + 1) % as->num_transfers;
        }
        return U3V_OK;
    }

    /* ---- Sync path: used when the queued ring is not running ---- */
    {
        int transferred = 0;
        int rc = libusb_bulk_transfer(handle->dev, handle->ep_stream_in,
                                       data, (int)length, &transferred, timeout_ms);
        if (rc == LIBUSB_ERROR_TIMEOUT) {
            if (actual_length) *actual_length = (uint32_t)transferred;
            return U3V_ERR_TIMEOUT;
        }
        if (rc < 0) return U3V_ERR_USB_IO;
        if (actual_length) *actual_length = (uint32_t)transferred;
        return U3V_OK;
    }
}

u3v_status_t u3v_usb_event_read(u3v_usb_handle_t *handle,
                                 uint8_t *data, uint32_t length,
                                 uint32_t *actual_length,
                                 uint32_t timeout_ms)
{
    if (!handle || !data) return U3V_ERR_INVALID_PARAM;
    if (!handle->ep_event_in) return U3V_ERR_NOT_CONNECTED;

    int transferred = 0;
    int rc = libusb_bulk_transfer(handle->dev, handle->ep_event_in,
                                   data, (int)length, &transferred, timeout_ms);

    if (rc < 0 && rc != LIBUSB_ERROR_TIMEOUT) {
        fprintf(stderr, "event_read failed: %s\n", libusb_error_name(rc));
        return U3V_ERR_USB_IO;
    }

    if (actual_length) *actual_length = (uint32_t)transferred;
    return U3V_OK;
}

uint32_t u3v_usb_get_stream_max_transfer(u3v_usb_handle_t *handle) {
    if (!handle) return 0;
    return handle->stream_max_transfer ? handle->stream_max_transfer : 1024 * 1024;
}

uint32_t u3v_usb_get_stream_packet_size(u3v_usb_handle_t *handle) {
    if (!handle) return 0;
    return handle->stream_packet_size ? handle->stream_packet_size : 1024;
}

void u3v_usb_stream_flush(u3v_usb_handle_t *handle) {
    if (!handle || !handle->ep_stream_in) return;

    /* If async is active, stop and destroy it */
    if (handle->async) {
        u3v_usb_stream_stop_async(handle);
    }

    /* Reset flags - next stream_read can restart async if needed */
    handle->async_disabled = 0;
    handle->consecutive_timeouts = 0;

    /* Clear halt on stream endpoint */
    libusb_clear_halt(handle->dev, handle->ep_stream_in);

    /* Drain residual data */
    uint8_t tmp[1024];
    int transferred;
    for (int i = 0; i < 100; i++) {
        int rc = libusb_bulk_transfer(handle->dev, handle->ep_stream_in,
                                       tmp, sizeof(tmp), &transferred, 50);
        if (rc == LIBUSB_ERROR_TIMEOUT || rc == LIBUSB_ERROR_NO_DEVICE || transferred == 0)
            break;
    }
}

void u3v_usb_stream_resync(u3v_usb_handle_t *handle) {
    if (!handle || !handle->ep_stream_in) return;

    /* The async ring owns the stream pipe and manages its own flow; a manual
     * drain here would fight it. Only act on the sync/trigger path. */
    if (handle->async && handle->async->running) return;

    /* Drain until the pipe goes momentarily quiet (first timeout) so the next
     * grab re-aligns to a fresh leader. Bounded and short: in trigger mode the
     * pipe is empty between triggers, so the first read times out at once and
     * we stop before consuming the next triggered frame. No clear_halt, and
     * async_disabled is left untouched. */
    uint8_t tmp[4096];
    int transferred;
    for (int i = 0; i < 16; i++) {
        int rc = libusb_bulk_transfer(handle->dev, handle->ep_stream_in,
                                       tmp, sizeof(tmp), &transferred, 20);
        if (rc == LIBUSB_ERROR_TIMEOUT || rc == LIBUSB_ERROR_NO_DEVICE ||
            transferred == 0)
            break;
    }
}
