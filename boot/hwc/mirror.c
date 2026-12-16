/*
 * mirror.c — tiny "first pixels" presenter for the ebba mainline-6.12 port
 *            (OnePlus Nord CE 5G / SM7225, AMS643YE01 1080x2400 DSI panel).
 *
 * No libdrm, no HWC, no GPU: raw DRM ioctls on /dev/dri/card1 (msm DPU) or
 * plain fbdev writes on the msm fbdev node (/dev/graphics/fb0, CONFIG_DRM_FBDEV_EMULATION).
 *
 * Commands:
 *   mirror info
 *   mirror bars  [--fbdev] [--secs N] [--fps N]
 *   mirror feed  --source screencap|file|stdin [--file PATH] [--fbdev]
 *                [--secs N] [--fps N] [--timeout-ms N] [--screencap PATH]
 *   mirror selftest
 *
 * Common options:
 *   --card PATH        DRM card node (default /dev/dri/card1)
 *   --fb PATH          fbdev node (default: autodetect msm fb via /sys/class/graphics)
 *   --connector ID     DRM connector id (default: first DSI connector with modes)
 *   --mode WxH         pick a mode (default: preferred mode, 1080x2400)
 *
 * Build: see build.sh (NDK clang, aarch64-linux-android29, -pie).
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "drm_uapi.h"

/* ABI guards: must match Linux 6.12 uapi/drm layouts on aarch64 */
_Static_assert(sizeof(struct drm_mode_card_res) == 64, "card_res");
_Static_assert(sizeof(struct drm_mode_get_connector) == 80, "connector");
_Static_assert(sizeof(struct drm_mode_get_encoder) == 20, "encoder");
_Static_assert(sizeof(struct drm_mode_modeinfo) == 68, "modeinfo");
_Static_assert(sizeof(struct drm_mode_crtc) == 104, "crtc");
_Static_assert(sizeof(struct drm_mode_fb_cmd2) == 104, "fb_cmd2");
_Static_assert(sizeof(struct drm_mode_fb_dirty_cmd) == 24, "dirty");
_Static_assert(sizeof(struct drm_mode_create_dumb) == 32, "create_dumb");
_Static_assert(sizeof(struct drm_mode_map_dumb) == 16, "map_dumb");
_Static_assert(sizeof(struct drm_mode_atomic) == 56, "atomic");

static const char *g_card = "/dev/dri/card1";
static const char *g_fb = NULL;
static int g_connector = -1;
static int g_verbose = 0;
static int g_letterbox = 0; /* 0: stretch captured frame to display, 1: keep aspect + black bars */

static double now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}
static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
static void msleep(int ms) {
    if (ms > 0) usleep((useconds_t)ms * 1000);
}

/* ------------------------------------------------------------------ */
/* generic helpers                                                     */
/* ------------------------------------------------------------------ */

static int read_text_file(const char *path, char *buf, size_t n) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t r = read(fd, buf, n - 1);
    close(fd);
    if (r < 0) return -1;
    buf[r] = 0;
    while (r > 0 && (buf[r - 1] == '\n' || buf[r - 1] == '\r')) buf[--r] = 0;
    return 0;
}

static const char *conn_type_name(uint32_t t) {
    switch (t) {
    case DRM_MODE_CONNECTOR_DSI: return "DSI";
    case DRM_MODE_CONNECTOR_VIRTUAL: return "VIRTUAL";
    case DRM_MODE_CONNECTOR_DPI: return "DPI";
    case DRM_MODE_CONNECTOR_DisplayPort: return "DP";
    case DRM_MODE_CONNECTOR_eDP: return "eDP";
    case DRM_MODE_CONNECTOR_HDMIA: return "HDMIA";
    case DRM_MODE_CONNECTOR_LVDS: return "LVDS";
    case DRM_MODE_CONNECTOR_WRITEBACK: return "WRITEBACK";
    default: return "?";
    }
}

static void mode_str(const struct drm_mode_modeinfo *m, char *out, size_t n) {
    snprintf(out, n, "%s %ux%u@%u clock=%u htotal=%u vtotal=%u flags=0x%x type=0x%x",
             m->name, m->hdisplay, m->vdisplay, m->vrefresh, m->clock, m->htotal, m->vtotal,
             m->flags, m->type);
}

/* ------------------------------------------------------------------ */
/* DRM raw ioctl layer                                                 */
/* ------------------------------------------------------------------ */

struct drm_disp {
    int fd;
    int have_master;
    uint32_t conn_id;
    uint32_t crtc_id;
    uint32_t fb_id;
    uint32_t handle;
    uint32_t w, h, pitch;
    uint64_t size;
    uint8_t *map;
    struct drm_mode_modeinfo mode;
};

static void drm_version_print(int fd) {
    char name[128] = {0}, date[128] = {0}, desc[256] = {0};
    struct drm_version v;
    memset(&v, 0, sizeof(v));
    v.name = name; v.name_len = sizeof(name) - 1;
    v.date = date; v.date_len = sizeof(date) - 1;
    v.desc = desc; v.desc_len = sizeof(desc) - 1;
    if (ioctl(fd, DRM_IOCTL_VERSION, &v) == 0) {
        printf("[drm] version: %d.%d.%d name='%s' date='%s' desc='%s'\n",
               v.version_major, v.version_minor, v.version_patchlevel, name, date, desc);
    } else {
        printf("[drm] VERSION ioctl failed: %s\n", strerror(errno));
    }
}

static long drm_get_cap(int fd, uint64_t cap) {
    struct drm_get_cap c;
    memset(&c, 0, sizeof(c));
    c.capability = cap;
    if (ioctl(fd, DRM_IOCTL_GET_CAP, &c) < 0) return -1;
    return (long)c.value;
}

/* fetch resources; caller frees *crtcs/conns/encs/fbs */
static int drm_get_resources(int fd, struct drm_mode_card_res *res,
                             uint32_t **crtcs, uint32_t **conns,
                             uint32_t **encs, uint32_t **fbs) {
    memset(res, 0, sizeof(*res));
    if (ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, res) < 0) return -1;
    *crtcs = calloc(res->count_crtcs ? res->count_crtcs : 1, sizeof(uint32_t));
    *conns = calloc(res->count_connectors ? res->count_connectors : 1, sizeof(uint32_t));
    *encs = calloc(res->count_encoders ? res->count_encoders : 1, sizeof(uint32_t));
    *fbs = calloc(res->count_fbs ? res->count_fbs : 1, sizeof(uint32_t));
    if (!*crtcs || !*conns || !*encs || !*fbs) return -1;
    res->crtc_id_ptr = (uint64_t)(uintptr_t)*crtcs;
    res->connector_id_ptr = (uint64_t)(uintptr_t)*conns;
    res->encoder_id_ptr = (uint64_t)(uintptr_t)*encs;
    res->fb_id_ptr = (uint64_t)(uintptr_t)*fbs;
    if (ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, res) < 0) return -1;
    return 0;
}

