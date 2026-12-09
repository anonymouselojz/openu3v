/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
/**
 * u3v_probe.c - U3V camera diagnostic / device-report tool
 *
 * Produces a diagnostic report and the camera's GenICam XML. Attach both to
 * a device report when asking for support of a new camera.
 *
 * Capabilities:
 *   - List U3V devices
 *   - Dump USB descriptor + bootstrap registers
 *   - Export raw GenICam XML (with traceable header comment)
 *   - Show curated regmap (30 fields the SDK currently tracks)
 *   - Full XML feature enumeration: scan every <Address>-bearing element,
 *     read live value, sort by address (the comprehensive register dump)
 *   - Stream test: grab N frames, report fps + drops
 *
 * Build: gated by U3V_BUILD_TOOLS option in sdk/CMakeLists.txt.
 *
 * Usage:
 *   u3v_probe                          List all U3V devices
 *   u3v_probe <idx>                    Full report → probe-<sn>-{diagnostic.txt,camera.xml}
 *   u3v_probe <idx> --info             USB + bootstrap registers only
 *   u3v_probe <idx> --xml-out <file>   Save raw GenICam XML only
 *   u3v_probe <idx> --regmap           Show 30-field curated regmap
 *   u3v_probe <idx> --features         Full XML feature enumeration
 *   u3v_probe <idx> --stream <N>       Grab N frames, report fps
 *   u3v_probe <idx> --full [prefix]    All sections to <prefix>-{diagnostic.txt,camera.xml}
 *   u3v_probe -h | --help
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <time.h>
#include <ctype.h>

#include <u3v/u3v_sdk.h>
#include <u3v/u3v_xml.h>
#include "u3v_internal.h"   /* struct u3v_camera (moved here in the 2.2.0 public/private
                              header split) + u3v_regmap_t + u3v_protocol.h (read_reg/mem) */

#ifdef _WIN32
  #include <windows.h>
  #define PROBE_OS_NAME "Windows"
#else
  #include <unistd.h>
  #define PROBE_OS_NAME "Linux"
#endif

#define PROBE_VERSION              "1.0.0"
#define PROBE_SDK_VERSION_STR      "2.1.0"
#define PROBE_MAX_FEATURES         2048
#define PROBE_DEFAULT_STREAM_FRAMES 60

/* ============================================================
 *  Helpers
 * ============================================================ */

static void probe_iso8601_utc(char *buf, size_t buflen) {
    time_t now = time(NULL);
    struct tm *gmt = gmtime(&now);
    if (gmt) strftime(buf, buflen, "%Y-%m-%dT%H:%M:%SZ", gmt);
    else     snprintf(buf, buflen, "(time-unavailable)");
}

static const char *probe_arch(void) {
#if defined(_M_X64) || defined(__x86_64__)
    return "x64";
#elif defined(_M_ARM64) || defined(__aarch64__)
    return "arm64";
#elif defined(_M_IX86) || defined(__i386__)
    return "x86";
#elif defined(__arm__)
    return "arm32";
#else
    return "unknown";
#endif
}

static const char *pfnc_name(uint32_t fmt) {
    switch (fmt) {
    case PFNC_MONO8:         return "Mono8";
    case PFNC_MONO10:        return "Mono10";
    case PFNC_MONO10_PACKED: return "Mono10Packed";
    case PFNC_MONO12:        return "Mono12";
    case PFNC_MONO12_PACKED: return "Mono12Packed";
    case PFNC_MONO16:        return "Mono16";
    case PFNC_BAYERGR8:      return "BayerGR8";
    case PFNC_BAYERRG8:      return "BayerRG8";
    case PFNC_BAYERGB8:      return "BayerGB8";
    case PFNC_BAYERBG8:      return "BayerBG8";
    case PFNC_RGB8:          return "RGB8";
    case PFNC_YUV422_8:      return "YUV422_8";
    default:                 return "Unknown";
    }
}

static double probe_now_seconds(void) {
#ifdef _WIN32
    static LARGE_INTEGER freq = {0};
    LARGE_INTEGER counter;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&counter);
    return (double)counter.QuadPart / (double)freq.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
#endif
}

/* ============================================================
 *  Section: list devices
 * ============================================================ */

static int probe_list_devices(FILE *out) {
    u3v_device_info_t devs[16];
    int count = u3v_discover(devs, 16);

    fprintf(out, "Found %d U3V camera(s).\n", count);
    for (int i = 0; i < count; i++) {
        fprintf(out, "  [%d] VID:PID=0x%04X:0x%04X  Mfg=\"%s\"  Model=\"%s\"  SN=\"%s\"\n",
                i, devs[i].vendor_id, devs[i].product_id,
                devs[i].manufacturer, devs[i].model, devs[i].serial);
    }
    return count;
}

