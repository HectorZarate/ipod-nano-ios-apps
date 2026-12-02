/*
 * host.c -- the libretro host: two statically linked cores (gpSP for the Game
 * Boy Advance, Gambatte for the Game Boy / Game Boy Color), game discovery,
 * the frame loop, save memory and the performance counters. GPL-2.0.
 */
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <unistd.h>

#include "libretro.h"
#include "nb.h"

/* Save files live on the RAM overlay of the read-only kernel: they last until
 * the iPod restarts. */
#define DATA_DIR "/var/mobile/Library/NanoBoy"

/* ------------------------------------------------------------------ helpers */

id nb_str(const char *s)
{
    return MSG1(C("NSString"), "stringWithUTF8String:", s ? s : "");
}

CGRect nb_rect(float x, float y, float w, float h)
{
    CGRect r = { { x, y }, { w, h } };
    return r;
}

id nb_color(float white, float alpha)
{
    return ((id (*)(id, SEL, float, float))objc_msgSend)(
        C("UIColor"), S("colorWithWhite:alpha:"), white, alpha);
}

id nb_rgb(float r, float g, float b)
{
    return ((id (*)(id, SEL, float, float, float, float))objc_msgSend)(
        C("UIColor"), S("colorWithRed:green:blue:alpha:"), r, g, b, 1.0f);
}

double nb_now(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (double)tv.tv_sec + tv.tv_usec / 1e6;
}

#ifdef NB_TEST_LOG
/* Status lines go to stderr and to the console, where NanoEmu's test harness
 * reads them. */
void nb_log(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    va_end(ap);
    if (n < 0)
        return;
    if ((size_t)n > sizeof(buf) - 2)
        n = (int)sizeof(buf) - 2;
    buf[n++] = '\n';
    fwrite(buf, 1, (size_t)n, stderr);
    int fd = open("/dev/console", O_WRONLY);
    if (fd >= 0) {
        (void)write(fd, buf, (size_t)n);
        close(fd);
    }
}
#endif

static id defaults(void)
{
    return MSG(C("NSUserDefaults"), "standardUserDefaults");
}

int nb_pref_int(const char *key, int fallback)
{
    id k = nb_str(key);
    if (!MSG1(defaults(), "objectForKey:", k))
        return fallback;
    return ((int (*)(id, SEL, id))objc_msgSend)(defaults(), S("integerForKey:"), k);
}

void nb_pref_set_int(const char *key, int value)
{
    ((void (*)(id, SEL, int, id))objc_msgSend)(defaults(), S("setInteger:forKey:"), value, nb_str(key));
    MSG(defaults(), "synchronize");
}

float nb_pref_float(const char *key, float fallback)
{
    id k = nb_str(key);
    if (!MSG1(defaults(), "objectForKey:", k))
        return fallback;
    return ((float (*)(id, SEL, id))objc_msgSend)(defaults(), S("floatForKey:"), k);
}

void nb_pref_set_float(const char *key, float value)
{
    ((void (*)(id, SEL, float, id))objc_msgSend)(defaults(), S("setFloat:forKey:"), value, nb_str(key));
    MSG(defaults(), "synchronize");
}

/* -------------------------------------------------------------------- cores */

#define CORE_API(p)                                                              \
    void p##_retro_set_environment(retro_environment_t);                         \
    void p##_retro_set_video_refresh(retro_video_refresh_t);                     \
    void p##_retro_set_audio_sample(retro_audio_sample_t);                       \
    void p##_retro_set_audio_sample_batch(retro_audio_sample_batch_t);           \
    void p##_retro_set_input_poll(retro_input_poll_t);                           \
    void p##_retro_set_input_state(retro_input_state_t);                         \
    void p##_retro_init(void);                                                   \
    void p##_retro_deinit(void);                                                 \
    void p##_retro_get_system_av_info(struct retro_system_av_info *);            \
    void p##_retro_get_system_info(struct retro_system_info *);                  \
    void p##_retro_run(void);                                                    \
    bool p##_retro_load_game(const struct retro_game_info *);                    \
    void p##_retro_unload_game(void);                                            \
    void *p##_retro_get_memory_data(unsigned);                                   \
    size_t p##_retro_get_memory_size(unsigned);

