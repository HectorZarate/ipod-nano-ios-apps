/*
 * doom_ios.c -- doomgeneric platform layer for iPhone OS 3.1 on iPod nano 7G.
 *
 * Plain C on the Objective-C runtime, following iOSOniPodNano's
 * examples/nanochat: built with the Command Line Tools' clang and the port's
 * ld64, no Xcode and no iOS SDK.
 *
 * Portrait 240x432: the game is drawn at 240x180 (4:3) on top, and the
 * touch controls fill the space below it.
 */
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include "doomgeneric.h"
#include "doomkeys.h"
#include "doomtype.h"
#include "p_saveg.h"            /* SAVESTRINGSIZE */

extern int key_nextweapon;      /* m_controls.c: "next weapon you own", unbound by default */
extern int messageToPrint;      /* m_menu.c: a message box is showing... */
extern boolean messageNeedsInput; /* ...and it is a Y/N question */
extern int saveStringEnter;     /* m_menu.c: typing a save game's name... */
extern int saveSlot;            /* ...for this slot... */
extern char savegamestrings[10][SAVESTRINGSIZE]; /* ...the slots' names */

typedef void *id;
typedef void *Class;
typedef void *SEL;
typedef void *IMP;
typedef signed char BOOL;
typedef struct { float x, y; } CGPoint;
typedef struct { float w, h; } CGSize;
typedef struct { CGPoint origin; CGSize size; } CGRect;

extern Class objc_getClass(const char *name);
extern Class objc_allocateClassPair(Class superclass, const char *name, size_t extra);
extern void objc_registerClassPair(Class cls);
extern SEL sel_registerName(const char *name);
/* Declared without parameters, as Apple recommends: every call casts it to the
 * exact signature of the method it sends. */
extern void objc_msgSend(void);
extern void objc_msgSend_stret(void);
extern BOOL class_addMethod(Class cls, SEL name, IMP imp, const char *types);
extern int UIApplicationMain(int argc, char **argv, id principal, id delegate);

extern void *CGColorSpaceCreateDeviceRGB(void);
extern void CGColorSpaceRelease(void *space);
extern void *CGBitmapContextCreate(void *data, size_t w, size_t h, size_t bpc,
                                   size_t bytes_per_row, void *space, uint32_t info);
extern void *CGBitmapContextCreateImage(void *ctx);
extern void CGImageRelease(void *image);

/* doomgeneric's rgba8888 mode stores 0x00RRGGBB words */
#define BITMAP_XRGB8888_LE ((2u << 12) | 6u) /* ByteOrder32Little | AlphaNoneSkipFirst */

#define S(n)              sel_registerName(n)
#define C(n)              ((id)objc_getClass(n))
#define MSG(o, s)         ((id (*)(id, SEL))objc_msgSend)((o), S(s))
#define MSG1(o, s, a)     ((id (*)(id, SEL, id))objc_msgSend)((o), S(s), (id)(a))
#define MSG2(o, s, a, b)  ((id (*)(id, SEL, id, id))objc_msgSend)((o), S(s), (id)(a), (id)(b))
#define MSG_INT(o, s, v)  ((id (*)(id, SEL, int))objc_msgSend)((o), S(s), (v))
#define MSG_BOOL(o, s, v) ((id (*)(id, SEL, BOOL))objc_msgSend)((o), S(s), (BOOL)(v))
#define MSG_RECT(o, s, r) ((id (*)(id, SEL, CGRect))objc_msgSend)((o), S(s), (r))
#define MSG_FLOAT(o, s, f) ((id (*)(id, SEL, float))objc_msgSend)((o), S(s), (f))
#define MSG_UINT(o, s)    ((unsigned int (*)(id, SEL))objc_msgSend)((o), S(s))
#define MSG_CSTR(o, s)    ((const char *(*)(id, SEL))objc_msgSend)((o), S(s))
#define MSG_IDX(o, s, i)  ((id (*)(id, SEL, unsigned int))objc_msgSend)((o), S(s), (i))
#define MSG_STRET(out, o, s, a) ((void (*)(void *, id, SEL, id))objc_msgSend_stret)((out), (o), S(s), (id)(a))

enum { UITextAlignmentCenter = 1, UITouchPhaseEnded = 3, UITouchPhaseCancelled = 4 };

#define GAME_W 240.0f
#define GAME_H 180.0f

/* ------------------------------- controls -------------------------------- */