/* ============================================================
 *  Section: report header
 * ============================================================ */

static void probe_print_header(FILE *out) {
    char ts[64];
    probe_iso8601_utc(ts, sizeof(ts));
    fprintf(out, "=== u3v_probe diagnostic report ===\n");
    fprintf(out, "Tool version:    %s\n", PROBE_VERSION);
    fprintf(out, "SDK version:     %s\n", PROBE_SDK_VERSION_STR);
    fprintf(out, "Date:            %s\n", ts);
    fprintf(out, "OS/Arch:         %s %s\n", PROBE_OS_NAME, probe_arch());
    fprintf(out, "\n");
}

/* ============================================================
 *  Section [1/6]: USB descriptor
 * ============================================================ */

static void probe_print_usb(FILE *out, u3v_camera_t *cam, int dev_idx,
                            const u3v_device_info_t *di) {
    const u3v_cam_info_t *info = u3v_camera_get_info(cam);
    fprintf(out, "--- [1/6] USB descriptor ---\n");
    fprintf(out, "Device index:    %d\n", dev_idx);
    if (di) {
        fprintf(out, "VID:PID:         0x%04X:0x%04X\n", di->vendor_id, di->product_id);
        fprintf(out, "Discover Mfg:    \"%s\"\n", di->manufacturer);
        fprintf(out, "Discover Model:  \"%s\"\n", di->model);
        fprintf(out, "Discover SN:     \"%s\"\n", di->serial);
    }
    if (info) {
        fprintf(out, "ABRM Mfg:        \"%s\"\n", info->manufacturer);
        fprintf(out, "ABRM Model:      \"%s\"\n", info->model);
        fprintf(out, "ABRM SN:         \"%s\"\n", info->serial);
        fprintf(out, "Firmware:        \"%s\"\n", info->firmware_version);
        fprintf(out, "Sensor:          %u x %u (max %u x %u)\n",
                info->sensor_width, info->sensor_height,
                info->width_max, info->height_max);
    }
    fprintf(out, "\n");
}

/* ============================================================
 *  Section [2/6]: bootstrap registers
 * ============================================================ */

static void probe_dump_reg32(FILE *out, u3v_protocol_t *p, uint64_t addr,
                              const char *label) {
    uint32_t v = 0;
    u3v_status_t st = u3v_read_reg32(p, addr, &v);
    if (st == U3V_OK) fprintf(out, "%-30s 0x%08X (%u)\n", label, v, v);
    else              fprintf(out, "%-30s ERR (%s)\n", label, u3v_status_str(st));
}

static void probe_dump_reg64(FILE *out, u3v_protocol_t *p, uint64_t addr,
                              const char *label) {
    uint64_t v = 0;
    u3v_status_t st = u3v_read_reg64(p, addr, &v);
    if (st == U3V_OK) fprintf(out, "%-30s 0x%016llX\n", label, (unsigned long long)v);
    else              fprintf(out, "%-30s ERR (%s)\n", label, u3v_status_str(st));
}

