/*
 * controls.c -- the game screen: the picture plus multitouch controls laid out
 * for the system being played, with pressed-state feedback. GPL-2.0.
 *
 * Layout (240x432 portrait, every touch target at least 44 px):
 *   GBA  picture 240x160 at 1:1, then L / R shoulder buttons
 *   GBC  picture 240x216 (160x144 scaled 1.5x), no shoulders
 *   both D-pad on the left, B and A on a diagonal like the real consoles,
 *        then Select, Start and Menu along the bottom.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "libretro.h"
#include "nb.h"

extern void *CGColorSpaceCreateDeviceRGB(void);
extern void CGColorSpaceRelease(void *space);
extern void *CGBitmapContextCreate(void *data, size_t w, size_t h, size_t bpc,
                                   size_t bytes_per_row, void *space, uint32_t info);
extern void *CGBitmapContextCreateImage(void *ctx);
extern void CGContextRelease(void *ctx);
extern void CGImageRelease(void *image);
extern void CGContextTranslateCTM(void *ctx, float tx, float ty);
extern void CGContextScaleCTM(void *ctx, float sx, float sy);
extern void CGContextSetRGBFillColor(void *ctx, float r, float g, float b, float a);
extern void CGContextBeginPath(void *ctx);
extern void CGContextMoveToPoint(void *ctx, float x, float y);
extern void CGContextAddLineToPoint(void *ctx, float x, float y);
extern void CGContextAddArcToPoint(void *ctx, float x1, float y1, float x2, float y2, float r);
extern void CGContextClosePath(void *ctx);
extern void CGContextFillPath(void *ctx);
extern void CGContextFillRect(void *ctx, CGRect r);

/* 0x00RRGGBB words: kCGBitmapByteOrder32Little | kCGImageAlphaNoneSkipFirst */
#define BITMAP_XRGB8888_LE ((2u << 12) | 6u)
/* premultiplied ARGB words, for images with transparent corners */
#define BITMAP_ARGB8888_LE ((2u << 12) | 2u)

#define JP(b) (1u << RETRO_DEVICE_ID_JOYPAD_##b)
#define PAD_KEYS (JP(UP) | JP(DOWN) | JP(LEFT) | JP(RIGHT))
#define GAME_KEYS 0x0fffu
#define MENU_KEY  (1u << 31)   /* not a console button */
#define PAD_CENTER (1u << 30)  /* the D-pad's dead centre: releases the direction */

/* ------------------------------------------------------------------ layout */

/* The D-pad square and its dead zone */
#define PAD_X 8.0f
#define PAD_Y 228.0f
#define PAD_SIZE 120.0f
#define PAD_DEAD 12.0f
/* in the gap where the A and B circles nearly touch (outside both): A+B */
#define AB_X 186.0f
#define AB_Y 294.0f
#define AB_R 8.0f
#define ARM 40.0f                       /* width of a D-pad arm */

struct control {
    unsigned mask;                      /* JP() bits, or MENU_KEY */
    CGRect r;                           /* visual frame */
    const char *title;
    float radius;                       /* corner radius */
    bool gba_only;
};

static const struct control kControls[] = {
    { JP(L),      { {   4, 168 }, { 100, 44 } }, "L",      10, true  },
    { JP(R),      { { 136, 168 }, { 100, 44 } }, "R",      10, true  },
    { JP(B),      { { 136, 292 }, {  52, 52 } }, "B",      26, false },
    { JP(A),      { { 184, 244 }, {  52, 52 } }, "A",      26, false },
    { JP(SELECT), { {   8, 380 }, {  72, 44 } }, "Select", 10, false },
    { JP(START),  { {  84, 380 }, {  72, 44 } }, "Start",  10, false },
    { MENU_KEY,   { { 164, 380 }, {  72, 44 } }, "Menu",   10, false },
};
#define NCONTROLS (sizeof(kControls) / sizeof(kControls[0]))
/* Touches up to this far outside a button still hit it (never into another). */
#define SLOP 4.0f

/* D-pad arms (visual only; the whole square is the touch target) */
static const struct { unsigned mask; CGRect r; } kArms[] = {
    { JP(UP),    { { PAD_X + 40, PAD_Y      }, { ARM, 44 } } },
    { JP(DOWN),  { { PAD_X + 40, PAD_Y + 76 }, { ARM, 44 } } },
    { JP(LEFT),  { { PAD_X,      PAD_Y + 40 }, { 44, ARM } } },
    { JP(RIGHT), { { PAD_X + 76, PAD_Y + 40 }, { 44, ARM } } },
};
#define NARMS 4

