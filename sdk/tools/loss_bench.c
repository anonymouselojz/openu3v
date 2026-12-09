/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
/**
 * loss_bench.c - Multi-camera frame-loss benchmark.
 *
 * Streams from N cameras at once (one thread per camera) at a chosen ROI and
 * frame rate, then reports the frame-loss rate per camera and in aggregate.
 * Intended to be run on the target host and USB topology to decide
 * whether a given "cameras x fps x ROI" configuration is sustained without loss.
 *
 * Loss is measured exactly from the frame block-id sequence: any gap in the
 * block-id stream is a dropped frame, and any frame the SDK reports as torn
 * (incomplete) is counted as not-usable. No image is saved by default so disk
 * I/O does not distort the throughput measurement (use --save to inspect).
 *
 * Build:  cmake -DU3V_BUILD_TOOLS=ON ...   then
 *         cmake --build <dir> --target loss_bench
 *
 * Examples:
 *   # 8 cameras, external trigger on Line1 falling edge, 1456x200, 3600 frames
 *   loss_bench --cameras 8 --width 1456 --height 200 \
 *              --trigger --source 1 --falling --frames 3600
 *
 *   # free-run throughput, all cameras, full-width x 200, 30 seconds
 *   loss_bench --width 1456 --height 200 --seconds 30
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <signal.h>
#include <u3v/u3v_sdk.h>

#ifdef _WIN32
#  include <windows.h>
#  include <direct.h>
#  define MKDIR(p) _mkdir(p)
typedef HANDLE thread_t;
static uint64_t now_ms(void) { return (uint64_t)GetTickCount64(); }
static void sleep_ms(unsigned ms) { if (ms) Sleep(ms); }
#else
#  include <pthread.h>
#  include <sys/stat.h>
#  include <sys/types.h>
#  include <time.h>
#  define MKDIR(p) mkdir((p), 0755)
typedef pthread_t thread_t;
static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}
static void sleep_ms(unsigned ms) {
    if (ms) { struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000L }; nanosleep(&t, NULL); }
}
#endif

#define MAX_CAMS 16

static volatile sig_atomic_t g_stop = 0;
static void on_sigint(int sig) { (void)sig; g_stop = 1; }

typedef struct {
    int      cameras;        /* 0 = all discovered */
    uint32_t width, height;
    uint32_t offset_x, offset_y;
    uint32_t pixel_format;
    int      trigger;         /* external hardware trigger (Line0..3) */
    int      source;
    int      falling;
    int      software;        /* software trigger — the tool fires each trigger */
    uint32_t sw_rate_hz;      /* software-trigger rate; 0 = as fast as grab allows */
    uint32_t exposure_us;
    uint32_t gain;
    long     frames;         /* per-camera good-frame target (0 = use --seconds/Ctrl+C) */
    long     seconds;        /* wall-clock cap (0 = ignore) */
    uint32_t timeout_ms;
    int      save;
    const char *save_dir;
} opts_t;

/* Per-camera worker state + results. */
typedef struct {
    int            idx;
    u3v_camera_t  *cam;
    const opts_t  *o;
    uint32_t       payload;
    char           model[64];
    char           serial[64];
    thread_t       thr;
    int            started;

    unsigned long  n_ok, n_incomplete, n_protocol, n_timeout, n_other;
    int            have_block;
    uint64_t       first_block, last_block, lost_frames;
    uint64_t       bytes;
    uint64_t       t_start_ms, t_end_ms;
} cam_ctx_t;