static void probe_print_bootstrap(FILE *out, u3v_camera_t *cam) {
    u3v_protocol_t *p = &cam->proto;
    fprintf(out, "--- [2/6] Bootstrap registers ---\n");

    fprintf(out, "(ABRM base = 0x0000)\n");
    probe_dump_reg32(out, p, ABRM_GENCP_VERSION,         "ABRM_GENCP_VERSION");
    probe_dump_reg64(out, p, ABRM_DEVICE_CAPABILITY,     "ABRM_DEVICE_CAPABILITY");
    probe_dump_reg32(out, p, ABRM_MAX_CMD_TRANSFER,      "ABRM_MAX_CMD_TRANSFER");
    probe_dump_reg32(out, p, ABRM_MAX_ACK_TRANSFER,      "ABRM_MAX_ACK_TRANSFER");
    probe_dump_reg32(out, p, ABRM_NUM_STREAM_CHANNELS,   "ABRM_NUM_STREAM_CHANNELS");
    probe_dump_reg64(out, p, ABRM_SBRM_ADDRESS,          "ABRM_SBRM_ADDRESS");
    probe_dump_reg64(out, p, ABRM_MANIFEST_TABLE_ADDR,   "ABRM_MANIFEST_TABLE_ADDR");
    fprintf(out, "\n");

    fprintf(out, "(SBRM base = 0x%016llX)\n", (unsigned long long)p->sbrm_address);
    if (p->sbrm_address) {
        probe_dump_reg32(out, p, p->sbrm_address + SBRM_U3V_VERSION,        "SBRM_U3V_VERSION");
        probe_dump_reg32(out, p, p->sbrm_address + SBRM_MAX_CMD_TRANSFER,   "SBRM_MAX_CMD_TRANSFER");
        probe_dump_reg32(out, p, p->sbrm_address + SBRM_MAX_ACK_TRANSFER,   "SBRM_MAX_ACK_TRANSFER");
        probe_dump_reg32(out, p, p->sbrm_address + SBRM_NUM_STREAM_CHANNELS,"SBRM_NUM_STREAM_CHANNELS");
        probe_dump_reg64(out, p, p->sbrm_address + SBRM_SIRM_ADDRESS,       "SBRM_SIRM_ADDRESS");
        probe_dump_reg32(out, p, p->sbrm_address + SBRM_CURRENT_SPEED,      "SBRM_CURRENT_SPEED");
    } else {
        fprintf(out, "(SBRM address is 0 — skipped)\n");
    }
    fprintf(out, "\n");

    fprintf(out, "(SIRM base = 0x%016llX, length=%u)\n",
            (unsigned long long)p->sirm_address, p->sirm_length);
    if (p->sirm_address) {
        probe_dump_reg32(out, p, p->sirm_address + SIRM_INFO,                  "SIRM_INFO");
        probe_dump_reg32(out, p, p->sirm_address + SIRM_CONTROL,               "SIRM_CONTROL");
        probe_dump_reg32(out, p, p->sirm_address + SIRM_PAYLOAD_TRANSFER_SIZE, "SIRM_PAYLOAD_TRANSFER_SIZE");
        probe_dump_reg32(out, p, p->sirm_address + SIRM_PAYLOAD_TRANSFER_COUNT,"SIRM_PAYLOAD_TRANSFER_COUNT");
        probe_dump_reg32(out, p, p->sirm_address + SIRM_MAX_LEADER_SIZE,       "SIRM_MAX_LEADER_SIZE");
        probe_dump_reg32(out, p, p->sirm_address + SIRM_MAX_TRAILER_SIZE,      "SIRM_MAX_TRAILER_SIZE");
    } else {
        fprintf(out, "(SIRM address is 0 — skipped)\n");
    }
    fprintf(out, "\n");
}

/* ============================================================
 *  Section [3/6]: XML export
 * ============================================================ */

static int probe_save_xml(const char *path, const char *xml, uint32_t size,
                          const u3v_cam_info_t *info, uint16_t vid, uint16_t pid) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return -1;

    char ts[64];
    probe_iso8601_utc(ts, sizeof(ts));
    fprintf(fp, "<!-- Exported by u3v_probe %s / SDK %s\n",
            PROBE_VERSION, PROBE_SDK_VERSION_STR);
    fprintf(fp, "     Camera: 0x%04X:0x%04X \"%s %s\" SN=%s\n",
            vid, pid,
            info ? info->manufacturer : "?",
            info ? info->model : "?",
            info ? info->serial : "?");
    fprintf(fp, "     Date:   %s -->\n", ts);
    fwrite(xml, 1, size, fp);
    fclose(fp);
    return 0;
}

/* Download XML and optionally save it. Returns size downloaded (0 = failed).
 * If xml_out != NULL, *xml_out is set to malloc'd buffer (caller frees). */
static int probe_print_xml(FILE *out, u3v_camera_t *cam, const char *save_path,
                           char **xml_out, uint32_t *xml_size_out,
                           uint16_t vid, uint16_t pid) {
    fprintf(out, "--- [3/6] GenICam XML ---\n");

    char *xml = NULL;
    uint32_t size = 0;
    u3v_status_t st = u3v_xml_download(&cam->proto, &xml, &size);

    if (st != U3V_OK || !xml) {
        fprintf(out, "Status:          FAILED (%s)\n", u3v_status_str(st));
        fprintf(out, "\n");
        if (xml) free(xml);
        return 0;
    }

    fprintf(out, "Status:          OK\n");
    fprintf(out, "Size:            %u bytes\n", size);

    if (save_path && save_path[0]) {
        int rc = probe_save_xml(save_path, xml, size,
                                u3v_camera_get_info(cam), vid, pid);
        if (rc == 0) fprintf(out, "Saved to:        %s\n", save_path);
        else         fprintf(out, "Save FAILED to:  %s\n", save_path);
    }
    fprintf(out, "\n");

    if (xml_out) { *xml_out = xml; *xml_size_out = size; }
    else         { free(xml); }
    return (int)size;
}

/* ============================================================
 *  Section [4/6]: curated regmap (30 SDK-known fields)
 * ============================================================ */

