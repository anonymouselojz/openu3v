/**
 * u3v_pipeline.c - ISP plugin pipeline implementation
 *
 * Design:
 *   - Fixed-cap array of loaded plugins (16 slots), sorted ascending by
 *     order_hint on every load. 16 is far above the practical fleet a real
 *     camera pipeline needs.
 *   - Two internal scratch buffers ping-ponged between stages, so N plugins
 *     require memory for 2 frames (not N+1). Buffers are grown on demand.
 *   - Zero plugins loaded (or all disabled) -> shallow alias of `in`, no copy.
 *   - Not thread-safe by design: single stream thread owns the pipeline.
 */
#include "u3v/u3v_pipeline.h"
#include "u3v_plugin_loader.h"
#include <stdio.h>   /* snprintf — required by macOS strict C11 -std=gnu11 */
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
    #define WIN32_LEAN_AND_MEAN
    #include <windows.h>
#else
    #include <dirent.h>
#endif

#define U3V_PIPELINE_MAX_PLUGINS 16

typedef struct {
    u3v_plugin_handle_t     *lib;
    u3v_plugin_vtable_t      vt;
    const u3v_plugin_info_t *info;
    u3v_plugin_ctx_t        *ctx;
    int                      enabled;
} plugin_slot_t;

struct u3v_pipeline {
    plugin_slot_t slots[U3V_PIPELINE_MAX_PLUGINS];
    uint32_t      count;

    /* Two scratch buffers used as ping-pong between stages. */
    u3v_buffer_t  scratch[2];
    uint32_t      scratch_alloc[2];  /* current allocation size, tracked separately from
                                        u3v_buffer_t.size which we reset per frame */
};

/* --- Scratch buffer management --- */

static u3v_status_t ensure_scratch(u3v_pipeline_t *pipe, int idx, uint32_t need) {
    if (pipe->scratch_alloc[idx] >= need) return U3V_OK;
    uint8_t *p = (uint8_t*)realloc(pipe->scratch[idx].data, need);
    if (!p) return U3V_ERR_NO_MEMORY;
    pipe->scratch[idx].data = p;
    pipe->scratch[idx].size = need;
    pipe->scratch_alloc[idx] = need;
    return U3V_OK;
}

/* --- Insertion-sort by order_hint after every load. Stable within equal keys. --- */
static void sort_slots(u3v_pipeline_t *pipe) {
    for (uint32_t i = 1; i < pipe->count; ++i) {
        plugin_slot_t cur = pipe->slots[i];
        uint32_t j = i;
        while (j > 0 && pipe->slots[j - 1].info->order_hint > cur.info->order_hint) {
            pipe->slots[j] = pipe->slots[j - 1];
            --j;
        }
        pipe->slots[j] = cur;
    }
}

/* --- Public API --- */

u3v_status_t u3v_pipeline_create(u3v_pipeline_t **out) {
    if (!out) return U3V_ERR_INVALID_PARAM;
    u3v_pipeline_t *p = (u3v_pipeline_t*)calloc(1, sizeof(*p));
    if (!p) return U3V_ERR_NO_MEMORY;
    *out = p;
    return U3V_OK;
}

void u3v_pipeline_destroy(u3v_pipeline_t *p) {
    if (!p) return;
    for (uint32_t i = 0; i < p->count; ++i) {
        plugin_slot_t *s = &p->slots[i];
        if (s->ctx && s->vt.destroy) s->vt.destroy(s->ctx);
        if (s->lib) u3v_plugin_handle_close(s->lib);
    }
    free(p->scratch[0].data);
    free(p->scratch[1].data);
    free(p);
}

u3v_status_t u3v_pipeline_load(u3v_pipeline_t *p, const char *path) {
    if (!p || !path) return U3V_ERR_INVALID_PARAM;
    if (p->count >= U3V_PIPELINE_MAX_PLUGINS) return U3V_ERR_BUSY;

    u3v_plugin_handle_t     *lib  = NULL;
    u3v_plugin_vtable_t      vt   = {0};
    const u3v_plugin_info_t *info = NULL;

    u3v_status_t st = u3v_plugin_handle_open(path, &lib, &vt, &info);
    if (st != U3V_OK) return st;

    u3v_plugin_ctx_t *ctx = vt.create();
    if (!ctx) {
        u3v_plugin_handle_close(lib);
        return U3V_ERR_NO_MEMORY;
    }

    plugin_slot_t *slot = &p->slots[p->count++];
    slot->lib     = lib;
    slot->vt      = vt;
    slot->info    = info;
    slot->ctx     = ctx;
    slot->enabled = 1;

    sort_slots(p);
    return U3V_OK;
}