/* --------------------------------------------------------------- the view */

/*
 * Drawing cost matters: on iPhone OS 3 SpringBoard composites every app's
 * layers, in software on this port, each time the picture changes. So the
 * controls are drawn once into one image (rounded shapes are rasterised here,
 * not on every composite), each control has a small pre-drawn "pressed" image
 * that is shown or hidden, and the picture is always displayed at 1:1.
 */
static enum nb_system g_system;
static id g_view, g_picture, g_stats, g_spinner;
static id g_menu_target;
static SEL g_menu_action;
static id g_control_lit[NCONTROLS], g_arm_lit[NARMS];
static unsigned g_shown_mask = ~0u;     /* which pressed images are showing */

static uint32_t g_pixels[240 * 216];
static void *g_bitmap;
static unsigned g_bitmap_w, g_bitmap_h;

static bool control_available(const struct control *c)
{
    return !(c->gba_only && g_system != NB_GBA);
}

static bool in_rect(CGPoint p, CGRect r, float slop)
{
    return p.x >= r.origin.x - slop && p.x < r.origin.x + r.size.w + slop &&
           p.y >= r.origin.y - slop && p.y < r.origin.y + r.size.h + slop;
}

/* What a point touches: D-pad directions, one button, MENU_KEY or 0. */
static unsigned zone_at(CGPoint p)
{
    if (in_rect(p, nb_rect(PAD_X, PAD_Y, PAD_SIZE, PAD_SIZE), SLOP)) {
        /* By angle: each direction owns 60 degrees around its arm, and only
         * the 30 degrees between two arms are diagonals, so the sides of an
         * arm never send a diagonal. */
        float dx = p.x - (PAD_X + PAD_SIZE / 2), dy = p.y - (PAD_Y + PAD_SIZE / 2);
        float ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
        if (ax * ax + ay * ay < PAD_DEAD * PAD_DEAD)
            return PAD_CENTER;
        unsigned h = dx < 0 ? JP(LEFT) : JP(RIGHT), v = dy < 0 ? JP(UP) : JP(DOWN);
        float lo = ax < ay ? ax : ay, hi = ax < ay ? ay : ax;
        if (lo > 0.577f * hi)           /* tan 30: within 15 degrees of a diagonal */
            return h | v;
        return ax > ay ? h : v;
    }
    /* Between A and B (outside both circles): both, for one thumb */
    {
        float ex = p.x - AB_X, ey = p.y - AB_Y;
        if (ex * ex + ey * ey < AB_R * AB_R)
            return JP(A) | JP(B);
    }
    for (unsigned i = 0; i < NCONTROLS; i++)
        if (control_available(&kControls[i]) && in_rect(p, kControls[i].r, SLOP))
            return kControls[i].mask;
    return 0;
}

struct rgb { float r, g, b; };

static struct rgb normal_rgb(unsigned mask)
{
    if (mask == MENU_KEY)
        return (struct rgb){ 0.16f, 0.30f, 0.55f };   /* the app tint, like a bar button */
    if (mask & (JP(A) | JP(B)))
        return (struct rgb){ 0.42f, 0.14f, 0.30f };   /* face buttons */
    return (struct rgb){ 0.24f, 0.24f, 0.26f };
}

static struct rgb pressed_rgb(unsigned mask)
{
    if (mask == MENU_KEY)
        return (struct rgb){ 0.32f, 0.50f, 0.82f };
    if (mask & (JP(A) | JP(B)))
        return (struct rgb){ 0.80f, 0.32f, 0.58f };
    return (struct rgb){ 0.58f, 0.58f, 0.62f };
}

/* A bitmap context with UIKit's top-left origin. */
static void *canvas(unsigned w, unsigned h, uint32_t **pixels)
{
    *pixels = calloc((size_t)w * h, 4);
    if (!*pixels)
        return NULL;
    void *space = CGColorSpaceCreateDeviceRGB();
    void *ctx = CGBitmapContextCreate(*pixels, w, h, 8, w * 4, space, BITMAP_ARGB8888_LE);
    CGColorSpaceRelease(space);
    if (!ctx) {
        free(*pixels);
        return NULL;
    }
    CGContextTranslateCTM(ctx, 0, (float)h);
    CGContextScaleCTM(ctx, 1, -1);
    return ctx;
}

