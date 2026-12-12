/* craftpanel — from-scratch bottom panel for the CraftLinux Openbox session.
 *
 * Zero desktop dependencies: plain Xlib + Xft only.
 * Plasma-look bottom bar (height 42): C-kickoff button, app launchers,
 * EWMH taskbar, clock. The kickoff opens a Windows 7 style two-pane start
 * menu (pinned programs + search + right-pane places + shutdown flyout);
 * `start_menu = classic` (or the in-menu switcher) selects the Windows
 * classic single-column menu (Programs/Documents/Settings/Find/Run/...).
 *
 * Layout: [C 48][4 x launcher 44][taskbar flex][clock ~120]
 *
 * Build:   cc -O2 -o craftpanel craftpanel.c -lX11 -lXft -lfontconfig
 * Run:     craftpanel &
 * Config:  ~/.config/craftpanel/panel.conf (KEY=VALUE, see panel.conf)
 *
 * License: MIT (part of the mc-linux-boot project).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <unistd.h>
#include <signal.h>
#include <time.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <dirent.h>
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/Xft/Xft.h>

#define MAX_LAUNCHERS 8
#define MAX_TASKS 64
#define MAX_PROG 24
#define MAX_LIST 32
#define FALLBACK_H 42

/* menu item actions */
enum {
    ACT_SPAWN = 0,
    ACT_ALLPROG,        /* win7 "All Programs" expand/collapse */
    ACT_STYLE_WIN7,     /* switch to win7 menu */
    ACT_STYLE_CLASSIC,  /* switch to classic menu */
    ACT_SUB_PROGRAMS,   /* classic cascading submenus */
    ACT_SUB_DOCS,
    ACT_SUB_SETTINGS,
    ACT_SUB_SHUTDOWN,
    ACT_FLYOUT,         /* win7 shutdown arrow flyout */
    ACT_RUN,            /* Run... dialog */
    ACT_FIND,           /* Find files... dialog */
    ACT_NOOP
};

typedef struct {
    char name[128];
    char exec[512];
    char icon[128];
    int kind; /* 0 terminal, 1 mc, 2 info, 3 power, 4 generic */
} Launcher;

typedef struct {
    Window win;
    char title[256];
    int active;
    int minimized;
} Task;

typedef struct {
    char name[128];
    char exec[512];
} Program;

typedef struct {
    char label[128];
    char cmd[512];
    int act;
} MItem;

/* ---------- config ---------- */
static int g_height = FALLBACK_H;
static char g_time1[64] = "%H:%M";
static char g_time2[64] = "%a %d %b";
static char g_font[128] = "DejaVu Sans-9";
static char g_font_big[128] = "DejaVu Sans-10:bold";
static char g_desktop_dir[256] = "/usr/share/applications";
static char g_launcher_files[MAX_LAUNCHERS][256];
static int g_nlauncher_files = 0;
static int g_mode = 0; /* 0 = Windows 7 menu, 1 = classic menu */

static void trim(char *s) {
    size_t n = strlen(s);
    while (n && (s[n-1] == '\n' || s[n-1] == '\r' || s[n-1] == ' ' || s[n-1] == '\t')) s[--n] = 0;
    while (*s == ' ' || *s == '\t') memmove(s, s+1, strlen(s));
}

static void config_path(char *out, size_t outsz) {
    const char *home = getenv("HOME");
    snprintf(out, outsz, "%s/.config/craftpanel/panel.conf", home ? home : "/root");
}

static void load_config(void) {
    /* defaults: the four craft launchers */
    strcpy(g_launcher_files[0], "/usr/share/applications/craft-terminal.desktop");
    strcpy(g_launcher_files[1], "/usr/share/applications/craft-mc.desktop");
    strcpy(g_launcher_files[2], "/usr/share/applications/craft-fetch.desktop");
    strcpy(g_launcher_files[3], "/usr/share/applications/craft-poweroff.desktop");
    g_nlauncher_files = 4;

    char p0[512], p1[512] = "/etc/craftpanel.conf";
    config_path(p0, sizeof(p0));
    const char *paths[2] = { p0, p1 };
    for (int p = 0; p < 2; p++) {
        FILE *f = fopen(paths[p], "r");
        if (!f) continue;
        char line[512];
        while (fgets(line, sizeof(line), f)) {
            trim(line);
            if (!line[0] || line[0] == '#') continue;
            char *eq = strchr(line, '=');
            if (!eq) continue;
            *eq = 0;
            char *k = line, *v = eq + 1;
            while (*v == ' ' || *v == '\t') v++;
            trim(k); trim(v);
            if (!strcasecmp(k, "height")) { int h = atoi(v); if (h >= 24 && h <= 96) g_height = h; }
            else if (!strcasecmp(k, "time1")) { strncpy(g_time1, v, sizeof(g_time1)-1); }
            else if (!strcasecmp(k, "time2")) { strncpy(g_time2, v, sizeof(g_time2)-1); }
            else if (!strcasecmp(k, "font")) { strncpy(g_font, v, sizeof(g_font)-1); }
            else if (!strcasecmp(k, "font_big")) { strncpy(g_font_big, v, sizeof(g_font_big)-1); }
            else if (!strcasecmp(k, "desktop_dir")) { strncpy(g_desktop_dir, v, sizeof(g_desktop_dir)-1); }
            else if (!strcasecmp(k, "start_menu")) {
                g_mode = (!strcasecmp(v, "classic") || !strcmp(v, "1")) ? 1 : 0;
            }
            else if (!strcasecmp(k, "launchers")) {
                g_nlauncher_files = 0;
                for (char *tok = strtok(v, ","); tok && g_nlauncher_files < MAX_LAUNCHERS; tok = strtok(NULL, ",")) {
                    while (*tok == ' ') tok++;
                    trim(tok);
                    if (tok[0]) strncpy(g_launcher_files[g_nlauncher_files++], tok, 255);
                }
            }
        }
        fclose(f);
        break; /* first found wins */
    }
}

/* Persist current settings (used when the user switches menu style). */
static void save_config(void) {
    char path[512];
    config_path(path, sizeof(path));
    /* mkdir -p ~/.config/craftpanel */
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char *s = tmp + 1; *s; s++) {
        if (*s == '/') { *s = 0; mkdir(tmp, 0755); *s = '/'; }
    }
    char *slash = strrchr(tmp, '/');
    if (slash) { *slash = 0; mkdir(tmp, 0755); }
    FILE *f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "# craftpanel config (written by craftpanel style switcher)\n");
    fprintf(f, "height = %d\n", g_height);
    fprintf(f, "time1 = %s\ntime2 = %s\n", g_time1, g_time2);
    fprintf(f, "font = %s\nfont_big = %s\n", g_font, g_font_big);
    fprintf(f, "desktop_dir = %s\n", g_desktop_dir);
    fprintf(f, "start_menu = %s\n", g_mode ? "classic" : "win7");
    fprintf(f, "launchers = ");
    for (int i = 0; i < g_nlauncher_files; i++)
        fprintf(f, "%s%s", i ? ", " : "", g_launcher_files[i]);
    fprintf(f, "\n");
    fclose(f);
}

/* ---------- process ---------- */
static void spawn_cmd(const char *cmd) {
    if (!cmd || !cmd[0]) return;
    pid_t pid = fork();
    if (pid == 0) {
        setsid();
        signal(SIGCHLD, SIG_DFL);
        execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
        _exit(127);
    }
}

/* Strip freedesktop Exec field codes (%f %F %u %U %i %c %k %% etc). */
static void clean_exec(const char *in, char *out, size_t outsz) {
    size_t j = 0;
    for (size_t i = 0; in[i] && j + 1 < outsz; i++) {
        if (in[i] == '%' && in[i+1]) { i++; continue; }
        out[j++] = in[i];
    }
    out[j] = 0;
    trim(out);
}

/* Parse Name=/Exec=/Icon= from a .desktop file. Returns 0 on success. */
static int parse_desktop(const char *path, char *name, size_t namesz,
                         char *exec, size_t execsz, char *icon, size_t iconsz) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[1024];
    int in_entry = 0;
    char raw_exec[512] = "";
    name[0] = exec[0] = 0;
    if (iconsz) icon[0] = 0;
    while (fgets(line, sizeof(line), f)) {
        trim(line);
        if (line[0] == '[') { in_entry = (strcasecmp(line, "[Desktop Entry]") == 0); continue; }
        if (!in_entry) continue;
        if (!strncasecmp(line, "Name=", 5)) { strncpy(name, line+5, namesz-1); name[namesz-1] = 0; }
        else if (!strncasecmp(line, "Exec=", 5)) { strncpy(raw_exec, line+5, sizeof(raw_exec)-1); }
        else if (iconsz && !strncasecmp(line, "Icon=", 5)) { strncpy(icon, line+5, iconsz-1); icon[iconsz-1] = 0; }
    }
    fclose(f);
    if (!name[0] || !raw_exec[0]) return -1;
    clean_exec(raw_exec, exec, execsz);
    return 0;
}

static int classify_launcher(const char *path, const char *exec) {
    if (strstr(path, "poweroff")) return 3;
    if (strstr(path, "fetch")) return 2;
    if (strstr(path, "-mc")) return 1;
    if (strstr(exec, "mc")) return 1;
    if (strstr(exec, "poweroff") || strstr(exec, "shutdown")) return 3;
    return 0;
}

static int contains_ci(const char *hay, const char *needle) {
    if (!needle[0]) return 1;
    for (; *hay; hay++) {
        const char *h = hay, *n = needle;
        while (*h && *n && tolower((unsigned char)*h) == tolower((unsigned char)*n)) { h++; n++; }
        if (!*n) return 1;
    }
    return 0;
}

/* Escape a string for safely embedding in single quotes in sh. */
static void shell_escape(const char *in, char *out, size_t outsz) {
    size_t j = 0;
    for (size_t i = 0; in[i] && j + 4 < outsz; i++) {
        if (in[i] == '\'') {
            if (j + 4 >= outsz) break;
            out[j++] = '\''; out[j++] = '\\'; out[j++] = '\''; out[j++] = '\'';
        } else out[j++] = in[i];
    }
    out[j] = 0;
}

/* ---------- EWMH ---------- */
static Atom A_NET_CLIENT_LIST, A_NET_ACTIVE_WINDOW, A_NET_WM_NAME, A_UTF8,
            A_NET_WM_STATE, A_NET_WM_STATE_SKIP, A_NET_WM_STATE_HIDDEN,
            A_NET_WM_WINDOW_TYPE, A_NET_WM_WINDOW_TYPE_DOCK,
            A_NET_WM_WINDOW_TYPE_DESKTOP, A_NET_WM_STRUT_PARTIAL,
            A_NET_WM_WINDOW_TYPE_SPLASH, A_NET_WM_WINDOW_TYPE_MENU,
            A_NET_ACTIVE, A_NET_CLOSE;

static void init_atoms(Display *d) {
    A_NET_CLIENT_LIST = XInternAtom(d, "_NET_CLIENT_LIST", False);
    A_NET_ACTIVE_WINDOW = XInternAtom(d, "_NET_ACTIVE_WINDOW", False);
    A_NET_WM_NAME = XInternAtom(d, "_NET_WM_NAME", False);
    A_UTF8 = XInternAtom(d, "UTF8_STRING", False);
    A_NET_WM_STATE = XInternAtom(d, "_NET_WM_STATE", False);
    A_NET_WM_STATE_SKIP = XInternAtom(d, "_NET_WM_STATE_SKIP_TASKBAR", False);
    A_NET_WM_STATE_HIDDEN = XInternAtom(d, "_NET_WM_STATE_HIDDEN", False);
    A_NET_WM_WINDOW_TYPE = XInternAtom(d, "_NET_WM_WINDOW_TYPE", False);
    A_NET_WM_WINDOW_TYPE_DOCK = XInternAtom(d, "_NET_WM_WINDOW_TYPE_DOCK", False);
    A_NET_WM_WINDOW_TYPE_DESKTOP = XInternAtom(d, "_NET_WM_WINDOW_TYPE_DESKTOP", False);
    A_NET_WM_WINDOW_TYPE_SPLASH = XInternAtom(d, "_NET_WM_WINDOW_TYPE_SPLASH", False);
    A_NET_WM_WINDOW_TYPE_MENU = XInternAtom(d, "_NET_WM_WINDOW_TYPE_MENU", False);
    A_NET_WM_STRUT_PARTIAL = XInternAtom(d, "_NET_WM_STRUT_PARTIAL", False);
    A_NET_ACTIVE = A_NET_ACTIVE_WINDOW;
    A_NET_CLOSE = XInternAtom(d, "_NET_CLOSE_WINDOW", False);
}

