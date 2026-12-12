/* craftterm - minimal Xlib terminal for the in-mod X11 server.
 * Core protocol only: fixed 8x16 font, XDrawString, PTY + /bin/bash.
 * Usage: craftterm [-e command...]
 */
#define _XOPEN_SOURCE 600
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <pty.h>
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

#define FW 8
#define FH 16
#define COLS 80
#define ROWS 25
#define MAXROWS 200

static Display *dpy;
static int scr;
static Window win;
static GC gc;
static XFontStruct *font;
static Atom wmDelete;
static int ptyfd = -1;
static pid_t child = -1;

static char cells[MAXROWS][COLS + 1];
static int nlines = 1;
static int cx = 0, cy = 0;
static int WW = COLS * FW, WH = ROWS * FH;

static unsigned long px(const char *spec) {
  XColor e;
  if (!XParseColor(dpy, DefaultColormap(dpy, scr), spec, &e)) return 0;
  XAllocColor(dpy, DefaultColormap(dpy, scr), &e);
  return e.pixel;
}

static void scroll_up(void) {
  if (nlines < MAXROWS) { nlines++; }
  else { memmove(cells[0], cells[1], (MAXROWS - 1) * (COLS + 1)); }
  memset(cells[nlines - 1], ' ', COLS);
  cells[nlines - 1][COLS] = 0;
  if (cy > 0) cy--;
}

static void newline(void) {
  cx = 0;
  cy++;
  if (cy >= ROWS) { scroll_up(); cy = ROWS - 1; }
  if (cy >= nlines) { nlines = cy + 1; memset(cells[nlines-1], ' ', COLS); }
}

static void putch(char c) {
  if (c == '\r') { cx = 0; return; }
  if (c == '\n') { newline(); return; }
  if (c == '\b' || c == 127) { if (cx > 0) cx--; cells[cy][cx] = ' '; return; }
  if (c == '\t') { do { putch(' '); } while (cx % 8); return; }
  if (c == 7) return; /* bell */
  if ((unsigned char)c < 32) return;
  if (cy >= MAXROWS) scroll_up();
  if (cy >= nlines) nlines = cy + 1;
  cells[cy][cx] = c;
  cx++;
  if (cx >= COLS) newline();
}

static void feed(const char *b, int n) {
  /* Minimal escape handling: strip CSI ... letter and ESC sequences. */
  for (int i = 0; i < n; i++) {
    unsigned char c = b[i];
    if (c == 27) {
      /* ESC [ ... letter  or ESC ( B etc: skip. */
      if (i + 1 < n && b[i+1] == '[') {
        i += 2;
        while (i < n && ((b[i] >= '0' && b[i] <= '?') || b[i] == ';')) i++;
        if (i < n && b[i] == 'H') { /* home */ cx = 0; cy = 0; }
        else if (i < n && b[i] == 'J') { /* clear below */ for (int r = cy; r < nlines; r++) memset(cells[r], ' ', COLS); }
        else if (i < n && b[i] == 'K') { /* clear line */ memset(cells[cy] + cx, ' ', COLS - cx); }
        /* otherwise ignore */
      } else if (i + 1 < n) { i++; }
      continue;
    }
    putch(c);
  }
}

static void redraw(void) {
  XSetForeground(dpy, gc, px("black"));
  XFillRectangle(dpy, win, gc, 0, 0, WW, WH);
  XSetForeground(dpy, gc, px("#33ff33"));
  int base = nlines > ROWS ? nlines - ROWS : 0;
  for (int r = 0; r < ROWS; r++) {
    int li = base + r;
    if (li >= nlines) break;
    char *s = cells[li];
    int len = COLS;
    while (len > 0 && s[len-1] == ' ') len--;
    if (len > 0) XDrawString(dpy, win, gc, 4, r * FH + 13, s, len);
  }
  /* cursor */
  int cr = cy - base;
  if (cr >= 0 && cr < ROWS) {
    XSetForeground(dpy, gc, px("#33ff33"));
    XFillRectangle(dpy, win, gc, 4 + cx * FW, cr * FH + 2, FW, FH);
  }
  XFlush(dpy);
}