/* Sets a view's layer contents from a canvas and frees the canvas. */
static void canvas_to_view(void *ctx, uint32_t *pixels, id view)
{
    void *img = CGBitmapContextCreateImage(ctx);
    if (img) {
        MSG1(MSG(view, "layer"), "setContents:", img);
        CGImageRelease(img);
    }
    CGContextRelease(ctx);
    free(pixels);
}

static void round_rect(void *ctx, CGRect r, float radius, struct rgb c)
{
    float x0 = r.origin.x, y0 = r.origin.y, x1 = x0 + r.size.w, y1 = y0 + r.size.h;
    CGContextSetRGBFillColor(ctx, c.r, c.g, c.b, 1);
    CGContextBeginPath(ctx);
    CGContextMoveToPoint(ctx, x0 + radius, y0);
    CGContextAddArcToPoint(ctx, x1, y0, x1, y1, radius);
    CGContextAddArcToPoint(ctx, x1, y1, x0, y1, radius);
    CGContextAddArcToPoint(ctx, x0, y1, x0, y0, radius);
    CGContextAddArcToPoint(ctx, x0, y0, x1, y0, radius);
    CGContextClosePath(ctx);
    CGContextFillPath(ctx);
}

/* A D-pad arrow in the middle of r, pointing the arm's way. */
static void arrow(void *ctx, CGRect r, unsigned dir, float shade)
{
    float cx = r.origin.x + r.size.w / 2, cy = r.origin.y + r.size.h / 2, k = 7;
    CGContextSetRGBFillColor(ctx, shade, shade, shade, 1);
    CGContextBeginPath(ctx);
    if (dir == JP(UP)) {
        CGContextMoveToPoint(ctx, cx, cy - k); CGContextAddLineToPoint(ctx, cx + k, cy + k * 0.6f);
        CGContextAddLineToPoint(ctx, cx - k, cy + k * 0.6f);
    } else if (dir == JP(DOWN)) {
        CGContextMoveToPoint(ctx, cx, cy + k); CGContextAddLineToPoint(ctx, cx - k, cy - k * 0.6f);
        CGContextAddLineToPoint(ctx, cx + k, cy - k * 0.6f);
    } else if (dir == JP(LEFT)) {
        CGContextMoveToPoint(ctx, cx - k, cy); CGContextAddLineToPoint(ctx, cx + k * 0.6f, cy - k);
        CGContextAddLineToPoint(ctx, cx + k * 0.6f, cy + k);
    } else {
        CGContextMoveToPoint(ctx, cx + k, cy); CGContextAddLineToPoint(ctx, cx - k * 0.6f, cy + k);
        CGContextAddLineToPoint(ctx, cx - k * 0.6f, cy - k);
    }
    CGContextClosePath(ctx);
    CGContextFillPath(ctx);
}

static CGRect at_origin(CGRect r) { return nb_rect(0, 0, r.size.w, r.size.h); }

/* A hidden view showing a control's pressed look. */
static id lit_view(id parent, CGRect r, float radius, unsigned mask, bool with_arrow)
{
    uint32_t *px;
    void *ctx = canvas((unsigned)r.size.w, (unsigned)r.size.h, &px);
    id v = MSG_RECT(MSG(C("UIView"), "alloc"), "initWithFrame:", r);
    MSG_BOOL(v, "setUserInteractionEnabled:", 0);
    MSG_BOOL(v, "setHidden:", 1);
    if (ctx) {
        round_rect(ctx, at_origin(r), radius, pressed_rgb(mask));
        if (with_arrow)
            arrow(ctx, at_origin(r), mask, 1.0f);
        canvas_to_view(ctx, px, v);
    }
    MSG1(parent, "addSubview:", v);
    MSG(v, "release");
    return v;                           /* owned by parent */
}

static void text_label(id parent, CGRect r, const char *title, float size)
{
    id l = MSG_RECT(MSG(C("UILabel"), "alloc"), "initWithFrame:", r);
    MSG1(l, "setText:", nb_str(title));
    MSG_INT(l, "setTextAlignment:", UITextAlignmentCenter);
    MSG1(l, "setTextColor:", MSG(C("UIColor"), "whiteColor"));
    MSG1(l, "setBackgroundColor:", MSG(C("UIColor"), "clearColor"));
    MSG1(l, "setFont:", MSG_FLOAT(C("UIFont"), "boldSystemFontOfSize:", size));
    MSG_BOOL(l, "setUserInteractionEnabled:", 0);
    MSG1(parent, "addSubview:", l);
    MSG(l, "release");
}

