/*
 * ui.c -- NanoBoy's screens, built from stock iPhone OS 3 UIKit parts so they
 * look and behave like the system's own apps. GPL-2.0.
 *
 *   Library (plain table, games grouped by system)  --Settings-->  Settings
 *   Settings (grouped)  -->  Frame Rate (checkmarks), Calibrate Touch, About
 *   Game (full screen, status bar hidden); its Menu button opens an action
 *   sheet: Resume / Settings / Quit Game.
 */
#include <stdio.h>
#include <string.h>

#include "nb.h"

#define MAX_GAMES 64
#define APP_VERSION "1.0"

static id g_window, g_nav;
static bool g_settings_modal;           /* Settings opened from a game: Done closes it */
static id g_settings_vc;                /* that Settings' navigation controller */
static struct nb_game g_games[MAX_GAMES];
static int g_ngames;

/* ------------------------------------------------------------------ helpers */

static id app(void) { return MSG(C("UIApplication"), "sharedApplication"); }

#ifndef NB_STATUS_BAR
#define NB_STATUS_BAR 1                 /* status bar in menus, hidden while playing */
#endif
static void status_bar_hidden(bool hidden)
{
    if (!NB_STATUS_BAR)
        return;
    ((void (*)(id, SEL, BOOL, BOOL))objc_msgSend)(app(), S("setStatusBarHidden:animated:"),
                                                 hidden, 1);
}

static unsigned ip_section(id ip) { return MSG_UINT(ip, "section"); }
static unsigned ip_row(id ip) { return MSG_UINT(ip, "row"); }

/* A reusable cell; style/identifier pairs are fixed per screen. */
static id cell_for(id table, int style, const char *ident)
{
    id c = MSG1(table, "dequeueReusableCellWithIdentifier:", nb_str(ident));
    if (!c) {
        c = ((id (*)(id, SEL, int, id))objc_msgSend)(MSG(C("UITableViewCell"), "alloc"),
                                                    S("initWithStyle:reuseIdentifier:"),
                                                    style, nb_str(ident));
        MSG(c, "autorelease");
    }
    MSG_INT(c, "setAccessoryType:", UITableViewCellAccessoryNone);
    MSG1(c, "setAccessoryView:", NULL);
    id own = MSG_INT(MSG(c, "contentView"), "viewWithTag:", 1001);
    if (own)
        MSG1(own, "setText:", NULL);
    MSG_INT(c, "setSelectionStyle:", 1 /* blue */);
    id label = MSG(c, "textLabel");
    MSG_INT(label, "setTextAlignment:", UITextAlignmentLeft);
    MSG1(label, "setTextColor:", MSG(C("UIColor"), "blackColor"));
    return c;
}

static void set_text(id cell, const char *text)
{
    MSG1(MSG(cell, "textLabel"), "setText:", nb_str(text));
}

/* A label of our own in the cell's content view (iPhone OS 3's Value1 and
 * Subtitle layouts do not show their detail text at this screen width). */
static id own_label(id cell, int tag, CGRect r, float size, bool bold, id color, int align)
{
    id content = MSG(cell, "contentView");
    id l = MSG_INT(content, "viewWithTag:", tag);
    if (!l) {
        l = MSG_RECT(MSG(C("UILabel"), "alloc"), "initWithFrame:", r);
        MSG_INT(l, "setTag:", tag);
        MSG1(l, "setBackgroundColor:", MSG(C("UIColor"), "clearColor"));
        MSG1(l, "setFont:", MSG_FLOAT(C("UIFont"), bold ? "boldSystemFontOfSize:" : "systemFontOfSize:", size));
        MSG1(l, "setTextColor:", color);
        MSG1(l, "setHighlightedTextColor:", MSG(C("UIColor"), "whiteColor"));
        MSG_INT(l, "setTextAlignment:", align);
        MSG_INT(l, "setAutoresizingMask:", align == UITextAlignmentLeft ? 2 /* flexible width */
                                                                         : 1 /* flexible left margin */);
        MSG1(content, "addSubview:", l);
        MSG(l, "release");
    }
    return l;
}

/* The value on the right of a settings row, in iPhone OS 3's blue-grey. */
static void set_value(id cell, const char *value)
{
    CGRect b;
    objc_msgSend_stret(&b, MSG(cell, "contentView"), S("bounds"));
    id l = own_label(cell, 1001, nb_rect(b.size.w - 108, 0, 100, b.size.h), 17, false,
                     nb_rgb(0.22f, 0.33f, 0.53f), 2 /* right */);
    MSG1(l, "setText:", value ? nb_str(value) : NULL);
}

static id new_table_controller(const char *cls, int style, const char *title)
{
    id vc = MSG_INT(MSG(C(cls), "alloc"), "initWithStyle:", style);
    MSG1(vc, "setTitle:", nb_str(title));
    return vc;                          /* +1 */
}

static id settings_nav(void);

/* Pushes onto the navigation controller on screen (the in-game Settings has its own). */
static void push(id vc)
{
    MSG_ID_BOOL(settings_nav(), "pushViewController:animated:", vc, 1);
    MSG(vc, "release");
}

static void alert(const char *title, const char *message)
{
    id a = ((id (*)(id, SEL, id, id, id, id, id))objc_msgSend)(
        MSG(C("UIAlertView"), "alloc"), S("initWithTitle:message:delegate:cancelButtonTitle:otherButtonTitles:"),
        nb_str(title), nb_str(message), NULL, nb_str("OK"), NULL);
    MSG(a, "show");
    MSG(a, "release");
}

static void deselect(id table)
{
    id ip = MSG(table, "indexPathForSelectedRow");
    if (ip)
        MSG_ID_BOOL(table, "deselectRowAtIndexPath:animated:", ip, 1);
}

/* ============================================================ the game screen */

/* The game screen goes straight onto the window, full screen (a modal view
 * controller on this port left the picture undrawn and 20 px low). Its
 * controller only owns the Menu button and the action sheet. */
static id g_game_ctl, g_game_view;
static struct nb_game g_current;
static bool g_menu_open;                /* the Menu sheet or Settings is showing */
static bool g_slept;                    /* paused because the iPod went to sleep */
static bool g_active = true;            /* between did-become-active and will-resign */

