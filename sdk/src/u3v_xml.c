/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
/**
 * u3v_xml.c - GenICam XML download and register map discovery
 */
#include "u3v/u3v_xml.h"
#include "u3v_internal.h"
#include "u3v/u3v_types.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

/* miniz for ZIP decompression */
#define MINIZ_NO_STDIO
#define MINIZ_NO_ARCHIVE_WRITING_APIS
/* miniz: define export macro before include to avoid needing miniz_export.h */
#define MINIZ_EXPORT
#define MINIZ_NO_STDIO
#include "miniz.h"

/* NOTE: u3v_regmap_init_defaults() and u3v_regmap_init_basler() moved to
 * sdk/src/u3v_sensors.c in SDK 2.1.0 (along with u3v_regmap_init_imx296()
 * and u3v_regmap_init_ov9281()). This file now only handles XML download
 * + parsing. */

/* ---- XML Download ---- */

/* Parse "Local:filename.ext;ADDR;SIZE" URL format */
static int parse_local_url(const char *url, uint64_t *addr, uint64_t *size) {
    const char *p = strstr(url, "Local:");
    if (!p) return 0;
    /* Find first semicolon (after filename) */
    p = strchr(p, ';');
    if (!p) return 0;
    p++;
    *addr = (uint64_t)strtoull(p, NULL, 16);
    p = strchr(p, ';');
    if (!p) return 0;
    p++;
    *size = (uint64_t)strtoull(p, NULL, 16);
    return (*addr != 0 && *size != 0);
}

/* Check if data is ZIP compressed (PK\x03\x04 magic) */
static int is_zip(const uint8_t *data, uint32_t size) {
    return (size >= 4 && data[0] == 'P' && data[1] == 'K' &&
            data[2] == 0x03 && data[3] == 0x04);
}

/* Decompress ZIP data, returns malloc'd buffer. Caller must free. */
static char *decompress_zip(const uint8_t *zip_data, uint32_t zip_size,
                             uint32_t *out_size) {
    mz_zip_archive zip;
    memset(&zip, 0, sizeof(zip));
    if (!mz_zip_reader_init_mem(&zip, zip_data, zip_size, 0))
        return NULL;

    /* Extract first file in the archive */
    if (mz_zip_reader_get_num_files(&zip) == 0) {
        mz_zip_reader_end(&zip);
        return NULL;
    }

    size_t uncomp_size = 0;
    char *xml = (char *)mz_zip_reader_extract_to_heap(&zip, 0, &uncomp_size, 0);
    mz_zip_reader_end(&zip);

    if (xml && out_size)
        *out_size = (uint32_t)uncomp_size;
    return xml;
}