/* Shows or hides only the pressed images that changed. */
static void show_pressed(unsigned mask)
{
    if (mask == g_shown_mask)
        return;
    unsigned changed = mask ^ g_shown_mask;
    g_shown_mask = mask;
    for (unsigned i = 0; i < NCONTROLS; i++)
        if (g_control_lit[i] && (changed & kControls[i].mask))
            MSG_BOOL(g_control_lit[i], "setHidden:", !(mask & kControls[i].mask));
    for (unsigned i = 0; i < NARMS; i++)
        if (g_arm_lit[i] && (changed & kArms[i].mask))
            MSG_BOOL(g_arm_lit[i], "setHidden:", !(mask & kArms[i].mask));
}

/* ------------------------------------------------------------ finger logic */

/*
 * Frame-accurate input. Touches update g_touch_buttons as they happen; once
 * per emulated frame (the core's input poll) nb_controls_poll() turns that
 * into what the game sees for the frame:
 *  - a tap that begins and ends between two polls is still seen for one frame;
 *  - a release followed by a press of the same button between two polls shows
 *    one released frame first, so quick repeated taps are separate presses.
 * Sliding: a finger that slides from the D-pad onto L or R keeps its direction
 * (a roll in one motion), and one that slides from a button onto the D-pad
 * keeps the button; sliding from the D-pad onto A, B, Start or Select does not
 * carry the direction, so a thumb that overshoots the pad presses nothing.
 */
#define MAX_FINGERS 4

struct finger { id touch; unsigned dir, btn; bool menu; };
static struct finger g_fingers[MAX_FINGERS];
static unsigned g_touch_buttons;        /* under fingers now */
static unsigned g_pressed_since_poll, g_released_since_poll;
static unsigned g_frame_buttons;        /* what the game sees this frame */

void nb_controls_poll(void)
{
    unsigned now = g_touch_buttons, prev = g_frame_buttons;
    /* released and pressed again since the last frame: show the release now */
    unsigned repressed = prev & now & g_released_since_poll;
    /* pressed and already released since the last frame: show the press now */
    unsigned tapped = g_pressed_since_poll & ~now & ~prev;
    g_frame_buttons = ((now & ~repressed) | tapped) & GAME_KEYS;
    g_pressed_since_poll = g_released_since_poll = 0;
}

unsigned nb_buttons_held(void)
{
    return g_frame_buttons;
}

void nb_controls_release_all(void)
{
    memset(g_fingers, 0, sizeof(g_fingers));
    g_touch_buttons = g_pressed_since_poll = g_released_since_poll = g_frame_buttons = 0;
    if (g_view)
        show_pressed(0);
}

static struct finger *finger_for(id touch)
{
    struct finger *free_slot = NULL;
    for (unsigned i = 0; i < MAX_FINGERS; i++) {
        if (g_fingers[i].touch == touch)
            return &g_fingers[i];
        if (!g_fingers[i].touch && !free_slot)
            free_slot = &g_fingers[i];
    }
    if (free_slot) {
        memset(free_slot, 0, sizeof(*free_slot));
        free_slot->touch = touch;
    }
    return free_slot;
}

static void finger_moved(struct finger *f, unsigned zone)
{
    if (zone & PAD_CENTER) {
        f->dir = 0;
    } else if (zone & PAD_KEYS) {
        f->dir = zone & PAD_KEYS;       /* a button held so far is kept */
    } else if (zone & GAME_KEYS) {
        if (!(zone & (JP(L) | JP(R))))
            f->dir = 0;                 /* only L and R keep the direction */
        f->btn = zone & GAME_KEYS;
    }
    /* 0 (a gap or the picture) and MENU_KEY: keep what the finger held */
}