#define REGMAP_FIELD(field) { #field, offsetof(u3v_regmap_t, field) }

static const struct { const char *name; size_t off; } REGMAP_FIELDS[] = {
    REGMAP_FIELD(width),
    REGMAP_FIELD(height),
    REGMAP_FIELD(offset_x),
    REGMAP_FIELD(offset_y),
    REGMAP_FIELD(pixel_format),
    REGMAP_FIELD(payload_size),
    REGMAP_FIELD(sensor_width),
    REGMAP_FIELD(sensor_height),
    REGMAP_FIELD(width_max),
    REGMAP_FIELD(height_max),
    REGMAP_FIELD(acq_mode),
    REGMAP_FIELD(acq_start),
    REGMAP_FIELD(acq_stop),
    REGMAP_FIELD(acq_frame_rate),
    REGMAP_FIELD(acq_frame_count),
    REGMAP_FIELD(exposure_time),
    REGMAP_FIELD(exposure_auto),
    REGMAP_FIELD(gain),
    REGMAP_FIELD(temperature),
    REGMAP_FIELD(device_reset),
    REGMAP_FIELD(fw_version),
    REGMAP_FIELD(trigger_selector),
    REGMAP_FIELD(trigger_mode),
    REGMAP_FIELD(trigger_source),
    REGMAP_FIELD(trigger_activation),
    REGMAP_FIELD(trigger_software),
    REGMAP_FIELD(line_debounce_time),
    REGMAP_FIELD(strobe_duration),
    REGMAP_FIELD(strobe_delay),
    REGMAP_FIELD(strobe_pre_delay),
};
#define REGMAP_FIELD_COUNT (sizeof(REGMAP_FIELDS) / sizeof(REGMAP_FIELDS[0]))

static void probe_print_regmap(FILE *out, u3v_camera_t *cam) {
    fprintf(out, "--- [4/6] Curated regmap (u3v_regmap_t, 30 fields) ---\n");
    fprintf(out, "%-22s %-20s %s\n", "Field", "Address", "Live value");
    fprintf(out, "%-22s %-20s %s\n", "----------------------",
                                     "--------------------",
                                     "----------------");

    for (size_t i = 0; i < REGMAP_FIELD_COUNT; i++) {
        uint64_t addr = *(uint64_t *)((char *)&cam->regmap + REGMAP_FIELDS[i].off);
        if (addr == 0) {
            fprintf(out, "%-22s %-20s %s\n",
                    REGMAP_FIELDS[i].name, "(unset)", "-");
            continue;
        }
        char addr_s[24];
        snprintf(addr_s, sizeof(addr_s), "0x%016llX", (unsigned long long)addr);

        uint32_t val = 0;
        u3v_status_t st = u3v_read_reg32(&cam->proto, addr, &val);
        if (st == U3V_OK)
            fprintf(out, "%-22s %-20s 0x%08X (%u)\n",
                    REGMAP_FIELDS[i].name, addr_s, val, val);
        else
            fprintf(out, "%-22s %-20s ERR (%s)\n",
                    REGMAP_FIELDS[i].name, addr_s, u3v_status_str(st));
    }
    fprintf(out, "\n");
}

/* ============================================================
 *  Section [5/6]: full XML feature enumeration
 *
 *  Walks the XML, finds every element with a direct <Address> sub-tag,
 *  extracts Name + tag + Length + AccessMode, then reads the live value.
 *  Output is sorted ascending by address.
 * ============================================================ */

typedef struct {
    char     name[96];
    char     tag[24];
    uint64_t address;
    uint32_t length;
    char     access[4];     /* "RO", "RW", "WO", "?" */
    int      read_ok;
    uint64_t value;
    u3v_status_t err;
} probe_feature_t;

/* Extract attribute value from a tag's opening header.
 * elem_start points to '<'. Searches up to the next '>'. */
static int probe_extract_attr(const char *elem_start, const char *attr,
                              char *out, size_t outlen) {
    const char *tag_end = strchr(elem_start, '>');
    if (!tag_end) return 0;
    char pat[64];
    snprintf(pat, sizeof(pat), "%s=\"", attr);
    const char *p = strstr(elem_start, pat);
    if (!p || p > tag_end) return 0;
    p += strlen(pat);
    const char *end = strchr(p, '"');
    if (!end || end > tag_end) return 0;
    size_t len = (size_t)(end - p);
    if (len >= outlen) len = outlen - 1;
    memcpy(out, p, len);
    out[len] = 0;
    return 1;
}