CORE_API(gba)
CORE_API(gbc)

struct core {
    const char *name;
    void (*set_environment)(retro_environment_t);
    void (*set_video_refresh)(retro_video_refresh_t);
    void (*set_audio_sample)(retro_audio_sample_t);
    void (*set_audio_sample_batch)(retro_audio_sample_batch_t);
    void (*set_input_poll)(retro_input_poll_t);
    void (*set_input_state)(retro_input_state_t);
    void (*init)(void);
    void (*deinit)(void);
    void (*get_system_av_info)(struct retro_system_av_info *);
    void (*get_system_info)(struct retro_system_info *);
    void (*run)(void);
    bool (*load_game)(const struct retro_game_info *);
    void (*unload_game)(void);
    void *(*get_memory_data)(unsigned);
    size_t (*get_memory_size)(unsigned);
};

#define CORE_TABLE(p, n) { n, p##_retro_set_environment, p##_retro_set_video_refresh, \
    p##_retro_set_audio_sample, p##_retro_set_audio_sample_batch, p##_retro_set_input_poll, \
    p##_retro_set_input_state, p##_retro_init, p##_retro_deinit, p##_retro_get_system_av_info, \
    p##_retro_get_system_info, p##_retro_run, p##_retro_load_game, p##_retro_unload_game, p##_retro_get_memory_data, \
    p##_retro_get_memory_size }

static const struct core kCores[] = {
    CORE_TABLE(gba, "gpSP"),
    CORE_TABLE(gbc, "Gambatte"),
};

const char *nb_system_name(enum nb_system s)
{
    return s == NB_GBA ? "Game Boy Advance" : "Game Boy Color";
}

/* -------------------------------------------------------------------- games */

/* "Legend of Zelda, The - The Minish Cap (USA)" -> "The Legend of Zelda: The Minish Cap" */
static void tidy_title(const char *file, char *out, size_t len)
{
    char name[256], clean[256];
    size_t n = 0;
    snprintf(name, sizeof(name), "%s", file);
    char *dot = strrchr(name, '.');
    if (dot)
        *dot = 0;
    /* drop "(USA)", "[!]" and the like */
    int depth = 0;
    for (const char *p = name; *p && n < sizeof(clean) - 1; p++) {
        if (*p == '(' || *p == '[') { depth++; continue; }
        if (*p == ')' || *p == ']') { if (depth) depth--; continue; }
        if (!depth)
            clean[n++] = *p;
    }
    while (n && isspace((unsigned char)clean[n - 1]))
        n--;
    clean[n] = 0;
    /* "Name, The - Subtitle" */
    char *dash = strstr(clean, " - ");
    char head[256], tail[256] = "";
    if (dash) {
        snprintf(head, sizeof(head), "%.*s", (int)(dash - clean), clean);
        snprintf(tail, sizeof(tail), "%s", dash + 3);
    } else {
        snprintf(head, sizeof(head), "%s", clean);
    }
    size_t hl = strlen(head);
    if (hl > 5 && !strcmp(head + hl - 5, ", The")) {
        head[hl - 5] = 0;
        char tmp[256];
        snprintf(tmp, sizeof(tmp), "The %s", head);
        snprintf(head, sizeof(head), "%s", tmp);
    }
    /* the accent the file names leave out */
    if (!strncmp(head, "Pokemon", 7)) {
        char tmp[256];
        snprintf(tmp, sizeof(tmp), "Pok\xc3\xa9mon%s", head + 7);
        snprintf(head, sizeof(head), "%s", tmp);
    }
    if (tail[0])
        snprintf(out, len, "%s: %s", head, tail);
    else
        snprintf(out, len, "%s", head);
}

static int cmp_games(const void *a, const void *b)
{
    return strcasecmp(((const struct nb_game *)a)->title, ((const struct nb_game *)b)->title);
}

