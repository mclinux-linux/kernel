/* craftdesktop - from-scratch desktop + minimal WM for the in-mod X11 server.
 * Core Xlib only (no Xft/RENDER): solid colors, fixed 8x16 core font.
 * Acts as a minimal window manager: SubstructureRedirect on root, grants
 * MapRequest/ConfigureRequest, click-to-focus + raise, bottom panel with
 * launcher buttons (Terminal, MC, Fetch, Power) and a clock.
 * DISPLAY is 10.0.2.2:10 (host mod X11 server on 127.0.0.1:6010).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

static Display *dpy;
static int scr;
static Window root, panel;
static GC gc, panel_gc;
static XFontStruct *font;
static Atom wmDelete, netActive;
static int SW = 800, SH = 600;
static int PH = 36;

static unsigned long px(const char *spec) {
  XColor e;
  if (!XParseColor(dpy, DefaultColormap(dpy, scr), spec, &e)) return 0;
  XAllocColor(dpy, DefaultColormap(dpy, scr), &e);
  return e.pixel;
}

static void draw_panel_clock(void) {
  char b[64];
  time_t t = time(NULL);
  struct tm *tm = localtime(&t);
  strftime(b, sizeof(b), "%H:%M  %a %d %b", tm);
  XSetForeground(dpy, panel_gc, px("#1d4e89"));
  XFillRectangle(dpy, panel, panel_gc, 0, 0, SW, PH);
  XSetForeground(dpy, panel_gc, px("white"));
  const char *btns[] = { "[ Terminal ]", "[ MC ]", "[ Fetch ]", "[ Power ]" };
  int x = 8;
  XSetFont(dpy, panel_gc, font->fid);
  for (int i = 0; i < 4; i++) {
    XDrawString(dpy, panel, panel_gc, x, 23, btns[i], strlen(btns[i]));
    x += 130;
  }
  int w = XTextWidth(font, b, strlen(b));
  XDrawString(dpy, panel, panel_gc, SW - w - 10, 23, b, strlen(b));
  XFlush(dpy);
}

static void spawn(const char *cmd) {
  pid_t p = fork();
  if (p == 0) {
    setsid();
    execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
    _exit(127);
  }
}

static void handle_map_request(XMapRequestEvent *e) {
  XWindowAttributes at;
  if (!XGetWindowAttributes(dpy, e->window, &at)) return;
  /* Center plain top-level windows at a cascade offset. */
  static int n = 0;
  int x = 40 + (n % 6) * 28, y = 30 + (n % 6) * 22;
  n++;
  if (at.x == 0 && at.y == 0 && at.width > 100)
    XMoveWindow(dpy, e->window, x, y);
  XMapWindow(dpy, e->window);
  XRaiseWindow(dpy, e->window);
  XSetInputFocus(dpy, e->window, RevertToParent, CurrentTime);
  /* Keep panel on top. */
  XRaiseWindow(dpy, panel);
}

static void handle_configure_request(XConfigureRequestEvent *e) {
  XWindowChanges c;
  c.x = e->x; c.y = e->y; c.width = e->width; c.height = e->height;
  c.border_width = e->border_width; c.sibling = e->above; c.stack_mode = e->detail;
  XConfigureWindow(dpy, e->window, e->value_mask, &c);
}

static int panel_button(int x) {
  if (x < 8) return -1;
  int rx = x - 8;
  if (rx % 130 < 110) return rx / 130;
  return -1;
}

int main(void) {
  dpy = XOpenDisplay("10.0.2.2:10");
  if (!dpy) { fprintf(stderr, "craftdesktop: cannot open 10.0.2.2:10\n"); return 1; }
  scr = DefaultScreen(dpy);
  root = RootWindow(dpy, scr);
  SW = DisplayWidth(dpy, scr);
  SH = DisplayHeight(dpy, scr);
  font = XLoadQueryFont(dpy, "fixed");
  if (!font) font = XLoadQueryFont(dpy, "6x13");
  if (!font) { fprintf(stderr, "craftdesktop: no fixed font\n"); return 1; }
  wmDelete = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
  netActive = XInternAtom(dpy, "_NET_ACTIVE_WINDOW", False);

  /* Root background: plasma blue. */
  XSetWindowBackground(dpy, root, px("#1d4e89"));
  XClearWindow(dpy, root);
  XSelectInput(dpy, root, SubstructureRedirectMask | SubstructureNotifyMask
      | ButtonPressMask | ExposureMask);

  gc = XCreateGC(dpy, root, 0, NULL);
  XSetFont(dpy, gc, font->fid);
  XSetForeground(dpy, gc, px("white"));

  /* Panel: override-redirect bottom bar. */
  XSetWindowAttributes pa;
  pa.override_redirect = True;
  pa.background_pixel = px("#1d4e89");
  panel = XCreateWindow(dpy, root, 0, SH - PH, SW, PH, 0,
      DefaultDepth(dpy, scr), InputOutput, DefaultVisual(dpy, scr),
      CWOverrideRedirect | CWBackPixel, &pa);
  XSelectInput(dpy, panel, ExposureMask | ButtonPressMask);
  XStoreName(dpy, panel, "craftdesktop-panel");
  panel_gc = XCreateGC(dpy, panel, 0, NULL);
  XSetFont(dpy, panel_gc, font->fid);
  XMapRaised(dpy, panel);

  /* Bootstrapping: open one terminal so the desktop is never empty. */
  spawn("craftterm &");

  for (;;) {
    XEvent ev;
    XNextEvent(dpy, &ev);
    if (ev.type == MapRequest) {
      handle_map_request(&ev.xmaprequest);
    } else if (ev.type == ConfigureRequest) {
      handle_configure_request(&ev.xconfigurerequest);
    } else if (ev.type == ButtonPress) {
      Window w = ev.xbutton.window;
      if (w == panel) {
        int b = panel_button(ev.xbutton.x);
        if (b == 0) spawn("craftterm &");
        else if (b == 1) spawn("craftterm -e mc &");
        else if (b == 2) spawn("craftterm -e craftfetch &");
        else if (b == 3) spawn("poweroff &");
      } else if (w != root) {
        XRaiseWindow(dpy, w);
        XSetInputFocus(dpy, w, RevertToParent, CurrentTime);
        XRaiseWindow(dpy, panel);
      }
    } else if (ev.type == Expose) {
      if (ev.xexpose.window == panel) draw_panel_clock();
      else if (ev.xexpose.window == root && ev.xexpose.count == 0) {
        const char *msg = "CraftLinux 1.21.11 (in-mod X11)";
        XDrawString(dpy, root, gc, 24, 32, msg, strlen(msg));
      }
    }
    /* Once a second the clock needs a repaint; poll cheaply. */
    static time_t last = 0;
    time_t now = time(NULL);
    if (now != last) { last = now; draw_panel_clock(); }
  }
  return 0;
}
