// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// The program around the engine (engine/venetium_symbian/shell/vs_app.h) for a PC:
// its screen is memory, saved as pictures when asked, its user is a script
// (the file VSRUN_SCRIPT names), one command a line:
//
//   wait MS | idle MS (until nothing was drawn for so long) | loaded MS (at most)
//   shot FILE.ppm (the page with the interface over it) | tap X Y | hold X Y
//   swipe X1 Y1 X2 Y2 MS | load ADDRESS | go N | text WORDS | field WORDS | key CODE
//   new ADDRESS | select TAB | close TAB | resize W H | script JAVASCRIPT
//   ui NAME (a command of the interface: Browser::Do) | back (the phone's key)
//   type WORDS (into the interface's field) | clear | enter | keyboard HEIGHT
//   memory | calls | quit
//
// Places are the screen's: a page begins below the toolbar (53 pixels).

#include <fcntl.h>
#include <sched.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "../../engine/venetium_symbian/shell/vs_app.h"
#include "../kernel/linux_abi.h"

extern "C" long vsrun_raw(long n, long a, long b, long c, long d, long e, long f);
extern "C" long vsrun_clone(long flags, long sp, long ptid, long ctid, long fn, long arg);
extern "C" void vsrun_tell_calls(void);
extern "C" long (*vsrun_engine_call)(long n, long a, long b, long c, long d, long e, long f);

static VsCanvas g_canvas;
static VsUi g_ui;                // the interface as it was given last, and a copy of its pixels
static unsigned* g_ui_pixels;
static int g_width = 360, g_height = 640, g_scale = 120;   // the screen's
static char g_edit[4096];        // what the phone's editor would have in it
static bool g_editing;
static int g_anchor, g_caret;    // UTF-16 units, as the engine has them
static char g_board[4096];       // the clipboard

// The byte in g_edit where so many units are before it; and how many it has.
static int Byte(int units) { int i = 0; for (; g_edit[i] && units > 0; units--) { const int f = (g_edit[i] & 0xf8) == 0xf0; i++; while ((g_edit[i] & 0xc0) == 0x80) i++; units -= f; } return i; }
static int Units(const char* s) { int n = 0; for (; *s; s++) n += (*s & 0xc0) != 0x80 ? ((*s & 0xf8) == 0xf0 ? 2 : 1) : 0; return n; }
static void Insert(const char* more) {
  static char all[4096];
  const int from = g_anchor < g_caret ? g_anchor : g_caret, to = g_anchor < g_caret ? g_caret : g_anchor;
  snprintf(all, sizeof all, "%.*s%s%s", Byte(from), g_edit, more, g_edit + Byte(to));
  strcpy(g_edit, all);
  g_anchor = g_caret = from + Units(more);
}
static volatile bool g_seen;     // something of the page in front
static volatile int g_frames, g_event = -1, g_loading = 1, g_lock;
static volatile long long g_drawn;
static bool g_tell;  // VSRUN_FRAMES: when each touch was taken and each frame came
static VsCommand g_ring[64];
static volatile unsigned g_head, g_tail;

static long long Now() { l_timespec64 t; vsrun_raw(N_clock_gettime64, 1, (long)&t, 0, 0, 0, 0); return t.tv_sec * 1000ll + t.tv_nsec / 1000000; }
// (A signal, tools/threads.sh's, does not end it.)
static void Sleep(long ms) { l_timespec64 t = {ms / 1000, (ms % 1000) * 1000000}; while (vsrun_raw(N_clock_nanosleep_time64, 1, 0, (long)&t, (long)&t, 0, 0) == -L_EINTR) {} }
static void Lock() { while (__sync_lock_test_and_set(&g_lock, 1)) Sleep(1); }
static void Unlock() { __sync_lock_release(&g_lock); }
static long long g_start;
#define SAY(...) do { char t_[2300]; int n_ = snprintf(t_, sizeof t_, "[%6lld] ", Now() - g_start); n_ += snprintf(t_ + n_, sizeof t_ - n_, __VA_ARGS__); vsrun_raw(SYS_write, 1, (long)t_, n_ < 2299 ? n_ : 2299, 0, 0, 0); } while (0)

