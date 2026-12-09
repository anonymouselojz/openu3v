/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
/**
 * u3v_plugin_loader.h - Internal: dynamic library loading & symbol resolution
 *
 * NOT part of the public SDK. Used only by u3v_pipeline.c.
 */
#ifndef U3V_PLUGIN_LOADER_H
#define U3V_PLUGIN_LOADER_H

#include "u3v/u3v_plugin.h"

typedef struct u3v_plugin_handle u3v_plugin_handle_t;

/* Resolved entry points of a loaded plugin binary. */
typedef struct {
    u3v_plugin_describe_fn        describe;
    u3v_plugin_create_fn          create;
    u3v_plugin_destroy_fn         destroy;
    u3v_plugin_process_fn         process;
    u3v_plugin_param_count_fn     param_count;
    u3v_plugin_param_get_fn       param_get;
    u3v_plugin_param_set_fn       param_set;
    u3v_plugin_param_get_value_fn param_get_value;
    u3v_plugin_attach_fn          attach;   /* optional: NULL if not exported */
} u3v_plugin_vtable_t;

/* Load `path`, resolve all entry points, and verify ABI version.
 * On success `*handle_out` owns the OS-level library handle; free with
 * u3v_plugin_handle_close(). On failure the returned status is
 * U3V_ERR_USB_IO for load failure, U3V_ERR_PROTOCOL for missing symbols,
 * or U3V_ERR_INVALID_PARAM for ABI mismatch. */
u3v_status_t u3v_plugin_handle_open(const char *path,
                                     u3v_plugin_handle_t **handle_out,
                                     u3v_plugin_vtable_t *vt_out,
                                     const u3v_plugin_info_t **info_out);

void u3v_plugin_handle_close(u3v_plugin_handle_t *handle);

#endif /* U3V_PLUGIN_LOADER_H */