/* two-call GETCONNECTOR; *modes gets count_modes entries, *encs count_encoders */
static int drm_get_connector(int fd, uint32_t id, struct drm_mode_get_connector *c,
                             struct drm_mode_modeinfo **modes, uint32_t **encs) {
    memset(c, 0, sizeof(*c));
    c->connector_id = id;
    if (ioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, c) < 0) return -1;
    uint32_t nm = c->count_modes, ne = c->count_encoders, np = c->count_props;
    struct drm_mode_modeinfo *m = calloc(nm ? nm : 1, sizeof(*m));
    uint32_t *e = calloc(ne ? ne : 1, sizeof(*e));
    uint32_t *p = calloc(np ? np : 1, sizeof(*p));
    uint64_t *pv = calloc(np ? np : 1, sizeof(*pv));
    if (!m || !e || !p || !pv) { free(m); free(e); free(p); free(pv); return -1; }
    c->modes_ptr = (uint64_t)(uintptr_t)m;
    c->encoders_ptr = (uint64_t)(uintptr_t)e;
    c->props_ptr = (uint64_t)(uintptr_t)p;        /* v71 fix: kernel copies props via put_user -> needed to avoid EFAULT */
    c->prop_values_ptr = (uint64_t)(uintptr_t)pv;
    if (ioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, c) < 0) {
        free(m); free(e); free(p); free(pv);
        return -1;
    }
    free(p); free(pv);
    *modes = m;
    *encs = e;
    return 0;
}

static int drm_get_encoder(int fd, uint32_t id, struct drm_mode_get_encoder *e) {
    memset(e, 0, sizeof(*e));
    e->encoder_id = id;
    return ioctl(fd, DRM_IOCTL_MODE_GETENCODER, e);
}

static void drm_get_crtc_print(int fd, uint32_t id) {
    uint32_t *conns = calloc(32, sizeof(uint32_t));
    struct drm_mode_crtc c;
    memset(&c, 0, sizeof(c));
    c.crtc_id = id;
    c.set_connectors_ptr = (uint64_t)(uintptr_t)conns;
    c.count_connectors = 32;
    if (ioctl(fd, DRM_IOCTL_MODE_GETCRTC, &c) < 0) {
        printf("[drm]   crtc %u: GETCRTC failed: %s\n", id, strerror(errno));
        free(conns);
        return;
    }
    char ms[200] = "(no mode)";
    if (c.mode_valid) mode_str(&c.mode, ms, sizeof(ms));
    printf("[drm]   crtc %u: fb_id=%u mode_valid=%u %s connectors:", id, c.fb_id,
           c.mode_valid, ms);
    for (uint32_t i = 0; i < c.count_connectors && i < 32; i++) printf(" %u", conns[i]);
    printf("\n");
    free(conns);
}

static int drm_try_master(int fd, const char *card) {
    if (ioctl(fd, DRM_IOCTL_SET_MASTER, 0) == 0) {
        printf("[drm] DRM master acquired on %s\n", card);
        return 1;
    }
    printf("[drm] SET_MASTER failed on %s: %s (errno=%d)\n", card, strerror(errno), errno);
    return 0;
}