/* Non-recursive directory scan. Extensions considered: .dll (Win), .so (POSIX). */
u3v_status_t u3v_pipeline_load_dir(u3v_pipeline_t *p, const char *dir) {
    if (!p || !dir) return U3V_ERR_INVALID_PARAM;

#ifdef _WIN32
    char pattern[1024];
    snprintf(pattern, sizeof(pattern), "%s\\*.dll", dir);
    WIN32_FIND_DATAA fd;
    HANDLE hFind = FindFirstFileA(pattern, &fd);
    if (hFind == INVALID_HANDLE_VALUE) return U3V_OK;  /* empty dir is not an error */
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        char full[1024];
        snprintf(full, sizeof(full), "%s\\%s", dir, fd.cFileName);
        u3v_pipeline_load(p, full);  /* ignore failures — non-plugin .dll is OK */
    } while (FindNextFileA(hFind, &fd));
    FindClose(hFind);
#else
    DIR *d = opendir(dir);
    if (!d) return U3V_OK;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        const char *name = ent->d_name;
        size_t n = strlen(name);
        int is_lib = (n > 3 && strcmp(name + n - 3, ".so") == 0) ||
                     (n > 6 && strcmp(name + n - 6, ".dylib") == 0);
        if (!is_lib) continue;
        char full[1024];
        snprintf(full, sizeof(full), "%s/%s", dir, name);
        u3v_pipeline_load(p, full);
    }
    closedir(d);
#endif
    return U3V_OK;
}

uint32_t u3v_pipeline_plugin_count(const u3v_pipeline_t *p) {
    return p ? p->count : 0;
}

const u3v_plugin_info_t* u3v_pipeline_plugin_info(const u3v_pipeline_t *p, uint32_t i) {
    if (!p || i >= p->count) return NULL;
    return p->slots[i].info;
}

u3v_plugin_ctx_t* u3v_pipeline_plugin_ctx(const u3v_pipeline_t *p, uint32_t i) {
    if (!p || i >= p->count) return NULL;
    return p->slots[i].ctx;
}

uint32_t u3v_pipeline_plugin_param_count(const u3v_pipeline_t *p, uint32_t i) {
    if (!p || i >= p->count) return 0;
    const plugin_slot_t *s = &p->slots[i];
    if (!s->vt.param_count || !s->ctx) return 0;
    return s->vt.param_count(s->ctx);
}

const u3v_param_t* u3v_pipeline_plugin_param_get(const u3v_pipeline_t *p,
                                                  uint32_t i, uint32_t pi)
{
    if (!p || i >= p->count) return NULL;
    const plugin_slot_t *s = &p->slots[i];
    if (!s->vt.param_get || !s->ctx) return NULL;
    return s->vt.param_get(s->ctx, pi);
}

u3v_status_t u3v_pipeline_plugin_param_set(u3v_pipeline_t *p, uint32_t i,
                                            const char *name, const void *value)
{
    if (!p || i >= p->count) return U3V_ERR_INVALID_PARAM;
    const plugin_slot_t *s = &p->slots[i];
    if (!s->vt.param_set || !s->ctx) return U3V_ERR_INVALID_PARAM;
    return s->vt.param_set(s->ctx, name, value);
}

u3v_status_t u3v_pipeline_plugin_param_get_value(u3v_pipeline_t *p, uint32_t i,
                                                  const char *name, void *out)
{
    if (!p || i >= p->count) return U3V_ERR_INVALID_PARAM;
    const plugin_slot_t *s = &p->slots[i];
    if (!s->vt.param_get_value || !s->ctx) return U3V_ERR_INVALID_PARAM;
    return s->vt.param_get_value(s->ctx, name, out);
}

