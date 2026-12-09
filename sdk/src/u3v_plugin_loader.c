/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
/**
 * u3v_plugin_loader.c - LoadLibrary / dlopen wrapper + symbol resolution
 */
#include "u3v_plugin_loader.h"
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
    #define WIN32_LEAN_AND_MEAN
    #include <windows.h>
    typedef HMODULE u3v_os_handle_t;
    #define U3V_DLOPEN(p)         LoadLibraryA(p)
    #define U3V_DLSYM(h, n)       ((void*)GetProcAddress((h), (n)))
    #define U3V_DLCLOSE(h)        FreeLibrary(h)
#else
    #include <dlfcn.h>
    typedef void* u3v_os_handle_t;
    #define U3V_DLOPEN(p)         dlopen((p), RTLD_NOW | RTLD_LOCAL)
    #define U3V_DLSYM(h, n)       dlsym((h), (n))
    #define U3V_DLCLOSE(h)        dlclose(h)
#endif

struct u3v_plugin_handle {
    u3v_os_handle_t os;
};

static void* resolve(u3v_os_handle_t h, const char *name) {
    return U3V_DLSYM(h, name);
}

u3v_status_t u3v_plugin_handle_open(const char *path,
                                     u3v_plugin_handle_t **handle_out,
                                     u3v_plugin_vtable_t *vt_out,
                                     const u3v_plugin_info_t **info_out)
{
    if (!path || !handle_out || !vt_out || !info_out) return U3V_ERR_INVALID_PARAM;

    u3v_os_handle_t os = U3V_DLOPEN(path);
    if (!os) return U3V_ERR_USB_IO;

    u3v_plugin_vtable_t vt;
    vt.describe        = (u3v_plugin_describe_fn)       resolve(os, "u3v_plugin_describe");
    vt.create          = (u3v_plugin_create_fn)         resolve(os, "u3v_plugin_create");
    vt.destroy         = (u3v_plugin_destroy_fn)        resolve(os, "u3v_plugin_destroy");
    vt.process         = (u3v_plugin_process_fn)        resolve(os, "u3v_plugin_process");
    vt.param_count     = (u3v_plugin_param_count_fn)    resolve(os, "u3v_plugin_param_count");
    vt.param_get       = (u3v_plugin_param_get_fn)      resolve(os, "u3v_plugin_param_get");
    vt.param_set       = (u3v_plugin_param_set_fn)      resolve(os, "u3v_plugin_param_set");
    vt.param_get_value = (u3v_plugin_param_get_value_fn)resolve(os, "u3v_plugin_param_get_value");
    vt.attach          = (u3v_plugin_attach_fn)         resolve(os, "u3v_plugin_attach");  /* optional */

    if (!vt.describe || !vt.create || !vt.destroy || !vt.process ||
        !vt.param_count || !vt.param_get ||
        !vt.param_set || !vt.param_get_value)
    {
        U3V_DLCLOSE(os);
        return U3V_ERR_PROTOCOL;
    }

    const u3v_plugin_info_t *info = vt.describe();
    if (!info || info->abi_version != U3V_PLUGIN_ABI_VERSION) {
        U3V_DLCLOSE(os);
        return U3V_ERR_INVALID_PARAM;
    }

    u3v_plugin_handle_t *h = (u3v_plugin_handle_t*)calloc(1, sizeof(*h));
    if (!h) { U3V_DLCLOSE(os); return U3V_ERR_NO_MEMORY; }
    h->os = os;

    *handle_out = h;
    *vt_out    = vt;
    *info_out  = info;
    return U3V_OK;
}

void u3v_plugin_handle_close(u3v_plugin_handle_t *handle) {
    if (!handle) return;
    if (handle->os) U3V_DLCLOSE(handle->os);
    free(handle);
}