/* Extract <Tag>value</Tag> within [begin, end_limit). Returns 1 if found. */
static int probe_extract_subtag(const char *begin, const char *end_limit,
                                const char *tag, char *out, size_t outlen) {
    char open[64], close[64];
    snprintf(open, sizeof(open), "<%s>", tag);
    snprintf(close, sizeof(close), "</%s>", tag);
    const char *s = strstr(begin, open);
    if (!s || s >= end_limit) return 0;
    s += strlen(open);
    const char *e = strstr(s, close);
    if (!e || e >= end_limit) return 0;
    while (s < e && isspace((unsigned char)*s)) s++;
    const char *te = e;
    while (te > s && isspace((unsigned char)*(te - 1))) te--;
    size_t len = (size_t)(te - s);
    if (len >= outlen) len = outlen - 1;
    memcpy(out, s, len);
    out[len] = 0;
    return 1;
}

/* Find end of element starting at elem_start (must point to '<').
 * Looks for matching </Tag> or self-closing />, with a 16 KB safety cap. */
static const char *probe_find_elem_end(const char *elem_start) {
    if (*elem_start != '<') return elem_start + 16384;

    /* Extract tag name (alnum / underscore after '<') */
    char tag[32] = {0};
    int ti = 0;
    const char *q = elem_start + 1;
    while (q < elem_start + 32 && (isalnum((unsigned char)*q) || *q == '_')) {
        if (ti < (int)sizeof(tag) - 1) tag[ti++] = *q;
        q++;
    }
    if (ti == 0) return elem_start + 16384;

    /* Check for self-closing /> within this element's opening tag */
    const char *gt = strchr(elem_start, '>');
    if (gt && gt > elem_start && *(gt - 1) == '/') return gt + 1;

    char close[40];
    snprintf(close, sizeof(close), "</%s>", tag);
    const char *e = strstr(elem_start, close);
    if (!e) return elem_start + 16384;
    return e + strlen(close);
}

static int probe_collect_features(const char *xml, probe_feature_t *out, int max) {
    int count = 0;
    const char *p = xml;

    while (p && *p && count < max) {
        const char *name_attr = strstr(p, "Name=\"");
        if (!name_attr) break;

        /* Walk back to find element's '<' */
        const char *elem_start = name_attr;
        while (elem_start > xml && *elem_start != '<') elem_start--;

        const char *elem_end = probe_find_elem_end(elem_start);
        if (elem_end <= elem_start + 1) { p = name_attr + 6; continue; }

        /* Extract tag name */
        char tag[24] = {0};
        const char *tp = elem_start + 1;
        int ti = 0;
        while (tp < elem_start + 32 && (isalnum((unsigned char)*tp) || *tp == '_')) {
            if (ti < (int)sizeof(tag) - 1) tag[ti++] = *tp;
            tp++;
        }

        /* Must have <Address> sub-tag */
        char addr_str[40];
        if (probe_extract_subtag(elem_start, elem_end, "Address",
                                  addr_str, sizeof(addr_str))) {
            char name_val[96];
            if (probe_extract_attr(elem_start, "Name", name_val, sizeof(name_val))) {
                uint64_t addr = (uint64_t)strtoull(addr_str, NULL, 0);
                if (addr != 0) {
                    probe_feature_t *f = &out[count];
                    memset(f, 0, sizeof(*f));
                    strncpy(f->name, name_val, sizeof(f->name) - 1);
                    strncpy(f->tag, tag, sizeof(f->tag) - 1);
                    f->address = addr;

                    char len_str[16];
                    if (probe_extract_subtag(elem_start, elem_end, "Length",
                                              len_str, sizeof(len_str)))
                        f->length = (uint32_t)strtoul(len_str, NULL, 0);
                    else
                        f->length = 4;

                    char acc[16] = "?";
                    probe_extract_subtag(elem_start, elem_end, "AccessMode",
                                          acc, sizeof(acc));
                    strncpy(f->access, acc, sizeof(f->access) - 1);

                    count++;
                }
            }
        }

        p = (elem_end > p) ? elem_end : (name_attr + 6);
    }
    return count;
}

static int probe_feature_cmp(const void *a, const void *b) {
    const probe_feature_t *fa = (const probe_feature_t *)a;
    const probe_feature_t *fb = (const probe_feature_t *)b;
    if (fa->address < fb->address) return -1;
    if (fa->address > fb->address) return  1;
    return strcmp(fa->name, fb->name);
}