static uint32_t parse_format(const char *s) {
    if (!strcmp(s, "mono8"))     return PFNC_MONO8;
    if (!strcmp(s, "mono10"))    return PFNC_MONO10;
    if (!strcmp(s, "mono12"))    return PFNC_MONO12;
    if (!strcmp(s, "bayerrg8"))  return PFNC_BAYERRG8;
    if (!strcmp(s, "bayergr8"))  return PFNC_BAYERGR8;
    if (!strcmp(s, "bayergb8"))  return PFNC_BAYERGB8;
    if (!strcmp(s, "bayerbg8"))  return PFNC_BAYERBG8;
    if (!strcmp(s, "bayerrg10")) return PFNC_BAYERRG10;
    if (!strcmp(s, "bayergr10")) return PFNC_BAYERGR10;
    if (!strcmp(s, "bayergb10")) return PFNC_BAYERGB10;
    if (!strcmp(s, "bayerbg10")) return PFNC_BAYERBG10;
    if (!strcmp(s, "bayerrg12")) return PFNC_BAYERRG12;
    if (!strcmp(s, "bayergr12")) return PFNC_BAYERGR12;
    if (!strcmp(s, "bayergb12")) return PFNC_BAYERGB12;
    if (!strcmp(s, "bayerbg12")) return PFNC_BAYERBG12;
    fprintf(stderr, "Unknown --format '%s', using bayerrg8\n", s);
    return PFNC_BAYERRG8;
}

/* Count a block-id gap as lost frames and advance the tracker. */
static void track_block(cam_ctx_t *c, uint64_t block_id) {
    if (c->have_block) {
        if (block_id > c->last_block + 1)
            c->lost_frames += block_id - c->last_block - 1;
    } else {
        c->first_block = block_id;
        c->have_block  = 1;
    }
    c->last_block = block_id;
}

/* The actual capture loop for one camera. Runs in its own thread. */
static void run_capture(cam_ctx_t *c) {
    const opts_t *o = c->o;

    u3v_stream_config_t scfg = { .num_buffers = 8, .timeout_ms = o->timeout_ms,
                                 .transfer_size = 0 };
    u3v_stream_t *stream = NULL;
    if (u3v_stream_create(&stream, c->cam, &scfg) != U3V_OK) {
        fprintf(stderr, "Cam%d: stream create failed\n", c->idx);
        return;
    }

    u3v_buffer_t buf = {0};
    uint32_t bufsz = c->payload ? c->payload : (o->width * o->height);
    if (u3v_buffer_alloc(&buf, bufsz) != U3V_OK) {
        fprintf(stderr, "Cam%d: buffer alloc failed\n", c->idx);
        u3v_stream_destroy(stream);
        return;
    }

    if (u3v_camera_start(c->cam) != U3V_OK) {
        fprintf(stderr, "Cam%d: start failed\n", c->idx);
        u3v_buffer_free(&buf);
        u3v_stream_destroy(stream);
        return;
    }

    c->t_start_ms = now_ms();
    unsigned long consec_to = 0;   /* consecutive trigger-idle timeouts */
    uint32_t sw_period_ms = (o->software && o->sw_rate_hz) ? (1000u / o->sw_rate_hz) : 0;

    while (!g_stop) {
        if (o->frames  > 0 && c->n_ok >= (unsigned long)o->frames) break;
        if (o->seconds > 0 && (now_ms() - c->t_start_ms) >= (uint64_t)o->seconds * 1000u) break;

        /* Software trigger: the tool fires each frame's trigger itself (no
         * external hardware). Optional --sw-rate paces it; 0 = as fast as the
         * grab loop allows. */
        if (o->software) {
            u3v_camera_send_software_trigger(c->cam);
            if (sw_period_ms) sleep_ms(sw_period_ms);
        }

        u3v_status_t st = u3v_stream_grab(stream, &buf);

        if (st == U3V_OK) {
            consec_to = 0;
            c->n_ok++;
            track_block(c, buf.block_id);
            c->bytes += buf.received_size;
            if ((c->n_ok % 1000u) == 0)
                printf("Cam%d: %lu frames\n", c->idx, c->n_ok);
            if (o->save && (c->n_ok % 30u) == 1) {
                char path[512];
                snprintf(path, sizeof(path), "%s/Cam%d_%llu.pgm",
                         o->save_dir, c->idx, (unsigned long long)buf.block_id);
                FILE *fp = fopen(path, "wb");
                if (fp) {
                    fprintf(fp, "P5\n%u %u\n255\n", buf.width, buf.height);
                    fwrite(buf.data, 1, buf.received_size, fp);
                    fclose(fp);
                }
            }
        } else if (st == U3V_ERR_TIMEOUT) {
            c->n_timeout++;
            if (o->trigger || o->software) {
                /* Triggered frame not here yet (hardware: waiting for a pulse;
                 * software: the triggered frame didn't come back). Not fatal —
                 * give up only after ~10 s of silence once we already saw frames. */
                consec_to++;
                if (c->n_ok > 0 && consec_to * (uint64_t)o->timeout_ms > 10000u) break;
                continue;
            }
            break;   /* free-run stall => stream ended */
        } else if (st == U3V_ERR_INCOMPLETE) {
            consec_to = 0;
            c->n_incomplete++;
            if (buf.block_id) track_block(c, buf.block_id);   /* still occupies a slot */
        } else if (st == U3V_ERR_PROTOCOL) {
            consec_to = 0;
            c->n_protocol++;
        } else {
            c->n_other++;
            if (st == U3V_ERR_NO_DEVICE || st == U3V_ERR_NOT_CONNECTED) break;
        }
    }

    c->t_end_ms = now_ms();
    u3v_camera_stop(c->cam);
    u3v_buffer_free(&buf);
    u3v_stream_destroy(stream);
}