static void Do(int kind, int a = 0, int b = 0, int c = 0, int d = 0, const char* text = "") {
  VsCommand& m = g_ring[g_tail % 64];
  memset(&m, 0, 32);
  m.kind = kind; m.a = a; m.b = b; m.c = c; m.d = d; m.length = (int)strlen(text); memcpy(m.text, text, m.length);
  __sync_synchronize();
  g_tail++;
  unsigned long long one = 1;
  vsrun_engine_call(N_write, g_event, (long)&one, 8, 0, 0, 0);
}

// The page where it is, and the parts of the interface over it (app/venetium's chip.cpp).
static unsigned g_screen[1024 * 1024];
static void Compose() {
  const int w = g_width, h = g_height;
  const unsigned ground = 0xff000000 | g_ui.ground;
  for (int i = 0; i < w * h; i++) g_screen[i] = ground;
  if (g_ui.page_width > 0 && g_canvas.pixels && g_seen) {
    for (int y = 0; y < g_canvas.height; y++) {
      const int to = y + g_ui.page_y;
      if (to < 0 || to >= h) continue;
      const int n = g_canvas.width < w - g_ui.page_x ? g_canvas.width : w - g_ui.page_x;
      memcpy(g_screen + to * w + g_ui.page_x, (char*)g_canvas.pixels + y * g_canvas.stride, n * 4);
    }
  }
  if (!g_ui_pixels) return;
  for (int i = 0; i < g_ui.count; i++) {
    const VsUiPart& p = g_ui.parts[i];
    for (int y = p.y; y < p.y + p.height; y++) {
      const int to = y + p.slide;
      if (to < 0 || to >= h || y < 0 || y >= g_ui.height) continue;
      for (int x = p.x; x < p.x + p.width && x < w; x++) {
        const unsigned c = g_ui_pixels[y * g_ui.width + x], a = p.blend ? 255 - (c >> 24) : 0;
        unsigned& d = g_screen[to * w + x];
        unsigned r = 0;
        for (int s = 0; s < 24; s += 8) { unsigned v = ((c >> s) & 255) + (((d >> s) & 255) * a + 127) / 255; r |= (v > 255 ? 255 : v) << s; }
        d = r;
      }
    }
  }
}

static void Shot(const char* path) {
  Lock();
  Compose();
  Unlock();
  long fd = vsrun_raw(SYS_open, (long)path, O_WRONLY | O_CREAT | O_TRUNC, 0644, 0, 0, 0);
  char head[64];
  vsrun_raw(SYS_write, fd, (long)head, snprintf(head, sizeof head, "P6\n%d %d\n255\n", g_width, g_height), 0, 0, 0);
  static unsigned char row[4096 * 3];
  for (int y = 0; y < g_height; y++) {
    const unsigned char* p = (unsigned char*)(g_screen + y * g_width);
    for (int x = 0; x < g_width; x++) { row[x * 3] = p[x * 4 + 2]; row[x * 3 + 1] = p[x * 4 + 1]; row[x * 3 + 2] = p[x * 4]; }
    vsrun_raw(SYS_write, fd, (long)row, g_width * 3, 0, 0, 0);
  }
  vsrun_raw(SYS_close, fd, 0, 0, 0, 0, 0);
  SAY("shot %s after %d frames\n", path, g_frames);
}

// "drive E 11700 /tmp/e": disk E: with 11700 MB free, whose packages are in that folder.
static VsDrive g_drives[8];
static int g_drive_count;
static bool g_no_installer;
static void SetDrive(const char* words) {
  VsDrive drive = {};
  int megabytes = 0;
  if (sscanf(words, "%c %d %110s", &drive.letter, &megabytes, drive.folder) != 3) return;
  snprintf(drive.downloads, sizeof drive.downloads, "%s/Downloads", drive.folder);
  drive.free = (long long)megabytes << 20;
  drive.size = drive.free * 2;
  Lock();
  int i = 0;
  while (i < g_drive_count && g_drives[i].letter != drive.letter) i++;
  if (i < 8) { g_drives[i] = drive; if (i == g_drive_count) g_drive_count++; }
  Unlock();
}