int nb_games_scan(struct nb_game *out, int max)
{
    char dir[1024];
    const char *bundle = MSG_CSTR(MSG(MSG(C("NSBundle"), "mainBundle"), "bundlePath"), "UTF8String");
    snprintf(dir, sizeof(dir), "%s/Games", bundle);
    DIR *d = opendir(dir);
    int n = 0;
    if (!d)
        return 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < max) {
        const char *ext = strrchr(e->d_name, '.');
        if (!ext || e->d_name[0] == '.')
            continue;
        enum nb_system sys;
        if (!strcasecmp(ext, ".gba"))
            sys = NB_GBA;
        else if (!strcasecmp(ext, ".gbc") || !strcasecmp(ext, ".gb"))
            sys = NB_GBC;
        else
            continue;
        struct nb_game *g = &out[n++];
        snprintf(g->path, sizeof(g->path), "%s/%s", dir, e->d_name);
        tidy_title(e->d_name, g->title, sizeof(g->title));
        g->system = sys;
    }
    closedir(d);
    qsort(out, (size_t)n, sizeof(out[0]), cmp_games);
    return n;
}

/* ----------------------------------------------------------- libretro host */

static const struct core *g_core;
static struct nb_game g_game;
static bool g_running, g_paused;
static bool g_xrgb;                    /* core chose XRGB8888 instead of RGB565 */
static unsigned g_frame_w, g_frame_h;
static int g_present;                  /* draw this frame (the others are skipped) */
static unsigned g_presented;
static double g_draw_s;
static retro_audio_buffer_status_callback_t g_skip_cb;
static id g_timer;
static void *g_rom_data;               /* for cores that take the game in memory */

unsigned nb_host_frame_w(void) { return g_frame_w; }
unsigned nb_host_frame_h(void) { return g_frame_h; }
bool nb_host_running(void) { return g_running; }

static void log_cb(enum retro_log_level level, const char *fmt, ...)
{
#ifdef NB_TEST_LOG
    static const char *const names[] = { "debug", "info", "warn", "error" };
    va_list ap;
    if (level == RETRO_LOG_DEBUG)
        return;
    fprintf(stderr, "[%s] ", (unsigned)level < 4 ? names[level] : "?");
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
#else
    (void)level; (void)fmt;
#endif
}

static bool environment(unsigned cmd, void *data)
{
    switch (cmd) {
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: {
        enum retro_pixel_format f = *(const enum retro_pixel_format *)data;
        if (f != RETRO_PIXEL_FORMAT_RGB565 && f != RETRO_PIXEL_FORMAT_XRGB8888)
            return false;
        g_xrgb = (f == RETRO_PIXEL_FORMAT_XRGB8888);
        return true;
    }
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        *(const char **)data = DATA_DIR;
        return true;
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
        ((struct retro_log_callback *)data)->log = log_cb;
        return true;
    case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
        return true;
    case RETRO_ENVIRONMENT_GET_CAN_DUPE:
        *(bool *)data = true;
        return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        /* gpSP's "auto" frameskip skips drawing a frame when the frontend
         * reports an audio underrun; NanoBoy has no audio and reports one for
         * every frame it will not show, so those frames are not rendered. */
        struct retro_variable *v = data;
        if (v && v->key && !strcmp(v->key, "gpsp_frameskip")) {
            v->value = "auto";
            return true;
        }
        return false; /* other options keep their defaults */
    }
    case RETRO_ENVIRONMENT_SET_AUDIO_BUFFER_STATUS_CALLBACK: {
        const struct retro_audio_buffer_status_callback *cb = data;
        g_skip_cb = cb ? cb->callback : NULL;
        return true;
    }
    case RETRO_ENVIRONMENT_SET_MINIMUM_AUDIO_LATENCY:
        return true;
    default:
        return false;
    }
}

static void video_refresh(const void *data, unsigned w, unsigned h, size_t pitch)
{
    if (!data || !g_present)
        return; /* duplicated or skipped frame: keep showing the last one */
    double t = nb_now();
    g_presented++;
    g_frame_w = w;
    g_frame_h = h;
    nb_game_view_present_frame(data, w, h, pitch, g_xrgb);
    nb_game_view_first_frame();
    g_draw_s += nb_now() - t;
}