static void quit_game(void)
{
    /* a game opened moments ago may not have started yet */
    MSG1(C("NSObject"), "cancelPreviousPerformRequestsWithTarget:", g_game_ctl);
    nb_host_stop();
    g_menu_open = g_slept = false;
    MSG_BOOL(app(), "setIdleTimerDisabled:", 0);
    status_bar_hidden(false);
    MSG(g_game_view, "removeFromSuperview");
    MSG(g_game_view, "release");
    g_game_view = NULL;
    MSG_BOOL(MSG(g_nav, "view"), "setHidden:", 0);
}

static void show_settings_modally(void);

static void game_show_menu(id self, SEL _cmd, id sender)
{
    (void)_cmd; (void)sender;
    if (g_menu_open || !g_game_view)
        return;
    g_menu_open = true;
    nb_host_pause(true);                /* also saves and lets go of every button */
    const char *title = "Progress since your last in-game save is lost when you quit.";
    id sheet = ((id (*)(id, SEL, id, id, id, id, id, id))objc_msgSend)(
        MSG(C("UIActionSheet"), "alloc"),
        S("initWithTitle:delegate:cancelButtonTitle:destructiveButtonTitle:otherButtonTitles:"),
        nb_str(title), self, nb_str("Resume"), nb_str("Quit Game"), nb_str("Settings"), NULL);
    MSG_INT(sheet, "setActionSheetStyle:", 2 /* black translucent, over a game */);
    MSG1(sheet, "showInView:", g_game_view);
    MSG(sheet, "release");
}

static void game_sheet_clicked(id self, SEL _cmd, id sheet, int index)
{
    (void)self; (void)_cmd;
    if (index == ((int (*)(id, SEL))objc_msgSend)(sheet, S("destructiveButtonIndex"))) {
        quit_game();
    } else if (index == ((int (*)(id, SEL))objc_msgSend)(sheet, S("cancelButtonIndex"))) {
        g_menu_open = false;
        nb_host_pause(false);
    } else {
        show_settings_modally();        /* stays paused until it closes */
    }
}

/* Runs on the next turn of the run loop, so the row's highlight is drawn first. */
static void game_start(id self, SEL _cmd, id unused)
{
    (void)self; (void)_cmd; (void)unused;
    if (!g_game_view || nb_host_running())
        return;
    char why[160];
    if (!nb_host_start(&g_current, why, sizeof(why))) {
        quit_game();
        alert("Can\xe2\x80\x99t Open Game", why);
        return;
    }
    if (g_menu_open || g_slept)         /* Menu was opened while it loaded */
        nb_host_pause(true);
}

/* Settings closed: show the game again and carry on. */
static void game_resume_after_settings(id self, SEL _cmd, id unused)
{
    (void)self; (void)_cmd; (void)unused;
    if (!g_game_view)
        return;
    MSG_BOOL(MSG(g_nav, "view"), "setHidden:", 1);
    MSG_BOOL(MSG(MSG(g_nav, "topViewController"), "view"), "setHidden:", 0);
    MSG_BOOL(g_game_view, "setHidden:", 0);
    g_menu_open = false;
    if (!g_active) {                    /* the iPod went to sleep meanwhile */
        g_slept = true;
        return;
    }
    nb_host_pause(false);
}

static void open_game(const struct nb_game *g)
{
    if (g_game_view)
        return;
    g_current = *g;
    g_menu_open = g_slept = false;
    status_bar_hidden(true);
    MSG_BOOL(app(), "setIdleTimerDisabled:", 1);   /* no auto-lock while playing */
    g_game_view = nb_game_view_create(g->system, g_game_ctl, S("showMenu:"));
    MSG_RECT(g_game_view, "setFrame:", nb_rect(0, 0, 240, 432));
    MSG1(g_window, "addSubview:", g_game_view);
    /* nothing under the game: the display only has the game to composite */
    MSG_BOOL(MSG(g_nav, "view"), "setHidden:", 1);
    ((id (*)(id, SEL, SEL, id, double))objc_msgSend)(g_game_ctl,
        S("performSelector:withObject:afterDelay:"), S("start:"), NULL, 0.3);
}

/* Sleep/Wake: pause (and save) while the screen is off; on waking, show the
 * Menu rather than dropping the player straight back into the action. */
static void will_resign_active(id self, SEL _cmd, id application)
{
    (void)self; (void)_cmd; (void)application;
    g_active = false;
    if (g_game_view && !g_menu_open) {
        g_slept = true;
        nb_host_pause(true);
    }
}

static void did_become_active(id self, SEL _cmd, id application)
{
    (void)self; (void)_cmd; (void)application;
    g_active = true;
    if (g_game_view && g_slept && !g_menu_open) {
        g_slept = false;
        if (nb_host_running())          /* (still loading: start: carries on normally) */
            game_show_menu(g_game_ctl, NULL, NULL);
    }
}

/* ============================================================== the library */

/* Sections: one per system that has games, GBA first. */
static int lib_sections(enum nb_system *out)
{
    int n = 0;
    for (int s = NB_GBA; s <= NB_GBC; s++)
        for (int i = 0; i < g_ngames; i++)
            if ((int)g_games[i].system == s) { out[n++] = (enum nb_system)s; break; }
    return n;
}

static const struct nb_game *lib_game(unsigned section, unsigned row)
{
    enum nb_system secs[2];
    int ns = lib_sections(secs);
    if ((int)section >= ns)
        return NULL;
    unsigned k = 0;
    for (int i = 0; i < g_ngames; i++)
        if (g_games[i].system == secs[section] && k++ == row)
            return &g_games[i];
    return NULL;
}

static int lib_num_sections(id self, SEL _cmd, id table)
{
    (void)self; (void)_cmd; (void)table;
    enum nb_system secs[2];
    int n = lib_sections(secs);
    return n ? n : 1;
}

static int lib_num_rows(id self, SEL _cmd, id table, int section)
{
    (void)self; (void)_cmd; (void)table;
    enum nb_system secs[2];
    int ns = lib_sections(secs), n = 0;
    if (section >= ns)
        return 0;
    for (int i = 0; i < g_ngames; i++)
        if (g_games[i].system == secs[section])
            n++;
    return n;
}

