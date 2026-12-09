/* SPDX-License-Identifier: MIT
 * Copyright (C) 2026 Joe Zou */
/**
 * basic_capture.c - USB3 Vision Camera SDK example
 *
 * Demonstrates: discover cameras -> open -> configure -> capture -> save image
 *
 * Build (MSVC):
 *   cl basic_capture.c /I ..\include /link u3v_cam.lib winusb.lib setupapi.lib
 *
 * Build (CMake):
 *   cmake --build build --target basic_capture
 */
#include <stdio.h>
#include <stdlib.h>
#include <u3v/u3v_sdk.h>

#define FRAMES_WANTED   5     /* complete frames to capture */
#define MAX_GRABS       50    /* upper bound on grab calls, complete or not */

int main(int argc, char *argv[]) {
    u3v_status_t st;

    printf("=== U3V Camera SDK - IMX296 Basic Capture ===\n\n");

    /* 1. Initialise the SDK */
    st = u3v_sdk_init();
    if (st != U3V_OK) {
        fprintf(stderr, "SDK init failed: %s\n", u3v_status_str(st));
        return 1;
    }

    /* 2. Discover cameras (before opening any of them) */
    u3v_device_info_t devices[4];
    int count = u3v_discover(devices, 4);
    printf("Found %d U3V camera(s)\n", count);

    if (count == 0) {
        printf("No camera found. Check:\n");
        printf("  - Camera is connected via USB3\n");
        printf("  - WinUSB or eBUS driver is installed\n");
        printf("  - Device appears in Device Manager\n");
        u3v_sdk_shutdown();
        return 1;
    }

    for (int i = 0; i < count; i++) {
        printf("  [%d] VID=%04X PID=%04X %s %s S/N=%s\n",
               i, devices[i].vendor_id, devices[i].product_id,
               devices[i].manufacturer, devices[i].model, devices[i].serial);
    }

    /* 3. Open the first camera */
    u3v_camera_t *cam = NULL;
    st = u3v_camera_open(&cam, 0);
    if (st != U3V_OK) {
        fprintf(stderr, "Camera open failed: %s\n", u3v_status_str(st));
        u3v_sdk_shutdown();
        return 1;
    }

    const u3v_cam_info_t *info = u3v_camera_get_info(cam);
    printf("\nConnected: %s %s (S/N: %s)\n", info->manufacturer, info->model, info->serial);
    printf("Sensor: %u x %u\n", info->sensor_width, info->sensor_height);

    /* 4. Configure the image */
    u3v_camera_set_width(cam, info->width_max);
    u3v_camera_set_height(cam, info->height_max);
    u3v_camera_set_pixel_format(cam, PFNC_MONO8);
    u3v_camera_set_exposure(cam, 10000);   /* 10 ms */
    u3v_camera_set_gain(cam, 0);
    u3v_camera_set_acq_mode(cam, U3V_ACQ_MODE_CONTINUOUS);

    /* Read back to confirm */
    uint32_t w, h, fmt, exp_us, payload;
    u3v_camera_get_width(cam, &w);
    u3v_camera_get_height(cam, &h);
    u3v_camera_get_pixel_format(cam, &fmt);
    u3v_camera_get_exposure(cam, &exp_us);
    u3v_camera_get_payload_size(cam, &payload);
    printf("\nConfig: %ux%u, PixFmt=0x%08X, Exposure=%uus, Payload=%u bytes\n",
           w, h, fmt, exp_us, payload);

    /* 5. Create the stream (after the image settings are final) */
    u3v_stream_t *stream = NULL;
    u3v_stream_config_t scfg = { .num_buffers = 4, .timeout_ms = 5000, .transfer_size = 0 };
    st = u3v_stream_create(&stream, cam, &scfg);
    if (st != U3V_OK) {
        fprintf(stderr, "Stream create failed: %s\n", u3v_status_str(st));
        u3v_camera_close(cam);
        u3v_sdk_shutdown();
        return 1;
    }

    /* 6. Allocate the frame buffer from the payload size */
    u3v_buffer_t buf;
    uint32_t buf_size = payload > 0 ? payload : (w * h);
    st = u3v_buffer_alloc(&buf, buf_size);
    if (st != U3V_OK) {
        fprintf(stderr, "Buffer alloc failed: %s\n", u3v_status_str(st));
        u3v_stream_destroy(stream);
        u3v_camera_close(cam);
        u3v_sdk_shutdown();
        return 1;
    }

    /* 7. Start acquisition */
    printf("\nStarting acquisition...\n");
    st = u3v_camera_start(cam);
    if (st != U3V_OK) {
        fprintf(stderr, "Acquisition start failed: %s\n", u3v_status_str(st));
        u3v_buffer_free(&buf);
        u3v_stream_destroy(stream);
        u3v_camera_close(cam);
        u3v_sdk_shutdown();
        return 1;
    }

    /* 8. Capture FRAMES_WANTED complete frames.
     *
     * A grab does not always return a usable frame: U3V_ERR_INCOMPLETE means
     * the frame is torn or short and must be dropped, U3V_ERR_PROTOCOL means
     * the stream is re-aligning, and both are normal right after a start.
     * Skip them and grab again. U3V_ERR_TIMEOUT means nothing arrived within
     * the stream timeout; a free-running camera that stopped sending is
     * restarted by the library itself, so just grab again. */
    int good = 0, grabs = 0;
    while (good < FRAMES_WANTED && grabs < MAX_GRABS) {
        grabs++;
        st = u3v_stream_grab(stream, &buf);

        if (st == U3V_OK) {
            printf("Frame %d: %ux%u, %u bytes, ts=%llu, status=%u\n",
                   good, buf.width, buf.height, buf.received_size,
                   (unsigned long long)buf.timestamp, buf.status);

            /* Save the first complete frame */
            if (good == 0) {
                const char *outfile = "capture_0.pgm";
                st = u3v_buffer_save(&buf, outfile);
                if (st == U3V_OK)
                    printf("  -> Saved to %s\n", outfile);
            }
            good++;
            continue;
        }

        fprintf(stderr, "Grab %d: %s (frame skipped)\n", grabs, u3v_status_str(st));
    }

    if (good < FRAMES_WANTED)
        fprintf(stderr, "Captured %d of %d frames in %d grabs\n", good, FRAMES_WANTED, grabs);
    if (u3v_stream_get_restart_count(stream) > 0)
        fprintf(stderr, "Acquisition was restarted %u time(s) by the library\n",
                u3v_stream_get_restart_count(stream));

    /* 9. Stop and clean up */
    printf("\nStopping...\n");
    u3v_camera_stop(cam);
    u3v_buffer_free(&buf);
    u3v_stream_destroy(stream);
    u3v_camera_close(cam);
    u3v_sdk_shutdown();

    printf("Done.\n");
    return good > 0 ? 0 : 1;
}
