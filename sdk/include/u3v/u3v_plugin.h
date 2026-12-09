/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
/**
 * u3v_plugin.h - Image Signal Processing plugin ABI (v1)
 *
 * A plugin is a dynamic library (.dll / .so / .dylib) that transforms a
 * captured u3v_buffer_t (raw Bayer / Mono / RGB) into another u3v_buffer_t
 * (demosaic, white balance, gamma, CCM, etc.).
 *
 * ABI contract: this file is the FROZEN interface between libu3v_cam and
 * third-party plugin binaries. Additive changes only. Breaking changes must
 * bump U3V_PLUGIN_ABI_VERSION.
 *
 * The ABI is deliberately C (not C++) to avoid vtable / name-mangling
 * differences across MSVC / GCC / Clang.
 */
#ifndef U3V_PLUGIN_H
#define U3V_PLUGIN_H

#include "u3v_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Plugin export macro: when authoring a plugin binary, define
 * U3V_PLUGIN_BUILD in the plugin's own build to mark the exported
 * entry points. When the host SDK compiles this header (loader/pipeline),
 * the macro collapses to nothing — the prototypes are just declarations,
 * resolved at runtime via dlsym/GetProcAddress.
 */
#if defined(U3V_PLUGIN_BUILD)
    #if defined(_WIN32)
        #define U3V_PLUGIN_EXPORT __declspec(dllexport)
    #else
        #define U3V_PLUGIN_EXPORT __attribute__((visibility("default")))
    #endif
#else
    #define U3V_PLUGIN_EXPORT
#endif

#define U3V_PLUGIN_ABI_VERSION 1

#define U3V_PLUGIN_NAME_MAX  64
#define U3V_PLUGIN_PARAM_MAX 64  /* name len */

/* Order hint: lower runs first. Reserved ranges:
 *     0..99    - reserved
 *   100..199   - demosaic
 *   200..299   - white balance
 *   300..399   - color correction (CCM)
 *   400..499   - tone mapping (gamma / curves)
 *   500..599   - saturation / hue
 *   600..699   - noise reduction / sharpening
 *   700..899   - third-party extensions (lens shading, AE/AF, 3D LUT, ...)
 *   900..999   - final format conversion
 * Plugins pick a hint inside their category. Pipeline sorts ascending. */

/* Special PFNC values for accepts/produces. */
#define U3V_PFNC_ANY        0x00000000u  /* plugin accepts/produces any format */
/* Sentinel: only valid for accepts_pfnc. Matches any 8-bit Bayer PFNC
 * (BAYERGR/RG/GB/BG). Lets a demosaic-style plugin be skipped for
 * non-Bayer inputs (Mono, RGB) instead of being invoked with pass-through.
 * Bit-depths >8 are not covered — extend the pipeline whitelist and the
 * plugin's demosaic switch together if higher-bit Bayer support is added. */
#define U3V_PFNC_BAYER_ANY  0xFFFFFFFEu

typedef enum {
    U3V_PARAM_TYPE_BOOL      = 0,
    U3V_PARAM_TYPE_INT32     = 1,
    U3V_PARAM_TYPE_UINT32    = 2,
    U3V_PARAM_TYPE_FLOAT     = 3,   /* IEEE754 float */
    U3V_PARAM_TYPE_ENUM      = 4,   /* int32 with enumerated labels */
    U3V_PARAM_TYPE_MATRIX3X3 = 5,   /* 9 floats, row-major */
    U3V_PARAM_TYPE_BUTTON    = 6,   /* stateless action (e.g. "run AWB once") */
} u3v_param_type_t;

/* Parameter descriptor. Points into plugin-owned storage; caller must not
 * free anything. Strings are UTF-8, NUL-terminated. */