static int has_atom(Display *d, Window w, Atom list_prop, Atom want) {
    Atom type = None;
    int fmt = 0;
    unsigned long n = 0, extra = 0;
    unsigned char *p = NULL;
    if (XGetWindowProperty(d, w, list_prop, 0, 64, False, XA_ATOM,
                           &type, &fmt, &n, &extra, &p) != Success)
        return 0;
    int found = 0;
    if (p && fmt == 32) {
        Atom *a = (Atom *)p;
        for (unsigned long i = 0; i < n; i++) if (a[i] == want) { found = 1; break; }
    }
    if (p) XFree(p);
    return found;
}

static void get_title(Display *d, Window w, char *out, size_t outsz) {
    out[0] = 0;
    Atom type = None;
    int fmt = 0;
    unsigned long n = 0, extra = 0;
    unsigned char *p = NULL;
    if (XGetWindowProperty(d, w, A_NET_WM_NAME, 0, 256, False, A_UTF8,
                           &type, &fmt, &n, &extra, &p) == Success && p && n) {
        size_t c = n < outsz - 1 ? n : outsz - 1;
        memcpy(out, p, c);
        out[c] = 0;
        XFree(p);
        return;
    }
    if (p) XFree(p);
    char *nm = NULL;
    if (XFetchName(d, w, &nm) && nm) {
        strncpy(out, nm, outsz - 1);
        out[outsz-1] = 0;
        XFree(nm);
    } else {
        snprintf(out, outsz, "0x%lx", (unsigned long)w);
    }
}

static Window get_active(Display *d, Window root) {
    Atom type = None;
    int fmt = 0;
    unsigned long n = 0, extra = 0;
    unsigned char *p = NULL;
    Window active = None;
    if (XGetWindowProperty(d, root, A_NET_ACTIVE_WINDOW, 0, 1, False, XA_WINDOW,
                           &type, &fmt, &n, &extra, &p) == Success && p && n && fmt == 32)
        active = *(Window *)p;
    if (p) XFree(p);
    return active;
}

/* Collect task windows: _NET_CLIENT_LIST, filtered for taskbar. */
static int collect_tasks(Display *d, Window root, Window self, Task *tasks, int max) {
    Atom type = None;
    int fmt = 0;
    unsigned long n = 0, extra = 0;
    unsigned char *p = NULL;
    Window *list = NULL;
    unsigned long count = 0;
    if (XGetWindowProperty(d, root, A_NET_CLIENT_LIST, 0, 256, False, XA_WINDOW,
                           &type, &fmt, &n, &extra, &p) == Success && p && fmt == 32) {
        list = (Window *)p;
        count = n;
    } else {
        if (p) XFree(p);
        Window r, par, *kids = NULL;
        unsigned int nk = 0;
        if (!XQueryTree(d, root, &r, &par, &kids, &nk)) return 0;
        list = kids;
        count = nk;
        p = (unsigned char *)kids;
    }
    Window active = get_active(d, root);
    int nt = 0;
    for (unsigned long i = 0; i < count && nt < max; i++) {
        Window w = list[i];
        if (w == self || w == root || w == None) continue;
        XWindowAttributes at;
        if (!XGetWindowAttributes(d, w, &at)) continue;
        if (at.map_state != IsViewable && at.map_state != IsUnmapped) continue;
        if (has_atom(d, w, A_NET_WM_STATE, A_NET_WM_STATE_SKIP)) continue;
        if (has_atom(d, w, A_NET_WM_WINDOW_TYPE, A_NET_WM_WINDOW_TYPE_DOCK)) continue;
        if (has_atom(d, w, A_NET_WM_WINDOW_TYPE, A_NET_WM_WINDOW_TYPE_DESKTOP)) continue;
        if (has_atom(d, w, A_NET_WM_WINDOW_TYPE, A_NET_WM_WINDOW_TYPE_SPLASH)) continue;
        if (has_atom(d, w, A_NET_WM_WINDOW_TYPE, A_NET_WM_WINDOW_TYPE_MENU)) continue;
        int minimized = has_atom(d, w, A_NET_WM_STATE, A_NET_WM_STATE_HIDDEN);
        if (at.map_state == IsUnmapped && !minimized) continue;
        tasks[nt].win = w;
        get_title(d, w, tasks[nt].title, sizeof(tasks[nt].title));
        tasks[nt].active = (w == active);
        tasks[nt].minimized = minimized;
        nt++;
    }
    if (p) XFree(p);
    return nt;
}

static void activate_task(Display *d, Window root, Window w, int is_active) {
    if (is_active) {
        XIconifyWindow(d, w, DefaultScreen(d));
        return;
    }
    XMapWindow(d, w);
    XRaiseWindow(d, w);
    XClientMessageEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = ClientMessage;
    ev.window = w;
    ev.message_type = A_NET_ACTIVE;
    ev.format = 32;
    ev.data.l[0] = 1;
    ev.data.l[1] = CurrentTime;
    XSendEvent(d, root, False,
               SubstructureRedirectMask | SubstructureNotifyMask,
               (XEvent *)&ev);
    XFlush(d);
}

static void close_task(Display *d, Window root, Window w) {
    XClientMessageEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = ClientMessage;
    ev.window = w;
    ev.message_type = A_NET_CLOSE;
    ev.format = 32;
    ev.data.l[0] = CurrentTime;
    XSendEvent(d, root, False,
               SubstructureRedirectMask | SubstructureNotifyMask,
               (XEvent *)&ev);
    XFlush(d);
}

/* ---------- globals ---------- */
static Display *g_dpy;
static int g_scr;
static Window g_root, g_panel;
static Window g_menu = None, g_sub = None, g_run = None, g_style = None;
static int g_menu_open = 0, g_sub_open = 0, g_run_open = 0, g_style_open = 0;
static XftDraw *g_draw = NULL, *g_menu_draw = NULL, *g_sub_draw = NULL,
               *g_run_draw = NULL, *g_style_draw = NULL;
static XftFont *g_fontSmall = NULL, *g_fontBig = NULL;
static XftColor g_cWhite, g_cDim, g_cBlack, g_cGray, g_cNavy;
static GC g_gc;
static Launcher g_launchers[MAX_LAUNCHERS];
static int g_nlaunchers = 0;
static Task g_tasks[MAX_TASKS];
static int g_ntasks = 0;
/* start-menu data */
static Program g_programs[MAX_PROG];
static int g_nprog = 0, g_npinned = 0;
static MItem g_left[MAX_LIST];
static int g_nleft = 0, g_left_off = 0;
static MItem g_classic[12];
static int g_nclassic = 0;
static MItem g_sub_items[MAX_LIST];
static int g_nsub = 0, g_sub_w = 200, g_sub_h = 40, g_sub_for = -1;
static char g_search[128] = "";
static int g_sel = -1;          /* selected index (left list or classic list) */
static int g_expanded = 0;      /* win7 "All Programs" expanded */
static int g_sub_sel = -1;
static char g_run_title[64] = "Run";
static char g_run_buf[256] = "";
static int g_run_mode = 0;      /* 0 = Run..., 1 = Find Files... */
static int g_hover = -1000;     /* see hover-code table in hit testing */

/* Win7 menu geometry */
#define W7_W 404
#define W7_H 452
#define W7_LX 6
#define W7_LY 58
#define W7_LW 246
#define W7_ROW 30
#define W7_RX 256
#define W7_RW 142
#define W7_RROW 30
#define W7_SEARCH_Y 394
#define W7_SEARCH_H 26
#define W7_FOOT_Y 428
#define W7_ROWS_VIS 11
/* classic menu geometry */
#define CL_W 244
#define CL_ROW 28
#define CL_X0 30
/* run dialog geometry */
#define RN_W 340
#define RN_H 122
/* style popup geometry */
#define ST_W 214
#define ST_H 100

/* Right-pane places (Win7 labels wired to the closest guest equivalent). */
static const struct { const char *label; const char *cmd; } g_right[] = {
    { "Documents",        "xterm -e sh -c 'cd ~ && ls -la && exec sh'" },
    { "Pictures",         "feh /usr/share/craftlinux/wallpaper.png" },
    { "Music",            "xterm -e cmatrix" },
    { "Games",            "xterm -e mc" },
    { "Computer",         "xterm -e sh -c 'df -h && echo ---- && lsblk && exec sh'" },
    { "Control Panel",    "xterm -e sh -c 'cat ~/.config/craftpanel/panel.conf && exec sh'" },
    { "Devices and Printers", "xterm -e sh -c 'lsblk && exec sh'" },
    { "Help and Support", "xterm -e sh -c 'cat /etc/motd && craftfetch && exec sh'" },
};
#define N_RIGHT (int)(sizeof(g_right) / sizeof(g_right[0]))

static const struct { const char *label; const char *cmd; } g_shutdown_items[] = {
    { "Shut down", "poweroff" },
    { "Restart",   "reboot" },
    { "Sleep",     "systemctl suspend" },
    { "Log off",   "openbox --exit" },
};
#define N_SHUTDOWN (int)(sizeof(g_shutdown_items) / sizeof(g_shutdown_items[0]))

/* ---------- drawing helpers ---------- */
static unsigned long g_px(const char *spec) {
    XColor exact;
    if (!XParseColor(g_dpy, DefaultColormap(g_dpy, g_scr), spec, &exact)) return 0;
    XAllocColor(g_dpy, DefaultColormap(g_dpy, g_scr), &exact);
    return exact.pixel;
}
static void xft_alloc(const char *spec, XftColor *out) {
    XRenderColor rc;
    XColor xc;
    XParseColor(g_dpy, DefaultColormap(g_dpy, g_scr), spec, &xc);
    rc.red = xc.red; rc.green = xc.green; rc.blue = xc.blue; rc.alpha = 0xffff;
    XftColorAllocValue(g_dpy, DefaultVisual(g_dpy, g_scr),
                       DefaultColormap(g_dpy, g_scr), &rc, out);
}
static int text_w(XftFont *f, const char *s) {
    XGlyphInfo e;
    XftTextExtentsUtf8(g_dpy, f, (const FcChar8 *)s, (int)strlen(s), &e);
    return e.xOff;
}
static void draw_text(XftDraw *dr, XftFont *f, XftColor *c, int x, int y, const char *s) {
    if (!s[0]) return;
    XftDrawStringUtf8(dr, c, f, x, y, (const FcChar8 *)s, (int)strlen(s));
}
static void draw_center(XftDraw *dr, XftFont *f, XftColor *c, int cx, int y, const char *s) {
    draw_text(dr, f, c, cx - text_w(f, s)/2, y, s);
}
/* Truncate s (in place copy to out) so it fits maxw px. */
static void trunc_to(const char *s, XftFont *f, int maxw, char *out, size_t outsz) {
    strncpy(out, s, outsz - 1);
    out[outsz-1] = 0;
    while (out[0] && text_w(f, out) > maxw) out[strlen(out)-1] = 0;
}
/* Vertical two-stop gradient, 24 steps. */
static void vgrad(Drawable d, int x, int y, int w, int h,
                  unsigned short r1, unsigned short g1, unsigned short b1,
                  unsigned short r2, unsigned short g2, unsigned short b2) {
    XColor xc;
    xc.flags = DoRed | DoGreen | DoBlue;
    for (int i = 0; i < 24; i++) {
        int y0 = y + (h * i) / 24, y1 = y + (h * (i + 1)) / 24;
        xc.red = r1 + (r2 - r1) * i / 23;
        xc.green = g1 + (g2 - g1) * i / 23;
        xc.blue = b1 + (b2 - b1) * i / 23;
        XAllocColor(g_dpy, DefaultColormap(g_dpy, g_scr), &xc);
        XSetForeground(g_dpy, g_gc, xc.pixel);
        XFillRectangle(g_dpy, d, g_gc, x, y0, w, y1 - y0);
    }
}
static void hgrad(Drawable d, int x, int y, int w, int h,
                  unsigned short r1, unsigned short g1, unsigned short b1,
                  unsigned short r2, unsigned short g2, unsigned short b2) {
    XColor xc;
    xc.flags = DoRed | DoGreen | DoBlue;
    for (int i = 0; i < 24; i++) {
        int x0 = x + (w * i) / 24, x1 = x + (w * (i + 1)) / 24;
        xc.red = r1 + (r2 - r1) * i / 23;
        xc.green = g1 + (g2 - g1) * i / 23;
        xc.blue = b1 + (b2 - b1) * i / 23;
        XAllocColor(g_dpy, DefaultColormap(g_dpy, g_scr), &xc);
        XSetForeground(g_dpy, g_gc, xc.pixel);
        XFillRectangle(g_dpy, d, g_gc, x0, y, x1 - x0, h);
    }
}