static void probe_read_features(u3v_camera_t *cam, probe_feature_t *features, int count) {
    for (int i = 0; i < count; i++) {
        probe_feature_t *f = &features[i];
        if (strcmp(f->access, "WO") == 0) continue;

        uint32_t len = f->length;
        if (len == 0) len = 4;

        if (len <= 4) {
            uint32_t v32 = 0;
            f->err = u3v_read_reg32(&cam->proto, f->address, &v32);
            f->value = v32;
        } else if (len == 8) {
            uint64_t v64 = 0;
            f->err = u3v_read_reg64(&cam->proto, f->address, &v64);
            f->value = v64;
        } else {
            /* Larger registers: read first 8 bytes for display */
            uint8_t tmp[8] = {0};
            uint32_t read_len = (len < 8) ? len : 8;
            f->err = u3v_read_mem(&cam->proto, f->address, tmp, read_len);
            f->value = 0;
            for (uint32_t j = 0; j < read_len; j++)
                f->value |= ((uint64_t)tmp[j]) << (j * 8);
        }
        f->read_ok = (f->err == U3V_OK);
    }
}

static void probe_print_features(FILE *out, const probe_feature_t *features, int count) {
    fprintf(out, "--- [5/6] Full feature enumeration (from XML, sorted by address) ---\n");
    fprintf(out, "Total addressable features: %d\n\n", count);
    fprintf(out, "%-44s %-20s %-12s %4s %-3s %s\n",
            "Name", "Address", "Tag", "Len", "Acc", "Live value");
    fprintf(out, "%-44s %-20s %-12s %4s %-3s %s\n",
            "--------------------------------------------",
            "--------------------",
            "------------",
            "----", "---", "----------");

    for (int i = 0; i < count; i++) {
        const probe_feature_t *f = &features[i];
        char addr_s[24];
        snprintf(addr_s, sizeof(addr_s), "0x%016llX", (unsigned long long)f->address);

        if (strcmp(f->access, "WO") == 0) {
            fprintf(out, "%-44s %-20s %-12s %4u %-3s (write-only)\n",
                    f->name, addr_s, f->tag, f->length, f->access);
        } else if (f->read_ok) {
            fprintf(out, "%-44s %-20s %-12s %4u %-3s 0x%016llX (%llu)\n",
                    f->name, addr_s, f->tag, f->length, f->access,
                    (unsigned long long)f->value, (unsigned long long)f->value);
        } else {
            fprintf(out, "%-44s %-20s %-12s %4u %-3s ERR (%s)\n",
                    f->name, addr_s, f->tag, f->length, f->access,
                    u3v_status_str(f->err));
        }
    }
    fprintf(out, "\n");
}

/* ============================================================
 *  Section [6/6]: stream test
 * ============================================================ */

static void probe_print_stream(FILE *out, u3v_camera_t *cam, int num_frames) {
    fprintf(out, "--- [6/6] Stream test ---\n");

    if (num_frames <= 0) {
        fprintf(out, "(skipped — pass --stream <N> or use --full)\n\n");
        return;
    }

    uint32_t w = 0, h = 0, fmt = 0, payload = 0;
    u3v_camera_get_width(cam, &w);
    u3v_camera_get_height(cam, &h);
    u3v_camera_get_pixel_format(cam, &fmt);
    u3v_camera_get_payload_size(cam, &payload);
    fprintf(out, "Config:          %ux%u %s (0x%08X), payload=%u bytes\n",
            w, h, pfnc_name(fmt), fmt, payload);
    fprintf(out, "Target frames:   %d\n", num_frames);

    u3v_stream_t *stream = NULL;
    u3v_stream_config_t scfg = { .num_buffers = 4, .timeout_ms = 5000, .transfer_size = 0 };
    u3v_status_t st = u3v_stream_create(&stream, cam, &scfg);
    if (st != U3V_OK) {
        fprintf(out, "Stream create FAILED: %s\n\n", u3v_status_str(st));
        return;
    }

    u3v_buffer_t buf;
    uint32_t buf_size = payload > 0 ? payload : (w * h * 2);
    if (buf_size == 0) buf_size = 4 * 1024 * 1024;
    st = u3v_buffer_alloc(&buf, buf_size);
    if (st != U3V_OK) {
        fprintf(out, "Buffer alloc FAILED: %s\n\n", u3v_status_str(st));
        u3v_stream_destroy(stream);
        return;
    }

    if (u3v_camera_start(cam) != U3V_OK) {
        fprintf(out, "Acquisition start FAILED\n\n");
        u3v_buffer_free(&buf);
        u3v_stream_destroy(stream);
        return;
    }

    int grabbed = 0, dropped = 0;
    uint64_t total_bytes = 0;
    double t0 = probe_now_seconds();
    for (int i = 0; i < num_frames; i++) {
        st = u3v_stream_grab(stream, &buf);
        if (st != U3V_OK) {
            dropped++;
            continue;
        }
        grabbed++;
        total_bytes += buf.received_size;
    }
    double dt = probe_now_seconds() - t0;
    u3v_camera_stop(cam);

    fprintf(out, "Grabbed:         %d frames in %.3f s\n", grabbed, dt);
    if (grabbed > 0 && dt > 0)
        fprintf(out, "Effective fps:   %.2f\n", grabbed / dt);
    fprintf(out, "Dropped:         %d\n", dropped);
    if (grabbed > 0)
        fprintf(out, "Avg bytes/frame: %llu\n", (unsigned long long)(total_bytes / grabbed));
    fprintf(out, "\n");

    u3v_buffer_free(&buf);
    u3v_stream_destroy(stream);
}