static id lib_header(id self, SEL _cmd, id table, int section)
{
    (void)self; (void)_cmd; (void)table;
    enum nb_system secs[2];
    int ns = lib_sections(secs);
    return section < ns ? nb_str(nb_system_name(secs[section])) : NULL;
}

/* Plain tables draw section footers as bars, so the note is a footer view. */
static id lib_footer_view(void)
{
    enum nb_system secs[2];
    const char *text = lib_sections(secs) == 0
        ? "No games yet. Add .gba, .gbc or .gb files to the app\xe2\x80\x99s Games folder."
        : "Your in-game saves are kept until the iPod restarts.";
    id l = MSG_RECT(MSG(C("UILabel"), "alloc"), "initWithFrame:", nb_rect(0, 0, 240, 64));
    MSG1(l, "setText:", nb_str(text));
    MSG_INT(l, "setNumberOfLines:", 3);
    MSG_INT(l, "setTextAlignment:", UITextAlignmentCenter);
    MSG1(l, "setFont:", MSG_FLOAT(C("UIFont"), "systemFontOfSize:", 13.0f));
    MSG1(l, "setTextColor:", nb_color(0.45f, 1));
    MSG1(l, "setBackgroundColor:", MSG(C("UIColor"), "clearColor"));
    return l;                           /* +1 */
}

static id lib_cell(id self, SEL _cmd, id table, id ip)
{
    (void)self; (void)_cmd;
    id c = cell_for(table, UITableViewCellStyleDefault, "game");
    const struct nb_game *g = lib_game(ip_section(ip), ip_row(ip));
    CGRect b;
    objc_msgSend_stret(&b, MSG(c, "contentView"), S("bounds"));
    id title = own_label(c, 1002, nb_rect(10, 7, b.size.w - 20, 22), 17, true,
                         MSG(C("UIColor"), "blackColor"), UITextAlignmentLeft);
    id sub = own_label(c, 1003, nb_rect(10, 29, b.size.w - 20, 18), 14, false,
                       nb_color(0.45f, 1), UITextAlignmentLeft);
    /* "The Legend of Zelda: The Minish Cap" -> two lines at the colon */
    char head[128] = "", tail[128] = "";
    if (g) {
        const char *colon = strstr(g->title, ": ");
        if (colon) {
            snprintf(head, sizeof(head), "%.*s", (int)(colon - g->title), g->title);
            snprintf(tail, sizeof(tail), "%s", colon + 2);
        } else {
            snprintf(head, sizeof(head), "%s", g->title);
        }
    }
    MSG1(title, "setText:", nb_str(head));
    MSG1(sub, "setText:", nb_str(tail));
    /* a title without a subtitle sits in the middle of the row */
    MSG_RECT(title, "setFrame:", nb_rect(10, tail[0] ? 7 : 16, b.size.w - 20, 22));
    return c;
}

static void lib_select(id self, SEL _cmd, id table, id ip)
{
    (void)self; (void)_cmd;
    const struct nb_game *g = lib_game(ip_section(ip), ip_row(ip));
    deselect(table);
    if (g)
        open_game(g);
}

static void lib_show_settings(id self, SEL _cmd, id sender)
{
    (void)self; (void)_cmd; (void)sender;
    g_settings_modal = false;
    push(new_table_controller("NBSettingsController", UITableViewStyleGrouped, "Settings"));
}