static void audio_sample(int16_t l, int16_t r) { (void)l; (void)r; }
static size_t audio_batch(const int16_t *d, size_t frames) { (void)d; return frames; }
static void input_poll(void) { nb_controls_poll(); }

static int16_t input_state(unsigned port, unsigned device, unsigned index, unsigned id_)
{
    static unsigned last;
    (void)index;
    if (port != 0 || device != RETRO_DEVICE_JOYPAD)
        return 0;
    unsigned m = nb_buttons_held();
#ifdef NB_TEST_LOG
    if (m != last) {
        nb_log("[GBA-KEYS] %03x", m); /* libretro JOYPAD bits, logged on change */
        last = m;
    }
#else
    (void)last;
#endif
    if (id_ == RETRO_DEVICE_ID_JOYPAD_MASK)
        return (int16_t)m;
    return (int16_t)((m >> id_) & 1u);
}

/* ------------------------------------------------------------- save memory */

struct save_area { unsigned id; const char *ext; uint8_t *copy; size_t size; };
static struct save_area g_saves[] = {
    { RETRO_MEMORY_SAVE_RAM, "sav", NULL, 0 },
    { RETRO_MEMORY_RTC, "rtc", NULL, 0 },          /* Pokemon Crystal's clock */
};
#define NSAVES (sizeof(g_saves) / sizeof(g_saves[0]))

static void save_path(const struct save_area *a, char *out, size_t len)
{
    const char *base = strrchr(g_game.path, '/');
    base = base ? base + 1 : g_game.path;
    snprintf(out, len, DATA_DIR "/%.*s.%s", (int)strcspn(base, "."), base, a->ext);
}

static void saves_load(void)
{
    for (unsigned i = 0; i < NSAVES; i++) {
        struct save_area *a = &g_saves[i];
        uint8_t *mem = g_core->get_memory_data(a->id);
        a->size = g_core->get_memory_size(a->id);
        free(a->copy);
        a->copy = NULL;
        if (!mem || !a->size)
            continue;
        char path[1100];
        save_path(a, path, sizeof(path));
        FILE *f = fopen(path, "rb");
        if (f) {
            size_t got = fread(mem, 1, a->size, f);
            fclose(f);
            nb_test_log("nanoboy: loaded %zu bytes from %s", got, path);
            (void)got;
        }
        a->copy = malloc(a->size);
        if (a->copy)
            memcpy(a->copy, mem, a->size);
    }
}

/* Writes an area only when the game changed it (temp file + rename). */
void nb_host_save_now(void)
{
    if (!g_core)
        return;
    for (unsigned i = 0; i < NSAVES; i++) {
        struct save_area *a = &g_saves[i];
        uint8_t *mem = g_core->get_memory_data(a->id);
        if (!mem || !a->copy || !a->size || !memcmp(mem, a->copy, a->size))
            continue;
        char path[1100], tmp[1110];
        save_path(a, path, sizeof(path));
        snprintf(tmp, sizeof(tmp), "%s.tmp", path);
        FILE *f = fopen(tmp, "wb");
        if (!f)
            continue;
        int ok = fwrite(mem, 1, a->size, f) == a->size;
        ok = (fclose(f) == 0) && ok;
        if (ok && rename(tmp, path) == 0)
            memcpy(a->copy, mem, a->size);
        else
            unlink(tmp);
    }
}

/* ------------------------------------------------------------ frame loop */

/* The kernel's touch counters (sysctl kern.n31_touch; absent on other kernels) */
struct n31_touch_stats {
    uint32_t version, frames, two_finger_frames, explicit_lifts, timeout_lifts,
             long_gaps, max_gap_ms, last_gap_ms, queue_drops;
};

extern unsigned nanoboy_cache_syncs; /* jit_ios3.c */

#define GB_FPS 59.7275   /* both systems refresh at 59.73 Hz */
#define MAX_CATCHUP 4