/* ---------- programs / launchers ---------- */
static void load_launchers(void) {
    g_nlaunchers = 0;
    for (int i = 0; i < g_nlauncher_files && g_nlaunchers < MAX_LAUNCHERS; i++) {
        char nm[128], ex[512], ic[128];
        if (parse_desktop(g_launcher_files[i], nm, sizeof(nm), ex, sizeof(ex), ic, sizeof(ic)) != 0) {
            snprintf(nm, sizeof(nm), "App%d", i+1);
            snprintf(ex, sizeof(ex), "xterm");
        }
        Launcher *L = &g_launchers[g_nlaunchers++];
        strncpy(L->name, nm, sizeof(L->name)-1);
        strncpy(L->exec, ex, sizeof(L->exec)-1);
        strncpy(L->icon, ic, sizeof(L->icon)-1);
        L->kind = classify_launcher(g_launcher_files[i], ex);
    }
}

static void load_programs(void) {
    g_nprog = 0; g_npinned = 0;
    for (int i = 0; i < g_nlauncher_files && g_nprog < MAX_PROG; i++) {
        char nm[128], ex[512], ic[128];
        if (parse_desktop(g_launcher_files[i], nm, sizeof(nm), ex, sizeof(ex), ic, sizeof(ic)) != 0) continue;
        strncpy(g_programs[g_nprog].name, nm, 127);
        strncpy(g_programs[g_nprog].exec, ex, 511);
        g_nprog++;
    }
    g_npinned = g_nprog;
    DIR *dp = opendir(g_desktop_dir);
    if (dp) {
        struct dirent *de;
        while ((de = readdir(dp)) && g_nprog < MAX_PROG) {
            if (strncmp(de->d_name, "craft-", 6) != 0) continue;
            size_t L = strlen(de->d_name);
            if (L < 9 || strcmp(de->d_name + L - 8, ".desktop") != 0) continue;
            char full[512];
            snprintf(full, sizeof(full), "%s/%s", g_desktop_dir, de->d_name);
            int dup = 0;
            for (int i = 0; i < g_nlauncher_files; i++)
                if (strcmp(full, g_launcher_files[i]) == 0) { dup = 1; break; }
            if (dup) continue;
            char nm[128], ex[512], ic[128];
            if (parse_desktop(full, nm, sizeof(nm), ex, sizeof(ex), ic, sizeof(ic)) != 0) continue;
            strncpy(g_programs[g_nprog].name, nm, 127);
            strncpy(g_programs[g_nprog].exec, ex, 511);
            g_nprog++;
        }
        closedir(dp);
    }
}

/* Build the Win7 left-pane list: search results, or pinned + All Programs. */
static void rebuild_left(void) {
    g_nleft = 0;
    if (g_search[0]) {
        for (int i = 0; i < g_nprog && g_nleft < MAX_LIST; i++) {
            if (!contains_ci(g_programs[i].name, g_search)) continue;
            strncpy(g_left[g_nleft].label, g_programs[i].name, 127);
            strncpy(g_left[g_nleft].cmd, g_programs[i].exec, 511);
            g_left[g_nleft].act = ACT_SPAWN;
            g_nleft++;
        }
    } else {
        for (int i = 0; i < g_npinned && g_nleft < MAX_LIST; i++) {
            strncpy(g_left[g_nleft].label, g_programs[i].name, 127);
            strncpy(g_left[g_nleft].cmd, g_programs[i].exec, 511);
            g_left[g_nleft].act = ACT_SPAWN;
            g_nleft++;
        }
        if (g_nprog > g_npinned && g_nleft < MAX_LIST) {
            snprintf(g_left[g_nleft].label, 128, g_expanded ? "Back" : "All Programs");
            g_left[g_nleft].cmd[0] = 0;
            g_left[g_nleft].act = ACT_ALLPROG;
            g_nleft++;
        }
        if (g_expanded) {
            for (int i = g_npinned; i < g_nprog && g_nleft < MAX_LIST; i++) {
                strncpy(g_left[g_nleft].label, g_programs[i].name, 127);
                strncpy(g_left[g_nleft].cmd, g_programs[i].exec, 511);
                g_left[g_nleft].act = ACT_SPAWN;
                g_nleft++;
            }
        }
    }
    if (g_sel >= g_nleft) g_sel = g_nleft - 1;
    if (g_sel < 0 && g_nleft > 0) g_sel = 0;
    if (g_sel - g_left_off >= W7_ROWS_VIS) g_left_off = g_sel - W7_ROWS_VIS + 1;
    if (g_sel < g_left_off) g_left_off = g_sel;
    if (g_left_off < 0) g_left_off = 0;
}

/* Build the classic single-column menu. */
static void rebuild_classic(void) {
    g_nclassic = 0;
#define CL_ADD(lbl, command, action) do { \
    strncpy(g_classic[g_nclassic].label, (lbl), 127); \
    strncpy(g_classic[g_nclassic].cmd, (command), 511); \
    g_classic[g_nclassic].act = (action); g_nclassic++; } while (0)
    CL_ADD("Programs", "", ACT_SUB_PROGRAMS);
    CL_ADD("Documents", "", ACT_SUB_DOCS);
    CL_ADD("Settings", "", ACT_SUB_SETTINGS);
    CL_ADD("Find Files...", "", ACT_FIND);
    CL_ADD("Help", "xterm -e sh -c 'cat /etc/motd && craftfetch && exec sh'", ACT_SPAWN);
    CL_ADD("Run...", "", ACT_RUN);
    CL_ADD("---", "", ACT_NOOP);
    CL_ADD("Use Windows 7 Menu", "", ACT_STYLE_WIN7);
    CL_ADD("Log Off...", "openbox --exit", ACT_SPAWN);
    CL_ADD("Shut Down...", "", ACT_SUB_SHUTDOWN);
#undef CL_ADD
    if (g_sel >= g_nclassic) g_sel = g_nclassic - 1;
    if (g_sel < 0) g_sel = 0;
}

/* Fill g_sub_items for a submenu action. Returns item count. */
static int build_sub(int action) {
    g_nsub = 0;
    if (action == ACT_SUB_PROGRAMS) {
        for (int i = 0; i < g_nprog && g_nsub < MAX_LIST; i++) {
            strncpy(g_sub_items[g_nsub].label, g_programs[i].name, 127);
            strncpy(g_sub_items[g_nsub].cmd, g_programs[i].exec, 511);
            g_sub_items[g_nsub].act = ACT_SPAWN;
            g_nsub++;
        }
        g_sub_w = 220;
    } else if (action == ACT_SUB_DOCS) {
        strncpy(g_sub_items[0].label, "My Documents", 127);
        strncpy(g_sub_items[0].cmd, "xterm -e sh -c 'cd ~ && ls -la && exec sh'", 511);
        g_sub_items[0].act = ACT_SPAWN;
        strncpy(g_sub_items[1].label, "My Pictures", 127);
        strncpy(g_sub_items[1].cmd, "feh /usr/share/craftlinux/wallpaper.png", 511);
        g_sub_items[1].act = ACT_SPAWN;
        g_nsub = 2; g_sub_w = 200;
    } else if (action == ACT_SUB_SETTINGS) {
        strncpy(g_sub_items[0].label, "Control Panel", 127);
        strncpy(g_sub_items[0].cmd, "xterm -e sh -c 'cat ~/.config/craftpanel/panel.conf && exec sh'", 511);
        g_sub_items[0].act = ACT_SPAWN;
        strncpy(g_sub_items[1].label, "Devices and Printers", 127);
        strncpy(g_sub_items[1].cmd, "xterm -e sh -c 'lsblk && exec sh'", 511);
        g_sub_items[1].act = ACT_SPAWN;
        g_nsub = 2; g_sub_w = 200;
    } else if (action == ACT_SUB_SHUTDOWN || action == ACT_FLYOUT) {
        for (int i = 0; i < N_SHUTDOWN && g_nsub < MAX_LIST; i++) {
            strncpy(g_sub_items[g_nsub].label, g_shutdown_items[i].label, 127);
            strncpy(g_sub_items[g_nsub].cmd, g_shutdown_items[i].cmd, 511);
            g_sub_items[g_nsub].act = ACT_SPAWN;
            g_nsub++;
        }
        g_sub_w = 170;
    }
    g_sub_h = g_nsub * 26 + 8;
    return g_nsub;
}

/* ---------- popup windows ---------- */
static void style_popup(Window w, int pw, int ph, const char *title) {
    XSetWindowAttributes at;
    at.override_redirect = True;
    XChangeWindowAttributes(g_dpy, w, CWOverrideRedirect, &at);
    XChangeProperty(g_dpy, w, A_NET_WM_WINDOW_TYPE, XA_ATOM, 32,
                    PropModeReplace, (unsigned char *)&A_NET_WM_WINDOW_TYPE_MENU, 1);
    Atom skip = XInternAtom(g_dpy, "_NET_WM_STATE_SKIP_TASKBAR", False);
    (void)skip;
    Atom st = A_NET_WM_STATE, sk = A_NET_WM_STATE_SKIP;
    XChangeProperty(g_dpy, w, st, XA_ATOM, 32, PropModeReplace,
                    (unsigned char *)&sk, 1);
    XStoreName(g_dpy, w, title);
    (void)pw; (void)ph;
}

static void close_all_popups(void); /* forward */

static void menu_show(void) {
    int sw = DisplayWidth(g_dpy, g_scr);
    int sh = DisplayHeight(g_dpy, g_scr);
    int mw = (g_mode == 0) ? W7_W : CL_W;
    int mh;
    if (g_mode == 0) mh = W7_H;
    else {
        rebuild_classic();
        mh = g_nclassic * CL_ROW + 10;
        int sep = 0;
        for (int i = 0; i < g_nclassic; i++) if (g_classic[i].act == ACT_NOOP) sep += 6;
        mh += sep;
    }
    int mx = 4, my = sh - g_height - mh - 4;
    if (my < 0) my = 0;
    if (mx + mw > sw) mx = sw - mw - 2;
    g_search[0] = 0; g_sel = 0; g_expanded = 0; g_left_off = 0;
    rebuild_left();
    g_menu = XCreateSimpleWindow(g_dpy, g_root, mx, my, mw, mh, 1,
                                 g_px("#1c3f66"), g_px("#d4d0c8"));
    style_popup(g_menu, mw, mh, "craftpanel-start-menu");
    XSelectInput(g_dpy, g_menu, ExposureMask | ButtonReleaseMask |
                 ButtonPressMask | PointerMotionMask | LeaveWindowMask | KeyPressMask);
    XMapRaised(g_dpy, g_menu);
    if (g_menu_draw) XftDrawDestroy(g_menu_draw);
    g_menu_draw = XftDrawCreate(g_dpy, g_menu, DefaultVisual(g_dpy, g_scr),
                                DefaultColormap(g_dpy, g_scr));
    g_menu_open = 1;
    XGrabPointer(g_dpy, g_menu, True,
                 ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
                 GrabModeAsync, GrabModeAsync, None, None, CurrentTime);
    XGrabKeyboard(g_dpy, g_menu, False, GrabModeAsync, GrabModeAsync, CurrentTime);
}