static void spawn_shell(char **cmd) {
  struct winsize ws;
  memset(&ws, 0, sizeof(ws));
  ws.ws_col = COLS; ws.ws_row = ROWS;
  child = forkpty(&ptyfd, NULL, NULL, &ws);
  if (child == 0) {
    setenv("TERM", "xterm", 1);
    setenv("DISPLAY", "10.0.2.2:10", 1);
    if (cmd) { execvp(cmd[0], cmd); _exit(127); }
    execl("/bin/bash", "bash", (char *)NULL);
    execl("/bin/sh", "sh", (char *)NULL);
    _exit(127);
  }
  int fl = fcntl(ptyfd, F_GETFL, 0);
  fcntl(ptyfd, F_SETFL, fl | O_NONBLOCK);
}

int main(int argc, char **argv) {
  char **cmd = NULL;
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "-e") && i + 1 < argc) { cmd = &argv[i+1]; break; }
  }
  dpy = XOpenDisplay("10.0.2.2:10");
  if (!dpy) { fprintf(stderr, "craftterm: cannot open 10.0.2.2:10\n"); return 1; }
  scr = DefaultScreen(dpy);
  font = XLoadQueryFont(dpy, "fixed");
  if (!font) font = XLoadQueryFont(dpy, "6x13");
  if (!font) return 1;
  memset(cells, ' ', sizeof(cells));
  for (int i = 0; i < MAXROWS; i++) cells[i][COLS] = 0;

  win = XCreateSimpleWindow(dpy, RootWindow(dpy, scr), 60, 50, WW, WH, 1,
      px("white"), px("black"));
  XStoreName(dpy, win, cmd ? cmd[0] : "craftterm");
  wmDelete = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
  XSetWMProtocols(dpy, win, &wmDelete, 1);
  XSelectInput(dpy, win, ExposureMask | KeyPressMask | StructureNotifyMask);
  gc = XCreateGC(dpy, win, 0, NULL);
  XSetFont(dpy, gc, font->fid);
  XSetBackground(dpy, gc, px("black"));
  XMapWindow(dpy, win);

  spawn_shell(cmd);

  int xfd = ConnectionNumber(dpy);
  for (;;) {
    fd_set rf;
    FD_ZERO(&rf);
    FD_SET(xfd, &rf);
    if (ptyfd >= 0) FD_SET(ptyfd, &rf);
    int mx = xfd > ptyfd ? xfd : ptyfd;
    if (select(mx + 1, &rf, NULL, NULL, NULL) < 0) {
      if (errno == EINTR) continue;
      break;
    }
    if (ptyfd >= 0 && FD_ISSET(ptyfd, &rf)) {
      char buf[4096];
      ssize_t n = read(ptyfd, buf, sizeof(buf));
      if (n > 0) { feed(buf, n); redraw(); }
      else if (n == 0) break;
    }
    while (XPending(dpy)) {
      XEvent ev;
      XNextEvent(dpy, &ev);
      if (ev.type == Expose && ev.xexpose.count == 0) redraw();
      else if (ev.type == KeyPress) {
        char kb[64];
        KeySym ks;
        int n = XLookupString(&ev.xkey, kb, sizeof(kb), &ks, NULL);
        if (n > 0 && ptyfd >= 0) write(ptyfd, kb, n);
        else if (ks == XK_Return && ptyfd >= 0) write(ptyfd, "\n", 1);
        else if (ks == XK_BackSpace && ptyfd >= 0) write(ptyfd, "\177", 1);
        else if (ks == XK_Tab && ptyfd >= 0) write(ptyfd, "\t", 1);
      } else if (ev.type == ClientMessage) {
        if ((Atom)ev.xclient.data.l[0] == wmDelete) goto out;
      } else if (ev.type == DestroyNotify) {
        goto out;
      }
    }
    /* reap */
    int st;
    pid_t w = waitpid(child, &st, WNOHANG);
    if (w == child) break;
  }
out:
  if (child > 0) kill(child, SIGHUP);
  return 0;
}
