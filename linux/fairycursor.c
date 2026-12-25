// FairyCursor for Linux: the Triforce Project fairy as a desktop cursor companion.
// Runs on Hyprland/Omarchy (wlroots layer-shell, Wayland) and on X11 desktops
// (Linux Mint Cinnamon, XWayland, etc.). Same physics and look as the Windows build.
//
// Build: ./build.sh   (gcc, cairo, X11, Xfixes, Xext, wayland-client, wayland-scanner)

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <poll.h>

#include <cairo/cairo.h>

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/Xfixes.h>
#include <X11/extensions/shape.h>

#include <wayland-client.h>
#include "layer-shell-client-protocol.h"

// The layer-shell protocol's unused get_popup request references xdg_popup; satisfy the linker without xdg-shell.
const struct wl_interface xdg_popup_interface = { "xdg_popup", 1, 0, NULL, 0, NULL };

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

typedef struct { unsigned char r, g, b; } Color;
static const Color BLUE = { 150, 215, 255 };
static const Color GOLD = { 255, 212, 120 };

#define BACKEND_NONE 0
#define BACKEND_WAYLAND 1
#define BACKEND_X11 2

typedef struct {
    Color color;
    cairo_surface_t *glow, *aura1, *aura2, *core;
} Palette;

typedef struct {
    float x, y, dx, dy, size;
    double born, life;
    Color color;
} Spark;

typedef struct App {
    float scale;
    int W, H;
    Palette blue, gold;
    cairo_surface_t *canvas;
    unsigned char *pix;
    int stride;
    int backend;

    // simulation
    double tPrev, movedAt, sparkAt;
    float px, py, x, y, vx, vy;
    int cursorReady, mouseDown;
    int hotShape;
    float hotMix;
    int pointerMode;
    int topTick;
    Spark sparks[48];
    int nsparks;
    uint64_t rng;
    int want_quit;

    // X11
    Display *dpy;
    Window xwin, xroot;
    GC xgc;
    XImage *ximg;
    Visual *xvisual;
    int haveXfixes;
    int pollTick, lastVisible, lastHot;
    int xlastL, xlastT;

    // Wayland
    struct wl_display *wl_display;
    struct wl_compositor *wl_compositor;
    struct wl_shm *wl_shm;
    struct zwlr_layer_shell_v1 *wl_layer_shell;
    struct wl_surface *wl_surface;
    struct zwlr_layer_surface_v1 *wl_ls;
    struct wl_buffer *wl_buf[2];
    void *wl_data[2];
    int wl_busy[2];
    struct wl_region *wl_empty;
    int wl_configured;
    float lastPx, lastPy;
    size_t wl_shm_size;
} App;

static App *g_app;

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static float rnd01(App *a)
{
    if (a->rng == 0) a->rng = 0x9e3779b97f4a7c15ULL;
    a->rng ^= a->rng << 13; a->rng ^= a->rng >> 7; a->rng ^= a->rng << 17;
    return (float)((a->rng >> 11) & ((1u << 24) - 1)) / (float)(1u << 24);
}

static float tri(double u)
{
    double f = u - floor(u);
    if (((long)floor(u)) % 2 != 0) f = 1.0 - f;
    return (float)f;
}
static float ease_inout(float p) { return p * p * (3.0f - 2.0f * p); }

// ---------- sprites (identical math to the Windows sprites) ----------

static uint32_t premul_u32(int a, int r, int g, int b)
{
    if (a < 0) a = 0;
    if (a > 255) a = 255;
    if (r < 0) r = 0;
    if (r > 255) r = 255;
    if (g < 0) g = 0;
    if (g > 255) g = 255;
    if (b < 0) b = 0;
    if (b > 255) b = 255;
    return ((uint32_t)a << 24) | ((uint32_t)(r * a / 255) << 16) |
           ((uint32_t)(g * a / 255) << 8) | (uint32_t)(b * a / 255);
}

static cairo_surface_t *sprite_new(int n, int *out_stride)
{
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, n, n);
    cairo_surface_flush(s);
    *out_stride = cairo_image_surface_get_stride(s);
    return s;
}

static cairo_surface_t *make_glow(Color c, float scale)
{
    int n = (int)lroundf(104.0f * scale); if (n < 8) n = 8;
    int stride; cairo_surface_t *s = sprite_new(n, &stride);
    unsigned char *data = cairo_image_surface_get_data(s);
    float half = n / 2.0f, reach = half * 1.41421356f;
    for (int yy = 0; yy < n; yy++) {
        uint32_t *row = (uint32_t *)(data + yy * stride);
        for (int xx = 0; xx < n; xx++) {
            float dx = xx + 0.5f - half, dy = yy + 0.5f - half;
            float r2 = dx * dx + dy * dy;
            float f = sqrtf(r2) / reach;
            float a;
            if (f < 0.42f) a = 0.44f + (0.13f - 0.44f) * (f / 0.42f);
            else if (f < 0.70f) a = 0.13f * (1.0f - (f - 0.42f) / 0.28f);
            else a = 0.0f;
            if (a < 0) a = 0;
            row[xx] = premul_u32((int)lroundf(a * 255.0f), c.r, c.g, c.b);
        }
    }
    cairo_surface_mark_dirty(s);
    return s;
}