/* ============================================================
 *  Verdict
 * ============================================================ */

static void probe_print_verdict(FILE *out, int xml_ok, int features_count) {
    fprintf(out, "=== Verdict ===\n");
    if (xml_ok) {
        fprintf(out, "[OK] Camera responsive; SDK can communicate.\n");
        fprintf(out, "Notes:\n");
        fprintf(out, "  - GenICam XML downloaded and parsed (%d addressable features).\n",
                features_count);
        fprintf(out, "  - Cross-reference section [4/6] (curated regmap) with [5/6] (full enum)\n");
        fprintf(out, "    to identify which curated fields the XML covered vs. which fell back\n");
        fprintf(out, "    to hardcoded defaults.\n");
    } else {
        fprintf(out, "[WARN] XML download failed; SDK fell back to hardcoded register map.\n");
        fprintf(out, "       Camera may still function, but new-sensor onboarding will need\n");
        fprintf(out, "       manual register-address discovery rather than XML-driven.\n");
    }
    fprintf(out, "\n");
}

/* ============================================================
 *  Mode dispatch
 * ============================================================ */

typedef enum {
    MODE_LIST,
    MODE_FULL,
    MODE_INFO,
    MODE_XML,
    MODE_REGMAP,
    MODE_FEATURES,
    MODE_STREAM,
    MODE_HELP,
} probe_mode_t;

static void print_help(FILE *out) {
    fprintf(out,
"u3v_probe %s - U3V camera diagnostic tool\n"
"\n"
"Usage:\n"
"  u3v_probe                          List all U3V devices\n"
"  u3v_probe <idx>                    Full report -> <sn>-{diagnostic.txt,camera.xml}\n"
"  u3v_probe <idx> --info             USB + bootstrap registers only\n"
"  u3v_probe <idx> --xml-out <file>   Save raw GenICam XML to <file>\n"
"  u3v_probe <idx> --regmap           Curated 29-field regmap\n"
"  u3v_probe <idx> --features         Full XML feature enumeration\n"
"  u3v_probe <idx> --stream <N>       Grab N frames, report fps\n"
"  u3v_probe <idx> --full [prefix]    Full report to <prefix>-{diagnostic.txt,camera.xml}\n"
"  u3v_probe -h | --help              Show this help\n",
        PROBE_VERSION);
}