static void touches(id self, SEL _cmd, id set, id event)
{
    (void)set; (void)_cmd;
    id all = MSG(MSG(event, "allTouches"), "allObjects");
    unsigned n = MSG_UINT(all, "count"), now = 0;
    bool menu_down = false, menu_fire = false;

    for (unsigned i = 0; i < n; i++) {
        id touch = MSG_IDX(all, "objectAtIndex:", i);
        unsigned phase = MSG_UINT(touch, "phase");
        CGPoint raw;
        objc_msgSend_stret(&raw, touch, S("locationInView:"), self);
        CGPoint p = nb_cal_apply(raw);
        unsigned zone = zone_at(p);
        bool ended = phase == UITouchPhaseEnded || phase == UITouchPhaseCancelled;
        if (phase == UITouchPhaseBegan)
            nb_test_log("[GBA-PT] view %.1f %.1f", raw.x, raw.y);
        struct finger *f = finger_for(touch);
        if (!f)
            continue;
        if (phase == UITouchPhaseBegan && zone == MENU_KEY)
            f->menu = true;             /* a Menu touch never presses game buttons */
        if (f->menu) {
            bool inside = zone == MENU_KEY;
            if (ended) {
                menu_fire = menu_fire || (inside && phase == UITouchPhaseEnded);
                memset(f, 0, sizeof(*f));
            } else {
                menu_down = menu_down || inside;
            }
            continue;
        }
        finger_moved(f, zone);
        if (ended) {
            memset(f, 0, sizeof(*f));
            continue;
        }
        now |= (f->dir | f->btn) & GAME_KEYS;
    }
    g_pressed_since_poll |= now & ~g_touch_buttons;
    g_released_since_poll |= g_touch_buttons & ~now;
    g_touch_buttons = now;
    show_pressed(now | (menu_down ? MENU_KEY : 0));
    if (menu_fire && g_menu_target)
        ((void (*)(id, SEL, id))objc_msgSend)(g_menu_target, g_menu_action, NULL);
}

/* ----------------------------------------------------------------- picture */

/* RRRRRGGGGGGBBBBB -> 0x00RRGGBB, low bits filled from the high bits so white
 * stays 0xffffff */
static inline uint32_t xrgb(uint32_t a)
{
    uint32_t v = ((a & 0xf800) << 8) | ((a & 0x07e0) << 5) | ((a & 0x001f) << 3);
    return v | ((v >> 5) & 0x070007) | ((v >> 6) & 0x000300);
}

/* the average of two 0x00RRGGBB pixels */
static inline uint32_t mix(uint32_t a, uint32_t b)
{
    return (a & b) + (((a ^ b) & 0xfefefe) >> 1);
}

static void convert_row(const uint8_t *row, unsigned w, bool xrgb8888, uint32_t *dst)
{
    if (xrgb8888) {
        memcpy(dst, row, w * 4);
        return;
    }
    unsigned x = 0;
    if (((uintptr_t)row & 3) == 0) {
        const uint32_t *two = (const uint32_t *)row;
        for (; x + 1 < w; x += 2) {
            uint32_t pp = two[x >> 1];
            dst[x] = xrgb(pp & 0xffff);
            dst[x + 1] = xrgb(pp >> 16);
        }
    }
    for (; x < w; x++)
        dst[x] = xrgb(((const uint16_t *)row)[x]);
}

/* 160 -> 240: every two pixels become three, the middle one their average */
static void widen_row(const uint32_t *src, uint32_t *dst)
{
    for (unsigned x = 0; x < 160; x += 2, dst += 3) {
        uint32_t a = src[x], b = src[x + 1];
        dst[0] = a;
        dst[1] = mix(a, b);
        dst[2] = b;
    }
}

void nb_game_view_present_frame(const uint16_t *data, unsigned w, unsigned h,
                                size_t pitch, bool xrgb8888)
{
    if (!g_picture)
        return;
    /* The Game Boy Color's 160x144 is scaled 1.5x here (the compositor would
     * otherwise scale it on every frame, in software). */
    bool scale = (w == 160 && h == 144);
    unsigned ow = scale ? 240 : w, oh = scale ? 216 : h;
    if (ow > 240 || oh > 216)
        return;
    if (!g_bitmap || ow != g_bitmap_w || oh != g_bitmap_h) {
        if (g_bitmap)
            CGContextRelease(g_bitmap);
        void *space = CGColorSpaceCreateDeviceRGB();
        g_bitmap = CGBitmapContextCreate(g_pixels, ow, oh, 8, ow * 4, space, BITMAP_XRGB8888_LE);
        CGColorSpaceRelease(space);
        g_bitmap_w = ow;
        g_bitmap_h = oh;
        if (!g_bitmap)
            return;
    }
    if (scale) {
        static uint32_t row0[160], row1[160];
        for (unsigned y = 0; y < 144; y += 2) {
            uint32_t *d0 = &g_pixels[(y / 2 * 3) * 240];
            uint32_t *d1 = d0 + 240, *d2 = d1 + 240;
            convert_row((const uint8_t *)data + y * pitch, 160, xrgb8888, row0);
            convert_row((const uint8_t *)data + (y + 1) * pitch, 160, xrgb8888, row1);
            widen_row(row0, d0);
            widen_row(row1, d2);
            for (unsigned x = 0; x < 240; x++)
                d1[x] = mix(d0[x], d2[x]);
        }
    } else {
        for (unsigned y = 0; y < h; y++)
            convert_row((const uint8_t *)data + y * pitch, w, xrgb8888, &g_pixels[y * w]);
    }
    void *img = CGBitmapContextCreateImage(g_bitmap);
    if (!img)
        return;
    MSG1(MSG(g_picture, "layer"), "setContents:", img);
    CGImageRelease(img);
}