static void sub_hide(void) {
    if (!g_sub_open) return;
    XDestroyWindow(g_dpy, g_sub);
    g_sub = None;
    g_sub_open = 0;
    g_sub_for = -1;
    g_sub_sel = -1;
}

static void menu_hide(void) {
    if (!g_menu_open) return;
    sub_hide();
    XUngrabPointer(g_dpy, CurrentTime);
    XUngrabKeyboard(g_dpy, CurrentTime);
    XDestroyWindow(g_dpy, g_menu);
    g_menu = None;
    g_menu_open = 0;
    if (g_hover >= 300) g_hover = -1000;
}

/* Generic gray popup (classic submenus + win7 shutdown flyout). */
static void sub_show(int action, int x, int y) {
    if (build_sub(action) == 0) return;
    if (g_sub_open && g_sub_for == action) return;
    sub_hide();
    int sw = DisplayWidth(g_dpy, g_scr);
    int sh = DisplayHeight(g_dpy, g_scr);
    if (x + g_sub_w > sw) x = sw - g_sub_w - 2;
    if (y + g_sub_h > sh - g_height) y = sh - g_height - g_sub_h - 2;
    if (y < 0) y = 0;
    g_sub = XCreateSimpleWindow(g_dpy, g_root, x, y, g_sub_w, g_sub_h, 1,
                                g_px("#808080"), g_px("#d4d0c8"));
    style_popup(g_sub, g_sub_w, g_sub_h, "craftpanel-submenu");
    XSelectInput(g_dpy, g_sub, ExposureMask | ButtonReleaseMask |
                 ButtonPressMask | PointerMotionMask | LeaveWindowMask);
    XMapRaised(g_dpy, g_sub);
    if (g_sub_draw) XftDrawDestroy(g_sub_draw);
    g_sub_draw = XftDrawCreate(g_dpy, g_sub, DefaultVisual(g_dpy, g_scr),
                               DefaultColormap(g_dpy, g_scr));
    g_sub_open = 1;
    g_sub_for = action;
    g_sub_sel = -1;
}

static void run_hide(void) {
    if (!g_run_open) return;
    XUngrabPointer(g_dpy, CurrentTime);
    XUngrabKeyboard(g_dpy, CurrentTime);
    XDestroyWindow(g_dpy, g_run);
    if (g_run_draw) { XftDrawDestroy(g_run_draw); g_run_draw = NULL; }
    g_run = None;
    g_run_open = 0;
}

static void run_show(int mode) {
    close_all_popups();
    g_run_mode = mode;
    snprintf(g_run_title, sizeof(g_run_title), mode ? "Find Files" : "Run");
    g_run_buf[0] = 0;
    int sw = DisplayWidth(g_dpy, g_scr);
    int sh = DisplayHeight(g_dpy, g_scr);
    int x = (sw - RN_W) / 2, y = sh - g_height - RN_H - 60;
    if (y < 0) y = 0;
    g_run = XCreateSimpleWindow(g_dpy, g_root, x, y, RN_W, RN_H, 1,
                                g_px("#1c3f66"), g_px("#d4d0c8"));
    style_popup(g_run, RN_W, RN_H, "craftpanel-run");
    XSelectInput(g_dpy, g_run, ExposureMask | ButtonReleaseMask |
                 ButtonPressMask | PointerMotionMask | KeyPressMask);
    XMapRaised(g_dpy, g_run);
    g_run_draw = XftDrawCreate(g_dpy, g_run, DefaultVisual(g_dpy, g_scr),
                               DefaultColormap(g_dpy, g_scr));
    g_run_open = 1;
    XGrabPointer(g_dpy, g_run, True,
                 ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
                 GrabModeAsync, GrabModeAsync, None, None, CurrentTime);
    XGrabKeyboard(g_dpy, g_run, False, GrabModeAsync, GrabModeAsync, CurrentTime);
}

static void style_show(void) {
    close_all_popups();
    int sw = DisplayWidth(g_dpy, g_scr);
    int sh = DisplayHeight(g_dpy, g_scr);
    (void)sw;
    int x = 4, y = sh - g_height - ST_H - 4;
    if (y < 0) y = 0;
    g_style = XCreateSimpleWindow(g_dpy, g_root, x, y, ST_W, ST_H, 1,
                                  g_px("#808080"), g_px("#d4d0c8"));
    style_popup(g_style, ST_W, ST_H, "craftpanel-style");
    XSelectInput(g_dpy, g_style, ExposureMask | ButtonReleaseMask |
                 ButtonPressMask | PointerMotionMask | KeyPressMask);
    XMapRaised(g_dpy, g_style);
    if (g_style_draw) XftDrawDestroy(g_style_draw);
    g_style_draw = XftDrawCreate(g_dpy, g_style, DefaultVisual(g_dpy, g_scr),
                                 DefaultColormap(g_dpy, g_scr));
    g_style_open = 1;
    XGrabPointer(g_dpy, g_style, True,
                 ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
                 GrabModeAsync, GrabModeAsync, None, None, CurrentTime);
    XGrabKeyboard(g_dpy, g_style, False, GrabModeAsync, GrabModeAsync, CurrentTime);
}

static void style_hide(void) {
    if (!g_style_open) return;
    XUngrabPointer(g_dpy, CurrentTime);
    XUngrabKeyboard(g_dpy, CurrentTime);
    XDestroyWindow(g_dpy, g_style);
    if (g_style_draw) { XftDrawDestroy(g_style_draw); g_style_draw = NULL; }
    g_style = None;
    g_style_open = 0;
    if (g_hover >= 900) g_hover = -1000;
}

static void close_all_popups(void) {
    sub_hide();
    menu_hide();
    run_hide();
    style_hide();
    g_hover = -1000;
}

static void set_mode(int mode) {
    g_mode = mode ? 1 : 0;
    save_config();
    if (g_menu_open) { menu_hide(); menu_show(); }
}

/* Resolve a menu item: spawn its command or run an internal action. */
static void activate_mitem(MItem *it) {
    if (!it) return;
    switch (it->act) {
    case ACT_SPAWN:
        close_all_popups();
        spawn_cmd(it->cmd);
        break;
    case ACT_ALLPROG:
        g_expanded = !g_expanded;
        g_left_off = 0; g_sel = 0;
        rebuild_left();
        break;
    case ACT_STYLE_WIN7:
        set_mode(0);
        break;
    case ACT_STYLE_CLASSIC:
        set_mode(1);
        break;
    case ACT_SUB_PROGRAMS:
    case ACT_SUB_DOCS:
    case ACT_SUB_SETTINGS:
    case ACT_SUB_SHUTDOWN: {
        /* position submenu right of the classic menu */
        XWindowAttributes at;
        int x = 4 + CL_W + 2, y = 100;
        if (g_menu_open && XGetWindowAttributes(g_dpy, g_menu, &at)) {
            x = at.x + at.width + 2;
            y = at.y + 20;
        }
        sub_show(it->act, x, y);
        break;
    }
    case ACT_FLYOUT: {
        XWindowAttributes at;
        int x = 256, y = 300;
        if (g_menu_open && XGetWindowAttributes(g_dpy, g_menu, &at)) {
            x = at.x + 256;
            y = at.y + 352;
        }
        sub_show(ACT_FLYOUT, x, y);
        break;
    }
    case ACT_RUN:
        run_show(0);
        break;
    case ACT_FIND:
        run_show(1);
        break;
    default:
        break;
    }
}

/* ---------- menu drawing ---------- */
static void draw_program_glyph(Drawable d, XftDraw *dr, int x, int y, const char *name, int selected) {
    XSetForeground(g_dpy, g_gc, selected ? g_px("#ffffff") : g_px("#3daee9"));
    XFillRectangle(g_dpy, d, g_gc, x, y, 20, 20);
    XSetForeground(g_dpy, g_gc, g_px("#1c3f66"));
    XDrawRectangle(g_dpy, d, g_gc, x, y, 20, 20);
    char init[2] = { name[0] ? (char)toupper((unsigned char)name[0]) : '?', 0 };
    draw_center(dr, g_fontSmall, selected ? &g_cNavy : &g_cWhite, x + 10, y + 15, init);
}