u3v_status_t u3v_pipeline_set_enabled(u3v_pipeline_t *p, uint32_t i, int enabled) {
    if (!p || i >= p->count) return U3V_ERR_INVALID_PARAM;
    p->slots[i].enabled = enabled ? 1 : 0;
    return U3V_OK;
}

int u3v_pipeline_is_enabled(const u3v_pipeline_t *p, uint32_t i) {
    if (!p || i >= p->count) return 0;
    return p->slots[i].enabled;
}

/* Count enabled plugins. */
static uint32_t enabled_count(const u3v_pipeline_t *p) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < p->count; ++i) if (p->slots[i].enabled) ++n;
    return n;
}

/* Check PFNC compatibility between producer's output and consumer's expected input.
 * U3V_PFNC_ANY on either side is a wildcard.
 * U3V_PFNC_BAYER_ANY on accepts side matches the 8-bit Bayer PFNCs listed
 * here. Adding a new Bayer PFNC to this whitelist is opt-in: unlisted
 * formats bypass BAYER_ANY plugins rather than reach a plugin that can't
 * demosaic them. */
static int pfnc_is_bayer(uint32_t pfnc) {
    switch (pfnc) {
    case PFNC_BAYERGR8: case PFNC_BAYERRG8:
    case PFNC_BAYERGB8: case PFNC_BAYERBG8:
        return 1;
    default:
        return 0;
    }
}

static int pfnc_compatible(uint32_t produces, uint32_t accepts) {
    if (produces == U3V_PFNC_ANY || accepts == U3V_PFNC_ANY) return 1;
    if (accepts == U3V_PFNC_BAYER_ANY) return pfnc_is_bayer(produces);
    return produces == accepts;
}

u3v_status_t u3v_pipeline_process(u3v_pipeline_t *p,
                                    const u3v_buffer_t *in,
                                    u3v_buffer_t *out)
{
    if (!p || !in || !out) return U3V_ERR_INVALID_PARAM;

    /* Zero-plugin fast path: shallow alias. Caller MUST NOT free out->data. */
    if (enabled_count(p) == 0) {
        *out = *in;
        return U3V_OK;
    }

    /* Ping-pong between the two scratch buffers. We start with the raw input
     * as the producer (stage_in), and pick scratch[0] as the first sink. */
    const u3v_buffer_t *stage_in  = in;
    int sink_idx = 0;
    uint32_t current_pfnc = in->pixel_format;

    for (uint32_t i = 0; i < p->count; ++i) {
        plugin_slot_t *s = &p->slots[i];
        if (!s->enabled) continue;

        if (!pfnc_compatible(current_pfnc, s->info->accepts_pfnc)) {
            /* Plugin refuses this format; skip it rather than abort so a
             * mono capture can still traverse a color-only chain. */
            continue;
        }

        /* Size the sink for worst case: same pixel count as producer.
         * Bit-depth-changing stages must reallocate internally if needed;
         * but a demosaic that goes Bayer8 (1 byte/px) -> RGB8 (3 bytes/px)
         * needs 3x. Use in->width*in->height*4 as a safe upper bound for
         * anything up to 32bpp. */
        uint32_t need = in->width * in->height * 4;
        if (need < in->received_size) need = in->received_size;
        u3v_status_t st = ensure_scratch(p, sink_idx, need);
        if (st != U3V_OK) return st;

        /* Prepare sink metadata (plugin will overwrite width/height/pixel_format
         * if it changes them; propagate timestamps/block_id unchanged). */
        u3v_buffer_t *sink = &p->scratch[sink_idx];
        uint8_t *saved_data = sink->data;
        uint32_t saved_size = p->scratch_alloc[sink_idx];
        *sink = *stage_in;
        sink->data = saved_data;
        sink->size = saved_size;
        sink->received_size = 0;

        st = s->vt.process(s->ctx, stage_in, sink);
        if (st != U3V_OK) return st;

        current_pfnc = sink->pixel_format;
        stage_in = sink;
        sink_idx ^= 1;
    }

    *out = *stage_in;
    return U3V_OK;
}
