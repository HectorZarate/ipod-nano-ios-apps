/*
 * nb.h -- shared declarations for NanoBoy, a Game Boy Advance / Game Boy Color
 * player for iPhone OS 3.1 on the iPod nano 7G (240x432 portrait).
 *
 * Plain C on the Objective-C runtime (no Xcode, no Objective-C compiler):
 * classes are built with objc_allocateClassPair and messages are sent with
 * objc_msgSend cast to the right signature.
 *
 *   host.c      libretro host: cores, loading, the frame loop, saves, stats
 *   controls.c  the game screen: layouts, multitouch buttons, calibration math
 *   ui.c        navigation, the library and settings screens, app delegate
 *
 * The cores are GPL-2.0 (gpSP, Gambatte), so NanoBoy is GPL-2.0 as well.
 */
#ifndef NB_H
#define NB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ------------------------------------------------------------ ObjC runtime */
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
extern id objc_msgSend(id self, SEL op, ...);
extern void objc_msgSend_stret(void *out, id self, SEL op, ...);
extern BOOL class_addMethod(Class cls, SEL name, IMP imp, const char *types);
extern int UIApplicationMain(int argc, char **argv, id principal, id delegate);

/* objc_super for [super ...] calls */
struct objc_super { id receiver; Class super_class; };
extern id objc_msgSendSuper(struct objc_super *super, SEL op, ...);

#define S(n)               sel_registerName(n)
#define C(n)               ((id)objc_getClass(n))
#define MSG(o, s)          ((id (*)(id, SEL))objc_msgSend)((o), S(s))
#define MSG1(o, s, a)      ((id (*)(id, SEL, id))objc_msgSend)((o), S(s), (id)(a))
#define MSG2(o, s, a, b)   ((id (*)(id, SEL, id, id))objc_msgSend)((o), S(s), (id)(a), (id)(b))
#define MSG3(o, s, a, b, c) ((id (*)(id, SEL, id, id, id))objc_msgSend)((o), S(s), (id)(a), (id)(b), (id)(c))
#define MSG_INT(o, s, v)   ((id (*)(id, SEL, int))objc_msgSend)((o), S(s), (v))
#define MSG_BOOL(o, s, v)  ((id (*)(id, SEL, BOOL))objc_msgSend)((o), S(s), (BOOL)(v))
#define MSG_RECT(o, s, r)  ((id (*)(id, SEL, CGRect))objc_msgSend)((o), S(s), (r))
#define MSG_FLOAT(o, s, f) ((id (*)(id, SEL, float))objc_msgSend)((o), S(s), (f))
#define MSG_UINT(o, s)     ((unsigned int (*)(id, SEL))objc_msgSend)((o), S(s))
#define MSG_RBOOL(o, s)    ((BOOL (*)(id, SEL))objc_msgSend)((o), S(s))
#define MSG_CSTR(o, s)     ((const char *(*)(id, SEL))objc_msgSend)((o), S(s))
#define MSG_IDX(o, s, i)   ((id (*)(id, SEL, unsigned int))objc_msgSend)((o), S(s), (i))
#define MSG_ID_BOOL(o, s, a, b) ((id (*)(id, SEL, id, BOOL))objc_msgSend)((o), S(s), (id)(a), (BOOL)(b))

/* UIKit constants (iPhone OS 3.1 values) */
enum {
    UITextAlignmentLeft = 0, UITextAlignmentCenter = 1,
    UITouchPhaseBegan = 0, UITouchPhaseEnded = 3, UITouchPhaseCancelled = 4,
    UITableViewStylePlain = 0, UITableViewStyleGrouped = 1,
    UITableViewCellStyleDefault = 0, UITableViewCellStyleValue1 = 1,
    UITableViewCellStyleSubtitle = 3,
    UITableViewCellAccessoryNone = 0, UITableViewCellAccessoryDisclosureIndicator = 1,
    UITableViewCellAccessoryCheckmark = 3,
    UITableViewCellSelectionStyleNone = 0,
    UIBarButtonItemStyleBordered = 1, UIBarButtonItemStyleDone = 2,
    UIBarButtonSystemItemDone = 0,
    UIControlEventValueChanged = 1 << 12,
    UIStatusBarStyleDefault = 0, UIStatusBarStyleBlackOpaque = 2,
    UIBarStyleDefault = 0, UIBarStyleBlackOpaque = 1,
};

/* ------------------------------------------------------------- small helpers */
id nb_str(const char *s);                          /* autoreleased NSString */
CGRect nb_rect(float x, float y, float w, float h);
id nb_color(float white, float alpha);             /* +[UIColor colorWithWhite:alpha:] */
id nb_rgb(float r, float g, float b);
double nb_now(void);
/* Status lines for NanoEmu's test harness (stderr and the console). Only
 * test builds (TEST_LOG=1 ./build.sh) have them; shipped builds log nothing. */
#ifdef NB_TEST_LOG
void nb_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#define nb_test_log(...) nb_log(__VA_ARGS__)
#else
#define nb_test_log(...) ((void)0)
#endif

/* Settings (NSUserDefaults; on the read-only iPod they last until restart) */
int nb_pref_int(const char *key, int fallback);
void nb_pref_set_int(const char *key, int value);
float nb_pref_float(const char *key, float fallback);
void nb_pref_set_float(const char *key, float value);
#define PREF_FRAME_RATE   "FrameRate"      /* 0 automatic, 1 every frame, 2, 3 */
#define PREF_SHOW_STATS   "ShowPerformance"
#define PREF_CAL_AX       "TouchCalAX"
#define PREF_CAL_BX       "TouchCalBX"
#define PREF_CAL_AY       "TouchCalAY"
#define PREF_CAL_BY       "TouchCalBY"

/* ------------------------------------------------------------------ host.c */
enum nb_system { NB_GBA, NB_GBC };

struct nb_game {
    char path[1024];
    char title[128];          /* display name, from the file name */
    enum nb_system system;
};

int nb_games_scan(struct nb_game *out, int max);   /* bundled games, sorted */
const char *nb_system_name(enum nb_system s);

/* Starts a game; the frontend's video callback draws into the game view.
 * Returns false (and fills why) if the core could not load it. */
bool nb_host_start(const struct nb_game *g, char *why, size_t why_len);
void nb_host_stop(void);                 /* saves, unloads, stops the timer */
void nb_host_pause(bool paused);
bool nb_host_running(void);
void nb_host_save_now(void);
unsigned nb_host_frame_w(void), nb_host_frame_h(void);

/* --------------------------------------------------------------- controls.c */
/* The game screen view (a UIView subclass): game picture plus touch controls. */
id nb_game_view_create(enum nb_system s, id menu_target, SEL menu_action);
void nb_game_view_present_frame(const uint16_t *rgb565, unsigned w, unsigned h,
                                size_t pitch, bool xrgb8888);
void nb_game_view_set_stats(const char *text);      /* NULL hides the overlay */
void nb_game_view_first_frame(void);                /* hides the loading spinner */
void nb_controls_poll(void);                        /* once per frame, from the core */
unsigned nb_buttons_held(void);                     /* this frame's JOYPAD bits */
void nb_controls_release_all(void);

/* Calibration: screen = a * reported + b, per axis */
void nb_cal_load(void);
void nb_cal_get(float *ax, float *bx, float *ay, float *by);
void nb_cal_set(float ax, float bx, float ay, float by);   /* also stores it */
bool nb_cal_is_default(void);
CGPoint nb_cal_apply(CGPoint p);

/* --------------------------------------------------------------------- ui.c */
void nb_ui_register_classes(void);

#endif