static cairo_surface_t *make_aura(Color c, float solid, float blur, float strength, float scale)
{
    float lo = solid - blur * 0.5f, hi = solid + blur * 0.5f;
    int n = (int)ceilf(hi * 2.0f * scale); if (n < 4) n = 4;
    int stride; cairo_surface_t *s = sprite_new(n, &stride);
    unsigned char *data = cairo_image_surface_get_data(s);
    for (int yy = 0; yy < n; yy++) {
        uint32_t *row = (uint32_t *)(data + yy * stride);
        for (int xx = 0; xx < n; xx++) {
            float dx = xx + 0.5f - n / 2.0f, dy = yy + 0.5f - n / 2.0f;
            float r = sqrtf(dx * dx + dy * dy) / scale;
            float u = (hi - r) / (hi - lo);
            int a = 0;
            if (u > 0) {
                if (u > 1) u = 1;
                float t = u * u * (3.0f - 2.0f * u);
                a = (int)lroundf(strength * t * 255.0f);
            }
            row[xx] = premul_u32(a, c.r, c.g, c.b);
        }
    }
    cairo_surface_mark_dirty(s);
    return s;
}

static cairo_surface_t *make_core(Color c, float scale)
{
    int n = (int)lroundf(13.0f * scale); if (n < 4) n = 4;
    int stride; cairo_surface_t *s = sprite_new(n, &stride);
    unsigned char *data = cairo_image_surface_get_data(s);
    float half = n / 2.0f, reach = half * 1.41421356f;
    for (int yy = 0; yy < n; yy++) {
        uint32_t *row = (uint32_t *)(data + yy * stride);
        for (int xx = 0; xx < n; xx++) {
            float dx = xx + 0.5f - half, dy = yy + 0.5f - half;
            float r = sqrtf(dx * dx + dy * dy);
            float cover = half - r + 0.5f;
            if (cover < 0) cover = 0;
            if (cover > 1) cover = 1;
            float f = r / reach;
            int cr, cg, cb;
            if (f <= 0.42f) { cr = cg = cb = 255; }
            else if (f < 0.78f) {
                float q = (f - 0.42f) / 0.36f;
                cr = (int)lroundf(255.0f + (c.r - 255.0f) * q);
                cg = (int)lroundf(255.0f + (c.g - 255.0f) * q);
                cb = (int)lroundf(255.0f + (c.b - 255.0f) * q);
            } else { cr = c.r; cg = c.g; cb = c.b; }
            row[xx] = premul_u32((int)lroundf(cover * 255.0f), cr, cg, cb);
        }
    }
    cairo_surface_mark_dirty(s);
    return s;
}

static void build_palette(App *a, Color c, Palette *p)
{
    p->color = c;
    p->glow = make_glow(c, a->scale);
    p->aura1 = make_aura(c, 9.5f, 9.0f, 0.95f, a->scale);
    p->aura2 = make_aura(c, 15.5f, 24.0f, 0.50f, a->scale);
    p->core = make_core(c, a->scale);
}

static void free_palette(Palette *p)
{
    if (p->glow) cairo_surface_destroy(p->glow);
    if (p->aura1) cairo_surface_destroy(p->aura1);
    if (p->aura2) cairo_surface_destroy(p->aura2);
    if (p->core) cairo_surface_destroy(p->core);
    memset(p, 0, sizeof(*p));
}

// ---------- drawing ----------

static void draw_sprite(cairo_t *cr, cairo_surface_t *spr, double cx, double cy,
                        double w, double h, double opacity)
{
    if (!spr || opacity <= 0.0005) return;
    int n = cairo_image_surface_get_width(spr);
    int m = cairo_image_surface_get_height(spr);
    cairo_save(cr);
    cairo_translate(cr, cx - w / 2.0, cy - h / 2.0);
    cairo_scale(cr, w / (double)n, h / (double)m);
    cairo_set_source_surface(cr, spr, 0, 0);
    cairo_pattern_t *pat = cairo_get_source(cr);
    cairo_pattern_set_filter(pat, CAIRO_FILTER_BILINEAR);
    cairo_rectangle(cr, 0, 0, n, m);
    cairo_clip(cr);
    if (opacity >= 0.999) cairo_paint(cr);
    else cairo_paint_with_alpha(cr, opacity);
    cairo_restore(cr);
}

