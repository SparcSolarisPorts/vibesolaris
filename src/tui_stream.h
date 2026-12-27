/* SPDX-License-Identifier: Unlicense */
#ifndef VIBESOLARIS_TUI_STREAM_H
#define VIBESOLARIS_TUI_STREAM_H

#include <stddef.h>

typedef struct {
    char *data;
    size_t len;
    size_t cap;
    int seen;
    int overflow;
} VSTUIStream;

typedef enum {
    VS_TUI_RENDER_FINAL = 0,
    VS_TUI_RENDER_EXACT = 1,
    VS_TUI_RENDER_SUFFIX = 2
} VSTUIRenderDecision;

void vs_tui_stream_init(VSTUIStream *stream);
void vs_tui_stream_reset(VSTUIStream *stream);
void vs_tui_stream_free(VSTUIStream *stream);
int vs_tui_stream_append(VSTUIStream *stream,const char *data,size_t len);
VSTUIRenderDecision vs_tui_stream_reconcile(const VSTUIStream *stream,
                                             const char *answer,
                                             size_t *suffix_offset);
const char *vs_tui_stream_select_answer(const VSTUIStream *stream,
                                        const char *answer,
                                        int cancelled);

/* Pure mid-turn prompt-line editor (no terminal I/O).  Feed bytes one at a
 * time while the agent worker runs in another thread. */
#define VS_TUI_MIDLINE_MAX 8191
typedef struct {
    char buf[VS_TUI_MIDLINE_MAX + 1];
    size_t len;
    int esc_state;
} VSTUIMidLine;

void vs_tui_midline_reset(VSTUIMidLine *ml);
/* Returns 1 on Enter when non-blank text is ready in ml->buf (caller reads it
 * and then calls vs_tui_midline_reset), otherwise 0.  Backspace removes a full
 * UTF-8 code point; ANSI/arrow escape sequences are swallowed cleanly. */
int vs_tui_midline_byte(VSTUIMidLine *ml, unsigned char ch);

/* 1 for trace kinds that are assistant prose rather than activity steps. */
int vs_tui_trace_is_prose(const char *kind);

/* Format a submitted prompt for the terminal scrollback: full text preserved
 * verbatim (indentation and tabs kept), newlines emitted as CRLF, and unsafe
 * terminal control bytes / invalid UTF-8 replaced so pastes cannot inject
 * escape sequences.  Caller frees the returned string. */
char *vs_tui_format_submitted_echo(const char *text);

/* Bounded in-memory ring of recent submitted user inputs, keeping full text
 * (unlike the 4096-byte Up-arrow history) so long prompts and pastes can be
 * re-expanded on narrow/SSH terminals via /expand-paste or Ctrl+O.
 * Indices are 1-based from oldest retained (1) to newest (count). */
#define VS_TUI_SUBMITTED_MAX 32
#define VS_TUI_SUBMITTED_BYTES 262144
void vs_tui_submitted_clear(void);
int vs_tui_submitted_add(const char *text);
int vs_tui_submitted_count(void);
const char *vs_tui_submitted_get(int index_1based);
void vs_tui_submitted_label(int index_1based, char *out, size_t cap);
char *vs_tui_format_submitted_item(int index_1based);
char *vs_tui_format_submitted_list(void);

/* Mouse reporting: button presses/releases and wheel only (no ?1002 motion
 * tracking, so mouse movement never floods a slow SSH link). */
#define VS_TUI_MOUSE_ENABLE_SEQ "\033[?1000h\033[?1006h"
#define VS_TUI_MOUSE_DISABLE_SEQ "\033[?1006l\033[?1000l"

typedef struct {
    int press;   /* 1 for press/wheel (final 'M'), 0 for release (final 'm') */
    int button;  /* 0 left, 1 middle, 2 right, 64 wheel-up, 65 wheel-down */
    int x, y;    /* 1-based column and row */
    int shift;   /* nonzero if Shift modifier bit set */
} VSTUIMouseEvent;

/* Parse SGR mouse body starting at '<' (after ESC [) of length len, ending in
 * 'M' or 'm'. Returns 1 on success, 0 on malformed/truncated input. */
int vs_tui_mouse_parse_sgr(const char *seq, size_t len, VSTUIMouseEvent *ev);

/* Persisted mouse mode (user-global ~/.vibesolaris/tui.conf, "mouse=auto|on|off").
 * Modes: -1 auto (default), 0 off, 1 on. */
int vs_tui_mouse_mode_parse(const char *text);          /* -1 auto, 0 off, 1 on, -2 invalid */
const char *vs_tui_mouse_mode_name(int mode);
int vs_tui_mouse_config_path(char *out, size_t cap);    /* 0 ok, -1 HOME unavailable */
int vs_tui_mouse_mode_load_file(const char *path);      /* path NULL -> default; returns -1 auto on miss */
int vs_tui_mouse_mode_save_file(const char *path, int mode); /* path NULL -> default; 0 ok, -1 fail */

/* Generic key=value preferences in ~/.vibesolaris/tui.conf.  Saves preserve
 * unrelated keys and comments and write atomically with 0600 permissions. */
int vs_tui_pref_load(const char *path, const char *key, char *out, size_t cap); /* 0 found, -1 missing */
int vs_tui_pref_save(const char *path, const char *key, const char *value);     /* 0 ok, -1 fail */
int vs_tui_colour_mode_parse(const char *text);  /* -1 auto, 1 on, 0 off, -2 invalid */
const char *vs_tui_colour_mode_name(int mode);
int vs_tui_exec_mode_parse(const char *text);    /* 0 auto, 1 plan, 2 manual, -1 invalid */
const char *vs_tui_exec_mode_name(int mode);
int vs_tui_effort_parse(const char *text);       /* 0 default, 1..6 = VS_EFFORT_*, -1 invalid */
const char *vs_tui_effort_name(int effort);

#endif