enum {
    B_UP, B_DOWN, B_LEFT, B_RIGHT, B_FIRE, B_USE, B_MENU, B_ENTER, B_WEAPON, B_MAP, B_COUNT
};

/* WPN sends a key bound to "next weapon" (see touches_changed). */
#define KEY_NEXT_WEAPON ']'

static const unsigned char kKeys[B_COUNT] = {
    KEY_UPARROW, KEY_DOWNARROW, KEY_LEFTARROW, KEY_RIGHTARROW,
    KEY_FIRE, KEY_USE, KEY_ESCAPE, KEY_ENTER, KEY_NEXT_WEAPON, KEY_TAB
};

struct zone { int button; float x, y, w, h; const char *title; };

static const struct zone kZones[] = {
    { B_FIRE,   152, 190, 84, 68, "FIRE"  },
    { B_USE,    152, 264, 84, 68, "USE"   },
    { B_MENU,     4, 346, 55, 76, "MENU"  },
    { B_ENTER,   63, 346, 55, 76, "ENTER" },
    { B_WEAPON, 122, 346, 55, 76, "WPN"   },
    { B_MAP,    181, 346, 55, 76, "MAP"   },
};
#define NZONES (sizeof(kZones) / sizeof(kZones[0]))

#define PAD_X    4.0f
#define PAD_Y    190.0f
#define PAD_SIZE 142.0f
#define PAD_DEAD 16.0f

#define QSIZE 64u
static struct { unsigned char key, pressed; } g_q[QSIZE];
static unsigned g_qr, g_qw;
static unsigned g_down;          /* bitmask of held buttons */
static unsigned char g_enter_key; /* what ENTER's press sent: Enter, or 'y' to a prompt */

static id g_pad, g_game_layer;
static void *g_bitmap;
static int g_ready;

static void push_key(unsigned char key, int pressed)
{
    /* Full (the game is stalled): drop presses, but never a release, which
     * would leave a key held down. */
    if (g_qw - g_qr >= QSIZE) {
        if (pressed)
            return;
        g_qr++;                         /* make room by dropping the oldest event */
    }
    g_q[g_qw % QSIZE].key = key;
    g_q[g_qw % QSIZE].pressed = (unsigned char)pressed;
    g_qw++;
}

static unsigned buttons_at(CGPoint p)
{
    if (p.x >= PAD_X && p.x < PAD_X + PAD_SIZE && p.y >= PAD_Y && p.y < PAD_Y + PAD_SIZE) {
        float dx = p.x - (PAD_X + PAD_SIZE / 2), dy = p.y - (PAD_Y + PAD_SIZE / 2);
        unsigned m = 0;
        if (dy < -PAD_DEAD) m |= 1u << B_UP;
        if (dy >  PAD_DEAD) m |= 1u << B_DOWN;
        if (dx < -PAD_DEAD) m |= 1u << B_LEFT;
        if (dx >  PAD_DEAD) m |= 1u << B_RIGHT;
        return m;
    }
    for (unsigned i = 0; i < NZONES; i++) {
        const struct zone *z = &kZones[i];
        if (p.x >= z->x && p.x < z->x + z->w && p.y >= z->y && p.y < z->y + z->h)
            return 1u << z->button;
    }
    return 0;
}

/* Rebuild the held set from every live touch, then queue only the changes. */
static void touches_changed(id self, SEL _cmd, id touches, id event)
{
    (void)_cmd; (void)touches;
    id all = MSG(MSG(event, "allTouches"), "allObjects");
    unsigned n = MSG_UINT(all, "count"), now = 0;

    for (unsigned i = 0; i < n; i++) {
        id t = MSG_IDX(all, "objectAtIndex:", i);
        unsigned phase = MSG_UINT(t, "phase");
        if (phase == UITouchPhaseEnded || phase == UITouchPhaseCancelled)
            continue;
        CGPoint p;
        MSG_STRET(&p, t, "locationInView:", self);
        now |= buttons_at(p);
    }

    unsigned changed = now ^ g_down;
    g_down = now;
    for (int b = 0; b < B_COUNT; b++) {
        if (!(changed & (1u << b)))
            continue;
        int pressed = (now >> b) & 1u;
        if (b == B_WEAPON)
            key_nextweapon = KEY_NEXT_WEAPON;   /* the saved config may have reset it */
        if (b == B_ENTER) {
            /* There is no keyboard: a new save game gets the name SAVE<slot>
             * (Doom ignores Enter on an empty name). */
            if (pressed && saveStringEnter && saveSlot >= 0 && saveSlot < 10 &&
                !savegamestrings[saveSlot][0]) {
                char name[8];
                snprintf(name, sizeof(name), "SAVE%d", saveSlot + 1);
                for (const char *c = name; *c; c++) {
                    push_key((unsigned char)*c, 1);
                    push_key((unsigned char)*c, 0);
                }
            }
            /* "yes" while Doom asks a Y/N question (quit, end game), else Enter */
            if (pressed)
                g_enter_key = (messageToPrint && messageNeedsInput) ? 'y' : KEY_ENTER;
            push_key(g_enter_key, pressed);
            continue;
        }
        push_key(kKeys[b], pressed);
    }
}