int main(int argc, char *argv[]) {
    probe_mode_t mode = MODE_LIST;
    int dev_idx = 0;
    const char *xml_path = NULL;
    const char *prefix = NULL;
    int stream_n = PROBE_DEFAULT_STREAM_FRAMES;

    if (argc == 1) {
        mode = MODE_LIST;
    } else if (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0) {
        print_help(stdout);
        return 0;
    } else {
        dev_idx = atoi(argv[1]);
        if (argc == 2) {
            mode = MODE_FULL;
        } else {
            const char *flag = argv[2];
            if      (strcmp(flag, "--info")     == 0) mode = MODE_INFO;
            else if (strcmp(flag, "--regmap")   == 0) mode = MODE_REGMAP;
            else if (strcmp(flag, "--features") == 0) mode = MODE_FEATURES;
            else if (strcmp(flag, "--xml-out")  == 0) {
                if (argc < 4) { fprintf(stderr, "--xml-out requires <path>\n"); return 1; }
                mode = MODE_XML; xml_path = argv[3];
            }
            else if (strcmp(flag, "--stream") == 0) {
                mode = MODE_STREAM;
                if (argc >= 4) stream_n = atoi(argv[3]);
            }
            else if (strcmp(flag, "--full") == 0) {
                mode = MODE_FULL;
                if (argc >= 4) prefix = argv[3];
            } else {
                fprintf(stderr, "Unknown flag: %s\n\n", flag);
                print_help(stderr);
                return 1;
            }
        }
    }

    if (u3v_sdk_init() != U3V_OK) {
        fprintf(stderr, "SDK init failed.\n");
        return 1;
    }

    if (mode == MODE_LIST) {
        probe_list_devices(stdout);
        u3v_sdk_shutdown();
        return 0;
    }

    /* Discover for context (probe_print_usb needs the discover info) */
    u3v_device_info_t devs[16];
    int n = u3v_discover(devs, 16);
    if (n <= 0 || dev_idx < 0 || dev_idx >= n) {
        fprintf(stderr, "Device index %d out of range (%d found)\n", dev_idx, n);
        u3v_sdk_shutdown();
        return 1;
    }
    u3v_device_info_t *di = &devs[dev_idx];

    u3v_camera_t *cam = NULL;
    u3v_status_t st = u3v_camera_open(&cam, dev_idx);
    if (st != U3V_OK) {
        fprintf(stderr, "Camera open failed: %s\n", u3v_status_str(st));
        u3v_sdk_shutdown();
        return 1;
    }

    /* Resolve output file paths for MODE_FULL */
    char diag_path[512] = {0};
    char xml_save_path[512] = {0};
    FILE *out_file = stdout;
    if (mode == MODE_FULL) {
        const u3v_cam_info_t *info = u3v_camera_get_info(cam);
        const char *pref = (prefix && prefix[0]) ? prefix
                          : ((info && info->serial[0]) ? info->serial : "probe");
        snprintf(diag_path,     sizeof(diag_path),     "%s-diagnostic.txt", pref);
        snprintf(xml_save_path, sizeof(xml_save_path), "%s-camera.xml",     pref);
        out_file = fopen(diag_path, "w");
        if (!out_file) {
            fprintf(stderr, "Cannot open %s for write\n", diag_path);
            u3v_camera_close(cam);
            u3v_sdk_shutdown();
            return 1;
        }
        fprintf(stdout, "Writing diagnostic to: %s\n", diag_path);
        fprintf(stdout, "Writing XML to:        %s\n", xml_save_path);
    }

    /* ----- Section execution ----- */

    if (mode == MODE_FULL || mode == MODE_INFO || mode == MODE_REGMAP ||
        mode == MODE_FEATURES || mode == MODE_STREAM) {
        probe_print_header(out_file);
        probe_print_usb(out_file, cam, dev_idx, di);
    }

    if (mode == MODE_FULL || mode == MODE_INFO) {
        probe_print_bootstrap(out_file, cam);
    }

    char *xml_buf = NULL;
    uint32_t xml_size = 0;
    int xml_ok = 0;

    if (mode == MODE_FULL) {
        xml_ok = probe_print_xml(out_file, cam, xml_save_path,
                                  &xml_buf, &xml_size,
                                  di->vendor_id, di->product_id) > 0;
    } else if (mode == MODE_XML) {
        xml_ok = probe_print_xml(stdout, cam, xml_path,
                                  NULL, NULL,
                                  di->vendor_id, di->product_id) > 0;
    } else if (mode == MODE_FEATURES) {
        xml_ok = probe_print_xml(out_file, cam, NULL,
                                  &xml_buf, &xml_size,
                                  di->vendor_id, di->product_id) > 0;
    }

    if (mode == MODE_FULL || mode == MODE_REGMAP) {
        probe_print_regmap(out_file, cam);
    }

    int features_count = 0;
    if ((mode == MODE_FULL || mode == MODE_FEATURES) && xml_ok && xml_buf) {
        /* Ensure null-terminated for string ops */
        char *xml_z = (char *)realloc(xml_buf, xml_size + 1);
        if (xml_z) {
            xml_buf = xml_z;
            xml_buf[xml_size] = 0;

            probe_feature_t *features = (probe_feature_t *)calloc(
                PROBE_MAX_FEATURES, sizeof(probe_feature_t));
            if (features) {
                features_count = probe_collect_features(xml_buf, features,
                                                         PROBE_MAX_FEATURES);
                qsort(features, features_count, sizeof(probe_feature_t),
                      probe_feature_cmp);
                probe_read_features(cam, features, features_count);
                probe_print_features(out_file, features, features_count);
                free(features);
            }
        }
    }

    if (mode == MODE_FULL || mode == MODE_STREAM) {
        int n_frames = (mode == MODE_FULL) ? PROBE_DEFAULT_STREAM_FRAMES : stream_n;
        probe_print_stream(out_file, cam, n_frames);
    }

    if (mode == MODE_FULL) {
        probe_print_verdict(out_file, xml_ok, features_count);
    }

    if (xml_buf) free(xml_buf);
    if (out_file != stdout) fclose(out_file);

    u3v_camera_close(cam);
    u3v_sdk_shutdown();
    return 0;
}