static double g_base, g_t0, g_last_save, g_busy;
static unsigned long g_emulated, g_ticks;
static unsigned g_frames, g_show_every = 1;

static void reset_clock(void)
{
    g_base = g_t0 = g_last_save = nb_now();
    g_emulated = 0;
    g_frames = g_presented = 0;
    g_busy = g_draw_s = 0;
}

static void update_stats(double t)
{
    double secs = t - g_t0;
    double game_fps = g_frames / secs;
    int mode = nb_pref_int(PREF_FRAME_RATE, 0);
    if (mode == 0) {
        /* Automatic: draw fewer frames when the game falls behind (the core
         * then skips rendering them), more again when there is room. */
        if (game_fps < 57.0 && g_show_every < 3)
            g_show_every++;
        else if (game_fps > 59.0 && g_busy / secs < 0.55 && g_show_every > 1)
            g_show_every--;
    } else {
        g_show_every = (unsigned)(mode < 1 ? 1 : mode > 3 ? 3 : mode);
    }
    double emu_ms = 1000.0 * (g_busy - g_draw_s) / g_frames;
    double draw_ms = g_presented ? 1000.0 * g_draw_s / g_presented : 0;
    nb_test_log("[GBA-FPS] game %.1f fps, shown %.1f fps, %.1f ms/frame, emu %.1f ms, "
           "draw %.1f ms, sync %.0f/s, show 1/%u", game_fps, g_presented / secs,
           1000.0 * g_busy / g_frames, emu_ms, draw_ms, nanoboy_cache_syncs / secs, g_show_every);
    (void)emu_ms; (void)draw_ms;

#ifdef NB_TEST_LOG
    struct n31_touch_stats ts;
    size_t sz = sizeof(ts);
    memset(&ts, 0, sizeof(ts));
    if (sysctlbyname("kern.n31_touch", &ts, &sz, NULL, 0) == 0 && sz >= sizeof(ts))
        nb_log("[GBA-TOUCH] touch %u fr, %u two, lifts %u/%u late, max gap %u ms",
               ts.frames, ts.two_finger_frames, ts.explicit_lifts, ts.timeout_lifts, ts.max_gap_ms);
#endif
    if (nb_pref_int(PREF_SHOW_STATS, 0)) {
        char line[64];
        snprintf(line, sizeof(line), " %.0f fps \xc2\xb7 %.0f drawn", game_fps, g_presented / secs);
        nb_game_view_set_stats(line);
    } else {
        nb_game_view_set_stats(NULL);
    }
    g_frames = g_presented = 0;
    nanoboy_cache_syncs = 0;
    g_busy = g_draw_s = 0;
    g_t0 = t;
}

/* Each tick emulates the frames that are due by the wall clock (at most
 * MAX_CATCHUP) and shows only the last one, so games keep their real speed
 * even when the screen cannot update that often. */
static void tick(id self, SEL _cmd, id timer)
{
    (void)self; (void)_cmd; (void)timer;
    if (!g_running || g_paused)
        return;
    double start = nb_now();
    long due = (long)((start - g_base) * GB_FPS) + 1 - (long)g_emulated;
    if (due <= 0)
        return; /* ahead of the console's clock */
    if (due > MAX_CATCHUP) {
        /* Too far behind: slow down instead of skipping a stretch of game. */
        g_base = start - (double)g_emulated / GB_FPS;
        due = MAX_CATCHUP;
    }
    bool show_this_tick = (g_ticks++ % g_show_every) == 0;
    for (long i = 0; i < due; i++) {
        g_present = show_this_tick && i == due - 1;
        if (g_skip_cb)
            g_skip_cb(true, g_present ? 100 : 0, !g_present);
        g_core->run();
    }
    g_present = 0;
    g_emulated += (unsigned long)due;
    g_frames += (unsigned)due;

    double t = nb_now();
    g_busy += t - start;
    if (t - g_t0 >= 2.0)
        update_stats(t);
    if (t - g_last_save >= 10.0) {
        nb_host_save_now();
        g_last_save = t;
    }
}