/* -------------------------- doomgeneric platform -------------------------- */

void DG_Init(void)
{
    void *space = CGColorSpaceCreateDeviceRGB();
    g_bitmap = CGBitmapContextCreate(DG_ScreenBuffer, DOOMGENERIC_RESX, DOOMGENERIC_RESY, 8,
                                     DOOMGENERIC_RESX * 4, space, BITMAP_XRGB8888_LE);
    CGColorSpaceRelease(space);
    if (!g_bitmap)
        fprintf(stderr, "doom_ios: CGBitmapContextCreate failed\n");
}

void DG_DrawFrame(void)
{
    if (!g_bitmap)
        return;
    void *img = CGBitmapContextCreateImage(g_bitmap);
    if (!img)
        return;
    MSG1(g_game_layer, "setContents:", img);
    CGImageRelease(img);
}

void DG_SleepMs(uint32_t ms)
{
    usleep(ms * 1000u);
}

uint32_t DG_GetTicksMs(void)
{
    static struct timeval start;
    struct timeval now;
    gettimeofday(&now, NULL);
    if (start.tv_sec == 0)
        start = now;
    return (uint32_t)((now.tv_sec - start.tv_sec) * 1000 + (now.tv_usec - start.tv_usec) / 1000);
}

int DG_GetKey(int *pressed, unsigned char *key)
{
    if (g_qr == g_qw)
        return 0;
    *pressed = g_q[g_qr % QSIZE].pressed;
    *key = g_q[g_qr % QSIZE].key;
    g_qr++;
    return 1;
}

void DG_SetWindowTitle(const char *title)
{
    (void)title;
}

/* ------------------------------ application ------------------------------- */

static id nsstr(const char *s)
{
    return MSG1(C("NSString"), "stringWithUTF8String:", s);
}

static CGRect rect(float x, float y, float w, float h)
{
    CGRect r = { { x, y }, { w, h } };
    return r;
}

static void add_label(id parent, CGRect r, const char *title)
{
    id l = MSG_RECT(MSG(C("UILabel"), "alloc"), "initWithFrame:", r);
    MSG1(l, "setText:", nsstr(title));
    MSG_INT(l, "setTextAlignment:", UITextAlignmentCenter);
    MSG1(l, "setTextColor:", MSG(C("UIColor"), "whiteColor"));
    MSG1(l, "setBackgroundColor:", MSG(C("UIColor"), "darkGrayColor"));
    MSG1(l, "setFont:", MSG_FLOAT(C("UIFont"), "boldSystemFontOfSize:", 13.0f));
    MSG1(parent, "addSubview:", l);
    MSG(l, "release");
}

static void tick(id self, SEL _cmd, id timer)
{
    (void)self; (void)_cmd; (void)timer;
    if (g_ready)
        doomgeneric_Tick();
}

/* Runs after launch finishes, so loading the WAD cannot trip the launch watchdog. */
static void start_game(id self, SEL _cmd, id unused)
{
    static char wad[1024];
    static char *argv[] = { "doom", "-iwad", wad, "-mb", "10", "-nogui", NULL };
    (void)_cmd; (void)unused;

    id path = MSG2(MSG(C("NSBundle"), "mainBundle"), "pathForResource:ofType:",
                   nsstr("freedoom1"), nsstr("wad"));
    if (!path) {
        fprintf(stderr, "doom_ios: freedoom1.wad is missing from the app bundle\n");
        add_label(g_pad, rect(0, 70, GAME_W, 40), "freedoom1.wad missing");
        return;
    }
    snprintf(wad, sizeof(wad), "%s", MSG_CSTR(path, "UTF8String"));

    doomgeneric_Create(6, argv);
    g_ready = 1;

    ((id (*)(id, SEL, double, id, SEL, id, BOOL))objc_msgSend)(
        C("NSTimer"), S("scheduledTimerWithTimeInterval:target:selector:userInfo:repeats:"),
        1.0 / 35.0, self, S("tick:"), NULL, 1);
}