static int cmd_info(int argc, char **argv) {
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--card") && i + 1 < argc) g_card = argv[++i];
        else if (!strcmp(argv[i], "--fb") && i + 1 < argc) g_fb = argv[++i];
        else if (!strcmp(argv[i], "--verbose")) g_verbose = 1;
    }

    printf("== mirror info ==\n");
    printf("[sys] uid=%u euid=%u\n", (unsigned)getuid(), (unsigned)geteuid());
    printf("[sys] /dev/dri:\n");
    {
        DIR *d = opendir("/dev/dri");
        if (d) {
            struct dirent *e;
            while ((e = readdir(d))) {
                if (e->d_name[0] == '.') continue;
                printf("[sys]   %s\n", e->d_name);
            }
            closedir(d);
        } else printf("[sys]   (opendir /dev/dri: %s)\n", strerror(errno));
    }
    printf("[sys] /proc/fb:\n");
    {
        char buf[1024];
        if (read_text_file("/proc/fb", buf, sizeof(buf)) == 0) {
            char *save = NULL;
            for (char *l = strtok_r(buf, "\n", &save); l; l = strtok_r(NULL, "\n", &save))
                printf("[sys]   %s\n", l);
        } else printf("[sys]   (unreadable)\n");
    }

    int fd = open(g_card, O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        printf("[drm] open(%s) failed: %s\n", g_card, strerror(errno));
    } else {
        drm_version_print(fd);
        long dumb = drm_get_cap(fd, DRM_CAP_DUMB_BUFFER);
        long prime = drm_get_cap(fd, DRM_CAP_PRIME);
        long mod = drm_get_cap(fd, DRM_CAP_ADDFB2_MODIFIERS);
        printf("[drm] caps: DUMB_BUFFER=%ld PRIME=0x%lx(import=%ld export=%ld) ADDFB2_MODIFIERS=%ld\n",
               dumb, prime, prime & DRM_PRIME_CAP_IMPORT, prime & DRM_PRIME_CAP_EXPORT, mod);
        drm_try_master(fd, g_card); /* makes GETCONNECTOR probe modes */
        struct drm_mode_card_res res;
        uint32_t *crtcs = NULL, *conns = NULL, *encs = NULL, *fbs = NULL;
        if (drm_get_resources(fd, &res, &crtcs, &conns, &encs, &fbs) < 0) {
            printf("[drm] GETRESOURCES failed: %s\n", strerror(errno));
        } else {
            printf("[drm] resources: fbs=%u crtcs=%u connectors=%u encoders=%u max=%ux%u\n",
                   res.count_fbs, res.count_crtcs, res.count_connectors, res.count_encoders,
                   res.max_width, res.max_height);
            for (uint32_t i = 0; i < res.count_connectors; i++) {
                struct drm_mode_get_connector c;
                struct drm_mode_modeinfo *modes = NULL;
                uint32_t *e = NULL;
                if (drm_get_connector(fd, conns[i], &c, &modes, &e) < 0) {
                    printf("[drm] connector %u: GETCONNECTOR failed: %s\n", conns[i], strerror(errno));
                    continue;
                }
                printf("[drm] connector %u: type=%s(%u) type_id=%u status=%s(%u) encoder=%u mm=%ux%u modes=%u\n",
                       c.connector_id, conn_type_name(c.connector_type), c.connector_type,
                       c.connector_type_id, c.connection == 1 ? "connected" : "disconnected",
                       c.connection, c.encoder_id, c.mm_width, c.mm_height, c.count_modes);
                for (uint32_t k = 0; k < c.count_modes && k < 12; k++) {
                    char ms[200];
                    mode_str(&modes[k], ms, sizeof(ms));
                    printf("[drm]   mode[%u] %s%s\n", k, ms,
                           (modes[k].type & DRM_MODE_TYPE_PREFERRED) ? "  <PREFERRED>" : "");
                }
                if (c.encoder_id) {
                    struct drm_mode_get_encoder en;
                    if (drm_get_encoder(fd, c.encoder_id, &en) == 0)
                        printf("[drm]   encoder %u: type=%u crtc_id=%u possible_crtcs=0x%x\n",
                               en.encoder_id, en.encoder_type, en.crtc_id, en.possible_crtcs);
                }
                free(modes);
                free(e);
            }
            printf("[drm] crtcs:\n");
            for (uint32_t i = 0; i < res.count_crtcs; i++) drm_get_crtc_print(fd, crtcs[i]);
            printf("[drm] connectors: ");
            for (uint32_t i = 0; i < res.count_connectors; i++) printf("%u ", conns[i]);
            printf("\n[drm] crtcs: ");
            for (uint32_t i = 0; i < res.count_crtcs; i++) printf("%u ", crtcs[i]);
            printf("\n[drm] encoders: ");
            for (uint32_t i = 0; i < res.count_encoders; i++) printf("%u ", encs[i]);
            printf("\n");
        }
        free(crtcs); free(conns); free(encs); free(fbs);
        close(fd);
    }

    /* fbdev info */
    printf("[fb] fbdev scan:\n");
    for (int i = 0; i < 8; i++) {
        char p[128], name[256] = {0};
        snprintf(p, sizeof(p), "/sys/class/graphics/fb%d/name", i);
        if (read_text_file(p, name, sizeof(name)) != 0) continue;
        printf("[fb]   fb%d name='%s'", i, name);
        const char *cand[2];
        char c1[64], c2[64];
        snprintf(c1, sizeof(c1), "/dev/graphics/fb%d", i);
        snprintf(c2, sizeof(c2), "/dev/fb%d", i);
        cand[0] = c1; cand[1] = c2;
        int shown = 0;
        for (int k = 0; k < 2 && !shown; k++) {
            int f = open(cand[k], O_RDWR | O_CLOEXEC);
            if (f < 0) continue;
            struct fb_var_screeninfo var;
            struct fb_fix_screeninfo fix;
            memset(&var, 0, sizeof(var)); memset(&fix, 0, sizeof(fix));
            if (ioctl(f, FBIOGET_VSCREENINFO, &var) == 0 && ioctl(f, FBIOGET_FSCREENINFO, &fix) == 0) {
                printf(" node=%s %ux%u (virtual %ux%u) bpp=%u line=%u smem_len=%u\n",
                       cand[k], var.xres, var.yres, var.xres_virtual, var.yres_virtual,
                       var.bits_per_pixel, fix.line_length, (unsigned)fix.smem_len);
                printf("[fb]     red=%u/%u green=%u/%u blue=%u/%u transp=%u/%u yoffset=%u\n",
                       var.red.offset, var.red.length, var.green.offset, var.green.length,
                       var.blue.offset, var.blue.length, var.transp.offset, var.transp.length,
                       var.yoffset);
            } else {
                printf(" node=%s open OK but FBIOGET_* failed: %s\n", cand[k], strerror(errno));
            }
            close(f);
            shown = 1;
        }
        if (!shown) printf(" (no usable /dev/graphics/fb%d or /dev/fb%d)\n", i, i);
    }
    printf("[fb] backlight sysfs:\n");
    {
        DIR *d = opendir("/sys/class/backlight");
        if (d) {
            struct dirent *e;
            while ((e = readdir(d))) {
                if (e->d_name[0] == '.') continue;
                char p[256], b[64] = "?";
                snprintf(p, sizeof(p), "/sys/class/backlight/%s/brightness", e->d_name);
                read_text_file(p, b, sizeof(b));
                printf("[fb]   %s brightness=%s\n", e->d_name, b);
            }
            closedir(d);
        } else printf("[fb]   (none)\n");
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* DRM setup: connector -> crtc -> dumb fb -> SETCRTC                  */
/* ------------------------------------------------------------------ */

static int drm_setup(struct drm_disp *d, int *out_master) {
    memset(d, 0, sizeof(*d));
    d->fd = open(g_card, O_RDWR | O_CLOEXEC);
    if (d->fd < 0) {
        fprintf(stderr, "[drm] open(%s) failed: %s\n", g_card, strerror(errno));
        return -1;
    }
    d->have_master = drm_try_master(d->fd, g_card);
    if (out_master) *out_master = d->have_master;

    struct drm_mode_card_res res;
    uint32_t *crtcs = NULL, *conns = NULL, *encs = NULL, *fbs = NULL;
    if (drm_get_resources(d->fd, &res, &crtcs, &conns, &encs, &fbs) < 0) {
        fprintf(stderr, "[drm] GETRESOURCES failed: %s\n", strerror(errno));
        return -1;
    }
    printf("[drm] resources: crtcs=%u connectors=%u encoders=%u\n",
           res.count_crtcs, res.count_connectors, res.count_encoders);

    /* choose connector (unless --connector) */
    struct drm_mode_get_connector conn;
    struct drm_mode_modeinfo *modes = NULL;
    uint32_t *cencs = NULL;
    int chosen = 0;
    for (int pass = 0; pass < 2 && !chosen; pass++) {
        for (uint32_t i = 0; i < res.count_connectors && !chosen; i++) {
            uint32_t id = conns[i];
            if (g_connector >= 0 && (uint32_t)g_connector != id) continue;
            struct drm_mode_get_connector c;
            struct drm_mode_modeinfo *m = NULL;
            uint32_t *e = NULL;
            if (drm_get_connector(d->fd, id, &c, &m, &e) < 0) continue;
            if (g_connector >= 0 || (c.connector_type == DRM_MODE_CONNECTOR_DSI && c.count_modes > 0)) {
                /* pass 0: only connected DSI; pass 1: accept any DSI */
                if (pass == 0 && g_connector < 0 && c.connection != 1) {
                    free(m); free(e);
                    continue;
                }
                conn = c; modes = m; cencs = e; chosen = 1;
                break;
            }
            free(m); free(e);
        }
    }
    if (!chosen) {
        fprintf(stderr, "[drm] no usable connector found (want DSI with modes; check --connector)\n");
        return -1;
    }
    char ms[200];
    printf("[drm] using connector %u type=%s(%u) status=%u encoder=%u modes=%u\n",
           conn.connector_id, conn_type_name(conn.connector_type), conn.connector_type,
           conn.connection, conn.encoder_id, conn.count_modes);
    if (conn.count_modes == 0) {
        fprintf(stderr, "[drm] connector has no modes (need DRM master for probe)\n");
        return -1;
    }
    for (uint32_t i = 0; i < conn.count_modes; i++) {
        mode_str(&modes[i], ms, sizeof(ms));
        printf("[drm]   mode[%u] %s\n", i, ms);
    }

    /* pick mode: preferred, else first */
    int mi = 0;
    for (uint32_t i = 0; i < conn.count_modes; i++)
        if (modes[i].type & DRM_MODE_TYPE_PREFERRED) { mi = (int)i; break; }
    d->mode = modes[mi];
    d->conn_id = conn.connector_id;
    d->w = d->mode.hdisplay;
    d->h = d->mode.vdisplay;
    mode_str(&d->mode, ms, sizeof(ms));
    printf("[drm] selected mode[%d]: %s\n", mi, ms);

    /* connector -> encoder -> crtc */
    uint32_t possible = 0;
    d->crtc_id = 0;
    if (conn.encoder_id) {
        struct drm_mode_get_encoder en;
        if (drm_get_encoder(d->fd, conn.encoder_id, &en) == 0) {
            possible = en.possible_crtcs;
            if (en.crtc_id) d->crtc_id = en.crtc_id;
            printf("[drm] encoder %u: type=%u crtc_id=%u possible_crtcs=0x%x\n",
                   en.encoder_id, en.encoder_type, en.crtc_id, en.possible_crtcs);
        }
    }
    if (!possible) {
        for (uint32_t i = 0; i < res.count_encoders; i++) {
            struct drm_mode_get_encoder en;
            if (drm_get_encoder(d->fd, encs[i], &en) == 0 && en.possible_crtcs) {
                possible = en.possible_crtcs;
                break;
            }
        }
    }
    if (!d->crtc_id) {
        int idx = 0;
        for (int i = 0; i < 32; i++) if (possible & (1u << i)) { idx = i; break; }
        if ((uint32_t)idx >= res.count_crtcs) idx = 0;
        d->crtc_id = crtcs[idx];
    }
    printf("[drm] using crtc %u for connector %u\n", d->crtc_id, d->conn_id);

    /* dumb buffer */
    struct drm_mode_create_dumb cd;
    memset(&cd, 0, sizeof(cd));
    cd.width = d->w; cd.height = d->h; cd.bpp = 32;
    if (ioctl(d->fd, DRM_IOCTL_MODE_CREATE_DUMB, &cd) < 0) {
        fprintf(stderr, "[drm] CREATE_DUMB %ux%u failed: %s\n", d->w, d->h, strerror(errno));
        return -1;
    }
    d->handle = cd.handle; d->pitch = cd.pitch; d->size = cd.size;
    printf("[drm] dumb: handle=%u pitch=%u size=%llu\n", d->handle, d->pitch,
           (unsigned long long)d->size);

    struct drm_mode_map_dumb md;
    memset(&md, 0, sizeof(md));
    md.handle = d->handle;
    if (ioctl(d->fd, DRM_IOCTL_MODE_MAP_DUMB, &md) < 0) {
        fprintf(stderr, "[drm] MAP_DUMB failed: %s\n", strerror(errno));
        return -1;
    }
    d->map = mmap(NULL, d->size, PROT_READ | PROT_WRITE, MAP_SHARED, d->fd, (off_t)md.offset);
    if (d->map == MAP_FAILED) {
        fprintf(stderr, "[drm] mmap dumb failed: %s\n", strerror(errno));
        d->map = NULL;
        return -1;
    }

    /* addfb2 (XRGB8888) */
    struct drm_mode_fb_cmd2 f;
    memset(&f, 0, sizeof(f));
    f.width = d->w; f.height = d->h; f.pixel_format = DRM_FORMAT_XRGB8888;
    f.handles[0] = d->handle; f.pitches[0] = d->pitch;
    if (ioctl(d->fd, DRM_IOCTL_MODE_ADDFB2, &f) < 0) {
        fprintf(stderr, "[drm] ADDFB2 failed: %s (falling back to legacy ADDFB not implemented)\n",
                strerror(errno));
        return -1;
    }
    d->fb_id = f.fb_id;
    printf("[drm] fb_id=%u (XRGB8888)\n", d->fb_id);

    /* modeset via legacy SETCRTC (atomic drivers run this through the atomic helper) */
    uint32_t one_conn = d->conn_id;
    struct drm_mode_crtc c;
    memset(&c, 0, sizeof(c));
    c.set_connectors_ptr = (uint64_t)(uintptr_t)&one_conn;
    c.count_connectors = 1;
    c.crtc_id = d->crtc_id;
    c.fb_id = d->fb_id;
    c.mode_valid = 1;
    c.mode = d->mode;
    if (ioctl(d->fd, DRM_IOCTL_MODE_SETCRTC, &c) < 0) {
        fprintf(stderr, "[drm] SETCRTC failed: %s\n", strerror(errno));
        return -1;
    }
    printf("[drm] SETCRTC OK: crtc=%u fb=%u conn=%u %ux%u@%u\n", d->crtc_id, d->fb_id,
           d->conn_id, d->w, d->h, d->mode.vrefresh);
    if (g_verbose) drm_get_crtc_print(d->fd, d->crtc_id);

    free(modes); free(cencs);
    free(crtcs); free(conns); free(encs); free(fbs);
    return 0;
}

static int drm_dirtyfb(struct drm_disp *d) {
    struct drm_clip_rect clip;
    memset(&clip, 0, sizeof(clip));
    clip.x1 = 0; clip.y1 = 0; clip.x2 = (unsigned short)d->w; clip.y2 = (unsigned short)d->h;
    struct drm_mode_fb_dirty_cmd cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.fb_id = d->fb_id;
    cmd.num_clips = 1;
    cmd.clips_ptr = (uint64_t)(uintptr_t)&clip;
    return ioctl(d->fd, DRM_IOCTL_MODE_DIRTYFB, &cmd);
}

static void drm_teardown(struct drm_disp *d) {
    if (d->map) munmap(d->map, d->size);
    if (d->fd >= 0) close(d->fd);
    d->map = NULL; d->fd = -1;
}

/* ------------------------------------------------------------------ */
/* fbdev path                                                          */
/* ------------------------------------------------------------------ */

struct fbdev {
    int fd;
    int index;
    uint32_t w, h;
    uint32_t pitch;
    uint32_t bpp;
    int xrgb_layout; /* 1: word == 0x00RRGGBB, memory B,G,R,X */
    struct fb_var_screeninfo var;
    struct fb_fix_screeninfo fix;
};

static int fbdev_find(char *out, size_t n) {
    if (g_fb) { snprintf(out, n, "%s", g_fb); return 0; }
    for (int i = 0; i < 8; i++) {
        char p[128], name[256] = {0};
        snprintf(p, sizeof(p), "/sys/class/graphics/fb%d/name", i);
        if (read_text_file(p, name, sizeof(name)) != 0) continue;
        if (!strstr(name, "msm")) continue;
        snprintf(out, n, "/dev/graphics/fb%d", i);
        if (access(out, R_OK | W_OK) == 0) return 0;
        snprintf(out, n, "/dev/fb%d", i);
        if (access(out, R_OK | W_OK) == 0) return 0;
    }
    /* fall back to the conventional Android paths */
    if (access("/dev/graphics/fb0", R_OK | W_OK) == 0) { snprintf(out, n, "/dev/graphics/fb0"); return 0; }
    if (access("/dev/fb0", R_OK | W_OK) == 0) { snprintf(out, n, "/dev/fb0"); return 0; }
    return -1;
}

static int fbdev_setup(struct fbdev *f) {
    memset(f, 0, sizeof(*f));
    f->fd = -1;
    char node[128];
    if (fbdev_find(node, sizeof(node)) != 0) {
        fprintf(stderr, "[fb] no msm fbdev node found (/sys/class/graphics/fb*/name, "
                        "/dev/graphics/fb0, /dev/fb0); pass --fb PATH\n");
        return -1;
    }
    f->fd = open(node, O_RDWR | O_CLOEXEC);
    if (f->fd < 0) { fprintf(stderr, "[fb] open(%s) failed: %s\n", node, strerror(errno)); return -1; }
    memset(&f->var, 0, sizeof(f->var)); memset(&f->fix, 0, sizeof(f->fix));
    if (ioctl(f->fd, FBIOGET_VSCREENINFO, &f->var) < 0 || ioctl(f->fd, FBIOGET_FSCREENINFO, &f->fix) < 0) {
        fprintf(stderr, "[fb] FBIOGET_* on %s failed: %s\n", node, strerror(errno));
        return -1;
    }
    f->w = f->var.xres; f->h = f->var.yres; f->bpp = f->var.bits_per_pixel; f->pitch = f->fix.line_length;
    f->xrgb_layout = (f->bpp == 32 && f->var.red.offset == 16 && f->var.green.offset == 8 && f->var.blue.offset == 0);
    printf("[fb] %s: fix.id='%s' %ux%u (virtual %ux%u) bpp=%u line=%u smem_len=%u layout=%s\n",
           node, f->fix.id, f->w, f->h, f->var.xres_virtual, f->var.yres_virtual, f->bpp, f->pitch,
           (unsigned)f->fix.smem_len, f->xrgb_layout ? "XRGB8888 (BGRX bytes)" : "non-XRGB32");
    if (f->bpp != 32) { fprintf(stderr, "[fb] only 32bpp fbdev is supported (got %u)\n", f->bpp); return -1; }
    return 0;
}

/* src is w*h pixels, 0x00RRGGBB words */
static int fbdev_present(struct fbdev *f, const uint8_t *src) {
    size_t len = (size_t)f->pitch * f->h;
    off_t off = (off_t)f->var.yoffset * f->pitch;
    ssize_t n;
    /* src is w*h pixels, 0x00RRGGBB words, packed with stride w*4.
     * v72 fix: always build a pitch-strided buffer unless pitch == w*4;
     * previously pwrite(src, pitch*h) read past the compact src buffer
     * (copy_from_user EFAULT -> partial write 10367952/10444800). */
    if (f->xrgb_layout && f->pitch == f->w * 4) {
        n = pwrite(f->fd, src, len, off);
    } else {
        uint8_t *tmp = malloc(len);
        if (!tmp) return -1;
        memset(tmp, 0, len);
        for (uint32_t y = 0; y < f->h; y++) {
            const uint32_t *s = (const uint32_t *)(src + (size_t)y * f->w * 4);
            uint32_t *d = (uint32_t *)(tmp + (size_t)y * f->pitch);
            for (uint32_t x = 0; x < f->w; x++) {
                uint32_t p = s[x];
                if (f->xrgb_layout) {
                    d[x] = p;
                } else {
                    uint32_t r = (p >> 16) & 0xff, g = (p >> 8) & 0xff, b = p & 0xff;
                    d[x] = (r << f->var.red.offset) | (g << f->var.green.offset) | (b << f->var.blue.offset);
                }
            }
        }
        n = pwrite(f->fd, tmp, len, off);
        free(tmp);
    }
    if (n < 0) { fprintf(stderr, "[fb] write failed: %s\n", strerror(errno)); return -1; }
    if ((size_t)n != len) fprintf(stderr, "[fb] short write %zd/%zu\n", n, len);
    return 0;
}

/* ------------------------------------------------------------------ */
/* frame drawing                                                       */
/* ------------------------------------------------------------------ */

static void draw_bars(uint8_t *buf, uint32_t w, uint32_t h, uint32_t pitch, uint32_t frame) {
    static const uint32_t pal[8] = {
        0xffffff, 0xffff00, 0x00ffff, 0x00ff00, 0xff00ff, 0xff0000, 0x0000ff, 0x000000};
    for (uint32_t y = 0; y < h; y++) {
        uint32_t *row = (uint32_t *)(buf + (size_t)y * pitch);
        for (uint32_t x = 0; x < w; x++) {
            uint32_t bar = (x * 8) / w;
            uint32_t c = pal[bar & 7];
            if ((x + y / 48 + frame * 7) % 16 < 2) c ^= 0x404040; /* diagonal motion */
            row[x] = c;
        }
    }
    /* moving vertical cursor (shows frame updates) */
    uint32_t cx = (frame * 37) % (w > 16 ? w - 16 : 1);
    for (uint32_t y = 0; y < h; y++) {
        uint32_t *row = (uint32_t *)(buf + (size_t)y * pitch);
        for (uint32_t x = cx; x < cx + 16 && x < w; x++) row[x] = 0x000000;
    }
    /* progress bar at bottom: frame & 255 */
    uint32_t bw = (w * (frame & 255)) / 256;
    for (uint32_t y = h > 24 ? h - 24 : 0; y < h; y++) {
        uint32_t *row = (uint32_t *)(buf + (size_t)y * pitch);
        for (uint32_t x = 0; x < bw && x < w; x++) row[x] = 0xff8000;
        for (uint32_t x = bw; x < w; x++) row[x] = 0x101010;
    }
}

/* Scale a source frame (sw x sh words, 0x00RRGGBB) into the output buffer
 * (ow x oh words at byte stride outpitch).  SF's null-display composer reports
 * 1080x1920 while the real panel is 1080x2400, so capture frames must be
 * scaled/letterboxed to fill the panel. */
static void scale_to_out(uint8_t *out, uint32_t outpitch, uint32_t ow, uint32_t oh,
                         const uint32_t *src, uint32_t sw, uint32_t sh, int letterbox) {
    if (!sw || !sh || !ow || !oh) return;
    if (sw == ow && sh == oh && outpitch == ow * 4) {
        for (uint32_t y = 0; y < oh; y++)
            memcpy(out + (size_t)y * outpitch, src + (size_t)y * sw, (size_t)ow * 4);
        return;
    }
    if (!letterbox) {
        for (uint32_t y = 0; y < oh; y++) {
            const uint32_t *srow = src + (size_t)((uint64_t)y * sh / oh) * sw;
            uint32_t *drow = (uint32_t *)(out + (size_t)y * outpitch);
            for (uint32_t x = 0; x < ow; x++) drow[x] = srow[(uint64_t)x * sw / ow];
        }
        return;
    }
    memset(out, 0, (size_t)outpitch * oh);
    uint32_t dw = ow, dh = (uint32_t)((uint64_t)sh * ow / sw);
    if (dh > oh) { dh = oh; dw = (uint32_t)((uint64_t)sw * oh / sh); }
    if (!dw || !dh) return;
    uint32_t ox = (ow - dw) / 2, oy = (oh - dh) / 2;
    for (uint32_t y = 0; y < dh; y++) {
        const uint32_t *srow = src + (size_t)((uint64_t)y * sh / dh) * sw;
        uint32_t *drow = (uint32_t *)(out + (size_t)(y + oy) * outpitch) + ox;
        for (uint32_t x = 0; x < dw; x++) drow[x] = srow[(uint64_t)x * sw / dw];
    }
}

/* ------------------------------------------------------------------ */
/* screencap frame source                                              */
/* ------------------------------------------------------------------ */

/* android_pixel_format (system/graphics.h) */
#define PF_RGBA_8888 1
#define PF_RGBX_8888 2
#define PF_RGB_888 3
#define PF_RGB_565 4
#define PF_BGRA_8888 5

struct rawframe {
    uint32_t w, h, fmt, colorspace;
    size_t pxsize;
    uint8_t *px;
};

static size_t raw_bpp(uint32_t fmt) {
    switch (fmt) {
    case PF_RGBA_8888: case PF_RGBX_8888: case PF_BGRA_8888: return 4;
    case PF_RGB_888: return 3;
    case PF_RGB_565: return 2;
    default: return 0;
    }
}

static void raw_free(struct rawframe *r) { free(r->px); memset(r, 0, sizeof(*r)); }

static int raw_parse(struct rawframe *r, const uint8_t *data, size_t len) {
    memset(r, 0, sizeof(*r));
    if (len < 16) return -1;
    memcpy(&r->w, data, 4); memcpy(&r->h, data + 4, 4);
    memcpy(&r->fmt, data + 8, 4); memcpy(&r->colorspace, data + 12, 4);
    size_t bpp = raw_bpp(r->fmt);
    if (!r->w || !r->h || !bpp || r->w > 8192 || r->h > 8192) {
        fprintf(stderr, "[raw] bad header: %ux%u fmt=%u bpp=%zu\n", r->w, r->h, r->fmt, bpp);
        return -1;
    }
    r->pxsize = (size_t)r->w * r->h * bpp;
    if (len < 16 + r->pxsize) {
        fprintf(stderr, "[raw] short frame: have %zu want %zu\n", len, 16 + r->pxsize);
        r->pxsize = 0;
        return -1;
    }
    r->px = malloc(r->pxsize);
    if (!r->px) return -1;
    memcpy(r->px, data + 16, r->pxsize);
    return 0;
}

static size_t read_exact_deadline(int fd, void *buf, size_t n, int64_t deadline_ms) {
    uint8_t *p = (uint8_t *)buf;
    size_t got = 0;
    while (got < n) {
        int64_t left = deadline_ms - now_ms();
        if (left <= 0) break;
        struct pollfd pfd;
        pfd.fd = fd; pfd.events = POLLIN; pfd.revents = 0;
        int pr = poll(&pfd, 1, (int)(left > 1000 ? 1000 : left));
        if (pr < 0) { if (errno == EINTR) continue; break; }
        if (pr == 0) continue;
        ssize_t r = read(fd, p + got, n - got);
        if (r < 0) { if (errno == EINTR) continue; break; }
        if (r == 0) break;
        got += (size_t)r;
    }
    return got;
}

/* Run /system/bin/screencap once; returns 0 and fills *r on success. */
static int screencap_once(const char *path, int timeout_ms, struct rawframe *r) {
    int pfd[2];
    if (pipe(pfd) != 0) { fprintf(stderr, "[cap] pipe: %s\n", strerror(errno)); return -1; }
    pid_t pid = fork();
    if (pid < 0) { fprintf(stderr, "[cap] fork: %s\n", strerror(errno)); close(pfd[0]); close(pfd[1]); return -1; }
    if (pid == 0) {
        setpgid(0, 0);
        dup2(pfd[1], STDOUT_FILENO);
        close(pfd[0]); close(pfd[1]);
        int dn = open("/dev/null", O_WRONLY);
        if (dn >= 0) { dup2(dn, STDERR_FILENO); close(dn); }
        execl(path, "screencap", (char *)NULL);
        _exit(127);
    }
    close(pfd[1]);
    int64_t deadline = now_ms() + timeout_ms;
    uint8_t hdr[16];
    size_t got = read_exact_deadline(pfd[0], hdr, 16, deadline);
    if (got != 16) {
        fprintf(stderr, "[cap] screencap header: got %zu/16 bytes in %d ms -> timeout/fail\n", got, timeout_ms);
        kill(-pid, SIGKILL); kill(pid, SIGKILL);
        close(pfd[0]); waitpid(pid, NULL, 0);
        return -1;
    }
    uint32_t w, h, fmt, cs;
    memcpy(&w, hdr, 4); memcpy(&h, hdr + 4, 4); memcpy(&fmt, hdr + 8, 4); memcpy(&cs, hdr + 12, 4);
    size_t bpp = raw_bpp(fmt);
    if (!w || !h || !bpp || w > 8192 || h > 8192) {
        fprintf(stderr, "[cap] bad screencap header %ux%u fmt=%u cs=%u\n", w, h, fmt, cs);
        kill(-pid, SIGKILL); kill(pid, SIGKILL); close(pfd[0]); waitpid(pid, NULL, 0);
        return -1;
    }
    size_t pxsize = (size_t)w * h * bpp;
    uint8_t *px = malloc(pxsize);
    if (!px) { kill(-pid, SIGKILL); close(pfd[0]); waitpid(pid, NULL, 0); return -1; }
    got = read_exact_deadline(pfd[0], px, pxsize, deadline);
    close(pfd[0]);
    if (got != pxsize) {
        fprintf(stderr, "[cap] screencap pixels: got %zu/%zu bytes (w=%u h=%u fmt=%u) -> timeout\n",
                got, pxsize, w, h, fmt);
        free(px);
        kill(-pid, SIGKILL); kill(pid, SIGKILL); waitpid(pid, NULL, 0);
        return -1;
    }
    /* let it exit; SIGKILL if it does not */
    int st = 0; pid_t wp;
    for (int i = 0; i < 30; i++) {
        wp = waitpid(pid, &st, WNOHANG);
        if (wp == pid) break;
        msleep(50);
    }
    if (wp != pid) { kill(-pid, SIGKILL); kill(pid, SIGKILL); waitpid(pid, NULL, 0); }
    if (!WIFEXITED(st) || WEXITSTATUS(st) != 0)
        fprintf(stderr, "[cap] screencap status=0x%x (frame bytes are still usable)\n", st);
    memset(r, 0, sizeof(*r));
    r->w = w; r->h = h; r->fmt = fmt; r->colorspace = cs; r->pxsize = pxsize; r->px = px;
    return 0;
}

/* convert raw screencap pixels to 0x00RRGGBB words; returns malloc'd buffer */
static uint32_t *raw_to_xrgb(const struct rawframe *r) {
    size_t np = (size_t)r->w * r->h;
    uint32_t *out = malloc(np * 4);
    if (!out) return NULL;
    const uint8_t *s = r->px;
    if (r->fmt == PF_RGBA_8888 || r->fmt == PF_RGBX_8888) {
        /* bytes R,G,B,X -> value 0x00RRGGBB */
        for (size_t i = 0; i < np; i++, s += 4)
            out[i] = ((uint32_t)s[0] << 16) | ((uint32_t)s[1] << 8) | (uint32_t)s[2];
    } else if (r->fmt == PF_BGRA_8888) {
        /* bytes B,G,R,A == XRGB8888 memory order already */
        for (size_t i = 0; i < np; i++, s += 4) {
            uint32_t v; memcpy(&v, s, 4); out[i] = v & 0x00ffffffu;
        }
    } else if (r->fmt == PF_RGB_888) {
        for (size_t i = 0; i < np; i++, s += 3)
            out[i] = ((uint32_t)s[0] << 16) | ((uint32_t)s[1] << 8) | (uint32_t)s[2];
    } else {
        free(out); return NULL;
    }
    return out;
}

/* ------------------------------------------------------------------ */
/* commands                                                            */
/* ------------------------------------------------------------------ */

static int cmd_bars(int argc, char **argv) {
    int use_fbdev = 0, secs = 8, fps = 10;
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--fbdev")) use_fbdev = 1;
        else if (!strcmp(argv[i], "--secs") && i + 1 < argc) secs = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--fps") && i + 1 < argc) fps = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--card") && i + 1 < argc) g_card = argv[++i];
        else if (!strcmp(argv[i], "--fb") && i + 1 < argc) g_fb = argv[++i];
        else if (!strcmp(argv[i], "--connector") && i + 1 < argc) g_connector = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--verbose")) g_verbose = 1;
    }
    if (fps <= 0) fps = 10;
    if (secs <= 0) secs = 8;

    if (use_fbdev) {
        struct fbdev f;
        if (fbdev_setup(&f) != 0) return 1;
        uint32_t w = f.w, h = f.h;
        size_t len = (size_t)w * h * 4;
        uint8_t *buf = malloc(len);
        if (!buf) return 1;
        printf("[bars/fbdev] showing color bars %ux%u for %d s @ %d fps ...\n", w, h, secs, fps);
        fflush(stdout);
        double t0 = now_sec(); uint32_t frame = 0;
        while (now_sec() - t0 < secs) {
            double ft = now_sec();
            draw_bars(buf, w, h, w * 4, frame);
            if (fbdev_present(&f, buf) != 0) break;
            frame++;
            double dt = now_sec() - ft;
            if (dt < 1.0 / fps) msleep((int)((1.0 / fps - dt) * 1000));
        }
        printf("[bars/fbdev] done: %u frames\n", frame);
        close(f.fd); free(buf);
        return 0;
    }

    struct drm_disp d;
    int master = 0;
    if (drm_setup(&d, &master) != 0) return 1;
    uint32_t w = d.w, h = d.h, pitch = d.pitch;
    uint8_t *buf = malloc((size_t)w * h * 4);
    if (!buf) return 1;
    printf("[bars/drm] showing color bars %ux%u for %d s @ %d fps ...\n", w, h, secs, fps);
    fflush(stdout);
    double t0 = now_sec(); uint32_t frame = 0; int errs = 0;
    while (now_sec() - t0 < secs) {
        double ft = now_sec();
        draw_bars(buf, w, h, w * 4, frame);
        for (uint32_t y = 0; y < h; y++) memcpy(d.map + (size_t)y * pitch, buf + (size_t)y * w * 4, (size_t)w * 4);
        if (drm_dirtyfb(&d) != 0) {
            if (errs++ < 3) fprintf(stderr, "[bars/drm] DIRTYFB failed: %s\n", strerror(errno));
        }
        frame++;
        double dt = now_sec() - ft;
        if (dt < 1.0 / fps) msleep((int)((1.0 / fps - dt) * 1000));
    }
    printf("[bars/drm] done: %u frames, %d dirtyfb errors\n", frame, errs);
    drm_teardown(&d); free(buf);
    return 0;
}