static void menu_draw_win7(void) {
    /* glass background */
    vgrad(g_menu, 0, 0, W7_W, W7_H, 0x9f00, 0xc300, 0xe000, 0x2f00, 0x6d00, 0xb300);
    XSetForeground(g_dpy, g_gc, g_px("#1c3f66"));
    XDrawRectangle(g_dpy, g_menu, g_gc, 0, 0, W7_W - 1, W7_H - 1);
    if (g_menu_draw) XftDrawDestroy(g_menu_draw);
    g_menu_draw = XftDrawCreate(g_dpy, g_menu, DefaultVisual(g_dpy, g_scr),
                                DefaultColormap(g_dpy, g_scr));
    /* header: user tile + name */
    XSetForeground(g_dpy, g_gc, g_px("#e8f0f8"));
    XFillArc(g_dpy, g_menu, g_gc, 14, 10, 32, 32, 0, 360 * 64);
    XSetForeground(g_dpy, g_gc, g_px("#ffffff"));
    XDrawArc(g_dpy, g_menu, g_gc, 14, 10, 32, 32, 0, 360 * 64);
    draw_center(g_menu_draw, g_fontBig, &g_cNavy, 30, 33, "R");
    draw_text(g_menu_draw, g_fontBig, &g_cWhite, 54, 34, "root");
    /* left pane */
    int ly1 = W7_LY, ly2 = W7_SEARCH_Y - 6;
    XSetForeground(g_dpy, g_gc, g_px("#f7fafd"));
    XFillRectangle(g_dpy, g_menu, g_gc, W7_LX, ly1, W7_LW, ly2 - ly1);
    XSetForeground(g_dpy, g_gc, g_px("#8aa8c0"));
    XDrawRectangle(g_dpy, g_menu, g_gc, W7_LX, ly1, W7_LW - 1, ly2 - ly1 - 1);
    for (int r = 0; r < W7_ROWS_VIS; r++) {
        int i = g_left_off + r;
        if (i >= g_nleft) break;
        int y = ly1 + 2 + r * W7_ROW;
        int sel = (i == g_sel);
        if (sel) {
            XSetForeground(g_dpy, g_gc, g_px("#d3e9f8"));
            XFillRectangle(g_dpy, g_menu, g_gc, W7_LX + 2, y, W7_LW - 4, W7_ROW - 2);
            XSetForeground(g_dpy, g_gc, g_px("#99c4e4"));
            XDrawRectangle(g_dpy, g_menu, g_gc, W7_LX + 2, y, W7_LW - 5, W7_ROW - 3);
        }
        if (g_left[i].act == ACT_ALLPROG) {
            draw_text(g_menu_draw, g_fontSmall, &g_cBlack, W7_LX + 12, y + 20, g_left[i].label);
            draw_text(g_menu_draw, g_fontSmall, &g_cBlack,
                      W7_LX + W7_LW - 22, y + 20, g_expanded ? "<" : ">");
        } else {
            draw_program_glyph(g_menu, g_menu_draw, W7_LX + 8, y + 4, g_left[i].label, sel);
            char t[128];
            trunc_to(g_left[i].label, g_fontSmall, W7_LW - 48, t, sizeof(t));
            draw_text(g_menu_draw, g_fontSmall, &g_cBlack, W7_LX + 34, y + 20, t);
        }
    }
    if (g_nleft == 0)
        draw_text(g_menu_draw, g_fontSmall, &g_cGray, W7_LX + 12, ly1 + 24, "No matches");
    /* search box */
    XSetForeground(g_dpy, g_gc, g_px("#ffffff"));
    XFillRectangle(g_dpy, g_menu, g_gc, W7_LX, W7_SEARCH_Y, W7_LW, W7_SEARCH_H);
    XSetForeground(g_dpy, g_gc, g_px("#8aa8c0"));
    XDrawRectangle(g_dpy, g_menu, g_gc, W7_LX, W7_SEARCH_Y, W7_LW - 1, W7_SEARCH_H - 1);
    if (g_search[0]) {
        char t[128];
        trunc_to(g_search, g_fontSmall, W7_LW - 16, t, sizeof(t));
        draw_text(g_menu_draw, g_fontSmall, &g_cBlack, W7_LX + 8, W7_SEARCH_Y + 18, t);
        int w = text_w(g_fontSmall, t);
        XSetForeground(g_dpy, g_gc, g_px("#000000"));
        XDrawLine(g_dpy, g_menu, g_gc, W7_LX + 9 + w, W7_SEARCH_Y + 5,
                  W7_LX + 9 + w, W7_SEARCH_Y + W7_SEARCH_H - 5);
    } else {
        draw_text(g_menu_draw, g_fontSmall, &g_cGray, W7_LX + 8, W7_SEARCH_Y + 18, "Start search");
    }
    /* right pane */
    int ry1 = W7_LY, ry2 = W7_SEARCH_Y + W7_SEARCH_H;
    XSetForeground(g_dpy, g_gc, g_px("#dbe7f2"));
    XFillRectangle(g_dpy, g_menu, g_gc, W7_RX, ry1, W7_RW, ry2 - ry1);
    XSetForeground(g_dpy, g_gc, g_px("#8aa8c0"));
    XDrawRectangle(g_dpy, g_menu, g_gc, W7_RX, ry1, W7_RW - 1, ry2 - ry1 - 1);
    for (int i = 0; i < N_RIGHT; i++) {
        int y = ry1 + 2 + i * W7_RROW;
        int sel = (g_hover == 400 + i);
        if (sel) {
            XSetForeground(g_dpy, g_gc, g_px("#d3e9f8"));
            XFillRectangle(g_dpy, g_menu, g_gc, W7_RX + 2, y, W7_RW - 4, W7_RROW - 2);
            XSetForeground(g_dpy, g_gc, g_px("#99c4e4"));
            XDrawRectangle(g_dpy, g_menu, g_gc, W7_RX + 2, y, W7_RW - 5, W7_RROW - 3);
        }
        char t[128];
        trunc_to(g_right[i].label, g_fontSmall, W7_RW - 14, t, sizeof(t));
        draw_text(g_menu_draw, g_fontSmall, &g_cNavy, W7_RX + 8, y + 20, t);
    }
    /* shutdown button + arrow */
    int sy = W7_SEARCH_Y + 2, shh = W7_SEARCH_H + 22;
    int bx = W7_RX + 6, bw = 104, ax = bx + bw, aw = 24;
    vgrad(g_menu, bx, sy, bw, shh, 0xf500, 0xd700, 0x8e00, 0xd900, 0x9a00, 0x2b00);
    XSetForeground(g_dpy, g_gc, g_px("#7a5a10"));
    XDrawRectangle(g_dpy, g_menu, g_gc, bx, sy, bw - 1, shh - 1);
    draw_center(g_menu_draw, g_fontSmall, &g_cBlack, bx + bw / 2, sy + shh / 2 + 5, "Shut down");
    vgrad(g_menu, ax, sy, aw, shh, 0xc900, 0x8f00, 0x1f00, 0xa800, 0x6f00, 0x0e00);
    XSetForeground(g_dpy, g_gc, g_px("#7a5a10"));
    XDrawRectangle(g_dpy, g_menu, g_gc, ax, sy, aw - 1, shh - 1);
    XPoint tri[3] = { { ax + 7, sy + 12 }, { ax + 17, sy + 12 }, { ax + 12, sy + 19 } };
    XSetForeground(g_dpy, g_gc, g_px("#ffffff"));
    XFillPolygon(g_dpy, g_menu, g_gc, tri, 3, Convex, CoordModeOrigin);
    if (g_hover == 500) {
        XSetForeground(g_dpy, g_gc, g_px("#ffffff"));
        XDrawRectangle(g_dpy, g_menu, g_gc, bx + 1, sy + 1, bw - 3, shh - 3);
    }
    if (g_hover == 501) {
        XSetForeground(g_dpy, g_gc, g_px("#ffffff"));
        XDrawRectangle(g_dpy, g_menu, g_gc, ax + 1, sy + 1, aw - 3, shh - 3);
    }
    /* footer: switch to classic (aligned in the left pane) */
    const char *fl = "Switch to Classic Menu";
    int fw = text_w(g_fontSmall, fl);
    int fx = W7_LX + (W7_LW - fw) / 2, fy = W7_FOOT_Y + 14;
    draw_text(g_menu_draw, g_fontSmall, g_hover == 502 ? &g_cWhite : &g_cDim, fx, fy, fl);
    if (g_hover == 502) {
        XSetForeground(g_dpy, g_gc, g_px("#ffffff"));
        XDrawLine(g_dpy, g_menu, g_gc, fx, fy + 2, fx + fw, fy + 2);
    }
    XFlush(g_dpy);
}

static void menu_draw_classic(void) {
    int mh = g_nclassic * CL_ROW + 10;
    int sep = 0;
    for (int i = 0; i < g_nclassic; i++) if (g_classic[i].act == ACT_NOOP) sep += 6;
    mh += sep;
    XSetForeground(g_dpy, g_gc, g_px("#d4d0c8"));
    XFillRectangle(g_dpy, g_menu, g_gc, 0, 0, CL_W, mh);
    /* 3D border */
    XSetForeground(g_dpy, g_gc, g_px("#ffffff"));
    XDrawLine(g_dpy, g_menu, g_gc, 0, 0, CL_W - 1, 0);
    XDrawLine(g_dpy, g_menu, g_gc, 0, 0, 0, mh - 1);
    XSetForeground(g_dpy, g_gc, g_px("#808080"));
    XDrawLine(g_dpy, g_menu, g_gc, 0, mh - 1, CL_W - 1, mh - 1);
    XDrawLine(g_dpy, g_menu, g_gc, CL_W - 1, 0, CL_W - 1, mh - 1);
    if (g_menu_draw) XftDrawDestroy(g_menu_draw);
    g_menu_draw = XftDrawCreate(g_dpy, g_menu, DefaultVisual(g_dpy, g_scr),
                                DefaultColormap(g_dpy, g_scr));
    /* blue sidebar band with vertical title */
    hgrad(g_menu, 2, 2, 24, mh - 4, 0x0000, 0x0000, 0x8000, 0x1000, 0x8400, 0xd000);
    const char *band = "CraftLinux";
    int blen = (int)strlen(band);
    int by = mh - 12;
    for (int i = blen - 1; i >= 0; i--) {
        char ch[2] = { band[i], 0 };
        int cw = text_w(g_fontBig, ch);
        draw_text(g_menu_draw, g_fontBig, &g_cWhite, 2 + (24 - cw) / 2, by, ch);
        by -= 18;
    }
    int y = 5;
    for (int i = 0; i < g_nclassic; i++) {
        if (g_classic[i].act == ACT_NOOP) {
            XSetForeground(g_dpy, g_gc, g_px("#808080"));
            XDrawLine(g_dpy, g_menu, g_gc, CL_X0, y + 2, CL_W - 4, y + 2);
            XSetForeground(g_dpy, g_gc, g_px("#ffffff"));
            XDrawLine(g_dpy, g_menu, g_gc, CL_X0, y + 3, CL_W - 4, y + 3);
            y += 8;
            continue;
        }
        int sel = (i == g_sel);
        if (sel) {
            XSetForeground(g_dpy, g_gc, g_px("#0a246a"));
            XFillRectangle(g_dpy, g_menu, g_gc, CL_X0 - 2, y, CL_W - CL_X0 - 2, CL_ROW);
        }
        XftColor *tc = sel ? &g_cWhite : &g_cBlack;
        draw_text(g_menu_draw, g_fontSmall, tc, CL_X0 + 6, y + 19, g_classic[i].label);
        if (g_classic[i].act == ACT_SUB_PROGRAMS || g_classic[i].act == ACT_SUB_DOCS ||
            g_classic[i].act == ACT_SUB_SETTINGS || g_classic[i].act == ACT_SUB_SHUTDOWN)
            draw_text(g_menu_draw, g_fontSmall, tc, CL_W - 16, y + 19, ">");
        y += CL_ROW;
    }
    XFlush(g_dpy);
}

static void menu_draw(void) {
    if (!g_menu_open) return;
    if (g_mode == 0) menu_draw_win7();
    else menu_draw_classic();
}

static void sub_draw(void) {
    if (!g_sub_open) return;
    XSetForeground(g_dpy, g_gc, g_px("#d4d0c8"));
    XFillRectangle(g_dpy, g_sub, g_gc, 0, 0, g_sub_w, g_sub_h);
    XSetForeground(g_dpy, g_gc, g_px("#ffffff"));
    XDrawLine(g_dpy, g_sub, g_gc, 0, 0, g_sub_w - 1, 0);
    XDrawLine(g_dpy, g_sub, g_gc, 0, 0, 0, g_sub_h - 1);
    XSetForeground(g_dpy, g_gc, g_px("#808080"));
    XDrawLine(g_dpy, g_sub, g_gc, 0, g_sub_h - 1, g_sub_w - 1, g_sub_h - 1);
    XDrawLine(g_dpy, g_sub, g_gc, g_sub_w - 1, 0, g_sub_w - 1, g_sub_h - 1);
    if (g_sub_draw) XftDrawDestroy(g_sub_draw);
    g_sub_draw = XftDrawCreate(g_dpy, g_sub, DefaultVisual(g_dpy, g_scr),
                               DefaultColormap(g_dpy, g_scr));
    for (int i = 0; i < g_nsub; i++) {
        int y = 4 + i * 26;
        int sel = (i == g_sub_sel);
        if (sel) {
            XSetForeground(g_dpy, g_gc, g_px("#0a246a"));
            XFillRectangle(g_dpy, g_sub, g_gc, 2, y, g_sub_w - 4, 26);
        }
        char t[128];
        trunc_to(g_sub_items[i].label, g_fontSmall, g_sub_w - 20, t, sizeof(t));
        draw_text(g_sub_draw, g_fontSmall, sel ? &g_cWhite : &g_cBlack, 10, y + 18, t);
    }
    XFlush(g_dpy);
}