static struct { long fd, rate, channels, frames, written; long long began; } g_sounds[16];
static struct { int width, height, smaller, count; volatile int wake; long long times[16]; unsigned char* pixels; } g_film;

static char g_script[65536];
static void Script(void*) {
  while (g_event < 0) Sleep(20);
  SAY("the engine is ready\n");
  Do(VS_DO_RESIZE, g_width, g_height, g_scale);
  for (char* line = strtok(g_script, "\n"); line; line = strtok(NULL, "\n")) {
    int a = 0, b = 0, c = 0, d = 0, e = 0;
    const char* rest = strchr(line, ' ');
    rest = rest ? rest + 1 : "";
    sscanf(rest, "%d %d %d %d %d", &a, &b, &c, &d, &e);
#define IS(word) (!strncmp(line, word, sizeof word - 1) && (line[sizeof word - 1] == ' ' || !line[sizeof word - 1]))
    if (IS("wait")) Sleep(a);
    else if (IS("idle")) { long long t = Now(); while (Now() - (g_drawn > t ? g_drawn : t) < a && Now() - t < a + 5000) Sleep(20); }  // (a caret blinks for ever)
    else if (IS("loaded")) { long long t = Now(); Sleep(300); while (g_loading && Now() - t < a) Sleep(20); SAY(g_loading ? "still loading\n" : "loaded in %lld ms\n", Now() - t); }
    else if (IS("shot")) Shot(rest);
    else if (IS("tap")) { Do(VS_DO_TOUCH, 0, a, b); Sleep(60); Do(VS_DO_TOUCH, 2, a, b); }
    else if (IS("hold")) { Do(VS_DO_TOUCH, 0, a, b); for (int i = 0; i < 30; i++) { Sleep(30); Do(VS_DO_TOUCH, 1, a + i % 2, b + i % 3); } Do(VS_DO_TOUCH, 2, a, b); }  // (a finger is never still)
    else if (IS("swipe")) { int n = e / 16 + 1, f = g_frames; long long t = Now(); Do(VS_DO_TOUCH, 0, a, b); for (int i = 1; i <= n; i++) { Sleep(16); Do(VS_DO_TOUCH, 1, a + (c - a) * i / n, b + (d - b) * i / n); } Do(VS_DO_TOUCH, 2, c, d); SAY("swipe: %d frames in %lld ms\n", g_frames - f, Now() - t); }
    else if (IS("load")) { g_loading = 1; Do(VS_DO_LOAD, 0, 0, 0, 0, rest); }
    else if (IS("go")) Do(VS_DO_GO, a);
    else if (IS("text")) Do(VS_DO_TEXT, 0, 0, 0, 0, rest);
    else if (IS("field")) Do(VS_DO_FIELD, 0, 0, 0, 0, rest);
    else if (IS("key")) { Do(VS_DO_KEY, a, 1); Do(VS_DO_KEY, a, 0); }
    else if (IS("new")) { g_loading = 1; Do(VS_DO_TAB_NEW, 0, 0, 0, 0, rest); }
    else if (IS("select")) Do(VS_DO_TAB_SELECT, a);
    else if (IS("close")) Do(VS_DO_TAB_CLOSE, a);
    else if (IS("resize")) { Lock(); g_width = a; g_height = b; Unlock(); Do(VS_DO_RESIZE, a, b, g_scale); }
    else if (IS("drive")) SetDrive(rest);
    else if (IS("noinstaller")) g_no_installer = true;
    else if (IS("ui")) Do(VS_DO_UI, 0, 0, 0, 0, rest);
    else if (IS("back")) Do(VS_DO_BACK);
    else if (IS("type")) { if (!g_editing) SAY("? nothing is edited\n"); Insert(rest); Do(VS_DO_EDITED, g_anchor, g_caret, 0, 0, g_edit); }
    else if (IS("erase")) { if (g_anchor == g_caret && g_caret) g_anchor--; Insert(""); Do(VS_DO_EDITED, g_anchor, g_caret, 0, 0, g_edit); }
    else if (IS("arrow")) { g_caret += a; if (g_caret < 0) g_caret = 0; if (g_caret > Units(g_edit)) g_caret = Units(g_edit); g_anchor = g_caret; Do(VS_DO_EDIT_CHOSEN, g_anchor, g_caret); }
    else if (IS("clear")) { g_edit[0] = 0; g_anchor = g_caret = 0; Do(VS_DO_EDITED); }
    else if (IS("edited")) SAY("edited: \"%.300s\" %d %d\n", g_edit, g_anchor, g_caret);
    else if (IS("enter")) Do(VS_DO_EDIT_ENTER);
    else if (IS("keyboard")) Do(VS_DO_KEYBOARD, a);
    else if (IS("script")) Do(VS_DO_SCRIPT, 0, 0, 0, 0, rest);
    else if (IS("memory")) { VsMemory m; vsrun_engine_call(VS_SYS_memory, (long)&m, 0, 0, 0, 0, 0); SAY("memory: the engine has %u MB of %u MB of addresses\n", m.mapped >> 20, m.reserved >> 20); vsrun_engine_call(VS_SYS_memory_tell, 0, 0, 0, 0, 0, 0); Do(VS_DO_MEMORY); }
    else if (IS("calls")) { SAY("frames so far: %d\n", g_frames); vsrun_tell_calls(); }
    else if (IS("quit")) Do(VS_DO_QUIT);
    else if (*line && *line != '#') SAY("? %s\n", line);
  }
}