static int cmd_feed(int argc, char **argv) {
    const char *source = "screencap";
    const char *file = NULL;
    const char *scpath = "/system/bin/screencap";
    int use_fbdev = 0, secs = 30, fps = 2, timeout_ms = 20000;
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--source") && i + 1 < argc) source = argv[++i];
        else if (!strcmp(argv[i], "--file") && i + 1 < argc) file = argv[++i];
        else if (!strcmp(argv[i], "--screencap") && i + 1 < argc) scpath = argv[++i];
        else if (!strcmp(argv[i], "--fbdev")) use_fbdev = 1;
        else if (!strcmp(argv[i], "--secs") && i + 1 < argc) secs = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--fps") && i + 1 < argc) fps = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--timeout-ms") && i + 1 < argc) timeout_ms = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--card") && i + 1 < argc) g_card = argv[++i];
        else if (!strcmp(argv[i], "--fb") && i + 1 < argc) g_fb = argv[++i];
        else if (!strcmp(argv[i], "--connector") && i + 1 < argc) g_connector = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--fit") && i + 1 < argc) g_letterbox = !strcmp(argv[++i], "letterbox");
        else if (!strcmp(argv[i], "--verbose")) g_verbose = 1;
    }
    if (fps <= 0) fps = 2;

    struct drm_disp d;
    struct fbdev f;
    memset(&d, 0, sizeof(d)); d.fd = -1; memset(&f, 0, sizeof(f)); f.fd = -1;
    uint32_t outw = 0, outh = 0, outpitch = 0;
    if (use_fbdev) {
        if (fbdev_setup(&f) != 0) return 1;
        outw = f.w; outh = f.h; outpitch = outw * 4;
    } else {
        int master = 0;
        if (drm_setup(&d, &master) != 0) return 1;
        outw = d.w; outh = d.h; outpitch = d.pitch;
    }
    uint8_t *out = malloc((size_t)outpitch * outh);
    if (!out) return 1;
    memset(out, 0, (size_t)outpitch * outh);

    uint32_t lastw = 0, lasth = 0;
    int errors = 0; uint32_t presented = 0;
    double t0 = now_sec();

    if (file) {
        int fd = open(file, O_RDONLY | O_CLOEXEC);
        if (fd < 0) { fprintf(stderr, "[feed] open(%s): %s\n", file, strerror(errno)); return 1; }
        struct stat st;
        fstat(fd, &st);
        uint8_t *data = malloc((size_t)st.st_size);
        ssize_t rd = 0, rr;
        while (rd < st.st_size && (rr = read(fd, data + rd, (size_t)(st.st_size - rd))) > 0) rd += rr;
        close(fd);
        struct rawframe r;
        if (rd < 16 || raw_parse(&r, data, (size_t)rd) != 0) { fprintf(stderr, "[feed] bad file %s\n", file); return 1; }
        printf("[feed] file %s: %ux%u fmt=%u cs=%u px=%zu\n", file, r.w, r.h, r.fmt, r.colorspace, r.pxsize);
        uint32_t *x = raw_to_xrgb(&r);
        if (!x) { fprintf(stderr, "[feed] unsupported pixel format %u\n", r.fmt); return 1; }
        if (r.w != outw || r.h != outh)
            printf("[feed] frame %ux%u -> display %ux%u (%s)\n", r.w, r.h, outw, outh,
                   g_letterbox ? "letterbox" : "stretch");
        lastw = r.w; lasth = r.h;
        scale_to_out(out, outpitch, outw, outh, x, r.w, r.h, g_letterbox);
        int err = 0;
        if (use_fbdev) err = fbdev_present(&f, out);
        else {
            for (uint32_t y = 0; y < d.h; y++) memcpy(d.map + (size_t)y * d.pitch, out + (size_t)y * outpitch, (size_t)outw * 4);
            err = drm_dirtyfb(&d);
        }
        printf("[feed] presented static file frame: %s\n", err == 0 ? "OK" : "FAILED");
        msleep(4000);
        free(x); raw_free(&r); free(data);
        goto done;
    }

    if (!strcmp(source, "stdin")) {
        /* stream: repeated [16-byte header][pixels] */
        for (;;) {
            uint8_t hdr[16];
            size_t g = 0;
            while (g < 16) { ssize_t n = read(STDIN_FILENO, hdr + g, 16 - g); if (n <= 0) break; g += (size_t)n; }
            if (g < 16) break;
            uint32_t w, h, fmt, cs;
            memcpy(&w, hdr, 4); memcpy(&h, hdr + 4, 4); memcpy(&fmt, hdr + 8, 4); memcpy(&cs, hdr + 12, 4);
            size_t bpp = raw_bpp(fmt); if (!bpp) break;
            size_t px = (size_t)w * h * bpp;
            uint8_t *data = malloc(16 + px);
            if (!data) break;
            memcpy(data, hdr, 16);
            size_t got = 0;
            while (got < px) { ssize_t n = read(STDIN_FILENO, data + 16 + got, px - got); if (n <= 0) break; got += (size_t)n; }
            if (got < px) { free(data); break; }
            struct rawframe r;
            if (raw_parse(&r, data, 16 + px) == 0) {
                uint32_t *x = raw_to_xrgb(&r);
                if (x) {
                    scale_to_out(out, outpitch, outw, outh, x, r.w, r.h, g_letterbox);
                    if (use_fbdev) fbdev_present(&f, out);
                    else {
                        for (uint32_t y = 0; y < d.h; y++) memcpy(d.map + (size_t)y * d.pitch, out + (size_t)y * outpitch, (size_t)outw * 4);
                        drm_dirtyfb(&d);
                    }
                    presented++;
                }
                free(x); raw_free(&r);
            }
            free(data);
        }
        printf("[feed] stdin: presented %u frames\n", presented);
        goto done;
    }

    /* default: periodically spawn screencap */
    printf("[feed] source=screencap path=%s timeout=%d ms fps<=%d secs=%d\n", scpath, timeout_ms, fps, secs);
    fflush(stdout);
    while (secs == 0 || now_sec() - t0 < secs) {
        double ft = now_sec();
        struct rawframe r;
        if (screencap_once(scpath, timeout_ms, &r) != 0) {
            errors++;
            fprintf(stderr, "[feed] capture failed (%d so far)\n", errors);
            if (errors >= 3) { fprintf(stderr, "[feed] giving up after 3 capture failures\n"); break; }
            msleep(500);
            continue;
        }
        if (r.w != lastw || r.h != lasth) {
            printf("[feed] screencap %ux%u fmt=%u cs=%u -> display %ux%u (%s)\n", r.w, r.h, r.fmt,
                   r.colorspace, outw, outh, (r.w == outw && r.h == outh) ? "1:1" :
                   (g_letterbox ? "letterbox" : "stretch"));
            lastw = r.w; lasth = r.h;
        }
        uint32_t *x = raw_to_xrgb(&r);
        if (!x) { fprintf(stderr, "[feed] unsupported screencap format %u\n", r.fmt); raw_free(&r); break; }
        scale_to_out(out, outpitch, outw, outh, x, r.w, r.h, g_letterbox);
        int err;
        if (use_fbdev) err = fbdev_present(&f, out);
        else {
            for (uint32_t y = 0; y < d.h; y++) memcpy(d.map + (size_t)y * d.pitch, out + (size_t)y * outpitch, (size_t)outw * 4);
            err = drm_dirtyfb(&d);
        }
        double dt = now_sec() - ft;
        if (!err) presented++;
        printf("[feed] frame %u: capture+present %.0f ms (%s)\n", presented, dt * 1000.0, err == 0 ? "ok" : "dirtyfb-fail");
        fflush(stdout);
        free(x); raw_free(&r);
        double wait = 1.0 / fps - (now_sec() - ft);
        if (wait > 0) msleep((int)(wait * 1000));
    }
    printf("[feed] done: presented=%u errors=%d elapsed=%.1fs\n", presented, errors, now_sec() - t0);