typedef struct {
    const char       *name;         /* stable machine-readable id, e.g. "wb.red_gain" */
    const char       *label;        /* short human-readable label */
    const char       *category;     /* logical group, e.g. "WhiteBalance", "Demosaic" */
    const char       *unit;         /* optional unit string, may be NULL */
    u3v_param_type_t  type;
    /* Numeric range (unused for BOOL/BUTTON/MATRIX3X3). For ENUM the range
     * is [0, enum_count-1] and values are int32. */
    double            min_value;
    double            max_value;
    double            default_value;
    /* Enum labels (only for U3V_PARAM_TYPE_ENUM). enum_labels[i] is the
     * label for value i. enum_count is the number of entries. */
    const char *const *enum_labels;
    uint32_t          enum_count;
    uint32_t          flags;        /* reserved, must be 0 */
} u3v_param_t;

/* Plugin self-description. Returned by u3v_plugin_describe(); statically
 * allocated inside the plugin binary. */
typedef struct {
    uint32_t    abi_version;                    /* must equal U3V_PLUGIN_ABI_VERSION */
    const char *name;                           /* stable id, e.g. "u3v_isp_color" */
    const char *vendor;                         /* human-readable vendor string */
    const char *version;                        /* plugin version, semver preferred */
    uint32_t    order_hint;                     /* see reserved ranges above */
    uint32_t    accepts_pfnc;                   /* PFNC accepted, or U3V_PFNC_ANY */
    uint32_t    produces_pfnc;                  /* PFNC produced, or U3V_PFNC_ANY */
    uint32_t    reserved[8];                    /* zero-init; future ABI additions */
} u3v_plugin_info_t;

/* Opaque per-instance state. Multiple instances of the same plugin may
 * exist simultaneously (one per camera / per pipeline). */
typedef struct u3v_plugin_ctx u3v_plugin_ctx_t;

/* ---- Exported entry points ---- */
/* Each plugin binary MUST export these eight C symbols. u3v_plugin_attach()
 * below is optional. */

typedef const u3v_plugin_info_t* (*u3v_plugin_describe_fn)(void);
typedef u3v_plugin_ctx_t*        (*u3v_plugin_create_fn)(void);
typedef void                     (*u3v_plugin_destroy_fn)(u3v_plugin_ctx_t *ctx);
typedef u3v_status_t             (*u3v_plugin_process_fn)(u3v_plugin_ctx_t *ctx,
                                                          const u3v_buffer_t *in,
                                                          u3v_buffer_t *out);
typedef uint32_t                 (*u3v_plugin_param_count_fn)(u3v_plugin_ctx_t *ctx);
typedef const u3v_param_t*       (*u3v_plugin_param_get_fn)(u3v_plugin_ctx_t *ctx,
                                                             uint32_t index);
/* Get/set value. Storage for `value` is caller-provided and sized according
 * to param type:
 *   BOOL      -> uint8_t
 *   INT32     -> int32_t
 *   UINT32/ENUM -> uint32_t
 *   FLOAT     -> float
 *   MATRIX3X3 -> float[9]
 *   BUTTON    -> value ignored on set, NULL on get
 */
typedef u3v_status_t             (*u3v_plugin_param_set_fn)(u3v_plugin_ctx_t *ctx,
                                                             const char *name,
                                                             const void *value);
typedef u3v_status_t             (*u3v_plugin_param_get_value_fn)(u3v_plugin_ctx_t *ctx,
                                                                   const char *name,
                                                                   void *value_out);

/* ---- Optional entry point: camera attach ----------------------------------
 *
 * A plugin MAY also export u3v_plugin_attach(). Plugins without it load and
 * run exactly as before; hosts without support for it never call it.
 *
 * The host calls it when the pipeline is bound to a camera (and again with
 * camera == NULL when it is unbound, e.g. for offline processing of saved
 * frames). The host calls it before the next u3v_plugin_process(), never
 * concurrently with it.
 *
 * Return U3V_OK to process frames for this camera, or U3V_ERR_UNSUPPORTED to
 * decline: the pipeline then skips this plugin while that camera is bound
 * and frames pass through unchanged. A plugin decides for itself whether it
 * runs when no camera is bound.
 *
 * The camera identity is reported by the host. It is suitable for selecting
 * per-model calibration data; it is not a tamper-proof device identity.
 */

/* Camera identity handed to u3v_plugin_attach(). Read struct_size before
 * reading any field added after the ones below. */