static void did_finish(id self, SEL _cmd, id app)
{
    (void)_cmd;
    MSG_BOOL(app, "setStatusBarHidden:", 1);
    MSG_BOOL(app, "setIdleTimerDisabled:", 1);

    CGRect b;
    ((void (*)(void *, id, SEL))objc_msgSend_stret)(&b, MSG(C("UIScreen"), "mainScreen"), S("bounds"));
    id window = MSG_RECT(MSG(C("UIWindow"), "alloc"), "initWithFrame:", b);
    MSG1(window, "setBackgroundColor:", MSG(C("UIColor"), "blackColor"));

    g_pad = MSG_RECT(MSG(C("DoomPadView"), "alloc"), "initWithFrame:", b);
    MSG_BOOL(g_pad, "setMultipleTouchEnabled:", 1);
    MSG1(g_pad, "setBackgroundColor:", MSG(C("UIColor"), "blackColor"));

    id game = MSG_RECT(MSG(C("UIView"), "alloc"), "initWithFrame:", rect(0, 0, GAME_W, GAME_H));
    MSG_BOOL(game, "setUserInteractionEnabled:", 0);
    g_game_layer = MSG(game, "layer");
    MSG_BOOL(g_game_layer, "setOpaque:", 1);
    MSG1(g_pad, "addSubview:", game);

    const float third = PAD_SIZE / 3;
    add_label(g_pad, rect(PAD_X + third, PAD_Y, third, third), "FWD");
    add_label(g_pad, rect(PAD_X + third, PAD_Y + 2 * third, third, third), "BACK");
    add_label(g_pad, rect(PAD_X, PAD_Y + third, third, third), "<");
    add_label(g_pad, rect(PAD_X + 2 * third, PAD_Y + third, third, third), ">");
    for (unsigned i = 0; i < NZONES; i++) {
        const struct zone *z = &kZones[i];
        add_label(g_pad, rect(z->x, z->y, z->w, z->h), z->title);
    }

    MSG1(window, "addSubview:", g_pad);
    MSG(window, "makeKeyAndVisible");

    ((id (*)(id, SEL, SEL, id, double))objc_msgSend)(
        self, S("performSelector:withObject:afterDelay:"), S("startGame:"), NULL, 0.1);
}

int main(int argc, char **argv)
{
    id pool = MSG(MSG(C("NSAutoreleasePool"), "alloc"), "init");

    /* doomgeneric keeps default.cfg and .savegame/ in the working directory.
     * They are written to the iPod's storage like any app's documents. */
    mkdir("/var/mobile/Library/Doom", 0755);
    if (chdir("/var/mobile/Library/Doom") != 0)
        (void)chdir("/tmp");

    Class pad = objc_allocateClassPair(objc_getClass("UIView"), "DoomPadView", 0);
    class_addMethod(pad, S("touchesBegan:withEvent:"), (IMP)touches_changed, "v@:@@");
    class_addMethod(pad, S("touchesMoved:withEvent:"), (IMP)touches_changed, "v@:@@");
    class_addMethod(pad, S("touchesEnded:withEvent:"), (IMP)touches_changed, "v@:@@");
    class_addMethod(pad, S("touchesCancelled:withEvent:"), (IMP)touches_changed, "v@:@@");
    objc_registerClassPair(pad);

    Class del = objc_allocateClassPair(objc_getClass("NSObject"), "DoomDelegate", 0);
    class_addMethod(del, S("applicationDidFinishLaunching:"), (IMP)did_finish, "v@:@");
    class_addMethod(del, S("startGame:"), (IMP)start_game, "v@:@");
    class_addMethod(del, S("tick:"), (IMP)tick, "v@:@");
    objc_registerClassPair(del);

    int rc = UIApplicationMain(argc, argv, NULL, nsstr("DoomDelegate"));
    MSG(pool, "release");
    return rc;
}

/* No crt1.o: pass argc/argv from the initial stack to main(). */
__asm__(
    ".text\n"
    ".align 2\n"
    ".globl __start\n"
    "__start:\n"
    "  ldr r0, [sp, #0]\n"
    "  add r1, sp, #4\n"
    "  bic sp, sp, #7\n"
    "  bl _main\n"
    "  bl _exit\n"
);