done:
    free(out);
    if (use_fbdev) { if (f.fd >= 0) close(f.fd); }
    else drm_teardown(&d);
    return presented > 0 ? 0 : 1;
}

static int cmd_selftest(void) {
    printf("[selftest] uid=%u sizeof: res=%zu connector=%zu encoder=%zu crtc=%zu mode=%zu\n",
           (unsigned)getuid(), sizeof(struct drm_mode_card_res), sizeof(struct drm_mode_get_connector),
           sizeof(struct drm_mode_get_encoder), sizeof(struct drm_mode_crtc), sizeof(struct drm_mode_modeinfo));
    printf("[selftest] fb_cmd2=%zu dirty=%zu create_dumb=%zu map_dumb=%zu atomic=%zu\n",
           sizeof(struct drm_mode_fb_cmd2), sizeof(struct drm_mode_fb_dirty_cmd),
           sizeof(struct drm_mode_create_dumb), sizeof(struct drm_mode_map_dumb),
           sizeof(struct drm_mode_atomic));
    printf("[selftest] ioctl DIRTYFB=0x%lx SETCRTC=0x%lx CREATE_DUMB=0x%lx ADDFB2=0x%lx\n",
           (unsigned long)DRM_IOCTL_MODE_DIRTYFB, (unsigned long)DRM_IOCTL_MODE_SETCRTC,
           (unsigned long)DRM_IOCTL_MODE_CREATE_DUMB, (unsigned long)DRM_IOCTL_MODE_ADDFB2);
    printf("[selftest] expected: res=64 connector=80 encoder=20 crtc=104 mode=68 cmd2=104 dirty=24 dumb=32 map=16 atomic=56\n");
    printf("[selftest] PF=%d %d %d %d %d raw_bpp(1)=%zu\n", PF_RGBA_8888, PF_RGBX_8888, PF_RGB_888, PF_RGB_565, PF_BGRA_8888, raw_bpp(1));
    return 0;
}

static void usage(void) {
    fprintf(stderr,
            "usage: mirror info [--card PATH] [--fb PATH]\n"
            "       mirror bars [--fbdev] [--secs N] [--fps N] [--connector ID]\n"
            "       mirror feed --source screencap|file|stdin [--file PATH] [--fbdev]\n"
            "                   [--secs N] [--fps N] [--timeout-ms N] [--screencap PATH]\n"
            "       mirror selftest\n");
}

int main(int argc, char **argv) {
    signal(SIGPIPE, SIG_IGN);
    if (argc < 2) { usage(); return 2; }
    const char *cmd = argv[1];
    if (!strcmp(cmd, "info")) return cmd_info(argc - 2, argv + 2);
    if (!strcmp(cmd, "bars")) return cmd_bars(argc - 2, argv + 2);
    if (!strcmp(cmd, "feed")) return cmd_feed(argc - 2, argv + 2);
    if (!strcmp(cmd, "selftest")) return cmd_selftest();
    usage();
    return 2;
}