u3v_status_t u3v_xml_download(u3v_protocol_t *proto,
                               char **xml_out, uint32_t *xml_size) {
    if (!proto || !xml_out || !xml_size) return U3V_ERR_INVALID_PARAM;
    *xml_out = NULL;
    *xml_size = 0;

    u3v_status_t st;
    uint64_t file_addr = 0, file_size = 0;

    /* Method 1: Try FIRST_URL */
    char url[512] = {0};
    st = u3v_read_string(proto, ABRM_FIRST_URL, url, sizeof(url));

    if (st == U3V_OK && url[0] && parse_local_url(url, &file_addr, &file_size)) {
        /* Got address from URL */
    } else {
        /* Method 2: Try manifest table */
        uint64_t manifest_addr = 0;
        st = u3v_read_reg64(proto, ABRM_MANIFEST_TABLE_ADDR, &manifest_addr);
        if (st != U3V_OK || manifest_addr == 0)
            return U3V_ERR_PROTOCOL;

        /* Read manifest header (8 bytes) */
        uint64_t manifest_hdr = 0;
        st = u3v_read_reg64(proto, manifest_addr, &manifest_hdr);
        if (st != U3V_OK) return st;
        (void)manifest_hdr;

        /* Read first entry: file address at offset +8, file size at +16 */
        st = u3v_read_reg64(proto, manifest_addr + 8 + 8, &file_addr);
        if (st != U3V_OK || file_addr == 0)
            return U3V_ERR_PROTOCOL;

        st = u3v_read_reg64(proto, manifest_addr + 8 + 16, &file_size);
        if (st != U3V_OK || file_size == 0)
            return U3V_ERR_PROTOCOL;
    }

    /* Sanity check */
    if (file_size > 4 * 1024 * 1024) return U3V_ERR_PROTOCOL; /* max 4MB */

    /* Download the file */
    uint8_t *raw = (uint8_t *)malloc((size_t)file_size);
    if (!raw) return U3V_ERR_NO_MEMORY;

    st = u3v_read_mem(proto, file_addr, raw, (uint32_t)file_size);
    if (st != U3V_OK) { free(raw); return st; }

    /* Decompress if ZIP */
    if (is_zip(raw, (uint32_t)file_size)) {
        uint32_t uncomp_size = 0;
        char *xml = decompress_zip(raw, (uint32_t)file_size, &uncomp_size);
        free(raw);
        if (!xml) return U3V_ERR_PROTOCOL;
        *xml_out = xml;
        *xml_size = uncomp_size;
    } else {
        *xml_out = (char *)raw;
        *xml_size = (uint32_t)file_size;
    }

    return U3V_OK;
}

/* ---- XML Parsing ---- */

/* Find next occurrence of a tag value: <tag>VALUE</tag> starting from pos.
 * Returns pointer to VALUE start, sets *val_len to value length. */
static const char *find_tag_value(const char *xml, const char *pos,
                                   const char *tag, int *val_len) {
    char open[64], close[64];
    snprintf(open, sizeof(open), "<%s>", tag);
    snprintf(close, sizeof(close), "</%s>", tag);

    const char *start = strstr(pos, open);
    if (!start) return NULL;
    start += strlen(open);

    const char *end = strstr(start, close);
    if (!end) return NULL;

    /* Skip whitespace */
    while (start < end && isspace((unsigned char)*start)) start++;
    const char *vend = end;
    while (vend > start && isspace((unsigned char)*(vend - 1))) vend--;

    if (val_len) *val_len = (int)(vend - start);
    return start;
}

/* Parse hex address from string like "0x30360" */
static uint64_t parse_hex_addr(const char *s, int len) {
    char buf[32] = {0};
    if (len <= 0 || len >= (int)sizeof(buf)) return 0;
    memcpy(buf, s, len);
    return (uint64_t)strtoull(buf, NULL, 0);
}

/* Find the XML element with Name="name" and return pointer to its opening tag.
 * Also sets *elem_end to the approximate end of the element. */
static const char *find_named_element(const char *xml, const char *name,
                                       const char **elem_end) {
    char pattern[128];
    snprintf(pattern, sizeof(pattern), "Name=\"%s\"", name);

    const char *p = xml;
    while ((p = strstr(p, pattern)) != NULL) {
        /* Walk back to find the opening '<' */
        const char *tag_start = p;
        while (tag_start > xml && *tag_start != '<') tag_start--;

        /* Find the closing of this element (next matching </Tag> or />)
         * For simplicity, search forward ~2KB for the next element start at same depth */
        const char *search_end = p + 2048;
        if (elem_end) *elem_end = search_end;

        return tag_start;
    }
    return NULL;
}

/* Get register address for a named feature.
 * Handles direct <Address> and indirect <pValue> -> <Address> lookup. */