static void run_draw(void) {
    if (!g_run_open) return;
    XSetForeground(g_dpy, g_gc, g_px("#d4d0c8"));
    XFillRectangle(g_dpy, g_run, g_gc, 0, 0, RN_W, RN_H);
    XSetForeground(g_dpy, g_gc, g_px("#ffffff"));
    XDrawLine(g_dpy, g_run, g_gc, 0, 0, RN_W - 1, 0);
    XDrawLine(g_dpy, g_run, g_gc, 0, 0, 0, RN_H - 1);
    XSetForeground(g_dpy, g_gc, g_px("#808080"));
    XDrawLine(g_dpy, g_run, g_gc, 0, RN_H - 1, RN_W - 1, RN_H - 1);
    XDrawLine(g_dpy, g_run, g_gc, RN_W - 1, 0, RN_W - 1, RN_H - 1);
    if (g_run_draw) XftDrawDestroy(g_run_draw);
    g_run_draw = XftDrawCreate(g_dpy, g_run, DefaultVisual(g_dpy, g_scr),
                               DefaultColormap(g_dpy, g_scr));
    /* title bar */
    hgrad(g_run, 3, 3, RN_W - 6, 22, 0x0000, 0x0000, 0x8000, 0x1000, 0x8400, 0xd000);
    draw_text(g_run_draw, g_fontBig, &g_cWhite, 10, 20, g_run_title);
    draw_text(g_run_draw, g_fontSmall, &g_cBlack, 10, 48,
              g_run_mode ? "Find files named:" : "Type the name of a program, and CraftLinux will open it.");
    /* entry */
    XSetForeground(g_dpy, g_gc, g_px("#ffffff"));
    XFillRectangle(g_dpy, g_run, g_gc, 10, 54, RN_W - 20, 24);
    XSetForeground(g_dpy, g_gc, g_px("#808080"));
    XDrawRectangle(g_dpy, g_run, g_gc, 10, 54, RN_W - 21, 23);
    char t[256];
    trunc_to(g_run_buf, g_fontSmall, RN_W - 40, t, sizeof(t));
    draw_text(g_run_draw, g_fontSmall, &g_cBlack, 14, 71, t);
    int w = text_w(g_fontSmall, t);
    XSetForeground(g_dpy, g_gc, g_px("#000000"));
    XDrawLine(g_dpy, g_run, g_gc, 15 + w, 58, 15 + w, 74);
    /* OK / Cancel */
    int oy = 86, oh = 26;
    int okx = RN_W - 180, ccx = RN_W - 94;
    int hov_ok = (g_hover == 800), hov_cc = (g_hover == 801);
    XSetForeground(g_dpy, g_gc, hov_ok ? g_px("#e8e4da") : g_px("#d4d0c8"));
    XFillRectangle(g_dpy, g_run, g_gc, okx, oy, 76, oh);
    XSetForeground(g_dpy, g_gc, g_px("#ffffff"));
    XDrawLine(g_dpy, g_run, g_gc, okx, oy, okx + 75, oy);
    XDrawLine(g_dpy, g_run, g_gc, okx, oy, okx, oy + oh - 1);
    XSetForeground(g_dpy, g_gc, g_px("#808080"));
    XDrawLine(g_dpy, g_run, g_gc, okx, oy + oh - 1, okx + 75, oy + oh - 1);
    XDrawLine(g_dpy, g_run, g_gc, okx + 75, oy, okx + 75, oy + oh - 1);
    draw_center(g_run_draw, g_fontSmall, &g_cBlack, okx + 38, oy + 18, "OK");
    XSetForeground(g_dpy, g_gc, hov_cc ? g_px("#e8e4da") : g_px("#d4d0c8"));
    XFillRectangle(g_dpy, g_run, g_gc, ccx, oy, 76, oh);
    XSetForeground(g_dpy, g_gc, g_px("#ffffff"));
    XDrawLine(g_dpy, g_run, g_gc, ccx, oy, ccx + 75, oy);
    XDrawLine(g_dpy, g_run, g_gc, ccx, oy, ccx, oy + oh - 1);
    XSetForeground(g_dpy, g_gc, g_px("#808080"));
    XDrawLine(g_dpy, g_run, g_gc, ccx, oy + oh - 1, ccx + 75, oy + oh - 1);
    XDrawLine(g_dpy, g_run, g_gc, ccx + 75, oy, ccx + 75, oy + oh - 1);
    draw_center(g_run_draw, g_fontSmall, &g_cBlack, ccx + 38, oy + 18, "Cancel");
    XFlush(g_dpy);
}

static void style_draw(void) {
    if (!g_style_open) return;
    XSetForeground(g_dpy, g_gc, g_px("#d4d0c8"));
    XFillRectangle(g_dpy, g_style, g_gc, 0, 0, ST_W, ST_H);
    XSetForeground(g_dpy, g_gc, g_px("#ffffff"));
    XDrawLine(g_dpy, g_style, g_gc, 0, 0, ST_W - 1, 0);
    XDrawLine(g_dpy, g_style, g_gc, 0, 0, 0, ST_H - 1);
    XSetForeground(g_dpy, g_gc, g_px("#808080"));
    XDrawLine(g_dpy, g_style, g_gc, 0, ST_H - 1, ST_W - 1, ST_H - 1);
    XDrawLine(g_dpy, g_style, g_gc, ST_W - 1, 0, ST_W - 1, ST_H - 1);
    if (g_style_draw) XftDrawDestroy(g_style_draw);
    g_style_draw = XftDrawCreate(g_dpy, g_style, DefaultVisual(g_dpy, g_scr),
                                 DefaultColormap(g_dpy, g_scr));
    draw_text(g_style_draw, g_fontSmall, &g_cBlack, 10, 20, "Start menu style:");
    const char *rows[2] = { "Windows 7", "Classic" };
    for (int i = 0; i < 2; i++) {
        int y = 30 + i * 30;
        int sel = (g_hover == 900 + i) || ((g_mode == i) && g_hover < 900);
        XSetForeground(g_dpy, g_gc, g_px("#000000"));
        XDrawArc(g_dpy, g_style, g_gc, 12, y + 4, 12, 12, 0, 360 * 64);
        if (g_mode == i) {
            XFillArc(g_dpy, g_style, g_gc, 15, y + 7, 6, 6, 0, 360 * 64);
        }
        if (sel && g_hover == 900 + i) {
            XSetForeground(g_dpy, g_gc, g_px("#0a246a"));
            XFillRectangle(g_dpy, g_style, g_gc, 30, y, ST_W - 40, 22);
            draw_text(g_style_draw, g_fontSmall, &g_cWhite, 34, y + 16, rows[i]);
        } else {
            draw_text(g_style_draw, g_fontSmall, &g_cBlack, 34, y + 16, rows[i]);
        }
    }
    XFlush(g_dpy);
}

/* ---------- hit testing ----------
 * -1 kickoff, 0..7 launcher, 100+i task, 300+i win7 left, 400+i win7 right,
 * 500 shutdown, 501 arrow, 502 classic-link, 600+i classic row,
 * 700+i submenu row, 800 run OK, 801 run Cancel, 900/901 style rows. */
static int hit_test(int px, int *task_idx) {
    int kw = 48, lw = 44;
    if (px < kw) return -1;
    px -= kw;
    for (int i = 0; i < g_nlaunchers; i++) {
        if (px < lw) return i;
        px -= lw;
    }
    px -= 6;
    int sw = DisplayWidth(g_dpy, g_scr);
    int cw = 0;
    {
        char b1[64], b2[64];
        time_t t = time(NULL);
        struct tm *tm = localtime(&t);
        strftime(b1, sizeof(b1), g_time1, tm);
        strftime(b2, sizeof(b2), g_time2, tm);
        int w = text_w(g_fontBig, b1);
        int w2 = text_w(g_fontSmall, b2);
        if (w2 > w) w = w2;
        cw = w + 20;
    }
    int task_x = kw + g_nlaunchers * lw + 6;
    int task_w = sw - task_x - cw - 8;
    if (task_w < 60) task_w = 60;
    int per = g_ntasks ? task_w / g_ntasks : task_w;
    if (per > 160) per = 160;
    int rel = px;
    if (rel >= 0 && per > 0) {
        int idx = rel / per;
        if (idx < g_ntasks) {
            if (task_idx) *task_idx = idx;
            return 100 + idx;
        }
    }
    return -1000;
}

static int hit_win7(int x, int y) {
    if (x >= W7_LX && x < W7_LX + W7_LW) {
        if (y >= W7_LY && y < W7_SEARCH_Y - 6) {
            int r = (y - W7_LY - 2) / W7_ROW;
            int i = g_left_off + r;
            if (i >= 0 && i < g_nleft) return 300 + i;
        }
        return -1000;
    }
    if (x >= W7_RX && x < W7_RX + W7_RW) {
        int sy = W7_SEARCH_Y + 2, shh = W7_SEARCH_H + 22;
        int bx = W7_RX + 6, bw = 104, ax = bx + bw;
        if (y >= sy && y < sy + shh) {
            if (x < ax) return 500;
            return 501;
        }
        if (y >= W7_LY && y < W7_LY + N_RIGHT * W7_RROW) {
            int i = (y - W7_LY - 2) / W7_RROW;
            if (i >= 0 && i < N_RIGHT) return 400 + i;
        }
        return -1000;
    }
    if (y >= W7_FOOT_Y && y < W7_H) return 502;
    return -1000;
}

static int hit_classic(int x, int y) {
    if (x < CL_X0 - 2 || x >= CL_W) return -1000;
    int yy = 5;
    for (int i = 0; i < g_nclassic; i++) {
        if (g_classic[i].act == ACT_NOOP) { yy += 8; continue; }
        if (y >= yy && y < yy + CL_ROW) return 600 + i;
        yy += CL_ROW;
    }
    return -1000;
}

static int hit_sub(int x, int y) {
    if (x < 0 || x >= g_sub_w) return -1000;
    int i = (y - 4) / 26;
    if (i >= 0 && i < g_nsub) return 700 + i;
    return -1000;
}

static int hit_run(int x, int y) {
    int oy = 86, oh = 26;
    if (y >= oy && y < oy + oh) {
        if (x >= RN_W - 180 && x < RN_W - 104) return 800;
        if (x >= RN_W - 94 && x < RN_W - 18) return 801;
    }
    return -1000;
}

static int hit_style(int x, int y) {
    for (int i = 0; i < 2; i++) {
        int yy = 30 + i * 30;
        if (y >= yy && y < yy + 26) return 900 + i;
    }
    return -1000;
}

/* ---------- panel drawing ---------- */
static void draw_launcher_glyph(int idx, int x, int y, int s) {
    int k = g_launchers[idx].kind;
    unsigned long fg = g_px("#ffffff");
    XSetForeground(g_dpy, g_gc, idx == g_hover ? g_px("#3a3f45") : g_px("#2e3338"));
    XFillRectangle(g_dpy, g_panel, g_gc, x, y, s, s);
    XSetForeground(g_dpy, g_gc, g_px("#4a4f55"));
    XDrawRectangle(g_dpy, g_panel, g_gc, x, y, s, s);
    if (k == 0) {
        XSetForeground(g_dpy, g_gc, g_px("#101010"));
        XFillRectangle(g_dpy, g_panel, g_gc, x+6, y+8, s-12, s-16);
        XSetForeground(g_dpy, g_gc, g_px("#3daee9"));
        XDrawRectangle(g_dpy, g_panel, g_gc, x+6, y+8, s-12, s-16);
        draw_text(g_draw, g_fontSmall, &g_cWhite, x+9, y+s-11, ">_");
    } else if (k == 1) {
        XSetForeground(g_dpy, g_gc, g_px("#c9a227"));
        XFillRectangle(g_dpy, g_panel, g_gc, x+6, y+8, s-12, s-16);
        XSetForeground(g_dpy, g_gc, g_px("#101010"));
        draw_text(g_draw, g_fontSmall, &g_cWhite, x+8, y+s-11, "MC");
    } else if (k == 2) {
        XSetForeground(g_dpy, g_gc, fg);
        XDrawArc(g_dpy, g_panel, g_gc, x+8, y+8, s-16, s-16, 0, 360*64);
        draw_center(g_draw, g_fontBig, &g_cWhite, x+s/2, y+s-9, "i");
    } else if (k == 3) {
        XSetForeground(g_dpy, g_gc, fg);
        XDrawArc(g_dpy, g_panel, g_gc, x+8, y+10, s-16, s-18, 40*64, 280*64);
        XDrawLine(g_dpy, g_panel, g_gc, x+s/2, y+6, x+s/2, y+s/2+2);
    } else {
        draw_center(g_draw, g_fontBig, &g_cWhite, x+s/2, y+s-9, "o");
    }
}

static int clock_width(void) {
    char b1[64], b2[64];
    time_t t = time(NULL);
    struct tm *tm = localtime(&t);
    strftime(b1, sizeof(b1), g_time1, tm);
    strftime(b2, sizeof(b2), g_time2, tm);
    int w = text_w(g_fontBig, b1);
    int w2 = text_w(g_fontSmall, b2);
    if (w2 > w) w = w2;
    return w + 20;
}