static void wing_path(cairo_t *cr, int upper)
{
    cairo_new_path(cr);
    if (upper) {
        cairo_move_to(cr, 2, -1);
        cairo_curve_to(cr, 8, -14, 22, -27, 36, -28);
        cairo_curve_to(cr, 37, -17, 24, -5, 2, -1);
    } else {
        cairo_move_to(cr, 2, 1);
        cairo_curve_to(cr, 9, 3, 20, 11, 25, 21);
        cairo_curve_to(cr, 15, 19, 6, 10, 2, 1);
    }
    cairo_close_path(cr);
}

static void draw_wing(cairo_t *cr, int upper, double sx, double rotDeg, int flip,
                      Color c, double opacity)
{
    cairo_save(cr);
    if (flip) cairo_scale(cr, -1, 1);
    cairo_rotate(cr, rotDeg * M_PI / 180.0);
    cairo_scale(cr, sx, 1.0);

    int widths[3] = { 12, 7, 4 };
    double alphas[3] = { 22.0 / 255.0, 46.0 / 255.0, 92.0 / 255.0 };
    for (int i = 0; i < 3; i++) {
        wing_path(cr, upper);
        cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        cairo_set_line_width(cr, widths[i]);
        cairo_set_source_rgba(cr, c.r / 255.0, c.g / 255.0, c.b / 255.0, alphas[i] * opacity);
        cairo_stroke(cr);
    }

    cairo_pattern_t *g = cairo_pattern_create_linear(0, 0, 36, 0);
    cairo_pattern_add_color_stop_rgba(g, 0.0, 1, 1, 1, 0.95 * opacity);
    cairo_pattern_add_color_stop_rgba(g, 0.5, c.r / 255.0, c.g / 255.0, c.b / 255.0, 0.6 * opacity);
    cairo_pattern_add_color_stop_rgba(g, 1.0, c.r / 255.0, c.g / 255.0, c.b / 255.0, 0.1 * opacity);
    wing_path(cr, upper);
    cairo_set_source(cr, g);
    cairo_fill(cr);
    cairo_pattern_destroy(g);
    cairo_restore(cr);
}

static void draw_fairy_body(cairo_t *cr, double t, Palette *pal, double alpha)
{
    Color c = pal->color;

    double breathe = ease_inout(tri(t / 2200.0));
    double glowScale = 1.0 + 0.15 * breathe;
    double glowOpacity = (1.0 - 0.24 * breathe) * alpha;
    draw_sprite(cr, pal->glow, 0, 0, 104.0 * glowScale, 104.0 * glowScale, glowOpacity);

    double pUp = ease_inout(tri(t / 140.0));
    double pLo = ease_inout(tri((t + 70.0) / 140.0));
    double sxUp = 1.0 - 0.64 * pUp, rotUp = -7.0 * pUp;
    double sxLo = 1.0 - 0.64 * pLo, rotLo = -7.0 * pLo;
    draw_wing(cr, 1, sxUp, rotUp, 0, c, alpha);
    draw_wing(cr, 0, sxLo, rotLo, 0, c, alpha);
    draw_wing(cr, 1, sxUp, rotUp, 1, c, alpha);
    draw_wing(cr, 0, sxLo, rotLo, 1, c, alpha);

    double gp = ease_inout(tri(t / 2200.0));
    double gscale = 0.5 + 0.5 * gp;
    double gop = (0.3 + 0.6 * gp) * alpha;
    cairo_pattern_t *g = cairo_pattern_create_linear(-25.0 * gscale, 0, 25.0 * gscale, 0);
    cairo_pattern_add_color_stop_rgba(g, 0.0, 1, 1, 1, 0);
    cairo_pattern_add_color_stop_rgba(g, 0.5, 1, 1, 1, (229.0 / 255.0) * gop);
    cairo_pattern_add_color_stop_rgba(g, 1.0, 1, 1, 1, 0);
    cairo_rectangle(cr, -25.0 * gscale, -0.75, 50.0 * gscale, 1.5);
    cairo_set_source(cr, g);
    cairo_fill(cr);
    cairo_pattern_destroy(g);

    draw_sprite(cr, pal->aura2, 0, 0, 55, 55, alpha);
    draw_sprite(cr, pal->aura1, 0, 0, 28, 28, alpha);
    draw_sprite(cr, pal->core, 0, 0, 13, 13, alpha);
}

static void draw_fairy(App *a, cairo_t *cr, double t, double cx, double cy)
{
    double tilt = (a->vx / a->scale) * 0.035;
    if (tilt < -24.0) tilt = -24.0;
    if (tilt > 24.0) tilt = 24.0;

    cairo_save(cr);
    cairo_translate(cr, cx, cy);
    cairo_rotate(cr, tilt * M_PI / 180.0);
    cairo_scale(cr, a->scale, a->scale);
    if (a->hotMix < 0.999f) draw_fairy_body(cr, t, &a->blue, 1.0 - a->hotMix);
    if (a->hotMix > 0.001f) draw_fairy_body(cr, t, &a->gold, a->hotMix);
    cairo_restore(cr);
}

