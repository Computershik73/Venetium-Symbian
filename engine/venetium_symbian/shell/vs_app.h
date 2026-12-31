/* Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
 *
 * What the engine and the program around it say to each other. The program
 * (app/ on a phone, host/qemu on a PC) has the screen, the fingers and the
 * phone's own editor of text; the engine has the pages and draws the interface
 * (vs_ui.h), a picture that lies over the page's.
 *
 * Engine to program: calls (VS_SYS_APP + ...), from any of its threads.
 * Program to engine: commands in a queue of the program's; after putting one
 * there it writes to the engine's eventfd, and the engine's main thread takes
 * all there are. */
#ifndef VENETIUM_SYMBIAN_SHELL_VS_APP_H_
#define VENETIUM_SYMBIAN_SHELL_VS_APP_H_

#include <vs_host.h>

#ifdef __cplusplus
extern "C" {
#endif

/* (eventfd): the engine is there and takes commands. */
#define VS_APP_ready (VS_SYS_APP + 0)
/* (VsCommand*) -> 1, or 0 where there is none. */
#define VS_APP_next (VS_SYS_APP + 1)
/* (VsCanvas*): the memory to draw a page of this size into. */
#define VS_APP_canvas (VS_SYS_APP + 2)
/* (x, y, width, height, texture, its width << 16 | height): this part of the canvas is new, or of that
 * texture where the graphics chip draws: then all of it is to be shown. */
#define VS_APP_present (VS_SYS_APP + 3)
/* (VsTell, tab, text, length, a, b): what the interface shows. */
#define VS_APP_tell (VS_SYS_APP + 4)

/* (VsGl*, which) -> 0, or an error where there is no graphics chip to draw with. Gives
 * its functions, and the calling thread a context of its own, whose textures the
 * program can show, and the other thread's can draw. |which|: 0 draws, 1 fills. */
#define VS_APP_gl (VS_SYS_APP + 5)
/* (milliseconds) -> 1 when the last texture given to VS_APP_present was shown, 0
 * when it was not in that time. Until then it must not be drawn into. */
#define VS_APP_shown (VS_SYS_APP + 6)

/* (const VsUi*) -> 1, or 0 where the last one is not shown yet: then nothing was
 * taken. Until it is, the picture must not be drawn into. (NULL: is it?) */
#define VS_APP_ui (VS_SYS_APP + 7)
/* (const VsEdit*): the phone's editor opens for a field, unseen, or changes; NULL: it
 * closes. */
#define VS_APP_edit (VS_SYS_APP + 8)
/* (text, length): as if typed into it; "" takes away what is chosen. */
#define VS_APP_edit_more (VS_SYS_APP + 9)
/* (text, length): to the phone's clipboard. */
#define VS_APP_copy (VS_SYS_APP + 10)
/* (): the program is to end. */
#define VS_APP_exit (VS_SYS_APP + 11)
/* (): another tab's page comes: what was shown of the last one is not to be seen
 * any more, until there is something of the new one. */
#define VS_APP_page_gone (VS_SYS_APP + 12)

/* (VsDrive*, how many there is room for) -> how many: the disks one can write to. */
#define VS_APP_drives (VS_SYS_APP + 13)
/* (path, length) -> 0, or an error: the phone's own program for such files opens it,
 * the installer a package. */
#define VS_APP_open (VS_SYS_APP + 14)

/* Sound: samples of 16 bits, one stream for each number. All calls for a number are
 * the same thread's: on a phone its own scheduler runs within them. */
/* (samples a second, channels, frames of a part) -> a number, or an error */
#define VS_APP_sound_open (VS_SYS_APP + 15)
/* (number, milliseconds): until there is room for another part. -> how many frames
 * are yet to be heard; an error: -L_EAGAIN when there was none in that time. */
#define VS_APP_sound_wait (VS_SYS_APP + 16)
/* (number, samples, 0..256: how loud): a part. */
#define VS_APP_sound_write (VS_SYS_APP + 17)
#define VS_APP_sound_close (VS_SYS_APP + 18)

/* Films: H.264 for the phone's own decoder, a picture at a time (Annex B). All calls
 * but film_wake are the same thread's, as above. */
/* (const VsFilm*) -> a number, or an error: there is none, or not for such a film.
 * Takes up to 3 s. */
#define VS_APP_film_open (VS_SYS_APP + 19)
/* (number, data, bytes, time in us: low and high word) -> 1, or 0: no room now. With
 * VS_FILM_KEY among the bytes it is a picture to begin with, and may be answered with
 * -EAGAIN: the phone was turned, to be opened anew with this one, for another size. */
#define VS_FILM_KEY 0x40000000
#define VS_APP_film_put (VS_SYS_APP + 20)
/* (number, VsPicture*) -> 1, or 0: none is ready. Valid until the next call for it. */
#define VS_APP_film_get (VS_SYS_APP + 21)
/* (number, milliseconds): until there is room or a picture, or film_wake. */
#define VS_APP_film_wait (VS_SYS_APP + 22)
/* (number), from any thread. */
#define VS_APP_film_wake (VS_SYS_APP + 23)
#define VS_APP_film_close (VS_SYS_APP + 25)

/* (anchor, caret, 1: the keyboard is to come again): what is chosen in the editor, in
 * UTF-16 units. */
#define VS_APP_edit_choose (VS_SYS_APP + 26)
/* (): what the phone's clipboard has comes in its place. */
#define VS_APP_edit_paste (VS_SYS_APP + 27)

typedef struct VsFilm {
  int width, height;
  int profile; /* 66 baseline, 77 main, 100 high */
  int level;   /* 30 for 3.0 */
  /* The first picture (0: not known yet), so that no more memory is taken than it needs. */
  const void* first;
  int first_size;
} VsFilm;
typedef struct VsPicture {
  const unsigned char* planes[3]; /* Y, U, V: 4:2:0 */
  int strides[3];
  int width, height;
  int smaller; /* all that is to be seen of the film's picture, made to fit the screen */
  long long time_us;
} VsPicture;
/* What is larger than the screen the decoder makes smaller itself, which leaves less to
 * copy. It is quicker then, too: of 720p an E7 gives 23 pictures a second as they are, 31
 * of 640x360, 38 of 544x306, 43 of 480x270. A film has 30, and the page needs some of the
 * time: so 544. And 360 for one that lies in an upright screen, which has no more: a third
 * to copy and to draw. 0: it is not larger. */
static inline int VsFilmFits(int width, int height, int upright, int* to_width, int* to_height) {
  const int most = width > height ? width : height;
  const int to = upright && width > height ? 360 : most > 900 ? 544 : 640;
  if (most <= to + 16) return 0;
  /* (Rows of the colors begin where four divides.) */
  *to_width = width == most ? to : (width * to / most + 4) & ~7;
  *to_height = height == most ? to : (height * to / most + 1) & ~1;
  if (*to_width < 16) *to_width = 16;
  if (*to_height < 16) *to_height = 16;
  return 1;
}

typedef struct VsDrive {
  char letter;       /* 'C' */
  char folder[123];  /* for Venetium's own files, as the engine names them, */
  char downloads[124]; /* and for the user's */
  long long size, free; /* bytes */
} VsDrive;

/* The interface: a picture as large as the screen, of which these parts are
 * seen. */
#define VS_UI_PARTS 6
typedef struct VsUiPart {
  short x, y, width, height;
  short slide; /* shown so much lower than it is in the picture */
  short blend; /* 0: nothing of what is below it shines through */
} VsUiPart;
typedef struct VsUi {
  const void* pixels; /* 32 bits each, blue first, multiplied by their alpha */
  int stride;         /* bytes */
  int width, height;
  int x, y, new_width, new_height; /* this of it is new */
  int page_x, page_y, page_width, page_height; /* the page's place; 0 wide: not seen */
  unsigned ground;    /* 0xRRGGBB, where neither is */
  int count;
  VsUiPart parts[VS_UI_PARTS];
} VsUi;

typedef struct VsEdit {
  int x, y, width, height;
  int font;             /* pixels */
  unsigned color, ground; /* 0xRRGGBB */
  int flags;
#define VS_EDIT_BEGIN 1   /* with this text, not only at another place */
#define VS_EDIT_ALL 2     /* all of it chosen */
#define VS_EDIT_ADDRESS 4 /* no capitals, no words offered */
#define VS_EDIT_SECRET 8
#define VS_EDIT_BOLD 16
#define VS_EDIT_LINES 32  /* Enter begins another line */
  int length;
  const char* text; /* UTF-8 */
} VsEdit;

typedef struct VsGl {
  void (*AttachShader)(unsigned, unsigned);
  void (*BindAttribLocation)(unsigned, unsigned, const char*);
  void (*BindFramebuffer)(unsigned, unsigned);
  void (*BindTexture)(unsigned, unsigned);
  void (*BlendFunc)(unsigned, unsigned);
  unsigned (*CheckFramebufferStatus)(unsigned);
  void (*Clear)(unsigned);
  void (*ClearColor)(float, float, float, float);
  void (*CompileShader)(unsigned);
  unsigned (*CreateProgram)(void);
  unsigned (*CreateShader)(unsigned);
  void (*DeleteTextures)(int, const unsigned*);
  void (*Disable)(unsigned);
  void (*DrawArrays)(unsigned, int, int);
  void (*Enable)(unsigned);
  void (*EnableVertexAttribArray)(unsigned);
  void (*Finish)(void);
  void (*Flush)(void);
  void (*FramebufferTexture2D)(unsigned, unsigned, unsigned, unsigned, int);
  void (*GenFramebuffers)(int, unsigned*);
  void (*GenTextures)(int, unsigned*);
  unsigned (*GetError)(void);
  void (*GetProgramiv)(unsigned, unsigned, int*);
  int (*GetUniformLocation)(unsigned, const char*);
  void (*LinkProgram)(unsigned);
  void (*ReadPixels)(int, int, int, int, unsigned, unsigned, void*);
  void (*Scissor)(int, int, int, int);
  void (*ShaderSource)(unsigned, int, const char* const*, const int*);
  void (*TexImage2D)(unsigned, int, int, int, int, int, unsigned, unsigned, const void*);
  void (*TexParameteri)(unsigned, unsigned, int);
  void (*TexSubImage2D)(unsigned, int, int, int, int, int, unsigned, unsigned, const void*);
  void (*Uniform1f)(int, float);
  void (*Uniform1i)(int, int);
  void (*Uniform2f)(int, float, float);
  void (*Uniform4f)(int, float, float, float, float);
  void (*UseProgram)(unsigned);
  void (*VertexAttribPointer)(unsigned, int, unsigned, unsigned char, int, const void*);
  void (*Viewport)(int, int, int, int);
  void (*ActiveTexture)(unsigned);
} VsGl;

typedef struct VsCanvas {
  int width, height; /* in; pixels */
  void* pixels;      /* out: 32 bits each, blue first, without alpha */
  int stride;        /* out: bytes */
} VsCanvas;

typedef enum VsTell {
  VS_TELL_TAB_NEW = 1,  /* a tab is there; it is the selected one if a is 1 */
  VS_TELL_TAB_GONE,
  VS_TELL_TAB_SELECTED,
  VS_TELL_URL,          /* text */
  VS_TELL_TITLE,        /* text */
  VS_TELL_LOADING,      /* a: 1 or 0 */
  VS_TELL_PROGRESS,     /* a: 0 to 100 */
  VS_TELL_CAN_GO,       /* a: back, b: forward */
  VS_TELL_SECURITY,     /* a: 0 none, 1 good, 2 bad */
  VS_TELL_KEYBOARD,     /* a: 0 hide, else ui::TextInputType; b: its mode; text: what is in the field */
  VS_TELL_DIALOG,       /* (none any more: the interface asks) */
  VS_TELL_FULLSCREEN,   /* a: 1 or 0 */
  VS_TELL_FIND,         /* a: which match, b: of how many */
  VS_TELL_ERROR,        /* text: for the user */
} VsTell;

typedef enum VsCommandKind {
  VS_DO_NOTHING = 0,
  VS_DO_RESIZE,     /* the screen's: a: width, b: height in pixels, c: how many hundredths of a pixel
                       a point of the interface has */
  VS_DO_TOUCH,      /* a: 0 down 1 move 2 up 3 cancel, b: x, c: y on the screen, d: which finger, time */
  VS_DO_KEY,        /* a: Windows' key code, b: 1 down 0 up, c: ui::EventFlags */
  VS_DO_TEXT,       /* text: typed */
  VS_DO_COMPOSE,    /* text: not final yet ("": none); a: the caret in it */
  VS_DO_LOAD,       /* text: an address, or words to search for */
  VS_DO_GO,         /* a: -1, 1; 0: again; 2: again, past the cache */
  VS_DO_STOP,
  VS_DO_TAB_NEW,    /* text: the address */
  VS_DO_TAB_SELECT, /* a: tab */
  VS_DO_TAB_CLOSE,  /* a: tab */
  VS_DO_VISIBLE,    /* a: 1 or 0 */
  VS_DO_ANSWER,     /* a: the dialog's number, b: 1 yes 0 no; text */
  VS_DO_FIND,       /* text; a: 1 next, -1 previous, 0 new; "" ends */
  VS_DO_ZOOM,       /* a: percent */
  VS_DO_DESKTOP,    /* a: 1 or 0, for the selected tab */
  VS_DO_FIELD,      /* text: all that the focused field holds from now on */
  VS_DO_SCRIPT,     /* text: runs in the page (for trying things) */
  VS_DO_QUIT,
  VS_DO_MEMORY,     /* the log is told who holds the engine's memory */
  VS_DO_EDITED,     /* text: all that is in the editor now; a: the anchor, b: the caret */
  VS_DO_EDIT_ENTER, /* its Enter */
  VS_DO_EDIT_END,   /* its keyboard was put away */
  VS_DO_KEYBOARD,   /* a: how much of the screen's foot the keyboard has */
  VS_DO_BACK,       /* the phone's own Back */
  VS_DO_UI,         /* text: something of the interface by its name (for trying things) */
  VS_DO_EDIT_CHOSEN, /* a: the anchor, b: the caret, moved by keys */
} VsCommandKind;

#define VS_COMMAND_TEXT 2048
typedef struct VsCommand {
  int kind;
  int a, b, c, d;
  unsigned time_ms; /* of the program's clock, touches' */
  int length;       /* of the text */
  char text[VS_COMMAND_TEXT]; /* UTF-8 */
} VsCommand;

#ifdef __cplusplus
}
#endif

#endif /* VENETIUM_SYMBIAN_SHELL_VS_APP_H_ */