void nb_game_view_first_frame(void)
{
    if (!g_spinner)
        return;
    MSG(g_spinner, "stopAnimating");
    MSG(g_spinner, "removeFromSuperview");
    g_spinner = NULL;
}

void nb_game_view_set_stats(const char *text)
{
    if (!g_stats)
        return;
    MSG_BOOL(g_stats, "setHidden:", text == NULL);
    if (text)
        MSG1(g_stats, "setText:", nb_str(text));
}

static void view_dealloc(id self, SEL _cmd)
{
    if (self == g_view) {
        g_view = g_picture = g_stats = g_spinner = NULL;
        memset(g_control_lit, 0, sizeof(g_control_lit));
        memset(g_arm_lit, 0, sizeof(g_arm_lit));
        g_menu_target = NULL;
    }
    struct objc_super sup = { self, objc_getClass("UIView") };
    ((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&sup, _cmd);
}

/* Everything that never changes, drawn once: D-pad, buttons, arrows. */
static void draw_panel(id panel)
{
    uint32_t *px;
    void *ctx = canvas(240, 432, &px);
    if (!ctx)
        return;
    CGContextSetRGBFillColor(ctx, 0, 0, 0, 1);
    CGContextFillRect(ctx, nb_rect(0, 0, 240, 432));
    struct rgb pad = normal_rgb(JP(UP));
    round_rect(ctx, nb_rect(PAD_X + 40, PAD_Y + 40, ARM, ARM), 2, pad);   /* centre */
    for (unsigned i = 0; i < NARMS; i++) {
        round_rect(ctx, kArms[i].r, 8, pad);
        arrow(ctx, kArms[i].r, kArms[i].mask, 0.80f);
    }
    for (unsigned i = 0; i < NCONTROLS; i++)
        if (control_available(&kControls[i]))
            round_rect(ctx, kControls[i].r, kControls[i].radius, normal_rgb(kControls[i].mask));
    canvas_to_view(ctx, px, panel);
}

id nb_game_view_create(enum nb_system s, id menu_target, SEL menu_action)
{
    static bool registered;
    if (!registered) {
        registered = true;
        Class cls = objc_allocateClassPair(objc_getClass("UIView"), "NBGameView", 0);
        class_addMethod(cls, S("touchesBegan:withEvent:"), (IMP)touches, "v@:@@");
        class_addMethod(cls, S("touchesMoved:withEvent:"), (IMP)touches, "v@:@@");
        class_addMethod(cls, S("touchesEnded:withEvent:"), (IMP)touches, "v@:@@");
        class_addMethod(cls, S("touchesCancelled:withEvent:"), (IMP)touches, "v@:@@");
        class_addMethod(cls, S("dealloc"), (IMP)view_dealloc, "v@:");
        objc_registerClassPair(cls);
    }
    g_system = s;
    g_menu_target = menu_target;
    g_menu_action = menu_action;
    g_shown_mask = ~0u;
    nb_controls_release_all();

    id v = MSG_RECT(MSG(C("NBGameView"), "alloc"), "initWithFrame:", nb_rect(0, 0, 240, 432));
    MSG_BOOL(v, "setMultipleTouchEnabled:", 1);
    MSG1(v, "setBackgroundColor:", MSG(C("UIColor"), "blackColor"));
    MSG_BOOL(MSG(v, "layer"), "setOpaque:", 1);
    g_view = v;

    id panel = MSG_RECT(MSG(C("UIView"), "alloc"), "initWithFrame:", nb_rect(0, 0, 240, 432));
    MSG_BOOL(panel, "setUserInteractionEnabled:", 0);
    MSG_BOOL(MSG(panel, "layer"), "setOpaque:", 1);
    draw_panel(panel);
    MSG1(v, "addSubview:", panel);
    MSG(panel, "release");

    /* The picture, always shown 1:1: 240x160, or 240x216 for the GBC */
    CGRect pic = s == NB_GBA ? nb_rect(0, 0, 240, 160) : nb_rect(0, 0, 240, 216);
    g_picture = MSG_RECT(MSG(C("UIView"), "alloc"), "initWithFrame:", pic);
    MSG_BOOL(g_picture, "setUserInteractionEnabled:", 0);
    MSG1(g_picture, "setBackgroundColor:", MSG(C("UIColor"), "blackColor"));
    MSG_BOOL(MSG(g_picture, "layer"), "setOpaque:", 1);
    MSG1(v, "addSubview:", g_picture);
    MSG(g_picture, "release");
    if (g_bitmap) {
        CGContextRelease(g_bitmap);
        g_bitmap = NULL;
    }

    for (unsigned i = 0; i < NARMS; i++)
        g_arm_lit[i] = lit_view(v, kArms[i].r, 8, kArms[i].mask, true);
    for (unsigned i = 0; i < NCONTROLS; i++) {
        const struct control *c = &kControls[i];
        g_control_lit[i] = NULL;
        if (!control_available(c))
            continue;
        g_control_lit[i] = lit_view(v, c->r, c->radius, c->mask, false);
        float size = (c->mask & (JP(A) | JP(B) | JP(L) | JP(R))) ? 18 : 14;
        text_label(v, c->r, c->title, size);
    }

    /* Settings > Show Stats: a small tag in the picture's top-left corner
     * (square corners: a rounded one would be re-rasterised every frame) */
    g_stats = MSG_RECT(MSG(C("UILabel"), "alloc"), "initWithFrame:", nb_rect(0, 0, 112, 17));
    MSG1(g_stats, "setFont:", MSG_FLOAT(C("UIFont"), "boldSystemFontOfSize:", 11.0f));
    MSG1(g_stats, "setTextColor:", MSG(C("UIColor"), "whiteColor"));
    MSG1(g_stats, "setBackgroundColor:", nb_color(0, 0.55f));
    MSG_BOOL(g_stats, "setHidden:", 1);
    MSG_BOOL(g_stats, "setUserInteractionEnabled:", 0);
    MSG1(v, "addSubview:", g_stats);
    MSG(g_stats, "release");

    /* Until the first frame: the system spinner over the picture */
    g_spinner = MSG_INT(MSG(C("UIActivityIndicatorView"), "alloc"),
                        "initWithActivityIndicatorStyle:", 0 /* white, large */);
    MSG_RECT(g_spinner, "setFrame:", nb_rect(120 - 18.5f, pic.size.h / 2 - 18.5f, 37, 37));
    MSG1(v, "addSubview:", g_spinner);
    MSG(g_spinner, "release");
    MSG(g_spinner, "startAnimating");

    show_pressed(0);
    return v;                           /* +1, caller releases */
}

/* ------------------------------------------------------------- calibration */

static float g_ax = 1, g_bx = 0, g_ay = 1, g_by = 0;

void nb_cal_load(void)
{
    g_ax = nb_pref_float(PREF_CAL_AX, 1);
    g_bx = nb_pref_float(PREF_CAL_BX, 0);
    g_ay = nb_pref_float(PREF_CAL_AY, 1);
    g_by = nb_pref_float(PREF_CAL_BY, 0);
}

void nb_cal_get(float *ax, float *bx, float *ay, float *by)
{
    *ax = g_ax; *bx = g_bx; *ay = g_ay; *by = g_by;
}

void nb_cal_set(float ax, float bx, float ay, float by)
{
    g_ax = ax; g_bx = bx; g_ay = ay; g_by = by;
    nb_pref_set_float(PREF_CAL_AX, ax);
    nb_pref_set_float(PREF_CAL_BX, bx);
    nb_pref_set_float(PREF_CAL_AY, ay);
    nb_pref_set_float(PREF_CAL_BY, by);
}

bool nb_cal_is_default(void)
{
    return g_ax == 1 && g_bx == 0 && g_ay == 1 && g_by == 0;
}

CGPoint nb_cal_apply(CGPoint p)
{
    CGPoint q = { g_ax * p.x + g_bx, g_ay * p.y + g_by };
    return q;
}
