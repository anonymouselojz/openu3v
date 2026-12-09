/* SPDX-License-Identifier: MIT
 * Copyright (C) 2026 Joe Zou */
/**
 * plugin_passthrough.c - Minimal ISP plugin: memcpy the input into the output.
 *
 * Purpose: prove the ABI is callable end-to-end. Also serves as the
 * reference skeleton for authoring new plugins.
 *
 * Build (Windows, MSVC):
 *   cl /LD /DU3V_DLL_EXPORTS plugin_passthrough.c
 * Build (Linux):
 *   gcc -shared -fPIC -o plugin_passthrough.so plugin_passthrough.c
 */
#include <u3v/u3v_plugin.h>
#include <stdlib.h>
#include <string.h>

struct u3v_plugin_ctx {
    int has_camera;   /* real plugins store per-instance state here */
};

static const u3v_plugin_info_t g_info = {
    .abi_version   = U3V_PLUGIN_ABI_VERSION,
    .name          = "u3v_passthrough",
    .vendor        = "U3V SDK reference",
    .version       = "1.0.0",
    .order_hint    = 999,        /* runs last if chained */
    .accepts_pfnc  = U3V_PFNC_ANY,
    .produces_pfnc = U3V_PFNC_ANY,
    .reserved      = {0},
};

U3V_PLUGIN_EXPORT const u3v_plugin_info_t* u3v_plugin_describe(void) {
    return &g_info;
}

U3V_PLUGIN_EXPORT u3v_plugin_ctx_t* u3v_plugin_create(void) {
    return (u3v_plugin_ctx_t*)calloc(1, sizeof(struct u3v_plugin_ctx));
}

U3V_PLUGIN_EXPORT void u3v_plugin_destroy(u3v_plugin_ctx_t *ctx) {
    free(ctx);
}

U3V_PLUGIN_EXPORT u3v_status_t u3v_plugin_process(u3v_plugin_ctx_t *ctx,
                                         const u3v_buffer_t *in,
                                         u3v_buffer_t *out)
{
    (void)ctx;
    if (!in || !out || !in->data || !out->data) return U3V_ERR_INVALID_PARAM;
    if (out->size < in->received_size)           return U3V_ERR_BUFFER_TOO_SMALL;

    memcpy(out->data, in->data, in->received_size);
    out->received_size = in->received_size;
    out->width         = in->width;
    out->height        = in->height;
    out->pixel_format  = in->pixel_format;
    out->timestamp     = in->timestamp;
    out->block_id      = in->block_id;
    out->status        = in->status;
    return U3V_OK;
}

U3V_PLUGIN_EXPORT uint32_t u3v_plugin_param_count(u3v_plugin_ctx_t *ctx) {
    (void)ctx;
    return 0;
}

U3V_PLUGIN_EXPORT const u3v_param_t* u3v_plugin_param_get(u3v_plugin_ctx_t *ctx, uint32_t i) {
    (void)ctx; (void)i;
    return NULL;
}

U3V_PLUGIN_EXPORT u3v_status_t u3v_plugin_param_set(u3v_plugin_ctx_t *ctx,
                                            const char *name, const void *value) {
    (void)ctx; (void)name; (void)value;
    return U3V_ERR_INVALID_PARAM;
}

U3V_PLUGIN_EXPORT u3v_status_t u3v_plugin_param_get_value(u3v_plugin_ctx_t *ctx,
                                                  const char *name, void *value_out) {
    (void)ctx; (void)name; (void)value_out;
    return U3V_ERR_INVALID_PARAM;
}

/* Optional. Called with the camera this instance works for (NULL = no
 * camera, e.g. processing saved frames). Return U3V_ERR_UNSUPPORTED to be
 * skipped for this camera, for example when you only have calibration data
 * for certain models:
 *
 *     if (camera && strcmp(camera->model, "MyModel") != 0)
 *         return U3V_ERR_UNSUPPORTED;
 *
 * `host` lets the plugin read exposure/gain and request new values; the
 * application decides whether such requests are honoured
 * (u3v_pipeline_allow_controls). This sample accepts every camera. */
U3V_PLUGIN_EXPORT u3v_status_t u3v_plugin_attach(u3v_plugin_ctx_t *ctx,
                                                 const u3v_plugin_camera_t *camera,
                                                 const u3v_plugin_host_t *host)
{
    (void)host;
    if (!ctx) return U3V_ERR_INVALID_PARAM;
    ctx->has_camera = (camera != NULL);
    return U3V_OK;
}