static void redraw_panel(void) {
    int sw = DisplayWidth(g_dpy, g_scr);
    int h = g_height;
    XSetForeground(g_dpy, g_gc, g_px("#232629"));
    XFillRectangle(g_dpy, g_panel, g_gc, 0, 0, sw, h);
    XSetForeground(g_dpy, g_gc, g_px("#3a3f45"));
    XDrawLine(g_dpy, g_panel, g_gc, 0, 0, sw, 0);
    if (g_draw) XftDrawDestroy(g_draw);
    g_draw = XftDrawCreate(g_dpy, g_panel, DefaultVisual(g_dpy, g_scr),
                           DefaultColormap(g_dpy, g_scr));

    int x = 0;
    int kw = 48;
    XSetForeground(g_dpy, g_gc, g_hover == -1 ? g_px("#5cc0ff") : g_px("#3daee9"));
    XFillRectangle(g_dpy, g_panel, g_gc, x+6, 5, kw-12, h-10);
    draw_center(g_draw, g_fontBig, &g_cWhite, x+kw/2, h/2+6, "C");
    x += kw;
    int lw = 44;
    for (int i = 0; i < g_nlaunchers; i++) {
        draw_launcher_glyph(i, x+6, 5, lw-12);
        x += lw;
    }
    x += 6;
    int task_x = x;
    int cw = clock_width();
    int task_w = sw - task_x - cw - 8;
    if (task_w < 60) task_w = 60;
    int per = g_ntasks ? task_w / g_ntasks : task_w;
    if (per > 160) per = 160;
    for (int i = 0; i < g_ntasks; i++) {
        int bx = task_x + i * per;
        if (bx + per > task_x + task_w) break;
        int hov = (g_hover == 100+i);
        XSetForeground(g_dpy, g_gc, g_tasks[i].active ? g_px("#3daee9")
                            : hov ? g_px("#3a3f45") : g_px("#2e3338"));
        XFillRectangle(g_dpy, g_panel, g_gc, bx+1, 5, per-2, h-10);
        if (g_tasks[i].active) {
            XSetForeground(g_dpy, g_gc, g_px("#ffffff"));
            XDrawRectangle(g_dpy, g_panel, g_gc, bx+1, 5, per-2, h-10);
        }
        char t[256];
        strncpy(t, g_tasks[i].title, sizeof(t)-1);
        t[sizeof(t)-1] = 0;
        if (g_tasks[i].minimized && strlen(t) < 250) { char tmp[256]; snprintf(tmp, sizeof(tmp), "(%s)", t); strcpy(t, tmp); }
        while ((int)strlen(t) > 4 && text_w(g_fontSmall, t) > per - 14) t[strlen(t)-1] = 0;
        draw_text(g_draw, g_fontSmall, g_tasks[i].active ? &g_cWhite : &g_cDim,
                  bx+7, h/2+4, t);
    }
    char b1[64], b2[64];
    time_t t = time(NULL);
    struct tm *tm = localtime(&t);
    strftime(b1, sizeof(b1), g_time1, tm);
    strftime(b2, sizeof(b2), g_time2, tm);
    int cx = sw - cw;
    XSetForeground(g_dpy, g_gc, g_px("#232629"));
    XFillRectangle(g_dpy, g_panel, g_gc, cx, 1, cw, h-1);
    draw_text(g_draw, g_fontBig, &g_cWhite, cx+10, h/2-1, b1);
    draw_text(g_draw, g_fontSmall, &g_cDim, cx+10, h/2+12, b2);
    XFlush(g_dpy);
}

/* ---------- keyboard ---------- */
static int x_error(Display *d, XErrorEvent *e) { (void)d; (void)e; return 0; }
static void sigchld(int s) { (void)s; while (waitpid(-1, NULL, WNOHANG) > 0) {} }

/* Activate whatever g_sel / g_sub_sel currently point at. */
static void activate_selection(void) {
    if (g_sub_open && g_sub_sel >= 0 && g_sub_sel < g_nsub) {
        MItem it = g_sub_items[g_sub_sel];
        activate_mitem(&it);
        menu_draw();
        return;
    }
    if (g_mode == 0) {
        if (g_sel >= 0 && g_sel < g_nleft) {
            MItem it = g_left[g_sel];
            activate_mitem(&it);
            menu_draw();
        }
    } else {
        if (g_sel >= 0 && g_sel < g_nclassic) {
            MItem it = g_classic[g_sel];
            if (it.act == ACT_NOOP) return;
            if (it.act == ACT_SUB_PROGRAMS || it.act == ACT_SUB_DOCS ||
                it.act == ACT_SUB_SETTINGS || it.act == ACT_SUB_SHUTDOWN) {
                activate_mitem(&it);
                if (g_nsub > 0) { g_sub_sel = 0; sub_draw(); }
                return;
            }
            activate_mitem(&it);
            menu_draw();
        }
    }
}

static void menu_keypress(XKeyEvent *ke) {
    char buf[64];
    KeySym ks = NoSymbol;
    int n = XLookupString(ke, buf, sizeof(buf) - 1, &ks, NULL);
    buf[n < 0 ? 0 : n] = 0;
    if (ks == XK_Escape) {
        if (g_sub_open) { sub_hide(); menu_draw(); }
        else if (g_mode == 0 && g_search[0]) { g_search[0] = 0; g_sel = 0; g_left_off = 0; rebuild_left(); menu_draw(); }
        else close_all_popups();
        return;
    }
    if (g_mode == 0) {
        if (ks == XK_Return || ks == XK_KP_Enter) { activate_selection(); return; }
        if (ks == XK_Up) {
            if (g_sel > 0) { g_sel--; if (g_sel < g_left_off) g_left_off = g_sel; menu_draw(); }
            return;
        }
        if (ks == XK_Down) {
            if (g_sel + 1 < g_nleft) { g_sel++; if (g_sel - g_left_off >= W7_ROWS_VIS) g_left_off = g_sel - W7_ROWS_VIS + 1; menu_draw(); }
            return;
        }
        if (ks == XK_Page_Up) { g_sel = 0; g_left_off = 0; menu_draw(); return; }
        if (ks == XK_Page_Down) {
            if (g_nleft) { g_sel = g_nleft - 1; g_left_off = g_sel - W7_ROWS_VIS + 1; if (g_left_off < 0) g_left_off = 0; menu_draw(); }
            return;
        }
        if (ks == XK_BackSpace) {
            size_t L = strlen(g_search);
            if (L) { g_search[L-1] = 0; g_sel = 0; g_left_off = 0; rebuild_left(); menu_draw(); }
            return;
        }
        if (n == 1 && isprint((unsigned char)buf[0]) && strlen(g_search) < sizeof(g_search) - 2) {
            size_t L = strlen(g_search);
            g_search[L] = buf[0]; g_search[L+1] = 0;
            g_sel = 0; g_left_off = 0;
            rebuild_left();
            menu_draw();
        }
    } else {
        if (ks == XK_Return || ks == XK_KP_Enter || ks == XK_Right) { activate_selection(); return; }
        if (ks == XK_Left) {
            if (g_sub_open) { sub_hide(); menu_draw(); }
            return;
        }
        if (ks == XK_Up) {
            int s = g_sel;
            do { s = (s - 1 + g_nclassic) % g_nclassic; } while (g_classic[s].act == ACT_NOOP);
            g_sel = s;
            sub_hide(); menu_draw();
            return;
        }
        if (ks == XK_Down) {
            int s = g_sel;
            do { s = (s + 1) % g_nclassic; } while (g_classic[s].act == ACT_NOOP);
            g_sel = s;
            if (g_classic[s].act == ACT_SUB_PROGRAMS || g_classic[s].act == ACT_SUB_DOCS ||
                g_classic[s].act == ACT_SUB_SETTINGS || g_classic[s].act == ACT_SUB_SHUTDOWN)
                activate_mitem(&g_classic[s]);
            else sub_hide();
            menu_draw();
            return;
        }
    }
}

static void run_keypress(XKeyEvent *ke) {
    char buf[64];
    KeySym ks = NoSymbol;
    int n = XLookupString(ke, buf, sizeof(buf) - 1, &ks, NULL);
    buf[n < 0 ? 0 : n] = 0;
    if (ks == XK_Escape) { run_hide(); return; }
    if (ks == XK_Return || ks == XK_KP_Enter) {
        char cmd[768];
        if (g_run_mode == 0) {
            snprintf(cmd, sizeof(cmd), "%s", g_run_buf);
        } else {
            char esc[512];
            shell_escape(g_run_buf, esc, sizeof(esc));
            snprintf(cmd, sizeof(cmd),
                     "xterm -e sh -c 'find /root /usr/share -iname \"*%s*\" 2>/dev/null | head -50; exec sh'", esc);
        }
        run_hide();
        if (cmd[0]) spawn_cmd(cmd);
        return;
    }
    if (ks == XK_BackSpace) {
        size_t L = strlen(g_run_buf);
        if (L) g_run_buf[L-1] = 0;
        run_draw();
        return;
    }
    if (n == 1 && isprint((unsigned char)buf[0]) && strlen(g_run_buf) < sizeof(g_run_buf) - 2) {
        size_t L = strlen(g_run_buf);
        g_run_buf[L] = buf[0]; g_run_buf[L+1] = 0;
        run_draw();
    }
}

static void style_keypress(XKeyEvent *ke) {
    char buf[16];
    KeySym ks = NoSymbol;
    XLookupString(ke, buf, sizeof(buf) - 1, &ks, NULL);
    if (ks == XK_Escape) { style_hide(); return; }
    if (ks == XK_Up || ks == XK_Down) {
        g_hover = (g_hover == 900) ? 901 : 900;
        style_draw();
        return;
    }
    if (ks == XK_Return || ks == XK_KP_Enter) {
        int m = (g_hover == 901) ? 1 : 0;
        style_hide();
        set_mode(m);
        redraw_panel();
    }
}