static void draw_sparks(App *a, cairo_t *cr, double t, int left, int top)
{
    double mults[3] = { 9.0, 4.0, 1.5 };
    double alphas[3] = { 0.10, 0.22, 0.50 };
    for (int i = 0; i < a->nsparks; i++) {
        Spark *sp = &a->sparks[i];
        double p = (t - sp->born) / sp->life;
        if (p < 0) p = 0;
        if (p > 1) p = 1;
        double e = 1.0 - pow(1.0 - p, 2.2);
        double sx = sp->x - left + sp->dx * e;
        double sy = sp->y - top + sp->dy * e;
        double size = sp->size * (1.0 - 0.85 * e);
        double fade = 1.0 - e;
        double baseR = size / 2.0;
        Color c = sp->color;
        for (int k = 0; k < 3; k++) {
            double r = baseR + mults[k] * a->scale;
            cairo_set_source_rgba(cr, c.r / 255.0, c.g / 255.0, c.b / 255.0, alphas[k] * fade);
            cairo_arc(cr, sx, sy, r, 0, 2 * M_PI);
            cairo_fill(cr);
        }
        cairo_set_source_rgba(cr, c.r / 255.0, c.g / 255.0, c.b / 255.0, 0.95 * fade);
        cairo_arc(cr, sx, sy, baseR, 0, 2 * M_PI);
        cairo_fill(cr);
    }
}

static void spawn_spark(App *a, double t, float sx, float sy, int burst, Color color)
{
    if (a->nsparks >= 40) return;
    Spark *sp = &a->sparks[a->nsparks++];
    sp->color = color;
    sp->x = sx; sp->y = sy;
    sp->size = (2.0f + rnd01(a) * 3.0f) * a->scale;
    double angle = rnd01(a) * 2.0 * M_PI;
    float r = (burst ? 18.0f + rnd01(a) * 28.0f : 3.0f + rnd01(a) * 8.0f) * a->scale;
    sp->dx = (float)cos(angle) * r;
    sp->dy = (float)(sin(angle) * r + (burst ? 0.0 : (14.0 + rnd01(a) * 18.0) * a->scale));
    sp->life = (0.55 + rnd01(a) * 0.6) * 1000.0;
    sp->born = t;
}

// ---------- backends ----------

static int x11_init(App *a);
static void x11_shutdown(App *a);
static void x11_present(App *a, int left, int top);
static void x11_poll(App *a, float *px, float *py, int *visible, int *hot, int *down);

static int wl_init(App *a);
static void wl_shutdown(App *a);
static void wl_present(App *a, int left, int top);
static void wl_poll(App *a, float *px, float *py, int *visible, int *hot, int *down);

static void render(App *a, double t);

static void step(App *a)
{
    double t = now_ms();
    double dt = 0.016;
    if (a->tPrev > 0) dt = (t - a->tPrev) / 1000.0;
    if (dt > 0.034) dt = 0.034;
    if (dt <= 0) dt = 0.001;
    a->tPrev = t;

    float nx = a->px, ny = a->py;
    int visible = 1, hot = 0, down = 0;
    if (a->backend == BACKEND_X11) x11_poll(a, &nx, &ny, &visible, &hot, &down);
    else if (a->backend == BACKEND_WAYLAND) wl_poll(a, &nx, &ny, &visible, &hot, &down);

    if (!a->cursorReady) {
        a->cursorReady = 1;
        a->px = nx; a->py = ny;
        a->x = a->px - 90.0f * a->scale;
        a->y = a->py - 70.0f * a->scale;
        a->movedAt = t;
    }
    if (nx != a->px || ny != a->py) a->movedAt = t;
    a->px = nx; a->py = ny;

    a->hotShape = (a->backend == BACKEND_X11) ? hot : 0;
    a->pointerMode = !visible;

    int hotNow = a->hotShape;
    float hmTarget = hotNow ? 1.0f : 0.0f;
    float hmStep = (float)(dt / 0.28);
    if (a->hotMix < hmTarget) a->hotMix = fminf(hmTarget, a->hotMix + hmStep);
    else if (a->hotMix > hmTarget) a->hotMix = fmaxf(hmTarget, a->hotMix - hmStep);
    Color sparkColor = hotNow ? GOLD : BLUE;

    if (a->pointerMode) {
        a->x = a->px; a->y = a->py; a->vx = 0; a->vy = 0;
    } else {
        double aa = t * 0.0021;
        float gx, gy;
        if (t - a->movedAt > 900.0) {
            gx = a->px + (float)cos(aa) * 36.0f * a->scale;
            gy = a->py - 6.0f * a->scale + (float)sin(aa) * 22.0f * a->scale;
        } else {
            gx = a->px + (26.0f + (float)cos(aa * 1.3) * 5.0f) * a->scale;
            gy = a->py + (-28.0f + (float)sin(aa * 2.1) * 6.0f) * a->scale;
        }
        a->vx += ((gx - a->x) * 120.0f - a->vx * 15.0f) * (float)dt;
        a->vy += ((gy - a->y) * 120.0f - a->vy * 15.0f) * (float)dt;
        a->x += a->vx * (float)dt;
        a->y += a->vy * (float)dt;

        float speed = sqrtf(a->vx * a->vx + a->vy * a->vy);
        if (speed > 150.0f * a->scale && t - a->sparkAt > 42.0) {
            a->sparkAt = t;
            spawn_spark(a, t,
                a->x + (rnd01(a) - 0.5f) * 8.0f * a->scale,
                a->y + (rnd01(a) - 0.5f) * 8.0f * a->scale, 0, sparkColor);
        }
    }

    if (down && !a->mouseDown) {
        for (int i = 0; i < 9; i++) spawn_spark(a, t, a->x, a->y, 1, sparkColor);
    }
    a->mouseDown = down;

    for (int i = a->nsparks - 1; i >= 0; i--) {
        if (t - a->sparks[i].born >= a->sparks[i].life) {
            a->sparks[i] = a->sparks[a->nsparks - 1];
            a->nsparks--;
        }
    }

    render(a, t);
}