static id ticker(void)
{
    static id obj;
    if (!obj) {
        Class cls = objc_allocateClassPair(objc_getClass("NSObject"), "NBTicker", 0);
        class_addMethod(cls, S("tick:"), (IMP)tick, "v@:@");
        objc_registerClassPair(cls);
        obj = MSG(MSG(C("NBTicker"), "alloc"), "init");
    }
    return obj;
}

bool nb_host_start(const struct nb_game *game, char *why, size_t why_len)
{
    if (g_running)
        nb_host_stop();
    mkdir("/var/mobile/Library", 0755);
    mkdir(DATA_DIR, 0755);

    g_game = *game;
    g_core = &kCores[game->system == NB_GBA ? 0 : 1];
    g_xrgb = false;
    g_skip_cb = NULL;
    g_frame_w = game->system == NB_GBA ? 240 : 160;
    g_frame_h = game->system == NB_GBA ? 160 : 144;

    g_core->set_environment(environment);
    g_core->set_video_refresh(video_refresh);
    g_core->set_audio_sample(audio_sample);
    g_core->set_audio_sample_batch(audio_batch);
    g_core->set_input_poll(input_poll);
    g_core->set_input_state(input_state);
    g_core->init();

    struct retro_game_info info = { g_game.path, NULL, 0, NULL };
    struct retro_system_info sys;
    memset(&sys, 0, sizeof(sys));
    g_core->get_system_info(&sys);
    double t = nb_now();
    (void)t;                            /* only the test log reports the load time */
    if (!sys.need_fullpath) {
        /* Gambatte wants the game's bytes, not its path */
        FILE *f = fopen(g_game.path, "rb");
        long len = -1;
        if (f && fseek(f, 0, SEEK_END) == 0 && (len = ftell(f)) > 0 && fseek(f, 0, SEEK_SET) == 0 &&
            (g_rom_data = malloc((size_t)len)) && fread(g_rom_data, 1, (size_t)len, f) == (size_t)len) {
            info.data = g_rom_data;
            info.size = (size_t)len;
        }
        if (f)
            fclose(f);
    }
    if ((!sys.need_fullpath && !info.data) || !g_core->load_game(&info)) {
        free(g_rom_data);
        g_rom_data = NULL;
        g_core->deinit();
        g_core = NULL;
        snprintf(why, why_len, "%s could not load this game.",
                 game->system == NB_GBA ? "The Game Boy Advance core" : "The Game Boy Color core");
        nb_test_log("[GBA-FAIL] %s: %s", game->title, why);
        return false;
    }
    nb_test_log("[GBA-LOADED] %s (%s) in %.2fs", game->title, g_core->name, nb_now() - t);
    saves_load();
    reset_clock();
    g_show_every = 1;
    g_running = true;
    g_paused = false;
    g_timer = ((id (*)(id, SEL, double, id, SEL, id, BOOL))objc_msgSend)(
        C("NSTimer"), S("scheduledTimerWithTimeInterval:target:selector:userInfo:repeats:"),
        1.0 / 60.0, ticker(), S("tick:"), NULL, 1);
    return true;
}

void nb_host_stop(void)
{
    if (!g_running)
        return;
    if (g_timer) {
        MSG(g_timer, "invalidate");
        g_timer = NULL;
    }
    nb_host_save_now();
    g_running = false;
    g_core->unload_game();
    g_core->deinit();
    free(g_rom_data);                   /* only after the core let go of it */
    g_rom_data = NULL;
    for (unsigned i = 0; i < NSAVES; i++) {
        free(g_saves[i].copy);
        g_saves[i].copy = NULL;
    }
    nb_test_log("nanoboy: stopped %s", g_game.title);
    g_core = NULL;
}

void nb_host_pause(bool paused)
{
    if (!g_running || paused == g_paused)
        return;
    g_paused = paused;
    if (paused) {
        nb_host_save_now();
        nb_controls_release_all();
    } else {
        /* resume without a burst of catch-up frames */
        g_base = nb_now() - (double)g_emulated / GB_FPS;
    }
}