extern "C" void vsrun_app_start(void) {
  const char* path = getenv("VSRUN_SCRIPT");
  if (!path) return;
  g_start = Now();
  g_tell = getenv("VSRUN_FRAMES") != NULL;
  int fd = open(path, O_RDONLY);
  if (fd < 0 || read(fd, g_script, sizeof g_script - 1) < 0) { fprintf(stderr, "vsrun: no script\n"); exit(127); }
  // (The engine asks for the disks before the script begins.)
  for (const char* line = g_script; line && !strncmp(line, "drive ", 6); line = strchr(line, '\n') ? strchr(line, '\n') + 1 : NULL) SetDrive(line + 6);
  char* stack = (char*)mmap(NULL, 262144, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  vsrun_clone(CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND | CLONE_THREAD | CLONE_SYSVSEM, (long)stack + 262144, 0, 0, (long)Script, 0);
}

extern "C" long vsrun_app_call(long n, long a, long b, long c, long d, long e, long f) {
  switch (n) {
    case VS_APP_ready: g_event = a; return 0;
    case VS_APP_next: {
      if (g_head == g_tail) return 0;
      const VsCommand& m = g_ring[g_head % 64];
      if (g_tell && m.kind == VS_DO_TOUCH) SAY("touch %d at %d,%d taken\n", m.a, m.b, m.c);
      memcpy((void*)a, &m, offsetof(VsCommand, text) + m.length);
      __sync_synchronize();
      g_head++;
      return 1;
    }
    case VS_APP_canvas: {
      VsCanvas* canvas = (VsCanvas*)a;
      canvas->stride = canvas->width * 4;
      canvas->pixels = (void*)vsrun_raw(SYS_mmap2, 0, canvas->stride * canvas->height, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
      Lock(); g_canvas = *canvas; Unlock();
      SAY("canvas %dx%d\n", canvas->width, canvas->height);
      return 0;
    }
    case VS_APP_page_gone: g_seen = false; return 0;
    case VS_APP_present: g_seen = true; g_frames++; if (g_tell) SAY("frame %ld,%ld %ldx%ld\n", a, b, c, d); g_drawn = Now(); if (g_frames == 1) SAY("first frame\n"); return 0;
    case VS_APP_ui: {
      const VsUi* ui = (const VsUi*)a;
      if (!ui) return 1;
      Lock();
      const int size = ui->width * ui->height * 4;
      if (!g_ui_pixels || g_ui.width != ui->width || g_ui.height != ui->height) {
        if (g_ui_pixels) vsrun_raw(SYS_munmap, (long)g_ui_pixels, g_ui.width * g_ui.height * 4, 0, 0, 0, 0);
        g_ui_pixels = (unsigned*)vsrun_raw(SYS_mmap2, 0, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
      }
      for (int y = ui->y; y < ui->y + ui->new_height; y++) memcpy(g_ui_pixels + y * ui->width + ui->x, (const char*)ui->pixels + y * ui->stride + ui->x * 4, ui->new_width * 4);
      g_ui = *ui;
      Unlock();
      g_drawn = Now();
      if (g_tell) SAY("ui %d,%d %dx%d, %d parts, page %d,%d %dx%d\n", ui->x, ui->y, ui->new_width, ui->new_height, ui->count, ui->page_x, ui->page_y, ui->page_width, ui->page_height);
      return 1;
    }
    case VS_APP_edit: {
      const VsEdit* edit = (const VsEdit*)a;
      g_editing = edit != NULL;
      if (!edit) { SAY("edit: ends\n"); g_edit[0] = 0; return 0; }
      if (edit->flags & VS_EDIT_BEGIN) { int n = edit->length < (int)sizeof g_edit - 1 ? edit->length : (int)sizeof g_edit - 1; memcpy(g_edit, edit->text, n); g_edit[n] = 0; g_caret = Units(g_edit); g_anchor = edit->flags & VS_EDIT_ALL ? 0 : g_caret; }
      SAY("edit: %d,%d %dx%d font %d flags %d \"%.200s\"\n", edit->x, edit->y, edit->width, edit->height, edit->font, edit->flags, g_edit);
      return 0;
    }
    case VS_APP_edit_more: { char more[1024]; snprintf(more, sizeof more, "%.*s", (int)b, (const char*)a); Insert(more); Do(VS_DO_EDITED, g_anchor, g_caret, 0, 0, g_edit); return 0; }
    case VS_APP_edit_choose: g_anchor = a; g_caret = b; SAY("chosen: %ld to %ld%s\n", a, b, c ? ", with the keyboard" : ""); return 0;
    case VS_APP_edit_paste: Insert(g_board); Do(VS_DO_EDITED, g_anchor, g_caret, 0, 0, g_edit); return 0;
    case VS_APP_copy: snprintf(g_board, sizeof g_board, "%.*s", (int)b, (const char*)a); SAY("copied: \"%.300s\"\n", g_board); return 0;
    // Sound: into a file of samples, as fast as it would be heard. (VSRUN_SOUND: its name.)
    case VS_APP_sound_open: {
      static int last;
      const int number = __sync_add_and_fetch(&last, 1);
      if (number >= 16) return -L_ENOMEM;
      auto& sound = g_sounds[number];
      const char* path = getenv("VSRUN_SOUND");
      char name[300];
      snprintf(name, sizeof name, "%s%d", path ? path : "", number);
      sound.fd = path ? vsrun_raw(SYS_open, (long)name, O_WRONLY | O_CREAT | O_TRUNC, 0644, 0, 0, 0) : 0;
      sound.rate = a; sound.channels = b; sound.frames = c; sound.written = 0; sound.began = Now();
      SAY("sound %d: %ld Hz, %ld channels, parts of %ld\n", number, a, b, c);
      return number;
    }
    case VS_APP_sound_wait: {
      auto& sound = g_sounds[a];
      for (long long until = Now() + b;; Sleep(5)) {
        long long heard = (Now() - sound.began) * sound.rate / 1000;
        if (heard > sound.written) { sound.began += (heard - sound.written) * 1000 / sound.rate; heard = sound.written; }  // (it ran dry)
        if (sound.written - heard <= 3 * sound.frames) return sound.written - heard;
        if (Now() >= until) return -L_EAGAIN;
      }
    }
    case VS_APP_sound_write:
      if (g_sounds[a].fd > 0) vsrun_raw(SYS_write, g_sounds[a].fd, b, g_sounds[a].frames * g_sounds[a].channels * 2, 0, 0, 0);
      g_sounds[a].written += g_sounds[a].frames;
      return g_sounds[a].frames;
    case VS_APP_sound_close: SAY("sound %ld: over after %ld frames\n", a, g_sounds[a].written); if (g_sounds[a].fd > 0) vsrun_raw(SYS_close, g_sounds[a].fd, 0, 0, 0, 0, 0); return 0;
    // Films: a picture for each that is put, by its time, two behind and in order, as
    // a decoder would give them: gray, with a white bar that goes on. (VSRUN_FILMS=1)
    case VS_APP_film_open: {
      if (!getenv("VSRUN_FILMS")) return -L_ENOENT;
      const VsFilm& film = *(const VsFilm*)a;
      g_film.width = film.width; g_film.height = film.height;
      g_film.smaller = VsFilmFits(film.width, film.height, 1, &g_film.width, &g_film.height);
      g_film.count = 0; g_film.wake = 0;
      if (!g_film.pixels) g_film.pixels = (unsigned char*)vsrun_raw(SYS_mmap2, 0, 1920 * 1088 * 3 / 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
      SAY("film: %dx%d, profile %d, level %d\n", film.width, film.height, film.profile, film.level);
      return 1;
    }
    case VS_APP_film_put: {
      const unsigned char* data = (const unsigned char*)b;
      if (g_film.count >= 6) return 0;
      c &= ~VS_FILM_KEY;
      if (c < 5 || data[0] || data[1] || (data[2] != 1 && (data[2] || data[3] != 1))) { SAY("film: that is no Annex B\n"); return -L_EINVAL; }
      long long time = (long long)((unsigned long long)(unsigned)e << 32 | (unsigned)d);
      // (In the order they are decoded in, as a phone gives them.)
      g_film.times[g_film.count++] = time;
      return 1;
    }
    case VS_APP_film_get: {
      // (The last one stays inside until another comes.)
      if (g_film.count < 2) return 0;
      VsPicture& picture = *(VsPicture*)b;
      const int w = g_film.width, h = g_film.height;
      picture.time_us = g_film.times[0];
      memmove(g_film.times, g_film.times + 1, --g_film.count * sizeof *g_film.times);
      memset(g_film.pixels, 90, w * h); memset(g_film.pixels + w * h, 100, w * h / 4); memset(g_film.pixels + w * h * 5 / 4, 160, w * h / 4);
      const int at = (int)(picture.time_us / 10000 % (w - 20));
      for (int y = 0; y < h; y++) memset(g_film.pixels + y * w + at, 235, 20);
      picture.planes[0] = g_film.pixels; picture.planes[1] = g_film.pixels + w * h; picture.planes[2] = picture.planes[1] + w * h / 4;
      picture.strides[0] = w; picture.strides[1] = picture.strides[2] = w / 2; picture.width = w; picture.height = h; picture.smaller = g_film.smaller;
      return 1;
    }
    case VS_APP_film_wait: for (long long until = Now() + b; Now() < until && !g_film.wake;) Sleep(2); g_film.wake = 0; return 0;
    case VS_APP_film_wake: g_film.wake = 1; return 0;
    case VS_APP_film_close: SAY("film: over\n"); return 0;
    case VS_APP_drives: {
      VsDrive* to = (VsDrive*)a;
      int count = 0;
      Lock();
      for (; count < g_drive_count && count < b; count++) to[count] = g_drives[count];
      Unlock();
      return count;
    }
    case VS_APP_open: SAY("open: %.*s\n", (int)b, (const char*)a); return g_no_installer ? -L_ENOENT : 0;
    case VS_APP_exit: SAY("the engine is done\n"); vsrun_raw(SYS_exit_group, 0, 0, 0, 0, 0, 0); return 0;
    case VS_APP_tell: {
      static const char* const kNames[] = {"?", "tab new", "tab gone", "tab selected", "url", "title", "loading", "progress", "can go", "security", "keyboard", "dialog", "fullscreen", "find", "error"};
      if (a == VS_TELL_LOADING) g_loading = e;
      if (a != VS_TELL_PROGRESS) SAY("tell: %s, tab %ld, \"%.*s\" %ld %ld\n", a > 0 && a <= 14 ? kNames[a] : "?", b, (int)(d > 300 ? 300 : d), (const char*)c, e, f);
      return 0;
    }
  }
  return -L_ENOSYS;
}