#ifdef _WIN32
static DWORD WINAPI trampoline(LPVOID p) { run_capture((cam_ctx_t *)p); return 0; }
#else
static void *trampoline(void *p) { run_capture((cam_ctx_t *)p); return NULL; }
#endif

static void spawn(cam_ctx_t *c) {
#ifdef _WIN32
    c->thr = CreateThread(NULL, 0, trampoline, c, 0, NULL);
    c->started = (c->thr != NULL);
#else
    c->started = (pthread_create(&c->thr, NULL, trampoline, c) == 0);
#endif
}

static void join(cam_ctx_t *c) {
    if (!c->started) return;
#ifdef _WIN32
    WaitForSingleObject(c->thr, INFINITE);
    CloseHandle(c->thr);
#else
    pthread_join(c->thr, NULL);
#endif
}

static void usage(const char *argv0) {
    printf("Usage: %s [options]\n"
           "  --cameras N        number of cameras to use (default: all found)\n"
           "  --width W          ROI width  (default 1456)\n"
           "  --height H         ROI height (default 200)\n"
           "  --offset-x X       ROI x offset (default 0)\n"
           "  --offset-y Y       ROI y offset (default 0)\n"
           "  --format F         mono8|mono10|mono12|bayer{rg,gr,gb,bg}{8,10,12} (default bayerrg8)\n"
           "  --trigger          external hardware trigger on a line (else free-run)\n"
           "  --source N         hardware trigger line 0..3 (default 0)\n"
           "  --falling          hardware trigger on falling edge (default rising)\n"
           "  --software         software trigger — tool fires each trigger (no HW rig)\n"
           "  --sw-rate HZ       software-trigger rate (default 0 = as fast as possible)\n"
           "  --exposure US      exposure microseconds (default 5000)\n"
           "  --gain G           analog gain (default 0)\n"
           "  --frames N         per-camera good-frame target (default 3600)\n"
           "  --seconds S        wall-clock cap in seconds (default 0 = off)\n"
           "  --timeout MS       per-frame grab timeout (default 2000)\n"
           "  --save             save 1 frame in 30 per camera (default off)\n"
           "  --save-dir DIR     output directory for --save (default capture)\n"
           "  --help\n", argv0);
}