/* ---------- main ---------- */
int main(int argc, char **argv) {
    (void)argc; (void)argv;
    signal(SIGCHLD, sigchld);
    signal(SIGPIPE, SIG_IGN);
    load_config();
    g_dpy = XOpenDisplay(NULL);
    if (!g_dpy) { fprintf(stderr, "craftpanel: cannot open display\n"); return 1; }
    XSetErrorHandler(x_error);
    g_scr = DefaultScreen(g_dpy);
    g_root = RootWindow(g_dpy, g_scr);
    init_atoms(g_dpy);

    g_fontSmall = XftFontOpenName(g_dpy, g_scr, g_font);
    g_fontBig = XftFontOpenName(g_dpy, g_scr, g_font_big);
    if (!g_fontSmall) g_fontSmall = XftFontOpenName(g_dpy, g_scr, "fixed-9");
    if (!g_fontSmall) { fprintf(stderr, "craftpanel: no usable font\n"); return 1; }
    if (!g_fontBig) g_fontBig = g_fontSmall;
    xft_alloc("#ffffff", &g_cWhite);
    xft_alloc("#bdc3c7", &g_cDim);
    xft_alloc("#000000", &g_cBlack);
    xft_alloc("#555555", &g_cGray);
    xft_alloc("#0a246a", &g_cNavy);
    g_gc = XCreateGC(g_dpy, g_root, 0, NULL);

    load_launchers();
    load_programs();

    int sw = DisplayWidth(g_dpy, g_scr);
    int sh = DisplayHeight(g_dpy, g_scr);
    g_panel = XCreateSimpleWindow(g_dpy, g_root, 0, sh - g_height, sw, g_height,
                                  0, g_px("#3a3f45"), g_px("#232629"));
    XSetWindowAttributes at;
    at.override_redirect = True;
    XChangeWindowAttributes(g_dpy, g_panel, CWOverrideRedirect, &at);
    Atom wtype = XInternAtom(g_dpy, "_NET_WM_WINDOW_TYPE", False);
    Atom dock = XInternAtom(g_dpy, "_NET_WM_WINDOW_TYPE_DOCK", False);
    XChangeProperty(g_dpy, g_panel, wtype, XA_ATOM, 32, PropModeReplace,
                    (unsigned char *)&dock, 1);
    XStoreName(g_dpy, g_panel, "craftpanel");
    long strut[12] = {0};
    strut[3] = g_height;
    strut[8] = 0; strut[9] = sw - 1;
    XChangeProperty(g_dpy, g_panel, A_NET_WM_STRUT_PARTIAL, XA_CARDINAL,
                    32, PropModeReplace, (unsigned char *)strut, 12);
    long strut2[4] = {0, 0, 0, g_height};
    Atom strut_old = XInternAtom(g_dpy, "_NET_WM_STRUT", False);
    XChangeProperty(g_dpy, g_panel, strut_old, XA_CARDINAL, 32,
                    PropModeReplace, (unsigned char *)strut2, 4);
    XSelectInput(g_dpy, g_root, SubstructureNotifyMask | PropertyChangeMask |
                 StructureNotifyMask | ButtonPressMask);
    XSelectInput(g_dpy, g_panel, ExposureMask | ButtonPressMask |
                 ButtonReleaseMask | PointerMotionMask | LeaveWindowMask);
    XMapRaised(g_dpy, g_panel);
    XFlush(g_dpy);

    g_ntasks = collect_tasks(g_dpy, g_root, g_panel, g_tasks, MAX_TASKS);
    redraw_panel();

    time_t last_clock = 0, last_poll = 0;
    int pressed = -2000;
    while (1) {
        while (XPending(g_dpy)) {
            XEvent e;
            XNextEvent(g_dpy, &e);
            if (e.type == Expose) {
                if (e.xexpose.window == g_panel) redraw_panel();
                else if (g_menu_open && e.xexpose.window == g_menu) menu_draw();
                else if (g_sub_open && e.xexpose.window == g_sub) sub_draw();
                else if (g_run_open && e.xexpose.window == g_run) run_draw();
                else if (g_style_open && e.xexpose.window == g_style) style_draw();
            } else if (e.type == MotionNotify) {
                Window w = e.xmotion.window;
                if (g_style_open && w == g_style) {
                    int nh = hit_style(e.xmotion.x, e.xmotion.y);
                    if (nh != g_hover) { g_hover = nh; style_draw(); }
                } else if (g_run_open && w == g_run) {
                    int nh = hit_run(e.xmotion.x, e.xmotion.y);
                    if (nh != g_hover) { g_hover = nh; run_draw(); }
                } else if (g_sub_open && w == g_sub) {
                    int nh = hit_sub(e.xmotion.x, e.xmotion.y);
                    if (nh != g_hover) {
                        g_hover = nh;
                        g_sub_sel = (nh >= 700) ? nh - 700 : -1;
                        sub_draw();
                    }
                } else if (g_menu_open && w == g_menu) {
                    int nh;
                    if (g_mode == 0) nh = hit_win7(e.xmotion.x, e.xmotion.y);
                    else nh = hit_classic(e.xmotion.x, e.xmotion.y);
                    if (nh != g_hover) {
                        g_hover = nh;
                        if (nh >= 300 && nh < 300 + MAX_LIST) {
                            g_sel = nh - 300;
                            if (g_sel - g_left_off >= W7_ROWS_VIS) g_left_off = g_sel - W7_ROWS_VIS + 1;
                            if (g_sel < g_left_off) g_left_off = g_sel;
                        } else if (nh >= 600 && nh < 612) {
                            int idx = nh - 600;
                            if (idx >= 0 && idx < g_nclassic && g_classic[idx].act != ACT_NOOP) {
                                g_sel = idx;
                                MItem *it = &g_classic[idx];
                                if (it->act == ACT_SUB_PROGRAMS || it->act == ACT_SUB_DOCS ||
                                    it->act == ACT_SUB_SETTINGS || it->act == ACT_SUB_SHUTDOWN) {
                                    XWindowAttributes wa;
                                    int sx = 4 + CL_W + 2, sy2 = 100;
                                    if (XGetWindowAttributes(g_dpy, g_menu, &wa)) {
                                        sx = wa.x + wa.width + 2;
                                        sy2 = wa.y + 20;
                                    }
                                    sub_show(it->act, sx, sy2);
                                } else sub_hide();
                            }
                        }
                        menu_draw();
                        if (g_sub_open) sub_draw();
                    }
                } else if (w == g_panel) {
                    int nh = hit_test(e.xmotion.x, NULL);
                    if (nh != g_hover) { g_hover = nh; redraw_panel(); }
                }
            } else if (e.type == LeaveNotify && e.xcrossing.window == g_panel) {
                if (g_hover != -1000 && !g_menu_open && !g_style_open) {
                    g_hover = -1000;
                    redraw_panel();
                }
            } else if (e.type == KeyPress) {
                if (g_run_open && e.xkey.window == g_run) run_keypress(&e.xkey);
                else if (g_style_open && e.xkey.window == g_style) style_keypress(&e.xkey);
                else if (g_menu_open && e.xkey.window == g_menu) menu_keypress(&e.xkey);
            } else if (e.type == ButtonPress) {
                int btn = e.xbutton.button;
                Window w = e.xbutton.window;
                if (btn == 4 || btn == 5) {
                    /* mouse wheel: scroll the win7 program list */
                    if (g_menu_open && g_mode == 0 && w == g_menu) {
                        int maxoff = g_nleft - W7_ROWS_VIS;
                        if (maxoff < 0) maxoff = 0;
                        if (btn == 4 && g_left_off > 0) g_left_off--;
                        if (btn == 5 && g_left_off < maxoff) g_left_off++;
                        menu_draw();
                    }
                    pressed = -2000;
                    continue;
                }
                if (g_style_open && w == g_style) {
                    pressed = hit_style(e.xbutton.x, e.xbutton.y);
                } else if (g_run_open && w == g_run) {
                    pressed = hit_run(e.xbutton.x, e.xbutton.y);
                } else if (g_sub_open && w == g_sub) {
                    pressed = hit_sub(e.xbutton.x, e.xbutton.y);
                } else if (g_menu_open && w == g_menu) {
                    if (g_mode == 0) pressed = hit_win7(e.xbutton.x, e.xbutton.y);
                    else pressed = hit_classic(e.xbutton.x, e.xbutton.y);
                } else if (w == g_panel) {
                    if (btn == 3) {
                        int h = hit_test(e.xbutton.x, NULL);
                        if (h == -1) { style_show(); pressed = -2000; continue; }
                        pressed = -2000;
                        continue;
                    }
                    if (btn == 2) {
                        int ti = -1;
                        int h = hit_test(e.xbutton.x, &ti);
                        if (h >= 100 && ti >= 0 && ti < g_ntasks)
                            close_task(g_dpy, g_root, g_tasks[ti].win);
                        pressed = -2000;
                        continue;
                    }
                    close_all_popups();
                    pressed = hit_test(e.xbutton.x, NULL);
                } else {
                    /* click outside everything: dismiss popups */
                    close_all_popups();
                    redraw_panel();
                    pressed = -2000;
                }
            } else if (e.type == ButtonRelease) {
                Window w = e.xbutton.window;
                int rel = -2000;
                if (g_style_open && w == g_style) rel = hit_style(e.xbutton.x, e.xbutton.y);
                else if (g_run_open && w == g_run) rel = hit_run(e.xbutton.x, e.xbutton.y);
                else if (g_sub_open && w == g_sub) rel = hit_sub(e.xbutton.x, e.xbutton.y);
                else if (g_menu_open && w == g_menu)
                    rel = (g_mode == 0) ? hit_win7(e.xbutton.x, e.xbutton.y)
                                        : hit_classic(e.xbutton.x, e.xbutton.y);
                else if (w == g_panel) rel = hit_test(e.xbutton.x, NULL);
                else if (g_menu_open || g_sub_open || g_run_open || g_style_open) {
                    close_all_popups();
                    redraw_panel();
                    pressed = -2000;
                    continue;
                }
                if (pressed >= 900 && pressed == rel) {
                    int m = pressed - 900;
                    style_hide();
                    set_mode(m);
                    redraw_panel();
                } else if (pressed == 800 && rel == 800) {
                    char cmd[768];
                    if (g_run_mode == 0) snprintf(cmd, sizeof(cmd), "%s", g_run_buf);
                    else {
                        char esc[512];
                        shell_escape(g_run_buf, esc, sizeof(esc));
                        snprintf(cmd, sizeof(cmd),
                                 "xterm -e sh -c 'find /root /usr/share -iname \"*%s*\" 2>/dev/null | head -50; exec sh'", esc);
                    }
                    run_hide();
                    if (cmd[0]) spawn_cmd(cmd);
                } else if (pressed == 801 && rel == 801) {
                    run_hide();
                } else if (pressed >= 700 && pressed == rel) {
                    int idx = pressed - 700;
                    if (idx >= 0 && idx < g_nsub) {
                        MItem it = g_sub_items[idx];
                        activate_mitem(&it);
                        menu_draw();
                    }
                } else if (pressed == -1 || (pressed == rel && rel == -1)) {
                    if (g_menu_open) menu_hide();
                    else menu_show();
                    redraw_panel();
                } else if (pressed >= 0 && pressed < MAX_LAUNCHERS && pressed == rel) {
                    close_all_popups();
                    spawn_cmd(g_launchers[pressed].exec);
                    redraw_panel();
                } else if (pressed >= 100 && pressed == rel) {
                    int ti = pressed - 100;
                    close_all_popups();
                    if (ti >= 0 && ti < g_ntasks)
                        activate_task(g_dpy, g_root, g_tasks[ti].win, g_tasks[ti].active);
                    redraw_panel();
                } else if (pressed >= 300 && pressed == rel && pressed < 300 + MAX_LIST) {
                    int idx = pressed - 300;
                    if (idx >= 0 && idx < g_nleft) {
                        MItem it = g_left[idx];
                        activate_mitem(&it);
                        menu_draw();
                    }
                } else if (pressed == 500 && rel == 500) {
                    close_all_popups();
                    spawn_cmd("poweroff");
                } else if (pressed == 501 && rel == 501) {
                    XWindowAttributes wa;
                    int sx = 256, sy2 = 300;
                    if (XGetWindowAttributes(g_dpy, g_menu, &wa)) {
                        sx = wa.x + 256;
                        sy2 = wa.y + 352;
                    }
                    sub_show(ACT_FLYOUT, sx, sy2);
                    sub_draw();
                } else if (pressed == 502 && rel == 502) {
                    set_mode(1);
                    redraw_panel();
                    if (g_menu_open) menu_draw();
                } else if (pressed >= 400 && pressed == rel && pressed < 400 + 32) {
                    int idx = pressed - 400;
                    if (idx >= 0 && idx < N_RIGHT) {
                        close_all_popups();
                        spawn_cmd(g_right[idx].cmd);
                    }
                } else if (pressed >= 600 && pressed == rel && pressed < 612) {
                    int idx = pressed - 600;
                    if (idx >= 0 && idx < g_nclassic) {
                        MItem it = g_classic[idx];
                        if (it.act == ACT_NOOP) { /* separator: ignore */ }
                        else if (it.act == ACT_SUB_PROGRAMS || it.act == ACT_SUB_DOCS ||
                                 it.act == ACT_SUB_SETTINGS || it.act == ACT_SUB_SHUTDOWN) {
                            activate_mitem(&it);
                            menu_draw();
                        } else {
                            activate_mitem(&it);
                            menu_draw();
                        }
                    }
                }
                pressed = -2000;
            } else if (e.type == MapNotify || e.type == UnmapNotify ||
                       e.type == DestroyNotify || e.type == ConfigureNotify ||
                       e.type == PropertyNotify) {
                time_t now = time(NULL);
                if (now != last_poll || e.type == PropertyNotify) {
                    g_ntasks = collect_tasks(g_dpy, g_root, g_panel, g_tasks, MAX_TASKS);
                    redraw_panel();
                    last_poll = now;
                }
            }
        }
        time_t now = time(NULL);
        if (now != last_clock) {
            last_clock = now;
            redraw_panel();
        }
        if (now - last_poll >= 2) {
            last_poll = now;
            int n = collect_tasks(g_dpy, g_root, g_panel, g_tasks, MAX_TASKS);
            int changed = (n != g_ntasks);
            if (!changed) {
                Window a = get_active(g_dpy, g_root);
                for (int i = 0; i < n; i++) {
                    int act = (g_tasks[i].win == a);
                    if (act != g_tasks[i].active) { g_tasks[i].active = act; changed = 1; }
                }
            }
            g_ntasks = n;
            if (changed) redraw_panel();
        }
        usleep(50000);
    }
    return 0;
}