static uint64_t get_feature_address(const char *xml, const char *feature_name) {
    const char *elem_end = NULL;
    const char *elem = find_named_element(xml, feature_name, &elem_end);
    if (!elem) return 0;

    /* Try direct <Address> within this element */
    int val_len = 0;
    const char *addr_val = find_tag_value(xml, elem, "Address", &val_len);
    if (addr_val && addr_val < elem_end)
        return parse_hex_addr(addr_val, val_len);

    /* Try <pValue> reference */
    val_len = 0;
    const char *pval = find_tag_value(xml, elem, "pValue", &val_len);
    if (pval && pval < elem_end && val_len > 0 && val_len < 128) {
        char ref_name[128] = {0};
        memcpy(ref_name, pval, val_len);

        /* Look up the referenced register */
        const char *ref_end = NULL;
        const char *ref_elem = find_named_element(xml, ref_name, &ref_end);
        if (ref_elem) {
            int alen = 0;
            const char *ref_addr = find_tag_value(xml, ref_elem, "Address", &alen);
            if (ref_addr && ref_addr < ref_end)
                return parse_hex_addr(ref_addr, alen);
        }
    }

    /* Try <pAddress> + <Address> (base + offset) */
    val_len = 0;
    const char *paddr = find_tag_value(xml, elem, "pAddress", &val_len);
    if (paddr && paddr < elem_end && val_len > 0 && val_len < 128) {
        char base_name[128] = {0};
        memcpy(base_name, paddr, val_len);

        /* Get base address value */
        uint64_t base = get_feature_address(xml, base_name);

        /* Get offset from <Address> after <pAddress> */
        const char *after_paddr = paddr + val_len;
        int alen = 0;
        const char *offset_val = find_tag_value(xml, after_paddr, "Address", &alen);
        if (offset_val && offset_val < elem_end) {
            uint64_t offset = parse_hex_addr(offset_val, alen);
            return base + offset;
        }
        return base;
    }

    return 0;
}

/* <CommandValue> of a Command feature: the value written to execute it.
 * Returns 1 and sets *value when the element carries one. */
static int get_feature_command_value(const char *xml, const char *feature_name, uint32_t *value) {
    const char *elem_end = NULL;
    const char *elem = find_named_element(xml, feature_name, &elem_end);
    if (!elem) return 0;
    int val_len = 0;
    const char *v = find_tag_value(xml, elem, "CommandValue", &val_len);
    if (!v || v >= elem_end) return 0;
    *value = (uint32_t)parse_hex_addr(v, val_len);
    return 1;
}

/* <Value> of the <EnumEntry Name="entry_name"> inside the <Enumeration
 * Name="enum_name"> element. Entry names such as "Continuous" or "Off" recur
 * in many enumerations, so the entry is looked up inside that element only.
 * Returns 1 and sets *value when found. */
static int get_enum_entry_value(const char *xml, const char *enum_name,
                                const char *entry_name, uint32_t *value) {
    const char *elem_end = NULL;
    const char *elem = find_named_element(xml, enum_name, &elem_end);
    if (!elem) return 0;
    char pattern[128];
    snprintf(pattern, sizeof(pattern), "Name=\"%s\"", entry_name);
    const char *e = strstr(elem, pattern);
    if (!e || e >= elem_end) return 0;
    int val_len = 0;
    const char *v = find_tag_value(xml, e, "Value", &val_len);
    if (!v || v >= elem_end) return 0;
    *value = (uint32_t)parse_hex_addr(v, val_len);
    return 1;
}

/* Feature name mapping table */
typedef struct {
    const char *names[4];  /* GenICam names to try (NULL-terminated) */
    size_t      offset;    /* offsetof into u3v_regmap_t */
    int         has_value; /* Command feature: value_offset holds its CommandValue */
    size_t      value_offset;
} feature_map_entry_t;

#define FMAP(field, ...)  { {__VA_ARGS__, NULL}, offsetof(u3v_regmap_t, field), 0, 0 }
#define FMAPC(field, ...) { {__VA_ARGS__, NULL}, offsetof(u3v_regmap_t, field), 1, offsetof(u3v_regmap_t, field##_value) }