typedef struct {
    uint32_t struct_size;          /* sizeof(u3v_plugin_camera_t) of the host */
    uint16_t vendor_id;            /* USB VID */
    uint16_t product_id;           /* USB PID */
    char     manufacturer[64];
    char     model[64];
    char     serial[64];
    char     firmware_version[64];
    uint32_t sensor_width;
    uint32_t sensor_height;
} u3v_plugin_camera_t;

/* Camera controls a plugin can read and request changes to. */
typedef enum {
    U3V_CONTROL_EXPOSURE_US = 1,   /* exposure time, microseconds */
    U3V_CONTROL_GAIN        = 2,   /* gain, camera units */
} u3v_control_id_t;

/* Bits for u3v_pipeline_allow_controls(). */
#define U3V_CONTROL_MASK(id)    (1u << (id))
#define U3V_CONTROL_MASK_ALL    (U3V_CONTROL_MASK(U3V_CONTROL_EXPOSURE_US) | \
                                 U3V_CONTROL_MASK(U3V_CONTROL_GAIN))

/* Services the host offers a plugin. Valid from u3v_plugin_attach() until
 * the next u3v_plugin_attach() or u3v_plugin_destroy(). Read struct_size
 * before using any member added after the ones below.
 *
 * request_control() does not touch the camera. It records the request; the
 * host applies it after the current frame has passed the whole pipeline,
 * on the same thread, at most once per control per frame, and only when the
 * value differs from the current one. The latest request per frame wins.
 * It returns U3V_ERR_UNSUPPORTED when no camera is bound or the application
 * has not allowed plugins to change that control (the default).
 *
 * Notes for automatic-control plugins:
 *   - A new exposure or gain shows up in the frames only after a few frames;
 *     do not judge a change on the next frame.
 *   - Do not run alongside the camera's own automatic exposure or gain.
 */
typedef struct u3v_plugin_host {
    uint32_t struct_size;          /* sizeof(u3v_plugin_host_t) of the host */
    void    *host_ctx;             /* pass back unchanged */
    u3v_status_t (*get_control)(void *host_ctx, uint32_t id, uint32_t *value);
    u3v_status_t (*request_control)(void *host_ctx, uint32_t id, uint32_t value);
} u3v_plugin_host_t;

typedef u3v_status_t (*u3v_plugin_attach_fn)(u3v_plugin_ctx_t *ctx,
                                             const u3v_plugin_camera_t *camera,
                                             const u3v_plugin_host_t *host);

/* Convenience declarations for authors writing a plugin in this project. */
U3V_PLUGIN_EXPORT const u3v_plugin_info_t* u3v_plugin_describe(void);
U3V_PLUGIN_EXPORT u3v_plugin_ctx_t*        u3v_plugin_create(void);
U3V_PLUGIN_EXPORT void                     u3v_plugin_destroy(u3v_plugin_ctx_t *ctx);
U3V_PLUGIN_EXPORT u3v_status_t             u3v_plugin_process(u3v_plugin_ctx_t *ctx,
                                                              const u3v_buffer_t *in,
                                                              u3v_buffer_t *out);
U3V_PLUGIN_EXPORT uint32_t                 u3v_plugin_param_count(u3v_plugin_ctx_t *ctx);
U3V_PLUGIN_EXPORT const u3v_param_t*       u3v_plugin_param_get(u3v_plugin_ctx_t *ctx,
                                                                 uint32_t index);
U3V_PLUGIN_EXPORT u3v_status_t             u3v_plugin_param_set(u3v_plugin_ctx_t *ctx,
                                                                 const char *name,
                                                                 const void *value);
U3V_PLUGIN_EXPORT u3v_status_t             u3v_plugin_param_get_value(u3v_plugin_ctx_t *ctx,
                                                                       const char *name,
                                                                       void *value_out);
/* Optional. */
U3V_PLUGIN_EXPORT u3v_status_t             u3v_plugin_attach(u3v_plugin_ctx_t *ctx,
                                                             const u3v_plugin_camera_t *camera,
                                                             const u3v_plugin_host_t *host);

#ifdef __cplusplus
}
#endif

#endif /* U3V_PLUGIN_H */