static void render(App *a, double t)
{
    int left = (int)lroundf(a->x - a->W / 2.0f);
    int top = (int)lroundf(a->y - a->H / 2.0f);
    double cx = a->x - left, cy = a->y - top;

    cairo_t *cr = cairo_create(a->canvas);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, 0, 0, 0, 0);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_set_antialias(cr, CAIRO_ANTIALIAS_BEST);
    draw_sparks(a, cr, t, left, top);
    draw_fairy(a, cr, t, cx, cy);
    cairo_destroy(cr);
    cairo_surface_flush(a->canvas);

    if (a->backend == BACKEND_X11) x11_present(a, left, top);
    else if (a->backend == BACKEND_WAYLAND) wl_present(a, left, top);
}

// ---------- X11 ----------

static int x11_init(App *a)
{
    a->dpy = XOpenDisplay(NULL);
    if (!a->dpy) return -1;
    int scr = DefaultScreen(a->dpy);
    a->xroot = RootWindow(a->dpy, scr);
    int ev, er, er2;
    a->haveXfixes = XFixesQueryExtension(a->dpy, &ev, &er);
    XShapeQueryExtension(a->dpy, &ev, &er2);

    XVisualInfo vinfo;
    if (!XMatchVisualInfo(a->dpy, scr, 32, TrueColor, &vinfo)) {
        fprintf(stderr, "fairycursor: no 32-bit ARGB visual on this display (is a compositor running?)\n");
        return -1;
    }
    a->xvisual = vinfo.visual;

    XSetWindowAttributes attrs;
    memset(&attrs, 0, sizeof(attrs));
    attrs.colormap = XCreateColormap(a->dpy, a->xroot, a->xvisual, AllocNone);
    attrs.background_pixel = 0;
    attrs.border_pixel = 0;
    attrs.override_redirect = True;
    a->xwin = XCreateWindow(a->dpy, a->xroot, 0, 0, a->W, a->H, 0, 32, InputOutput,
        a->xvisual, CWColormap | CWBackPixel | CWBorderPixel | CWOverrideRedirect, &attrs);
    if (!a->xwin) return -1;

    // click-through: empty input shape, the window still draws
    XShapeCombineRectangles(a->dpy, a->xwin, ShapeInput, 0, 0, NULL, 0, ShapeSet, Unsorted);
    XStoreName(a->dpy, a->xwin, "Fairy Cursor");
    XMapRaised(a->dpy, a->xwin);
    XFlush(a->dpy);

    a->xgc = XCreateGC(a->dpy, a->xwin, 0, NULL);
    a->ximg = XCreateImage(a->dpy, a->xvisual, 32, ZPixmap, 0, (char *)a->pix, a->W, a->H, 32, a->W * 4);
    if (!a->ximg) return -1;
    a->ximg->byte_order = LSBFirst;
    a->ximg->bitmap_bit_order = LSBFirst;
    a->ximg->bitmap_unit = 32;
    a->ximg->bitmap_pad = 32;
    a->ximg->red_mask = 0x00ff0000;
    a->ximg->green_mask = 0x0000ff00;
    a->ximg->blue_mask = 0x000000ff;
    a->xlastL = a->xlastT = -999999;
    a->lastVisible = 1; a->lastHot = 0; a->pollTick = 0;
    return 0;
}

static void x11_shutdown(App *a)
{
    if (a->ximg) { a->ximg->data = NULL; XDestroyImage(a->ximg); a->ximg = NULL; }
    if (a->dpy) {
        if (a->xgc) XFreeGC(a->dpy, a->xgc);
        if (a->xwin) XDestroyWindow(a->dpy, a->xwin);
        XCloseDisplay(a->dpy);
        a->dpy = NULL;
    }
}