static const feature_map_entry_t g_feature_map[] = {
    FMAP(width,          "Width"),
    FMAP(height,         "Height"),
    FMAP(offset_x,       "OffsetX"),
    FMAP(offset_y,       "OffsetY"),
    FMAP(pixel_format,   "PixelFormat"),
    FMAP(payload_size,   "PayloadSize"),
    FMAP(sensor_width,   "SensorWidth"),
    FMAP(sensor_height,  "SensorHeight"),
    FMAP(width_max,      "WidthMax"),
    FMAP(height_max,     "HeightMax"),
    FMAP(acq_mode,       "AcquisitionMode"),
    FMAPC(acq_start,     "AcquisitionStart"),
    FMAPC(acq_stop,      "AcquisitionStop"),
    FMAP(acq_frame_rate, "AcquisitionFrameRate", "AcquisitionFrameRateAbs"),
    FMAP(acq_frame_count, "AcquisitionFrameCount"),
    FMAP(exposure_time,  "ExposureTime", "ExposureTimeAbs", "ExposureTimeRaw"),
    FMAP(exposure_auto,  "ExposureAuto"),
    FMAP(gain,           "Gain", "GainRaw"),
    FMAP(temperature,    "DeviceTemperature"),
    FMAPC(device_reset,  "DeviceReset"),
    FMAP(fw_version,     "DeviceFirmwareVersion"),
    /* Trigger */
    FMAP(trigger_selector,  "TriggerSelector"),
    FMAP(trigger_mode,      "TriggerMode"),
    FMAP(trigger_source,    "TriggerSource"),
    FMAP(trigger_activation, "TriggerActivation"),
    FMAPC(trigger_software, "TriggerSoftware"),
    FMAP(line_debounce_time, "LineDebouncerTimeAbs", "LineDebouncerTime"),
    /* Strobe */
    FMAP(strobe_duration,   "StrobeDuration", "StrobeDurationAbs"),
    FMAP(strobe_delay,      "StrobeDelay", "StrobeDelayAbs"),
    FMAP(strobe_pre_delay,  "StrobePreDelay", "StrobePreDelayAbs"),
};

u3v_status_t u3v_xml_discover_registers(u3v_camera_t *cam) {
    if (!cam) return U3V_ERR_INVALID_PARAM;

    /* Download XML */
    char *xml = NULL;
    uint32_t xml_size = 0;
    u3v_status_t st = u3v_xml_download(&cam->proto, &xml, &xml_size);
    if (st != U3V_OK || !xml) {
        /* XML download failed - keep existing regmap (don't overwrite) */
        return st;
    }

    /* Null-terminate for string operations */
    char *xml_z = (char *)realloc(xml, xml_size + 1);
    if (!xml_z) { free(xml); return U3V_ERR_NO_MEMORY; }
    xml_z[xml_size] = '\0';

    /* Parse each feature */
    int found = 0;
    int total = sizeof(g_feature_map) / sizeof(g_feature_map[0]);

    for (int i = 0; i < total; i++) {
        const feature_map_entry_t *entry = &g_feature_map[i];
        uint64_t addr = 0;

        const char *name = NULL;
        for (int n = 0; entry->names[n] && !addr; n++) {
            name = entry->names[n];
            addr = get_feature_address(xml_z, name);
        }

        if (addr != 0) {
            *(uint64_t *)((char *)&cam->regmap + entry->offset) = addr;
            found++;
            uint32_t cv = 0;
            if (entry->has_value && get_feature_command_value(xml_z, name, &cv))
                *(uint32_t *)((char *)&cam->regmap + entry->value_offset) = cv;
        }
    }

    /* AcquisitionMode entry values: the register value of each public mode */
    {
        static const char *entry_names[3] = { "Continuous", "SingleFrame", "MultiFrame" };
        for (int m = 0; m < 3; m++) {
            uint32_t ev = 0;
            if (get_enum_entry_value(xml_z, "AcquisitionMode", entry_names[m], &ev))
                cam->regmap.acq_mode_values[m] = ev;
        }
    }

    fprintf(stderr, "u3v: loaded %d/%d camera parameters\n", found, total);
    free(xml_z);
    return U3V_OK;
}