static void lib_view_did_load(id self, SEL _cmd)
{
    struct objc_super sup = { self, objc_getClass("UITableViewController") };
    ((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&sup, _cmd);
    id button = ((id (*)(id, SEL, id, int, id, SEL))objc_msgSend)(
        MSG(C("UIBarButtonItem"), "alloc"), S("initWithTitle:style:target:action:"),
        nb_str("Settings"), UIBarButtonItemStyleBordered, self, S("showSettings:"));
    MSG1(MSG(self, "navigationItem"), "setRightBarButtonItem:", button);
    MSG(button, "release");
    id table = MSG(self, "tableView");
    MSG_FLOAT(table, "setRowHeight:", 54.0f);
    id foot = lib_footer_view();
    MSG1(table, "setTableFooterView:", foot);
    MSG(foot, "release");
}

/* ============================================================= settings */


/* "6 px up and 2 px left", leaving out a direction that rounds to 0 */
static void shift_text(float dx, float dy, char *out, size_t len)
{
    int ix = (int)(dx < 0 ? -dx + 0.5f : dx + 0.5f), iy = (int)(dy < 0 ? -dy + 0.5f : dy + 0.5f);
    char h[32] = "", v[32] = "";
    if (iy)
        snprintf(v, sizeof(v), "%d px %s", iy, dy < 0 ? "up" : "down");
    if (ix)
        snprintf(h, sizeof(h), "%d px %s", ix, dx < 0 ? "left" : "right");
    snprintf(out, len, "%s%s%s", v, (ix && iy) ? " and " : "", h);
}

static const char *frame_rate_name(int mode)
{
    static const char *const names[] = { "Automatic", "60 fps", "30 fps", "20 fps" };
    return names[mode < 0 || mode > 3 ? 0 : mode];
}

/* Grouped-table footers with side margins (the system's own run edge to edge
 * on a 240-pixel screen). */
#define FOOTER_MARGIN 16.0f
#define FOOTER_FONT 14.0f

static CGSize footer_size(const char *text)
{
    CGSize max = { 240 - 2 * FOOTER_MARGIN, 1000 }, size;
    ((void (*)(CGSize *, id, SEL, id, CGSize, int))objc_msgSend_stret)(
        &size, nb_str(text), S("sizeWithFont:constrainedToSize:lineBreakMode:"),
        MSG_FLOAT(C("UIFont"), "systemFontOfSize:", FOOTER_FONT), max, 0 /* word wrap */);
    return size;
}

static id footer_view(const char *text)
{
    if (!text)
        return NULL;
    CGSize size = footer_size(text);
    id v = MSG_RECT(MSG(C("UIView"), "alloc"), "initWithFrame:", nb_rect(0, 0, 240, size.h + 16));
    id l = MSG_RECT(MSG(C("UILabel"), "alloc"), "initWithFrame:",
                    nb_rect(FOOTER_MARGIN, 6, 240 - 2 * FOOTER_MARGIN, size.h));
    MSG1(l, "setText:", nb_str(text));
    MSG_INT(l, "setNumberOfLines:", 0);
    MSG_INT(l, "setTextAlignment:", UITextAlignmentCenter);
    MSG1(l, "setFont:", MSG_FLOAT(C("UIFont"), "systemFontOfSize:", FOOTER_FONT));
    MSG1(l, "setTextColor:", nb_rgb(0.30f, 0.34f, 0.42f));       /* grouped-table footer grey */
    MSG1(l, "setShadowColor:", MSG(C("UIColor"), "whiteColor"));
    MSG1(l, "setBackgroundColor:", MSG(C("UIColor"), "clearColor"));
    CGSize shadow = { 0, 1 };
    ((void (*)(id, SEL, CGSize))objc_msgSend)(l, S("setShadowOffset:"), shadow);
    MSG1(v, "addSubview:", l);
    MSG(l, "release");
    MSG(v, "autorelease");
    return v;
}

static float footer_height(const char *text)
{
    return text ? footer_size(text).h + 16 : 0;
}

enum { SET_DISPLAY, SET_CONTROLS, SET_RESET, SET_ABOUT };

/* Reset Calibration has its own group, only while a calibration is in use. */
static int set_section_kind(int section)
{
    if (section < SET_RESET)
        return section;
    return nb_cal_is_default() ? section + 1 : section;
}

static int set_num_sections(id self, SEL _cmd, id table)
{
    (void)self; (void)_cmd; (void)table;
    return nb_cal_is_default() ? 3 : 4;
}

static int set_num_rows(id self, SEL _cmd, id table, int section)
{
    (void)self; (void)_cmd; (void)table;
    return set_section_kind(section) == SET_DISPLAY ? 2 : 1;
}

static id set_header(id self, SEL _cmd, id table, int section)
{
    (void)self; (void)_cmd; (void)table;
    int k = set_section_kind(section);
    return k == SET_DISPLAY ? nb_str("Display") : k == SET_CONTROLS ? nb_str("Controls") : NULL;
}

static const char *set_footer_text(int section, char *buf, size_t len)
{
    int k = set_section_kind(section);
    if (k == SET_DISPLAY)
        return "Shows the game\xe2\x80\x99s frame rate in a corner of the screen.";
    if (k == SET_CONTROLS) {
        if (nb_cal_is_default())
            return "Calibrate if buttons respond a little away from where you touch.";
        float ax, bx, ay, by;
        nb_cal_get(&ax, &bx, &ay, &by);
        float dx = ax * 120 + bx - 120, dy = ay * 216 + by - 216;   /* mid-screen */
        char shift[80];
        shift_text(dx, dy, shift, sizeof(shift));
        snprintf(buf, len, shift[0] ? "Touches are moved %s." : "Touches are not moved.", shift);
        return buf;
    }
    return NULL;
}

static id set_footer_view(id self, SEL _cmd, id table, int section)
{
    (void)self; (void)_cmd; (void)table;
    char buf[160];
    return footer_view(set_footer_text(section, buf, sizeof(buf)));
}

static float set_footer_height(id self, SEL _cmd, id table, int section)
{
    (void)self; (void)_cmd; (void)table;
    char buf[160];
    return footer_height(set_footer_text(section, buf, sizeof(buf)));
}

static void set_stats_changed(id self, SEL _cmd, id sw)
{
    (void)self; (void)_cmd;
    nb_pref_set_int(PREF_SHOW_STATS, MSG_RBOOL(sw, "isOn") ? 1 : 0);
}

static id set_cell(id self, SEL _cmd, id table, id ip)
{
    (void)_cmd;
    int k = set_section_kind((int)ip_section(ip));
    unsigned r = ip_row(ip);
    id c;
    if (k == SET_DISPLAY && r == 0) {
        c = cell_for(table, UITableViewCellStyleDefault, "value");
        MSG_INT(c, "setAccessoryType:", UITableViewCellAccessoryDisclosureIndicator);
        set_text(c, "Frame Rate");
        set_value(c, frame_rate_name(nb_pref_int(PREF_FRAME_RATE, 0)));
    } else if (k == SET_DISPLAY) {
        c = cell_for(table, UITableViewCellStyleDefault, "switch");
        set_text(c, "Show Stats");
        id sw = MSG_RECT(MSG(C("UISwitch"), "alloc"), "initWithFrame:", nb_rect(0, 0, 94, 27));
        MSG_BOOL(sw, "setOn:", nb_pref_int(PREF_SHOW_STATS, 0) != 0);
        ((void (*)(id, SEL, id, SEL, unsigned))objc_msgSend)(sw, S("addTarget:action:forControlEvents:"),
                                                            self, S("statsChanged:"),
                                                            UIControlEventValueChanged);
        MSG1(c, "setAccessoryView:", sw);
        MSG(sw, "release");
        MSG_INT(c, "setSelectionStyle:", UITableViewCellSelectionStyleNone);
    } else if (k == SET_CONTROLS) {
        c = cell_for(table, UITableViewCellStyleDefault, "plain");
        set_text(c, "Calibrate Touch");
        MSG_INT(c, "setAccessoryType:", UITableViewCellAccessoryDisclosureIndicator);
    } else if (k == SET_RESET) {
        c = cell_for(table, UITableViewCellStyleDefault, "plain");
        set_text(c, "Reset Calibration");
        MSG_INT(MSG(c, "textLabel"), "setTextAlignment:", UITextAlignmentCenter);
    } else {
        c = cell_for(table, UITableViewCellStyleDefault, "plain");
        set_text(c, "About NanoBoy");
        MSG_INT(c, "setAccessoryType:", UITableViewCellAccessoryDisclosureIndicator);
    }
    return c;
}

static void open_calibration(void);
static void close_calibration(void);

static void set_select(id self, SEL _cmd, id table, id ip)
{
    (void)_cmd;
    int k = set_section_kind((int)ip_section(ip));
    unsigned r = ip_row(ip);
    if (k == SET_DISPLAY && r == 0) {
        push(new_table_controller("NBFrameRateController", UITableViewStyleGrouped, "Frame Rate"));
    } else if (k == SET_DISPLAY) {
        deselect(table);
    } else if (k == SET_CONTROLS) {
        deselect(table);
        open_calibration();
    } else if (k == SET_RESET) {
        /* like Settings > General > Reset: confirm with a red button */
        id sheet = ((id (*)(id, SEL, id, id, id, id, id))objc_msgSend)(
            MSG(C("UIActionSheet"), "alloc"),
            S("initWithTitle:delegate:cancelButtonTitle:destructiveButtonTitle:otherButtonTitles:"),
            nb_str("Touches will no longer be adjusted."), self, nb_str("Cancel"),
            nb_str("Reset Calibration"), NULL);
        MSG1(sheet, "showInView:", MSG(settings_nav(), "view"));
        MSG(sheet, "release");
    } else {
        push(new_table_controller("NBAboutController", UITableViewStyleGrouped, "About"));
    }
}

static void set_sheet_clicked(id self, SEL _cmd, id sheet, int index)
{
    (void)_cmd;
    id table = MSG(self, "tableView");
    deselect(table);
    if (index == ((int (*)(id, SEL))objc_msgSend)(sheet, S("destructiveButtonIndex"))) {
        nb_cal_set(1, 0, 1, 0);
        MSG(table, "reloadData");
    }
}

static void set_view_will_appear(id self, SEL _cmd, BOOL animated)
{
    struct objc_super sup = { self, objc_getClass("UITableViewController") };
    ((void (*)(struct objc_super *, SEL, BOOL))objc_msgSendSuper)(&sup, _cmd, animated);
    MSG(MSG(self, "tableView"), "reloadData");    /* values changed on a sub-screen */
}

static void set_done(id self, SEL _cmd, id sender)
{
    (void)self; (void)_cmd; (void)sender;
    g_settings_modal = false;
    status_bar_hidden(true);
    /* black behind Settings as it slides away, not a flash of the library */
    MSG_BOOL(MSG(MSG(g_nav, "topViewController"), "view"), "setHidden:", 1);
    MSG_BOOL(g_nav, "dismissModalViewControllerAnimated:", 1);
    /* once it has slid away, the game comes back and carries on */
    ((id (*)(id, SEL, SEL, id, double))objc_msgSend)(g_game_ctl,
        S("performSelector:withObject:afterDelay:"), S("resumeAfterSettings:"), NULL, 0.4);
}

/* From a game: a navigation controller of its own, with Done, sliding up
 * over the game. */
static void show_settings_modally(void)
{
    id vc = new_table_controller("NBSettingsController", UITableViewStyleGrouped, "Settings");
    id done = ((id (*)(id, SEL, int, id, SEL))objc_msgSend)(
        MSG(C("UIBarButtonItem"), "alloc"), S("initWithBarButtonSystemItem:target:action:"),
        UIBarButtonSystemItemDone, vc, S("done:"));
    MSG1(MSG(vc, "navigationItem"), "setRightBarButtonItem:", done);
    MSG(done, "release");
    id nav = MSG1(MSG(C("UINavigationController"), "alloc"), "initWithRootViewController:", vc);
    MSG(vc, "release");
    g_settings_modal = true;
    g_settings_vc = nav;
    /* the game view sits on the window above everything: step it aside */
    MSG_BOOL(g_game_view, "setHidden:", 1);
    MSG_BOOL(MSG(g_nav, "view"), "setHidden:", 0);
    status_bar_hidden(false);
    MSG_ID_BOOL(g_nav, "presentModalViewController:animated:", nav, 1);
    MSG(nav, "release");
}

/* Sub-screens push onto whichever navigation controller shows Settings. */
static id settings_nav(void)
{
    return g_settings_modal && g_settings_vc ? g_settings_vc : g_nav;
}

/* ============================================================ frame rate */

static int fr_num_sections(id self, SEL _cmd, id table) { (void)self; (void)_cmd; (void)table; return 1; }
static int fr_num_rows(id self, SEL _cmd, id table, int section) { (void)self; (void)_cmd; (void)table; (void)section; return 4; }

#define FR_FOOTER "How often the screen is redrawn, at most. Fewer frames leave more " \
                  "time to run the game, which keeps its normal speed either way. " \
                  "Automatic adjusts as you play."

static id fr_footer_view(id self, SEL _cmd, id table, int section)
{
    (void)self; (void)_cmd; (void)table; (void)section;
    return footer_view(FR_FOOTER);
}

static float fr_footer_height(id self, SEL _cmd, id table, int section)
{
    (void)self; (void)_cmd; (void)table; (void)section;
    return footer_height(FR_FOOTER);
}

static id fr_cell(id self, SEL _cmd, id table, id ip)
{
    (void)self; (void)_cmd;
    unsigned r = ip_row(ip);
    id c = cell_for(table, UITableViewCellStyleDefault, "plain");
    set_text(c, frame_rate_name((int)r));
    MSG_INT(c, "setAccessoryType:", (int)r == nb_pref_int(PREF_FRAME_RATE, 0)
            ? UITableViewCellAccessoryCheckmark : UITableViewCellAccessoryNone);
    return c;
}

static void fr_select(id self, SEL _cmd, id table, id ip)
{
    (void)self; (void)_cmd;
    nb_pref_set_int(PREF_FRAME_RATE, (int)ip_row(ip));
    deselect(table);
    MSG(table, "reloadData");
}

/* ================================================================= about */

static int ab_num_sections(id self, SEL _cmd, id table) { (void)self; (void)_cmd; (void)table; return 2; }
static int ab_num_rows(id self, SEL _cmd, id table, int section) { (void)self; (void)_cmd; (void)table; return section == 0 ? 1 : 2; }

static id ab_header(id self, SEL _cmd, id table, int section)
{
    (void)self; (void)_cmd; (void)table;
    return section == 1 ? nb_str("Emulation") : NULL;
}

#define AB_FOOTER "NanoBoy, gpSP and Gambatte are free software under the GNU General " \
                  "Public License, version 2. Their licenses are included in the app."

static id ab_footer_view(id self, SEL _cmd, id table, int section)
{
    (void)self; (void)_cmd; (void)table;
    return section == 1 ? footer_view(AB_FOOTER) : NULL;
}

static float ab_footer_height(id self, SEL _cmd, id table, int section)
{
    (void)self; (void)_cmd; (void)table;
    return section == 1 ? footer_height(AB_FOOTER) : 0;
}

static id ab_cell(id self, SEL _cmd, id table, id ip)
{
    (void)self; (void)_cmd;
    id c = cell_for(table, UITableViewCellStyleDefault, "value");
    MSG_INT(c, "setSelectionStyle:", UITableViewCellSelectionStyleNone);
    if (ip_section(ip) == 0) {
        set_text(c, "Version");
        set_value(c, APP_VERSION);
    } else if (ip_row(ip) == 0) {
        set_text(c, "GBA");
        set_value(c, "gpSP");
    } else {
        set_text(c, "GBC and GB");
        set_value(c, "Gambatte");
    }
    return c;
}

/* ============================================================ calibration */

#define CAL_N 5
static const CGPoint kTargets[CAL_N] = {
    { 40, 60 }, { 200, 60 }, { 120, 216 }, { 40, 340 }, { 200, 340 },
};
static int g_cal_step;                  /* 0..CAL_N-1: target; CAL_N: result */
static CGPoint g_cal_got[CAL_N];
static float g_cal_fit[4];
static bool g_cal_ok;
static id g_cal_label, g_cal_h, g_cal_v, g_cal_ring, g_cal_dot, g_cal_left, g_cal_right;

static id cal_plain(id parent, CGRect r, id color, float radius)
{
    id v = MSG_RECT(MSG(C("UIView"), "alloc"), "initWithFrame:", r);
    MSG1(v, "setBackgroundColor:", color);
    MSG_BOOL(v, "setUserInteractionEnabled:", 0);
    if (radius > 0)
        MSG_FLOAT(MSG(v, "layer"), "setCornerRadius:", radius);
    MSG1(parent, "addSubview:", v);
    MSG(v, "release");
    return v;
}

static void cal_button(id b, const char *title, bool visible)
{
    ((void (*)(id, SEL, id, unsigned))objc_msgSend)(b, S("setTitle:forState:"), nb_str(title), 0);
    MSG_BOOL(b, "setHidden:", !visible);
}

static void cal_show(void)
{
    char text[200];
    if (g_cal_step < CAL_N) {
        CGPoint t = kTargets[g_cal_step];
        MSG_RECT(g_cal_h, "setFrame:", nb_rect(t.x - 22, t.y - 1, 44, 2));
        MSG_RECT(g_cal_v, "setFrame:", nb_rect(t.x - 1, t.y - 22, 2, 44));
        MSG_RECT(g_cal_ring, "setFrame:", nb_rect(t.x - 12, t.y - 12, 24, 24));
        MSG_BOOL(g_cal_ring, "setHidden:", 0);
        snprintf(text, sizeof(text), "Tap the center of each target with the part of your "
                 "finger you aim with.\n%d of %d", g_cal_step + 1, CAL_N);
        cal_button(g_cal_left, "Cancel", true);
        cal_button(g_cal_right, "", false);
    } else {
        MSG_RECT(g_cal_h, "setFrame:", nb_rect(-50, -50, 1, 1));
        MSG_RECT(g_cal_v, "setFrame:", nb_rect(-50, -50, 1, 1));
        MSG_BOOL(g_cal_ring, "setHidden:", 1);
        MSG_BOOL(g_cal_dot, "setHidden:", 1);
        if (g_cal_ok) {
            /* what will change, at the middle of the screen */
            float dx = g_cal_fit[0] * 120 + g_cal_fit[1] - 120;
            float dy = g_cal_fit[2] * 216 + g_cal_fit[3] - 216;
            char shift[80];
            shift_text(dx, dy, shift, sizeof(shift));
            if (!shift[0])
                snprintf(text, sizeof(text), "Your touches already land where you aim. "
                         "Nothing needs adjusting.");
            else
                snprintf(text, sizeof(text), "Touches will be moved %s.", shift);
        } else {
            snprintf(text, sizeof(text), "Those taps were too far apart to use. Try again, "
                     "tapping each target as precisely as you can.");
        }
        cal_button(g_cal_left, "Try Again", true);
        cal_button(g_cal_right, g_cal_ok ? "Done" : "Cancel", true);
    }
    MSG1(g_cal_label, "setText:", nb_str(text));
}

/* Least squares t = a * r + b over the CAL_N taps of one axis. */
static void cal_fit(const float *r, const float *t, float *a, float *b)
{
    float sr = 0, st = 0, srr = 0, srt = 0;
    for (int i = 0; i < CAL_N; i++) {
        sr += r[i]; st += t[i]; srr += r[i] * r[i]; srt += r[i] * t[i];
    }
    float d = CAL_N * srr - sr * sr;
    *a = d != 0 ? (CAL_N * srt - sr * st) / d : 1;
    *b = (st - *a * sr) / CAL_N;
}

static void cal_finish(void)
{
    float rx[CAL_N], ry[CAL_N], tx[CAL_N], ty[CAL_N], ax, bx, ay, by, before = 0, after = 0;
    for (int i = 0; i < CAL_N; i++) {
        rx[i] = g_cal_got[i].x; ry[i] = g_cal_got[i].y;
        tx[i] = kTargets[i].x; ty[i] = kTargets[i].y;
    }
    cal_fit(rx, tx, &ax, &bx);
    cal_fit(ry, ty, &ay, &by);
    for (int i = 0; i < CAL_N; i++) {
        float ex = rx[i] - tx[i], ey = ry[i] - ty[i];
        float fx = ax * rx[i] + bx - tx[i], fy = ay * ry[i] + by - ty[i];
        before += __builtin_sqrtf(ex * ex + ey * ey) / CAL_N;
        after += __builtin_sqrtf(fx * fx + fy * fy) / CAL_N;
    }
    g_cal_ok = ax > 0.85f && ax < 1.15f && ay > 0.85f && ay < 1.15f &&
               bx > -40 && bx < 40 && by > -40 && by < 40;
    /* kept until Done: Cancel and Try Again leave the calibration alone */
    g_cal_fit[0] = ax; g_cal_fit[1] = bx; g_cal_fit[2] = ay; g_cal_fit[3] = by;
    nb_test_log("[GBA-CAL] x = %.3f * x + %.1f, y = %.3f * y + %.1f, error %.1f -> %.1f px%s",
           ax, bx, ay, by, before, after, g_cal_ok ? "" : " (rejected)");
    (void)before; (void)after;
}

static void cal_touches(id self, SEL _cmd, id set, id event)
{
    (void)_cmd; (void)event;
    if (g_cal_step >= CAL_N)
        return;
    id touch = MSG(set, "anyObject");
    CGPoint p;
    objc_msgSend_stret(&p, touch, S("locationInView:"), self);
    g_cal_got[g_cal_step] = p;          /* raw: calibration is measured uncorrected */
    MSG_RECT(g_cal_dot, "setFrame:", nb_rect(p.x - 4, p.y - 4, 8, 8));
    MSG_BOOL(g_cal_dot, "setHidden:", 0);
    if (++g_cal_step == CAL_N)
        cal_finish();
    cal_show();
}

static void cal_left(id self, SEL _cmd, id sender)
{
    (void)self; (void)_cmd; (void)sender;
    if (g_cal_step < CAL_N) {           /* Cancel */
        close_calibration();
        return;
    }
    g_cal_step = 0;                     /* Try Again */
    MSG_BOOL(g_cal_dot, "setHidden:", 1);
    cal_show();
}

/* Done (applies the new calibration) or, after a rejected one, Cancel */
static void cal_right(id self, SEL _cmd, id sender)
{
    (void)self; (void)_cmd; (void)sender;
    if (g_cal_step >= CAL_N && g_cal_ok)
        nb_cal_set(g_cal_fit[0], g_cal_fit[1], g_cal_fit[2], g_cal_fit[3]);
    close_calibration();
}

static id make_button(id parent, CGRect r, id target, SEL action)
{
    id b = MSG_INT(C("UIButton"), "buttonWithType:", 1 /* rounded rect */);
    MSG_RECT(b, "setFrame:", r);
    ((void (*)(id, SEL, id, SEL, unsigned))objc_msgSend)(b, S("addTarget:action:forControlEvents:"),
                                                        target, action, 1u << 6 /* touch up inside */);
    MSG1(MSG(b, "titleLabel"), "setFont:", MSG_FLOAT(C("UIFont"), "boldSystemFontOfSize:", 16.0f));
    MSG1(parent, "addSubview:", b);
    return b;
}

static void cal_load_view(id self, SEL _cmd)
{
    (void)_cmd;
    id v = MSG_RECT(MSG(C("NBCalView"), "alloc"), "initWithFrame:", nb_rect(0, 0, 240, 432));
    MSG1(v, "setBackgroundColor:", nb_color(0.1f, 1));
    g_cal_label = MSG_RECT(MSG(C("UILabel"), "alloc"), "initWithFrame:", nb_rect(16, 110, 208, 80));
    MSG_INT(g_cal_label, "setNumberOfLines:", 4);
    MSG_INT(g_cal_label, "setTextAlignment:", UITextAlignmentCenter);
    MSG1(g_cal_label, "setTextColor:", MSG(C("UIColor"), "whiteColor"));
    MSG1(g_cal_label, "setBackgroundColor:", MSG(C("UIColor"), "clearColor"));
    MSG1(g_cal_label, "setFont:", MSG_FLOAT(C("UIFont"), "systemFontOfSize:", 15.0f));
    MSG_BOOL(g_cal_label, "setUserInteractionEnabled:", 0);
    MSG1(v, "addSubview:", g_cal_label);
    MSG(g_cal_label, "release");
    g_cal_ring = cal_plain(v, nb_rect(0, 0, 24, 24), nb_rgb(0.20f, 0.45f, 0.85f), 12);
    g_cal_h = cal_plain(v, nb_rect(0, 0, 1, 1), MSG(C("UIColor"), "whiteColor"), 0);
    g_cal_v = cal_plain(v, nb_rect(0, 0, 1, 1), MSG(C("UIColor"), "whiteColor"), 0);
    g_cal_dot = cal_plain(v, nb_rect(0, 0, 8, 8), nb_rgb(1.0f, 0.25f, 0.2f), 4);
    MSG_BOOL(g_cal_dot, "setHidden:", 1);
    g_cal_left = make_button(v, nb_rect(16, 380, 100, 44), self, S("left:"));
    g_cal_right = make_button(v, nb_rect(124, 380, 100, 44), self, S("right:"));
    MSG1(self, "setView:", v);
    MSG(v, "release");
    g_cal_step = 0;
    cal_show();
}

/* Calibration covers the whole screen, so like the game it goes straight
 * onto the window (a modal controller would sit below the status bar's place
 * and measure every tap 20 px off). */
static id g_cal_vc;

static void open_calibration(void)
{
    if (g_cal_vc)
        return;
    g_cal_vc = MSG(MSG(C("NBCalController"), "alloc"), "init");
    status_bar_hidden(true);
    id v = MSG(g_cal_vc, "view");
    MSG_RECT(v, "setFrame:", nb_rect(0, 0, 240, 432));
    MSG1(g_window, "addSubview:", v);
}

static void close_calibration(void)
{
    if (!g_cal_vc)
        return;
    MSG(MSG(g_cal_vc, "view"), "removeFromSuperview");
    MSG(g_cal_vc, "release");
    g_cal_vc = NULL;
    status_bar_hidden(false);
    /* the Settings screen underneath shows the new calibration */
    id top = MSG(settings_nav(), "topViewController");
    if (top && MSG_RBOOL(top, "isViewLoaded"))
        MSG(MSG(top, "tableView"), "reloadData");
}

/* ======================================================= app and classes */

static Class subclass(const char *super, const char *name)
{
    return objc_allocateClassPair(objc_getClass(super), name, 0);
}

static void add_table_methods(Class c, IMP sections, IMP rows, IMP cell, IMP select,
                              IMP header, IMP footer)
{
    class_addMethod(c, S("numberOfSectionsInTableView:"), sections, "i@:@");
    class_addMethod(c, S("tableView:numberOfRowsInSection:"), rows, "i@:@i");
    class_addMethod(c, S("tableView:cellForRowAtIndexPath:"), cell, "@@:@@");
    if (select)
        class_addMethod(c, S("tableView:didSelectRowAtIndexPath:"), select, "v@:@@");
    if (header)
        class_addMethod(c, S("tableView:titleForHeaderInSection:"), header, "@@:@i");
    if (footer)
        class_addMethod(c, S("tableView:titleForFooterInSection:"), footer, "@@:@i");
}

void nb_ui_register_classes(void)
{
    Class c = subclass("UITableViewController", "NBLibraryController");
    add_table_methods(c, (IMP)lib_num_sections, (IMP)lib_num_rows, (IMP)lib_cell,
                      (IMP)lib_select, (IMP)lib_header, NULL);
    class_addMethod(c, S("viewDidLoad"), (IMP)lib_view_did_load, "v@:");
    class_addMethod(c, S("showSettings:"), (IMP)lib_show_settings, "v@:@");
    objc_registerClassPair(c);

    c = subclass("UITableViewController", "NBSettingsController");
    add_table_methods(c, (IMP)set_num_sections, (IMP)set_num_rows, (IMP)set_cell,
                      (IMP)set_select, (IMP)set_header, NULL);
    class_addMethod(c, S("tableView:viewForFooterInSection:"), (IMP)set_footer_view, "@@:@i");
    class_addMethod(c, S("tableView:heightForFooterInSection:"), (IMP)set_footer_height, "f@:@i");
    class_addMethod(c, S("actionSheet:clickedButtonAtIndex:"), (IMP)set_sheet_clicked, "v@:@i");
    class_addMethod(c, S("viewWillAppear:"), (IMP)set_view_will_appear, "v@:c");
    class_addMethod(c, S("statsChanged:"), (IMP)set_stats_changed, "v@:@");
    class_addMethod(c, S("done:"), (IMP)set_done, "v@:@");
    objc_registerClassPair(c);

    c = subclass("UITableViewController", "NBFrameRateController");
    add_table_methods(c, (IMP)fr_num_sections, (IMP)fr_num_rows, (IMP)fr_cell,
                      (IMP)fr_select, NULL, NULL);
    class_addMethod(c, S("tableView:viewForFooterInSection:"), (IMP)fr_footer_view, "@@:@i");
    class_addMethod(c, S("tableView:heightForFooterInSection:"), (IMP)fr_footer_height, "f@:@i");
    objc_registerClassPair(c);

    c = subclass("UITableViewController", "NBAboutController");
    add_table_methods(c, (IMP)ab_num_sections, (IMP)ab_num_rows, (IMP)ab_cell,
                      NULL, (IMP)ab_header, NULL);
    class_addMethod(c, S("tableView:viewForFooterInSection:"), (IMP)ab_footer_view, "@@:@i");
    class_addMethod(c, S("tableView:heightForFooterInSection:"), (IMP)ab_footer_height, "f@:@i");
    objc_registerClassPair(c);

    c = subclass("UIView", "NBCalView");
    class_addMethod(c, S("touchesBegan:withEvent:"), (IMP)cal_touches, "v@:@@");
    objc_registerClassPair(c);

    c = subclass("UIViewController", "NBCalController");
    class_addMethod(c, S("loadView"), (IMP)cal_load_view, "v@:");
    class_addMethod(c, S("left:"), (IMP)cal_left, "v@:@");
    class_addMethod(c, S("right:"), (IMP)cal_right, "v@:@");
    objc_registerClassPair(c);

    c = subclass("NSObject", "NBGameController");
    class_addMethod(c, S("start:"), (IMP)game_start, "v@:@");
    class_addMethod(c, S("showMenu:"), (IMP)game_show_menu, "v@:@");
    class_addMethod(c, S("resumeAfterSettings:"), (IMP)game_resume_after_settings, "v@:@");
    class_addMethod(c, S("actionSheet:clickedButtonAtIndex:"), (IMP)game_sheet_clicked, "v@:@i");
    objc_registerClassPair(c);
}

static void did_finish(id self, SEL _cmd, id application)
{
    (void)self; (void)_cmd;
    MSG_BOOL(application, "setStatusBarHidden:", !NB_STATUS_BAR);
    nb_cal_load();
    g_game_ctl = MSG(MSG(C("NBGameController"), "alloc"), "init");
    g_ngames = nb_games_scan(g_games, MAX_GAMES);
    nb_test_log("[NB-READY] %d games", g_ngames);

    CGRect screen;
    objc_msgSend_stret(&screen, MSG(C("UIScreen"), "mainScreen"), S("bounds"));
    g_window = MSG_RECT(MSG(C("UIWindow"), "alloc"), "initWithFrame:", screen);
    MSG1(g_window, "setBackgroundColor:", MSG(C("UIColor"), "blackColor"));
    id lib = new_table_controller("NBLibraryController", UITableViewStylePlain, "NanoBoy");
    g_nav = MSG1(MSG(C("UINavigationController"), "alloc"), "initWithRootViewController:", lib);
    MSG(lib, "release");
    MSG1(g_window, "addSubview:", MSG(g_nav, "view"));
    MSG(g_window, "makeKeyAndVisible");
}

static void will_terminate(id self, SEL _cmd, id application)
{
    (void)self; (void)_cmd; (void)application;
    nb_host_stop();                     /* saves */
}

int main(int argc, char **argv)
{
    id pool = MSG(MSG(C("NSAutoreleasePool"), "alloc"), "init");
#ifdef NB_TEST_LOG
    (void)freopen("/tmp/nanoboy.log", "w", stderr);
    setvbuf(stderr, NULL, _IONBF, 0);
#endif

    nb_ui_register_classes();
    Class del = objc_allocateClassPair(objc_getClass("NSObject"), "NBAppDelegate", 0);
    class_addMethod(del, S("applicationDidFinishLaunching:"), (IMP)did_finish, "v@:@");
    class_addMethod(del, S("applicationWillTerminate:"), (IMP)will_terminate, "v@:@");
    class_addMethod(del, S("applicationWillResignActive:"), (IMP)will_resign_active, "v@:@");
    class_addMethod(del, S("applicationDidBecomeActive:"), (IMP)did_become_active, "v@:@");
    objc_registerClassPair(del);

    int rc = UIApplicationMain(argc, argv, NULL, nb_str("NBAppDelegate"));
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