static void x11_present(App *a, int left, int top)
{
    if (left != a->xlastL || top != a->xlastT) {
        XMoveWindow(a->dpy, a->xwin, left, top);
        a->xlastL = left; a->xlastT = top;
    }
    XPutImage(a->dpy, a->xwin, a->xgc, a->ximg, 0, 0, 0, 0, a->W, a->H);
    if (++a->topTick >= 45) {
        a->topTick = 0;
        XRaiseWindow(a->dpy, a->xwin);
    }
    XFlush(a->dpy);
}

static void x11_poll(App *a, float *px, float *py, int *visible, int *hot, int *down)
{
    Window rr, ch; int rx = 0, ry = 0, wx, wy; unsigned int mask = 0;
    if (XQueryPointer(a->dpy, a->xroot, &rr, &ch, &rx, &ry, &wx, &wy, &mask)) {
        *px = (float)rx; *py = (float)ry;
        *down = (mask & (Button1Mask | Button3Mask)) != 0;
    } else {
        *down = 0;
    }

    if (a->pollTick-- <= 0) {
        a->pollTick = 2;
        if (a->haveXfixes) {
            XFixesCursorImage *ci = XFixesGetCursorImage(a->dpy);
            if (ci) {
                int vis = 1, ishot = 0;
                if (ci->width <= 1 || ci->height <= 1) vis = 0;
                else {
                    int any = 0;
                    unsigned long n = (unsigned long)ci->width * ci->height;
                    for (unsigned long i = 0; i < n; i++) {
                        if ((ci->pixels[i] >> 24) & 0xff) { any = 1; break; }
                    }
                    if (!any) vis = 0;
                }
                if (ci->name) {
                    if (strstr(ci->name, "hand") || strstr(ci->name, "pointer")) ishot = 1;
                }
                a->lastVisible = vis;
                a->lastHot = ishot;
                XFree(ci);
            }
        }
    }
    *visible = a->lastVisible;
    *hot = a->lastHot;
}

// ---------- Wayland (wlr layer-shell + Hyprland IPC for the pointer) ----------

static void wl_registry_global(void *data, struct wl_registry *reg, uint32_t name,
                               const char *iface, uint32_t ver)
{
    App *a = (App *)data;
    (void)ver;
    if (strcmp(iface, wl_compositor_interface.name) == 0)
        a->wl_compositor = (struct wl_compositor *)wl_registry_bind(reg, name, &wl_compositor_interface, 1);
    else if (strcmp(iface, wl_shm_interface.name) == 0)
        a->wl_shm = (struct wl_shm *)wl_registry_bind(reg, name, &wl_shm_interface, 1);
    else if (strcmp(iface, zwlr_layer_shell_v1_interface.name) == 0)
        a->wl_layer_shell = (struct zwlr_layer_shell_v1 *)wl_registry_bind(reg, name, &zwlr_layer_shell_v1_interface, 1);
}
static void wl_registry_global_remove(void *data, struct wl_registry *reg, uint32_t name)
{
    (void)data; (void)reg; (void)name;
}

static void wl_ls_configure(void *data, struct zwlr_layer_surface_v1 *ls, uint32_t serial,
                            uint32_t w, uint32_t h)
{
    (void)w; (void)h;
    App *a = (App *)data;
    zwlr_layer_surface_v1_ack_configure(ls, serial);
    a->wl_configured = 1;
}
static void wl_ls_closed(void *data, struct zwlr_layer_surface_v1 *ls)
{
    (void)ls;
    App *a = (App *)data;
    a->want_quit = 1;
}

static int hypr_cursor_pos(App *a, float *x, float *y)
{
    const char *sig = getenv("HYPRLAND_INSTANCE_SIGNATURE");
    const char *rt = getenv("XDG_RUNTIME_DIR");
    if (!sig || !rt) return -1;
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    if (snprintf(sa.sun_path, sizeof(sa.sun_path), "%s/hypr/%s/.socket.sock", rt, sig) >= (int)sizeof(sa.sun_path))
        return -1;
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) { close(fd); return -1; }
    if (write(fd, "cursorpos", 9) != 9) { close(fd); return -1; }
    char buf[127];
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return -1;
    buf[n] = 0;
    char *p = buf, *e1 = NULL, *e2 = NULL;
    float xx = strtof(p, &e1);
    if (e1 == p) return -1;
    p = e1;
    while (*p == ' ' || *p == ',') p++;
    float yy = strtof(p, &e2);
    if (e2 == p) return -1;
    *x = xx; *y = yy;
    (void)a;
    return 0;
}

static void wl_buf_release(void *data, struct wl_buffer *buf)
{
    App *a = (App *)data;
    for (int i = 0; i < 2; i++) {
        if (a->wl_buf[i] == buf) { a->wl_busy[i] = 0; break; }
    }
}