int main(int argc, char *argv[]) {
    opts_t o = {
        .cameras = 0, .width = 1456, .height = 200, .offset_x = 0, .offset_y = 0,
        .pixel_format = PFNC_BAYERRG8, .trigger = 0, .source = 0, .falling = 0,
        .exposure_us = 5000, .gain = 0, .frames = 3600, .seconds = 0,
        .timeout_ms = 2000, .save = 0, .save_dir = "capture",
    };

    int frames_set = 0, seconds_set = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if      (!strcmp(a, "--cameras")  && i + 1 < argc) o.cameras   = atoi(argv[++i]);
        else if (!strcmp(a, "--width")    && i + 1 < argc) o.width     = (uint32_t)atoi(argv[++i]);
        else if (!strcmp(a, "--height")   && i + 1 < argc) o.height    = (uint32_t)atoi(argv[++i]);
        else if (!strcmp(a, "--offset-x") && i + 1 < argc) o.offset_x  = (uint32_t)atoi(argv[++i]);
        else if (!strcmp(a, "--offset-y") && i + 1 < argc) o.offset_y  = (uint32_t)atoi(argv[++i]);
        else if (!strcmp(a, "--format")   && i + 1 < argc) o.pixel_format = parse_format(argv[++i]);
        else if (!strcmp(a, "--trigger"))                  o.trigger   = 1;
        else if (!strcmp(a, "--source")   && i + 1 < argc) o.source    = atoi(argv[++i]);
        else if (!strcmp(a, "--falling"))                  o.falling   = 1;
        else if (!strcmp(a, "--software"))                 o.software  = 1;
        else if (!strcmp(a, "--sw-rate")  && i + 1 < argc) o.sw_rate_hz = (uint32_t)atoi(argv[++i]);
        else if (!strcmp(a, "--exposure") && i + 1 < argc) o.exposure_us = (uint32_t)atoi(argv[++i]);
        else if (!strcmp(a, "--gain")     && i + 1 < argc) o.gain      = (uint32_t)atoi(argv[++i]);
        else if (!strcmp(a, "--frames")   && i + 1 < argc) { o.frames  = atol(argv[++i]); frames_set = 1; }
        else if (!strcmp(a, "--seconds")  && i + 1 < argc) { o.seconds = atol(argv[++i]); seconds_set = 1; }
        else if (!strcmp(a, "--timeout")  && i + 1 < argc) o.timeout_ms = (uint32_t)atoi(argv[++i]);
        else if (!strcmp(a, "--save"))                     o.save      = 1;
        else if (!strcmp(a, "--save-dir") && i + 1 < argc) o.save_dir  = argv[++i];
        else if (!strcmp(a, "--help"))                   { usage(argv[0]); return 0; }
        else { fprintf(stderr, "Unknown arg: %s\n", a); usage(argv[0]); return 1; }
    }

    /* --seconds alone makes wall-clock the authority: drop the default frame
     * target so a fast camera hitting 3600 frames can't stop a time-boxed run
     * early (which would leave slower cameras running solo and understate the
     * simultaneous aggregate). Passing both keeps both as explicit stop
     * conditions, whichever fires first. */
    if (seconds_set && !frames_set) o.frames = 0;

    signal(SIGINT, on_sigint);
    if (o.save) MKDIR(o.save_dir);

    u3v_status_t st = u3v_sdk_init();
    if (st != U3V_OK) { fprintf(stderr, "SDK init failed: %s\n", u3v_status_str(st)); return 1; }

    u3v_device_info_t devs[MAX_CAMS];
    int found = u3v_discover(devs, MAX_CAMS);
    printf("Found %d U3V camera(s)\n", found);
    if (found <= 0) { u3v_sdk_shutdown(); return 1; }

    int ncam = (o.cameras > 0 && o.cameras < found) ? o.cameras : found;
    if (o.cameras > found)
        printf("Requested %d cameras but only %d present; using %d.\n",
               o.cameras, found, found);
    if (ncam > MAX_CAMS) ncam = MAX_CAMS;

    /* Open + configure every camera up front (serial, in the main thread). */
    cam_ctx_t ctx[MAX_CAMS];
    memset(ctx, 0, sizeof(ctx));
    int opened = 0;
    for (int i = 0; i < ncam; i++) {
        cam_ctx_t *c = &ctx[opened];
        c->idx = i;
        c->o   = &o;
        if (u3v_camera_open(&c->cam, i) != U3V_OK) {
            fprintf(stderr, "Cam%d: open failed, skipping\n", i);
            continue;
        }
        const u3v_cam_info_t *info = u3v_camera_get_info(c->cam);
        snprintf(c->model,  sizeof(c->model),  "%s", info->model);
        snprintf(c->serial, sizeof(c->serial), "%s", info->serial);

        /* ROI: zero the offsets first so a large existing offset can't clip the
         * new width/height, then set size, then the requested offsets. */
        u3v_camera_set_offset_x(c->cam, 0);
        u3v_camera_set_offset_y(c->cam, 0);
        u3v_camera_set_width(c->cam, o.width);
        u3v_camera_set_height(c->cam, o.height);
        u3v_camera_set_offset_x(c->cam, o.offset_x);
        u3v_camera_set_offset_y(c->cam, o.offset_y);
        u3v_camera_set_pixel_format(c->cam, o.pixel_format);
        u3v_camera_set_exposure(c->cam, o.exposure_us);
        u3v_camera_set_gain(c->cam, o.gain);
        u3v_camera_set_acq_mode(c->cam, U3V_ACQ_MODE_CONTINUOUS);

        if (o.software) {
            /* Software trigger — the tool fires each trigger. Order matches the
             * proven GUI/Python path: SELECT the FrameStart trigger first, then
             * mode/source/activation apply to it (GenICam TriggerSelector is a
             * selector; setting source before selecting lands on the wrong one). */
            u3v_camera_set_trigger_selector(c->cam, U3V_TRIGGER_SELECTOR_FRAME_START);
            u3v_camera_set_trigger_mode(c->cam, U3V_TRIGGER_MODE_ON);
            u3v_camera_set_trigger_source(c->cam, U3V_TRIGGER_SOURCE_SOFTWARE);
            u3v_camera_set_trigger_activation(c->cam, U3V_TRIGGER_ACTIVATION_RISING_EDGE);
        } else if (o.trigger) {
            /* External hardware trigger on Line0..3. */
            u3v_camera_set_trigger_source(c->cam,
                (uint32_t)(U3V_TRIGGER_SOURCE_LINE0 + o.source));
            u3v_camera_set_trigger_activation(c->cam,
                o.falling ? U3V_TRIGGER_ACTIVATION_FALLING_EDGE
                          : U3V_TRIGGER_ACTIVATION_RISING_EDGE);
            u3v_camera_set_trigger_selector(c->cam, U3V_TRIGGER_SELECTOR_FRAME_START);
            u3v_camera_set_trigger_mode(c->cam, U3V_TRIGGER_MODE_ON);
        } else {
            u3v_camera_set_trigger_mode(c->cam, U3V_TRIGGER_MODE_OFF);
        }

        u3v_camera_get_payload_size(c->cam, &c->payload);
        printf("Cam%d: %s (S/N %s)  %ux%u  payload=%u\n",
               i, c->model, c->serial, o.width, o.height, c->payload);
        opened++;
    }

    if (opened == 0) { fprintf(stderr, "No cameras opened.\n"); u3v_sdk_shutdown(); return 1; }

    char target[64];
    if      (o.frames > 0 && o.seconds > 0)
        snprintf(target, sizeof(target), "%ld frames or %lds (first reached)", o.frames, o.seconds);
    else if (o.frames  > 0) snprintf(target, sizeof(target), "%ld frames", o.frames);
    else if (o.seconds > 0) snprintf(target, sizeof(target), "%lds", o.seconds);
    else                    snprintf(target, sizeof(target), "Ctrl+C");
    const char *mode = o.software ? "SW-TRIGGER" : (o.trigger ? "HW-TRIGGER" : "free-run");
    if (o.software && o.sw_rate_hz)
        printf("\nStreaming %d camera(s)  %s @%uHz  ROI %ux%u  target=%s\n\n",
               opened, mode, o.sw_rate_hz, o.width, o.height, target);
    else
        printf("\nStreaming %d camera(s)  %s  ROI %ux%u  target=%s\n\n",
               opened, mode, o.width, o.height, target);

    /* Run all cameras concurrently — one thread each. */
    for (int i = 0; i < opened; i++) spawn(&ctx[i]);
    for (int i = 0; i < opened; i++) join(&ctx[i]);

    /* ---- Report ---- */
    printf("\n===== Frame-loss report =====\n");
    printf("%-4s %-22s %8s %6s %6s %6s %8s %8s %8s\n",
           "Cam", "Model/SN", "Good", "Torn", "Gap", "Proto", "Loss%", "fps", "MB/s");

    unsigned long tot_good = 0, tot_missing = 0;
    uint64_t tot_window = 0;
    double   agg_mbps = 0.0;

    for (int i = 0; i < opened; i++) {
        cam_ctx_t *c = &ctx[i];
        uint64_t window = c->have_block ? (c->last_block - c->first_block + 1) : c->n_ok;
        uint64_t missing = (window > c->n_ok) ? (window - c->n_ok) : 0;   /* torn + dropped */
        double   secs = (c->t_end_ms > c->t_start_ms)
                        ? (double)(c->t_end_ms - c->t_start_ms) / 1000.0 : 0.0;
        double   fps  = secs > 0 ? (double)c->n_ok / secs : 0.0;
        double   mbps = secs > 0 ? (double)c->bytes / secs / 1e6 : 0.0;
        double   loss = window > 0 ? 100.0 * (double)missing / (double)window : 0.0;

        char tag[40];
        snprintf(tag, sizeof(tag), "%s/%s", c->model, c->serial);
        tag[21] = '\0';
        printf("%-4d %-22s %8lu %6lu %6llu %6lu %7.2f%% %8.1f %8.1f\n",
               c->idx, tag, c->n_ok, c->n_incomplete,
               (unsigned long long)c->lost_frames, c->n_protocol,
               loss, fps, mbps);

        tot_good    += c->n_ok;
        tot_missing += (unsigned long)missing;
        tot_window  += window;
        agg_mbps    += mbps;
    }

    /* A camera that received no frames reports no losses either, so a run with
     * any empty camera would otherwise read as 0.000% loss / PASS — the most
     * dangerous misread (a first trigger run with the wrong line/edge produces
     * exactly this). Treat it as NO-DATA, distinct from a real PASS. */
    int any_empty = 0;
    for (int i = 0; i < opened; i++) if (ctx[i].n_ok == 0) any_empty = 1;

    double tot_loss = tot_window > 0 ? 100.0 * (double)tot_missing / (double)tot_window : 0.0;
    printf("-----------------------------------------------------------------------------\n");
    printf("TOTAL good=%lu  not-usable=%lu  loss=%.3f%%  aggregate=%.1f MB/s\n",
           tot_good, tot_missing, tot_loss, agg_mbps);

    int rc;
    if (any_empty) {
        printf("Verdict: NO-DATA (a camera received no frames — not a pass; "
               "check trigger line/edge and that the signal reaches every camera)\n");
        rc = 3;
    } else if (tot_missing == 0) {
        printf("Verdict: PASS (0 frames lost)\n");
        rc = 0;
    } else {
        printf("Verdict: LOSS (%.3f%% — see per-camera rows)\n", tot_loss);
        rc = 2;
    }

    for (int i = 0; i < opened; i++)
        if (ctx[i].cam) u3v_camera_close(ctx[i].cam);
    u3v_sdk_shutdown();
    return rc;
}