static void wl_pump(App *a)
{
    struct wl_display *d = a->wl_display;
    while (wl_display_prepare_read(d) != 0)
        wl_display_dispatch_pending(d);
    wl_display_flush(d);
    struct pollfd pfd;
    pfd.fd = wl_display_get_fd(d);
    pfd.events = POLLIN;
    pfd.revents = 0;
    if (poll(&pfd, 1, 0) > 0 && (pfd.revents & POLLIN)) wl_display_read_events(d);
    else wl_display_cancel_read(d);
    wl_display_dispatch_pending(d);
}

static int wl_init(App *a)
{
    a->wl_display = wl_display_connect(NULL);
    if (!a->wl_display) return -1;
    struct wl_registry *reg = wl_display_get_registry(a->wl_display);
    static const struct wl_registry_listener reg_l = { wl_registry_global, wl_registry_global_remove };
    wl_registry_add_listener(reg, &reg_l, a);
    wl_display_roundtrip(a->wl_display);
    if (!a->wl_compositor || !a->wl_shm || !a->wl_layer_shell) {
        fprintf(stderr, "fairycursor: Wayland compositor lacks wlr-layer-shell; use the X11 backend (--x11) instead\n");
        return -1;
    }

    a->wl_surface = wl_compositor_create_surface(a->wl_compositor);
    a->wl_ls = zwlr_layer_shell_v1_get_layer_surface(a->wl_layer_shell, a->wl_surface, NULL,
        ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "fairy-cursor");
    static const struct zwlr_layer_surface_v1_listener ls_l = { wl_ls_configure, wl_ls_closed };
    zwlr_layer_surface_v1_add_listener(a->wl_ls, &ls_l, a);
    zwlr_layer_surface_v1_set_size(a->wl_ls, (uint32_t)a->W, (uint32_t)a->H);
    zwlr_layer_surface_v1_set_anchor(a->wl_ls,
        ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT);
    zwlr_layer_surface_v1_set_exclusive_zone(a->wl_ls, 0);
    zwlr_layer_surface_v1_set_keyboard_interactivity(a->wl_ls, 0);
    zwlr_layer_surface_v1_set_margin(a->wl_ls, 0, 0, 0, 0);
    a->wl_empty = wl_compositor_create_region(a->wl_compositor);
    wl_surface_set_input_region(a->wl_surface, a->wl_empty);
    wl_surface_commit(a->wl_surface);

    while (!a->wl_configured) {
        if (wl_display_dispatch(a->wl_display) < 0) return -1;
    }

    size_t need = (size_t)a->W * (size_t)a->H * 4;
    int fd = memfd_create("fairycursor-shm", MFD_CLOEXEC);
    if (fd < 0) return -1;
    if (ftruncate(fd, (off_t)(need * 2)) < 0) { close(fd); return -1; }
    unsigned char *data = (unsigned char *)mmap(NULL, need * 2, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (data == MAP_FAILED) { close(fd); return -1; }
    struct wl_shm_pool *pool = wl_shm_create_pool(a->wl_shm, fd, (int32_t)(need * 2));
    static const struct wl_buffer_listener buf_l = { wl_buf_release };
    for (int i = 0; i < 2; i++) {
        a->wl_data[i] = data + i * need;
        a->wl_buf[i] = wl_shm_pool_create_buffer(pool, (int32_t)(i * need), a->W, a->H, a->W * 4, WL_SHM_FORMAT_ARGB8888);
        wl_buffer_add_listener(a->wl_buf[i], &buf_l, a);
        a->wl_busy[i] = 0;
    }
    wl_shm_pool_destroy(pool);
    close(fd);
    a->wl_shm_size = need * 2;
    a->wl_configured = 1;
    return 0;
}

static void wl_shutdown(App *a)
{
    for (int i = 0; i < 2; i++) if (a->wl_buf[i]) wl_buffer_destroy(a->wl_buf[i]);
    if (a->wl_empty) wl_region_destroy(a->wl_empty);
    if (a->wl_ls) zwlr_layer_surface_v1_destroy(a->wl_ls);
    if (a->wl_surface) wl_surface_destroy(a->wl_surface);
    if (a->wl_layer_shell) zwlr_layer_shell_v1_destroy(a->wl_layer_shell);
    if (a->wl_shm) wl_shm_destroy(a->wl_shm);
    if (a->wl_compositor) wl_compositor_destroy(a->wl_compositor);
    if (a->wl_display) wl_display_disconnect(a->wl_display);
    if (a->wl_data[0]) munmap(a->wl_data[0], a->wl_shm_size);
    a->wl_data[0] = a->wl_data[1] = NULL;
}

static void wl_present(App *a, int left, int top)
{
    int idx = -1;
    for (int i = 0; i < 2; i++) if (!a->wl_busy[i]) { idx = i; break; }
    if (idx < 0) { wl_pump(a); return; }
    memcpy(a->wl_data[idx], a->pix, (size_t)a->W * (size_t)a->H * 4);
    zwlr_layer_surface_v1_set_margin(a->wl_ls, top, 0, 0, left);
    wl_surface_attach(a->wl_surface, a->wl_buf[idx], 0, 0);
    wl_surface_damage(a->wl_surface, 0, 0, a->W, a->H);
    wl_surface_commit(a->wl_surface);
    a->wl_busy[idx] = 1;
    wl_pump(a);
}

static void wl_poll(App *a, float *px, float *py, int *visible, int *hot, int *down)
{
    float cx, cy;
    if (hypr_cursor_pos(a, &cx, &cy) == 0) { a->lastPx = cx; a->lastPy = cy; }
    *px = a->lastPx; *py = a->lastPy;
    *visible = 1; *hot = 0; *down = 0;
}

// ---------- main ----------

static void on_signal(int sig) { (void)sig; if (g_app) g_app->want_quit = 1; }

static void usage(void)
{
    printf("Fairy Cursor for Linux\n"
           "  --scale=N      size multiplier, 0.4 to 3 (default 1.0)\n"
           "  --x11          force the X11 backend (Mint, XWayland, any X11 desktop)\n"
           "  --wayland      force the Wayland layer-shell backend (Hyprland / Omarchy)\n"
           "  --help         this help\n");
}

int main(int argc, char **argv)
{
    App app;
    memset(&app, 0, sizeof(app));
    app.scale = 1.0f;
    int force = BACKEND_NONE;

    for (int i = 1; i < argc; i++) {
        if (strncmp(argv[i], "--scale=", 8) == 0) {
            float f = (float)atof(argv[i] + 8);
            if (f >= 0.4f && f <= 3.0f) app.scale = f;
        } else if (strcmp(argv[i], "--x11") == 0) force = BACKEND_X11;
        else if (strcmp(argv[i], "--wayland") == 0) force = BACKEND_WAYLAND;
        else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) { usage(); return 0; }
    }

    const char *envb = getenv("FAIRYCURSOR_BACKEND");
    if (force == BACKEND_NONE && envb) {
        if (strcmp(envb, "x11") == 0) force = BACKEND_X11;
        else if (strcmp(envb, "wayland") == 0) force = BACKEND_WAYLAND;
    }

    app.W = (int)ceilf(2.0f * 130.0f * app.scale);
    app.H = app.W;
    app.pix = (unsigned char *)calloc(1, (size_t)app.W * (size_t)app.H * 4);
    app.stride = app.W * 4;
    if (!app.pix) return 1;

    int ok = 0;
    if (force == BACKEND_WAYLAND) {
        ok = (wl_init(&app) == 0);
        if (ok) app.backend = BACKEND_WAYLAND;
    } else if (force == BACKEND_X11) {
        ok = (x11_init(&app) == 0);
        if (ok) app.backend = BACKEND_X11;
    } else {
        // auto: Hyprland/Omarchy Wayland first, then X11
        if (getenv("HYPRLAND_INSTANCE_SIGNATURE") && getenv("WAYLAND_DISPLAY")) {
            ok = (wl_init(&app) == 0);
            if (ok) app.backend = BACKEND_WAYLAND;
        }
        if (!ok && getenv("DISPLAY")) {
            ok = (x11_init(&app) == 0);
            if (ok) app.backend = BACKEND_X11;
        }
        if (!ok && getenv("WAYLAND_DISPLAY")) {
            ok = (wl_init(&app) == 0);
            if (ok) app.backend = BACKEND_WAYLAND;
        }
    }
    if (!ok || app.backend == BACKEND_NONE) {
        fprintf(stderr, "fairycursor: could not open a display (try --x11 or --wayland)\n");
        return 1;
    }

    app.canvas = cairo_image_surface_create_for_data(app.pix, CAIRO_FORMAT_ARGB32,
        app.W, app.H, app.stride);
    build_palette(&app, BLUE, &app.blue);
    build_palette(&app, GOLD, &app.gold);
    app.rng = 0x9e3779b97f4a7c15ULL ^ (uint64_t)getpid();
    app.sparkAt = -100000.0;
    app.tPrev = 0;
    g_app = &app;

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    while (!app.want_quit) {
        double t0 = now_ms();
        step(&app);
        double el = now_ms() - t0;
        double sleepms = 15.0 - el;
        if (sleepms < 1.0) sleepms = 1.0;
        struct timespec ts;
        ts.tv_sec = 0;
        ts.tv_nsec = (long)(sleepms * 1e6);
        nanosleep(&ts, NULL);
    }

    free_palette(&app.blue);
    free_palette(&app.gold);
    cairo_surface_destroy(app.canvas);
    if (app.backend == BACKEND_X11) x11_shutdown(&app);
    else if (app.backend == BACKEND_WAYLAND) wl_shutdown(&app);
    free(app.pix);
    return 0;
}
