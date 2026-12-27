/* SPDX-License-Identifier: Unlicense */
#include "vibesolaris.h"
#include "stream_sanitize.h"
#include "gui_scroll.h"
#include "gui_layout.h"
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <errno.h>
#include <signal.h>
#include <sys/select.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <unistd.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <locale.h>
#include <limits.h>
#include <pthread.h>
#include "thread_stack.h"
#include <fcntl.h>

#define UI_MAX_MESSAGES 128
#define UI_INPUT_MAX 8192
#define UI_SIDEBAR_W 228
#define UI_SIDEBAR_COMPACT_W 188
#define UI_TOPBAR_H 58
#define UI_COMPOSER_H 208
#define UI_ROLE_USER 0
#define UI_ROLE_ASSISTANT 1
#define UI_ROLE_TRACE 2

typedef struct {
    int role;
    char *text;
    size_t text_len;
    size_t text_cap;
    int collapsed;
    int layout_valid;
    int layout_cw;
    int layout_collapsed;
    int layout_text_height;
    int layout_step_height;
    char summary[192];
    unsigned long trace_steps;
    int trace_models;
    int trace_tools;
    int trace_mcps;
    int trace_errors;
    /* Incremental [[...]] protocol-block stripper state for streamed text. */
    VSProtocolStrip strip;
} UIMessage;

/* Append raw bytes to a message's text (no NUL requirement on input). */
static int append_trace_bytes(UIMessage *m, const char *data, size_t len)
{
    size_t need, cap; char *n;
    if (!m || (!data && len)) return -1;
    if (!len) return 0;
    need = m->text_len + len + 1;
    if (need > m->text_cap) {
        cap = m->text_cap ? m->text_cap : 1024;
        while (cap < need) { if (cap > ((size_t)-1) / 2) return -1; cap *= 2; }
        n = (char *)realloc(m->text, cap);
        if (!n) return -1;
        m->text = n; m->text_cap = cap;
    }
    memcpy(m->text + m->text_len, data, len);
    m->text_len += len; m->text[m->text_len] = 0; m->layout_valid = 0;
    return 0;
}

static void stream_emit(void *ud, const char *data, size_t len)
{
    (void)append_trace_bytes((UIMessage *)ud, data, len);
}

/* Append streamed text with [[...]] protocol blocks removed (shared
   incremental stripper handles blocks split across deltas). */
static void append_stream_sanitized(UIMessage *m, const char *data, size_t len)
{
    if (!m || !data) return;
    vs_protocol_strip_feed(&m->strip, data, len, stream_emit, m);
}

typedef struct {
    int type; /* 1 trace, 2 done, 3 response delta */
    int step;
    char *kind;
    char *detail;
} UIWorkerEvent;

typedef enum {
    MODAL_NONE,
    MODAL_ATTACH,
    MODAL_PROVIDER,
    MODAL_AUTH_DETAIL,
    MODAL_PROTOCOL,
    MODAL_MODEL,
    MODAL_KEY,
    MODAL_BASE,
    MODAL_PROXY,
    MODAL_ACCOUNT,
    MODAL_OAUTH_CONFIG,
    MODAL_OAUTH_EDIT,
    MODAL_GLOBAL_CONFIG,
    MODAL_MCP,
    MODAL_INTEGRATIONS,
    MODAL_INTEGRATION_EDIT,
    MODAL_EFFORT
} ModalType;

typedef enum {
    SEL_NONE,
    SEL_INPUT,
    SEL_MODAL,
    SEL_MESSAGE
} SelectionKind;

typedef struct {
    SelectionKind kind;
    int message_index;
    size_t anchor;
    size_t cursor;
    int dragging;
} UISelection;

typedef struct {
    unsigned long bg;
    unsigned long sidebar;
    unsigned long panel;
    unsigned long text;
    unsigned long muted;
    unsigned long border;
    unsigned long soft;
    unsigned long accent;
    unsigned long accent_dark;
    unsigned long overlay;
    unsigned long danger;
    unsigned long selection;
} UIColor;

typedef struct {
    Display *dpy;
    int screen;
    Window win;
    GC gc;
    Atom wm_delete;
    Atom clipboard_atom;
    Atom utf8_atom;
    Atom targets_atom;
    Atom paste_atom;
    Atom incr_atom;
    Atom png_atom;
    Atom xdnd_aware_atom;
    Atom xdnd_enter_atom;
    Atom xdnd_position_atom;
    Atom xdnd_status_atom;
    Atom xdnd_leave_atom;
    Atom xdnd_drop_atom;
    Atom xdnd_finished_atom;
    Atom xdnd_selection_atom;
    Atom xdnd_action_copy_atom;
    Atom xdnd_type_list_atom;
    Atom uri_list_atom;
    Atom xdnd_property_atom;
    XFontStruct *font;
    XFontStruct *bold;
    XFontStruct *small;
    XFontSet font_set;
    XFontSet bold_set;
    XFontSet small_set;
    XIM xim;
    XIC xic;
    UIColor c;
    int width;
    int height;
    VSContext ctx;
    UIMessage messages[UI_MAX_MESSAGES];
    int message_count;
    char input[UI_INPUT_MAX];
    size_t input_len;
    size_t input_cursor;
    int input_scroll_row;    /* composer viewport, independent of chat scrolling */
    int input_scroll_manual; /* wheel scrolling must not snap back to the caret */
    int input_scroll_x, input_scroll_y, input_scroll_h, input_scroll_thumb_h;
    int input_scroll_max, input_scroll_dragging, input_scroll_grab;
    int scroll_y;
    int auto_scroll;
    int dirty;              /* a repaint is needed; painted once per loop pass */
    int spin_tick;          /* throttles busy-spinner repaints */
    int painted_valid;      /* back_buffer holds a complete current frame */
    int painted_w, painted_h;
    int painted_scroll_y;   /* scroll_y the painted chat region reflects */
    unsigned content_gen;   /* bumped on any chat-content change */
    unsigned painted_gen;
    int painted_overlay;    /* last paint included a modal/graph overlay */
    ModalType modal;
    char modal_text[VS_MAX_PATH * 2];
    size_t modal_len;
    size_t modal_cursor;
    int provider_sel;
    int protocol_sel;
    int auth_focus;
    int oauth_field;
    VSOAuthProvider oauth_provider;
    char busy_label[128];
    long busy_since;
    unsigned spin_frame;
    VSOAuthFlow oauth_flow;
    char oauth_url[4096];
    char status[512];
    int cursor_visible;
    UISelection selection;
    char *clipboard_text;
    Pixmap back_buffer;
    Drawable canvas;
    int back_w;
    int back_h;
    int has_focus;
    SelectionKind paste_target;
    Atom paste_selection;
    Atom paste_requested_target;
    int paste_incr;
    int paste_failed;
    char paste_files[VS_MAX_ATTACH][VS_MAX_PATH];
    int paste_file_count;
    char *paste_data;
    size_t paste_len;
    size_t paste_cap;
    Window xdnd_source;
    int xdnd_version;
    Atom xdnd_type;
    int xdnd_accept;
    int xdnd_hover;
    int xdnd_pending;
    int live_trace_message;
    int worker_pipe[2];
    pthread_t worker_thread;
    pthread_mutex_t worker_lock;
    int worker_busy;
    int worker_started;
    int pending_plan_choice;
    int pending_question_choice;
    int question_selected;
    unsigned long question_revision;
    int slash_selected;
    int slash_dismissed;
    char *worker_reply;
    char *worker_user;
    int live_response_message;

    /* Project relationship explorer.  Coordinates are normalized 0..1 and
       laid out with a small deterministic force simulation when opened. */
    int graph_open;
    VSGraphMode graph_mode;
    VSGraph graph;
    double graph_x[VS_GRAPH_MAX_NODES];
    double graph_y[VS_GRAPH_MAX_NODES];
    double graph_vx[VS_GRAPH_MAX_NODES];
    double graph_vy[VS_GRAPH_MAX_NODES];
    int graph_selected;
} App;

static void redraw(App *a);
static int sidebar_w(const App *a);
static void slash_reset(App *a);
static void integration_finish_refresh(App *a, int rc);

static const char *provider_names[] = {
    "openai", "claude", "gemini", "glm", "glm-coding",
    "kimi", "qwen", "ernie", "deepseek", "custom"
};
static const char *provider_labels[] = {
    "OpenAI API", "Claude", "Gemini", "GLM", "GLM Coder Plan",
    "Kimi", "Qwen", "ERNIE", "DeepSeek", "Custom API"
};
#define PROVIDER_COUNT 10

static const char *gui_slash_commands[] = {
    "/web ", "/graph files", "/graph fields", "/trace", "/usage", "/help", "/clear",
    "/mode auto", "/mode plan", "/mode manual", "/mode status", "/plan", "/plan accept", "/plan approve-action", "/plan reject", "/plan revise", "/subagent ",
    "/resume", "/conversations", "/plans", "/custom-commands list",
    "/rewind", "/rewind list", "/rewind mark ", "/rewind to ", "/checkpoint create", "/checkpoint rollback", "/checkpoint list",
    "/permission list", "/permission allow ", "/permission deny ", "/auto-mode on", "/auto-mode off", "/auto-mode status", "/auto-mode rules",
    "/mcp list", "/mcp refresh", "/mcp tools", "/mcp add-stdio ", "/mcp add-http ", "/mcp remove ", NULL
};


static char *ui_dup(const char *s)
{
    size_t n;
    char *p;
    if (!s) s = "";
    n = strlen(s);
    p = (char *)malloc(n + 1);
    if (!p) return NULL;
    memcpy(p, s, n + 1);
    return p;
}

static int mini(int a, int b) { return a < b ? a : b; }
static int maxi(int a, int b) { return a > b ? a : b; }
static int ui_attachment_count(const App *a) { return (a && !a->worker_busy) ? a->ctx.attachment_count : 0; }

static int shortcut_mod(unsigned int state)
{
    return (state & (ControlMask | Mod1Mask | Mod4Mask)) != 0;
}

/* Endpoint URLs can embed credentials too. Never export these editors. */
static int modal_is_sensitive(const App *a)
{
    return a->modal == MODAL_KEY || a->modal == MODAL_BASE ||
           a->modal == MODAL_PROXY || a->modal == MODAL_OAUTH_EDIT ||
           a->modal == MODAL_INTEGRATION_EDIT;
}

static int integration_field_is_secret(void);

/* Application metadata and MCP server names must be readable while editing.
 * Keep clipboard protection separate: URLs and command arguments may carry
 * credentials, even when their field label does not mention a secret. */
static int modal_masks_text(const App *a)
{
    if (a->modal == MODAL_INTEGRATION_EDIT) return integration_field_is_secret();
    return modal_is_sensitive(a) && a->modal != MODAL_OAUTH_EDIT;
}

static void selection_clear(App *a)
{
    if (a->selection.kind != SEL_NONE) a->content_gen++;
    a->selection.kind = SEL_NONE;
    a->selection.message_index = -1;
    a->selection.anchor = a->selection.cursor = 0;
    a->selection.dragging = 0;
}

static int selection_bounds(const App *a, size_t *lo, size_t *hi)
{
    size_t x, y;
    if (a->selection.kind == SEL_NONE || a->selection.anchor == a->selection.cursor) return 0;
    x = a->selection.anchor; y = a->selection.cursor;
    if (x > y) { size_t t = x; x = y; y = t; }
    if (lo) *lo = x;
    if (hi) *hi = y;
    return 1;
}

static const char *selection_source(const App *a, size_t *len)
{
    const char *s = NULL;
    if (a->selection.kind == SEL_INPUT) { s = a->input; if (len) *len = a->input_len; }
    else if (a->selection.kind == SEL_MODAL) { s = a->modal_text; if (len) *len = a->modal_len; }
    else if (a->selection.kind == SEL_MESSAGE && a->selection.message_index >= 0 && a->selection.message_index < a->message_count) {
        s = a->messages[a->selection.message_index].text;
        if (len) *len = s ? strlen(s) : 0;
    }
    else if (len) *len = 0;
    return s;
}

static char *selected_text(const App *a)
{
    size_t lo, hi, n, slen;
    const char *src = selection_source(a, &slen);
    char *out;
    if (a->selection.kind == SEL_MODAL && modal_is_sensitive(a)) return NULL;
    if (!src || !selection_bounds(a, &lo, &hi)) return NULL;
    if (lo > slen) lo = slen;
    if (hi > slen) hi = slen;
    if (hi <= lo) return NULL;
    n = hi - lo;
    out = (char *)malloc(n + 1);
    if (!out) return NULL;
    memcpy(out, src + lo, n);
    out[n] = 0;
    return out;
}

static void own_selection(App *a, int clipboard)
{
    char *s = selected_text(a);
    if (!s) return;
    free(a->clipboard_text);
    a->clipboard_text = s;
    XSetSelectionOwner(a->dpy, XA_PRIMARY, a->win, CurrentTime);
    if (clipboard) XSetSelectionOwner(a->dpy, a->clipboard_atom, a->win, CurrentTime);
}

static void handle_selection_request(App *a, XSelectionRequestEvent *req)
{
    XEvent out;
    Atom property = req->property ? req->property : req->target;
    memset(&out, 0, sizeof(out));
    out.xselection.type = SelectionNotify;
    out.xselection.display = req->display;
    out.xselection.requestor = req->requestor;
    out.xselection.selection = req->selection;
    out.xselection.target = req->target;
    out.xselection.time = req->time;
    out.xselection.property = None;
    if (req->target == a->targets_atom) {
        Atom targets[3];
        targets[0] = a->utf8_atom; targets[1] = XA_STRING; targets[2] = a->targets_atom;
        XChangeProperty(a->dpy, req->requestor, property, XA_ATOM, 32, PropModeReplace,
                        (unsigned char *)targets, 3);
        out.xselection.property = property;
    } else if (a->clipboard_text && (req->target == a->utf8_atom || req->target == XA_STRING)) {
        XChangeProperty(a->dpy, req->requestor, property, req->target, 8, PropModeReplace,
                        (unsigned char *)a->clipboard_text, (int)strlen(a->clipboard_text));
        out.xselection.property = property;
    }
    XSendEvent(a->dpy, req->requestor, False, 0, &out);
    XFlush(a->dpy);
}

static int delete_edit_selection(App *a, SelectionKind kind)
{
    size_t lo, hi, len;
    char *buf;
    size_t *cursor;
    if (a->selection.kind != kind || !selection_bounds(a, &lo, &hi)) return 0;
    if (kind == SEL_INPUT) { buf = a->input; len = a->input_len; cursor = &a->input_cursor; }
    else { buf = a->modal_text; len = a->modal_len; cursor = &a->modal_cursor; }
    if (hi > len) hi = len;
    if (lo > hi) lo = hi;
    memmove(buf + lo, buf + hi, len - hi + 1);
    len -= hi - lo;
    if (kind == SEL_INPUT) {
        a->input_len = len;
        a->input_scroll_manual = 0;
        slash_reset(a);
    } else a->modal_len = len;
    a->painted_valid = 0;
    a->dirty = 1;
    *cursor = lo;
    selection_clear(a);
    return 1;
}

static void select_all_edit(App *a)
{
    if (a->modal != MODAL_NONE && a->modal != MODAL_PROVIDER && a->modal != MODAL_PROTOCOL &&
        a->modal != MODAL_ACCOUNT && a->modal != MODAL_OAUTH_CONFIG && a->modal != MODAL_GLOBAL_CONFIG) {
        a->selection.kind = SEL_MODAL;
        a->selection.message_index = -1;
        a->selection.anchor = 0;
        a->selection.cursor = a->modal_len;
        a->modal_cursor = a->modal_len;
    } else if (a->selection.kind == SEL_MESSAGE && a->selection.message_index >= 0 && a->selection.message_index < a->message_count) {
        a->selection.anchor = 0;
        a->selection.cursor = strlen(a->messages[a->selection.message_index].text);
    } else {
        a->selection.kind = SEL_INPUT;
        a->selection.message_index = -1;
        a->selection.anchor = 0;
        a->selection.cursor = a->input_len;
        a->input_cursor = a->input_len;
    }
}

static unsigned long alloc_color(App *a, const char *name, unsigned long fallback)
{
    XColor exact, screen;
    Colormap cm;
    cm = DefaultColormap(a->dpy, a->screen);
    if (XAllocNamedColor(a->dpy, cm, name, &screen, &exact)) return screen.pixel;
    return fallback;
}

static void init_colors(App *a)
{
    unsigned long black, white;
    black = BlackPixel(a->dpy, a->screen);
    white = WhitePixel(a->dpy, a->screen);
    a->c.bg = alloc_color(a, "#ffffff", white);
    a->c.sidebar = alloc_color(a, "#f7f7f8", white);
    a->c.panel = alloc_color(a, "#ffffff", white);
    a->c.text = alloc_color(a, "#202123", black);
    a->c.muted = alloc_color(a, "#6b6b74", black);
    a->c.border = alloc_color(a, "#dedee3", black);
    a->c.soft = alloc_color(a, "#f1f1f3", white);
    a->c.accent = alloc_color(a, "#10a37f", black);
    a->c.accent_dark = alloc_color(a, "#0d8f70", black);
    a->c.overlay = alloc_color(a, "#e9e9ec", white);
    a->c.danger = alloc_color(a, "#b42318", black);
    a->c.selection = alloc_color(a, "#bfe9df", white);
}

static XFontStruct *load_font(App *a, const char *pattern, const char *fallback)
{
    XFontStruct *f;
    f = XLoadQueryFont(a->dpy, pattern);
    if (!f) f = XLoadQueryFont(a->dpy, fallback);
    return f;
}

static XFontSet load_font_set(App *a, const char *pattern)
{
    char **missing = NULL;
    int missing_count = 0;
    char *def = NULL;
    XFontSet fs;
    fs = XCreateFontSet(a->dpy, pattern, &missing, &missing_count, &def);
    if (missing) XFreeStringList(missing);
    if (!fs && strcmp(pattern, "*")) {
        missing = NULL; missing_count = 0; def = NULL;
        fs = XCreateFontSet(a->dpy, "*", &missing, &missing_count, &def);
        if (missing) XFreeStringList(missing);
    }
    return fs;
}

static int lookup_utf8(App *a, XKeyEvent *ke, char *buf, int cap, KeySym *ks)
{
    int n;
    if (!buf || cap < 2) return 0;
    buf[0] = 0;
    if (a->xic) {
        Status st;
#ifdef X_HAVE_UTF8_STRING
        n = Xutf8LookupString(a->xic, ke, buf, cap - 1, ks, &st);
#else
        n = XmbLookupString(a->xic, ke, buf, cap - 1, ks, &st);
#endif
        if (st == XBufferOverflow) return 0;
        if (n < 0) n = 0;
        if (n >= cap) n = cap - 1;
        buf[n] = 0;
        return n;
    }
    n = XLookupString(ke, buf, cap - 1, ks, 0);
    if (n < 0) n = 0;
    if (n >= cap) n = cap - 1;
    buf[n] = 0;
    return n;
}

static void set_font(App *a, XFontStruct *f)
{
    if (f) XSetFont(a->dpy, a->gc, f->fid);
}

static XFontSet font_set_for(App *a, XFontStruct *f)
{
    if (!a) return (XFontSet)0;
    if (f == a->bold) return a->bold_set;
    if (f == a->small) return a->small_set;
    return a->font_set;
}

static int utf8_cont(unsigned char c)
{
    return (c & 0xc0U) == 0x80U;
}

static size_t utf8_prev(const char *s, size_t pos)
{
    if (!s || pos == 0) return 0;
    pos--;
    while (pos > 0 && utf8_cont((unsigned char)s[pos])) pos--;
    return pos;
}

static size_t utf8_next(const char *s, size_t len, size_t pos)
{
    if (!s || pos >= len) return len;
    pos++;
    while (pos < len && utf8_cont((unsigned char)s[pos])) pos++;
    return pos;
}

static size_t utf8_floor(const char *s, size_t len, size_t pos)
{
    if (!s) return 0;
    if (pos > len) pos = len;
    while (pos > 0 && pos < len && utf8_cont((unsigned char)s[pos])) pos--;
    return pos;
}

static int text_width_n(App *a, XFontStruct *f, const char *s, size_t n)
{
    XFontSet fs;
    if (!s || n == 0) return 0;
    fs = font_set_for(a, f);
    if (fs) {
#ifdef X_HAVE_UTF8_STRING
        return Xutf8TextEscapement(fs, s, (int)n);
#else
        return XmbTextEscapement(fs, s, (int)n);
#endif
    }
    return XTextWidth(f, s, (int)n);
}

static int text_w(App *a, XFontStruct *f, const char *s)
{
    if (!s || !*s) return 0;
    return text_width_n(a, f, s, strlen(s));
}

static void fill_round(App *a, int x, int y, int w, int h, int r, unsigned long color)
{
    if (w <= 0 || h <= 0) return;
    if (r < 1) r = 1;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    XSetForeground(a->dpy, a->gc, color);
    XFillRectangle(a->dpy, a->canvas, a->gc, x + r, y, (unsigned int)maxi(1, w - 2 * r), (unsigned int)h);
    XFillRectangle(a->dpy, a->canvas, a->gc, x, y + r, (unsigned int)w, (unsigned int)maxi(1, h - 2 * r));
    XFillArc(a->dpy, a->canvas, a->gc, x, y, (unsigned int)(2 * r), (unsigned int)(2 * r), 90 * 64, 90 * 64);
    XFillArc(a->dpy, a->canvas, a->gc, x + w - 2 * r, y, (unsigned int)(2 * r), (unsigned int)(2 * r), 0, 90 * 64);
    XFillArc(a->dpy, a->canvas, a->gc, x, y + h - 2 * r, (unsigned int)(2 * r), (unsigned int)(2 * r), 180 * 64, 90 * 64);
    XFillArc(a->dpy, a->canvas, a->gc, x + w - 2 * r, y + h - 2 * r, (unsigned int)(2 * r), (unsigned int)(2 * r), 270 * 64, 90 * 64);
}

static void stroke_round(App *a, int x, int y, int w, int h, int r, unsigned long color)
{
    XSetForeground(a->dpy, a->gc, color);
    XDrawLine(a->dpy, a->canvas, a->gc, x + r, y, x + w - r, y);
    XDrawLine(a->dpy, a->canvas, a->gc, x + r, y + h - 1, x + w - r, y + h - 1);
    XDrawLine(a->dpy, a->canvas, a->gc, x, y + r, x, y + h - r);
    XDrawLine(a->dpy, a->canvas, a->gc, x + w - 1, y + r, x + w - 1, y + h - r);
    XDrawArc(a->dpy, a->canvas, a->gc, x, y, (unsigned int)(2 * r), (unsigned int)(2 * r), 90 * 64, 90 * 64);
    XDrawArc(a->dpy, a->canvas, a->gc, x + w - 2 * r, y, (unsigned int)(2 * r), (unsigned int)(2 * r), 0, 90 * 64);
    XDrawArc(a->dpy, a->canvas, a->gc, x, y + h - 2 * r, (unsigned int)(2 * r), (unsigned int)(2 * r), 180 * 64, 90 * 64);
    XDrawArc(a->dpy, a->canvas, a->gc, x + w - 2 * r, y + h - 2 * r, (unsigned int)(2 * r), (unsigned int)(2 * r), 270 * 64, 90 * 64);
}

static void draw_text(App *a, XFontStruct *f, unsigned long color, int x, int y, const char *s)
{
    XFontSet fs;
    if (!s) return;
    XSetForeground(a->dpy, a->gc, color);
    fs = font_set_for(a, f);
    if (fs) {
#ifdef X_HAVE_UTF8_STRING
        Xutf8DrawString(a->dpy, a->canvas, fs, a->gc, x, y, s, (int)strlen(s));
#else
        XmbDrawString(a->dpy, a->canvas, fs, a->gc, x, y, s, (int)strlen(s));
#endif
    } else {
        set_font(a, f);
        XDrawString(a->dpy, a->canvas, a->gc, x, y, s, (int)strlen(s));
    }
}

static void draw_ellipsis(App *a, XFontStruct *f, unsigned long color, int x, int y, int maxw, const char *s)
{
    char b[512];
    size_t n;
    if (!s) s = "";
    if (text_w(a, f, s) <= maxw) {
        draw_text(a, f, color, x, y, s);
        return;
    }
    n = strlen(s);
    if (n > sizeof(b) - 4) n = utf8_floor(s, strlen(s), sizeof(b) - 4);
    memcpy(b, s, n);
    b[n] = 0;
    while (n > 0) {
        size_t p = utf8_prev(b, n);
        n = p;
        b[n] = '.'; b[n + 1] = '.'; b[n + 2] = '.'; b[n + 3] = 0;
        if (text_w(a, f, b) <= maxw) break;
        b[n] = 0;
    }
    draw_text(a, f, color, x, y, b);
}

static int hit(int px, int py, int x, int y, int w, int h)
{
    return px >= x && px < x + w && py >= y && py < y + h;
}

static void graph_layout(App *a)
{
    int i,j,k,iters,n=a->graph.node_count;double dx,dy,d2,f,desired=0.11;
    if(n<=0)return;
    for(i=0;i<n;i++){unsigned long h=vs_hash_string(a->graph.nodes[i].label);a->graph_x[i]=0.08+0.84*(double)(h&0xffffUL)/65535.0;a->graph_y[i]=0.08+0.84*(double)((h>>16)&0xffffUL)/65535.0;a->graph_vx[i]=a->graph_vy[i]=0.0;}
    iters=n>180?35:(n>100?55:80);
    for(k=0;k<iters;k++){
        for(i=0;i<n;i++){a->graph_vx[i]*=0.72;a->graph_vy[i]*=0.72;}
        for(i=0;i<n;i++)for(j=i+1;j<n;j++){
            dx=a->graph_x[i]-a->graph_x[j];dy=a->graph_y[i]-a->graph_y[j];d2=dx*dx+dy*dy+0.0025;f=0.00008/d2;
            a->graph_vx[i]+=dx*f;a->graph_vy[i]+=dy*f;a->graph_vx[j]-=dx*f;a->graph_vy[j]-=dy*f;
        }
        for(i=0;i<a->graph.edge_count;i++){
            int u=a->graph.edges[i].from,v=a->graph.edges[i].to;if(u>=n||v>=n)continue;dx=a->graph_x[v]-a->graph_x[u];dy=a->graph_y[v]-a->graph_y[u];d2=dx*dx+dy*dy;f=0.045*(d2-desired*desired);
            a->graph_vx[u]+=dx*f;a->graph_vy[u]+=dy*f;a->graph_vx[v]-=dx*f;a->graph_vy[v]-=dy*f;
        }
        for(i=0;i<n;i++){
            a->graph_vx[i]+=(0.5-a->graph_x[i])*0.002;a->graph_vy[i]+=(0.5-a->graph_y[i])*0.002;
            a->graph_x[i]+=a->graph_vx[i];a->graph_y[i]+=a->graph_vy[i];
            if(a->graph_x[i]<0.035)a->graph_x[i]=0.035;
            if(a->graph_x[i]>0.965)a->graph_x[i]=0.965;
            if(a->graph_y[i]<0.045)a->graph_y[i]=0.045;
            if(a->graph_y[i]>0.955)a->graph_y[i]=0.955;
        }
    }
}

static void open_graph(App *a,VSGraphMode mode)
{
    int n;if(!a)return;if(a->worker_busy){snprintf(a->status,sizeof(a->status),"Project graph is available after the active agent operation finishes");return;}
    a->graph_mode=mode;a->graph_selected=-1;snprintf(a->status,sizeof(a->status),"Building %s graph...",mode==VS_GRAPH_FIELDS?"field":"file");
    n=vs_graph_build(&a->ctx,a->ctx.cwd,mode,&a->graph);if(n<0){a->graph_open=0;snprintf(a->status,sizeof(a->status),"Could not build project graph");return;}
    graph_layout(a);a->graph_open=1;snprintf(a->status,sizeof(a->status),"%s graph: %d nodes, %d edges%s",mode==VS_GRAPH_FIELDS?"Field":"File",a->graph.node_count,a->graph.edge_count,a->graph.truncated?" (bounded)":"");
}

static void graph_canvas_rect(App *a,int *x,int *y,int *w,int *h)
{
    int sb=sidebar_w(a);*x=sb+12;*y=70;*w=a->width-sb-24;*h=a->height-82;if(*w<320)*w=320;if(*h<260)*h=260;
}

static void draw_graph_overlay(App *a)
{
    int x,y,w,h,cx,cy,cw,ch,i,u,v,nx,ny,nx2,ny2,r;char b[256];
    if(!a->graph_open)return;
    graph_canvas_rect(a,&x,&y,&w,&h);
    fill_round(a,x,y,w,h,12,a->c.panel);stroke_round(a,x,y,w,h,12,a->c.border);
    draw_text(a,a->bold,a->c.text,x+18,y+28,"Project graph");
    fill_round(a,x+142,y+10,86,28,7,a->graph_mode==VS_GRAPH_FILES?a->c.soft:a->c.panel);stroke_round(a,x+142,y+10,86,28,7,a->c.border);draw_text(a,a->small,a->c.text,x+160,y+29,"Files");
    fill_round(a,x+236,y+10,86,28,7,a->graph_mode==VS_GRAPH_FIELDS?a->c.soft:a->c.panel);stroke_round(a,x+236,y+10,86,28,7,a->c.border);draw_text(a,a->small,a->c.text,x+249,y+29,"Fields");
    fill_round(a,x+w-70,y+10,52,28,7,a->c.soft);draw_text(a,a->small,a->c.text,x+w-56,y+29,"Close");
    snprintf(b,sizeof(b),"%d nodes  |  %d edges%s  |  click a node for its path",a->graph.node_count,a->graph.edge_count,a->graph.truncated?"  |  bounded":"");draw_ellipsis(a,a->small,a->c.muted,x+18,y+51,w-36,b);
    cx=x+14;cy=y+62;cw=w-28;ch=h-78;fill_round(a,cx,cy,cw,ch,9,a->c.sidebar);
    XSetForeground(a->dpy,a->gc,a->c.border);
    for(i=0;i<a->graph.edge_count;i++){u=a->graph.edges[i].from;v=a->graph.edges[i].to;if(u>=a->graph.node_count||v>=a->graph.node_count)continue;nx=cx+(int)(a->graph_x[u]*(double)cw);ny=cy+(int)(a->graph_y[u]*(double)ch);nx2=cx+(int)(a->graph_x[v]*(double)cw);ny2=cy+(int)(a->graph_y[v]*(double)ch);XDrawLine(a->dpy,a->canvas,a->gc,nx,ny,nx2,ny2);}
    for(i=0;i<a->graph.node_count;i++){nx=cx+(int)(a->graph_x[i]*(double)cw);ny=cy+(int)(a->graph_y[i]*(double)ch);r=3+(int)(a->graph.nodes[i].weight>5?5:a->graph.nodes[i].weight);if(i==a->graph_selected)r+=3;XSetForeground(a->dpy,a->gc,i==a->graph_selected?a->c.accent_dark:(a->graph.nodes[i].kind==3?a->c.accent:a->c.text));XFillArc(a->dpy,a->canvas,a->gc,nx-r,ny-r,(unsigned)(2*r),(unsigned)(2*r),0,360*64);if(i==a->graph_selected||a->graph.nodes[i].weight>=5)draw_ellipsis(a,a->small,a->c.text,nx+r+3,ny+4,150,a->graph.nodes[i].label);}
    if(a->graph_selected>=0&&a->graph_selected<a->graph.node_count){VSGraphNode *gn=&a->graph.nodes[a->graph_selected];snprintf(b,sizeof(b),"%s%s%s",gn->label,gn->path[0]?"  -  ":"",gn->path);draw_ellipsis(a,a->small,a->c.text,cx+10,cy+ch-10,cw-20,b);}
}

static int handle_graph_click(App *a,int px,int py)
{
    int x,y,w,h,cx,cy,cw,ch,i,nx,ny,dx,dy,r;if(!a->graph_open)return 0;graph_canvas_rect(a,&x,&y,&w,&h);
    if(hit(px,py,x+w-70,y+10,52,28)){a->graph_open=0;return 1;}
    if(hit(px,py,x+142,y+10,86,28)){if(a->graph_mode!=VS_GRAPH_FILES)open_graph(a,VS_GRAPH_FILES);return 1;}
    if(hit(px,py,x+236,y+10,86,28)){if(a->graph_mode!=VS_GRAPH_FIELDS)open_graph(a,VS_GRAPH_FIELDS);return 1;}
    cx=x+14;cy=y+62;cw=w-28;ch=h-78;if(!hit(px,py,cx,cy,cw,ch))return 1;
    for(i=0;i<a->graph.node_count;i++){nx=cx+(int)(a->graph_x[i]*(double)cw);ny=cy+(int)(a->graph_y[i]*(double)ch);r=8+(int)(a->graph.nodes[i].weight>5?5:a->graph.nodes[i].weight);dx=px-nx;dy=py-ny;if(dx*dx+dy*dy<=r*r){a->graph_selected=i;snprintf(a->status,sizeof(a->status),"%s%s%s",a->graph.nodes[i].label,a->graph.nodes[i].path[0]?" - ":"",a->graph.nodes[i].path);return 1;}}
    a->graph_selected=-1;return 1;
}

static int slash_matches(const char *input,const char **out,int cap)
{
    int i,n=0;size_t z=input?strlen(input):0;
    if(!input||input[0]!='/'||strchr(input,'\n')||strchr(input,' ')||strchr(input,'\t'))return 0;
    for(i=0;gui_slash_commands[i]&&n<cap;i++)if(!strncmp(gui_slash_commands[i],input,z)){
        if(out)out[n]=gui_slash_commands[i];
        n++;
    }
    return n;
}
static void slash_reset(App *a)
{
    if(!a)return;
    a->slash_selected=0;a->slash_dismissed=0;
}
static void gui_complete_slash(App *a, int select)
{
    const char *m[16];int n,i;size_t p=0,cur,add;
    if(!a||a->input_cursor!=a->input_len)return;
    n=slash_matches(a->input,m,16);if(n<=0)return;cur=a->input_len;
    if(select){
        size_t z=strlen(m[a->slash_selected<n?a->slash_selected:0]);
        if(z>=sizeof(a->input))z=sizeof(a->input)-1;
        memcpy(a->input,m[a->slash_selected<n?a->slash_selected:0],z);
        a->input[z]=0;a->input_len=a->input_cursor=z;selection_clear(a);return;
    }
    while(m[0][p]){for(i=1;i<n;i++)if(m[i][p]!=m[0][p])goto done;p++;}
 done:
    if(p<=cur&&n==1){p=strlen(m[0]);if(p==cur&&m[0][p-1]!=' ')return;}
    if(p<=cur)return;
    add=p-cur;if(cur+add>=sizeof(a->input))add=sizeof(a->input)-cur-1;
    memcpy(a->input+cur,m[0]+cur,add);a->input_len=cur+add;a->input[a->input_len]=0;a->input_cursor=a->input_len;selection_clear(a);
}

static VSOAuthConfig *app_oauth_cfg(App *a)
{
    return vs_oauth_config(&a->ctx, a->oauth_provider);
}

/* Claude settings and tokens live in the encrypted config only; OpenAI keeps its
   existing compatibility profile. */
static int app_oauth_save(App *a)
{
    if (a->oauth_provider == VS_OAUTH_CLAUDE) return vs_persist_settings(&a->ctx);
    return vs_oauth_save_profile(&a->ctx);
}

static const char *oauth_status_label(const VSContext *c, VSOAuthProvider p)
{
    const VSOAuthConfig *o = p == VS_OAUTH_CLAUDE ? &c->claude_oauth : &c->oauth;
    if (vs_oauth_is_signed_in_for(c, p)) return "Signed in";
    if (o->access_token[0]) return "Refresh needed";
    if (vs_oauth_is_configured_for(c, p)) return "Ready to sign in";
    return "Not configured";
}

static void start_oauth_login(App *a)
{
    char err[512];
    if (a->worker_busy) {
        strcpy(a->status, "Wait for the active task before starting browser login");
        return;
    }
    if (a->oauth_flow.active) {
        strcpy(a->status, "OAuth login is already waiting for the browser callback");
        return;
    }
    err[0] = 0;
    a->oauth_url[0] = 0;
    if (vs_oauth_begin_for(&a->ctx, a->oauth_provider, &a->oauth_flow, a->oauth_url, sizeof(a->oauth_url), err, sizeof(err)) != 0) {
        snprintf(a->status, sizeof(a->status), "OAuth login could not start: %.430s", err);
        return;
    }
    if (err[0]) snprintf(a->status, sizeof(a->status), "%.470s", err);
    else if (a->oauth_provider == VS_OAUTH_CLAUDE) strcpy(a->status, "Browser opened. Complete Claude/Anthropic authorisation; VibeSolaris is waiting on the loopback callback.");
    else strcpy(a->status, "Browser opened. Complete ChatGPT/OpenAI authorisation; VibeSolaris is waiting on the loopback callback.");
}

static void draw_caret(App *a, int x, int baseline)
{
    if (!a->cursor_visible) return;
    XSetForeground(a->dpy, a->gc, a->c.text);
    XDrawLine(a->dpy, a->canvas, a->gc, x, baseline - 14, x, baseline + 3);
}

static int wrap_line(App *a, XFontStruct *f, const char *p, int maxw, char *out, int cap, const char **next)
{
    size_t i, j, last_space, use, plen;
    int width;
    if (!p || !*p) {
        out[0] = 0;
        *next = p;
        return 0;
    }
    if (*p == '\n') {
        out[0] = 0;
        *next = p + 1;
        return 1;
    }
    plen = strlen(p);
    i = 0;
    last_space = (size_t)-1;
    while (i < plen && p[i] != '\n') {
        j = utf8_next(p, plen, i);
        if (j >= (size_t)cap) break;
        if (p[i] == ' ' || p[i] == '	') last_space = i;
        width = text_width_n(a, f, p, j);
        if (width > maxw) break;
        i = j;
    }
    if (i < plen && p[i] == '\n') {
        use = i;
        *next = p + i + 1;
    } else if (i >= plen) {
        use = i;
        *next = p + i;
    } else if (i >= (size_t)cap - 1) {
        use = utf8_floor(p, plen, (size_t)cap - 1);
        if (!use) use = utf8_next(p, plen, 0);
        *next = p + use;
    } else {
        if (last_space != (size_t)-1 && last_space > 0) use = last_space;
        else use = i > 0 ? i : utf8_next(p, plen, 0);
        *next = p + use;
        while (**next == ' ' || **next == '	') (*next)++;
    }
    while (use > 0 && (p[use - 1] == ' ' || p[use - 1] == '	')) use--;
    if (use >= (size_t)cap) use = utf8_floor(p, plen, (size_t)cap - 1);
    memcpy(out, p, use);
    out[use] = 0;
    return 1;
}

static int wrapped_height(App *a, XFontStruct *f, const char *s, int maxw, int lineh)
{
    const char *p, *n;
    char line[2048];
    int lines;
    if (!s || !*s) return lineh;
    p = s;
    lines = 0;
    while (*p) {
        if (!wrap_line(a, f, p, maxw, line, sizeof(line), &n)) break;
        lines++;
        if (n == p) break;
        p = n;
    }
    if (lines < 1) lines = 1;
    return lines * lineh;
}

static void draw_selection_span(App *a, XFontStruct *f, int x, int baseline,
                                const char *line, size_t line_off, size_t lo, size_t hi)
{
    size_t llen, a0, a1;
    int x0, x1, h;
    llen = strlen(line);
    a0 = lo > line_off ? lo : line_off;
    a1 = hi < line_off + llen ? hi : line_off + llen;
    if (a1 <= a0) return;
    a0 = utf8_floor(line, llen, a0 - line_off) + line_off;
    a1 = utf8_floor(line, llen, a1 - line_off) + line_off;
    if (a1 <= a0) return;
    x0 = x + text_width_n(a, f, line, a0 - line_off);
    x1 = x + text_width_n(a, f, line, a1 - line_off);
    h = f->ascent + f->descent + 2;
    XSetForeground(a->dpy, a->gc, a->c.selection);
    XFillRectangle(a->dpy, a->canvas, a->gc, x0, baseline - f->ascent - 1,
                   (unsigned int)maxi(1, x1 - x0), (unsigned int)h);
}

static int draw_wrapped_message(App *a, int message_index, XFontStruct *f, unsigned long color,
                                int x, int y, int maxw, int lineh, int clip_top, int clip_bottom,
                                const char *s)
{
    const char *p, *n;
    char line[2048];
    int yy, total;
    size_t lo=0, hi=0;
    int has_sel = a->selection.kind == SEL_MESSAGE && a->selection.message_index == message_index &&
                  selection_bounds(a,&lo,&hi);
    if (!s) s = "";
    p = s; yy = y; total = 0;
    if (!*p) return lineh;
    while (*p) {
        size_t off;
        if (!wrap_line(a, f, p, maxw, line, sizeof(line), &n)) break;
        off = (size_t)(p - s);
        if (yy >= clip_top - lineh && yy <= clip_bottom + lineh) {
            if (has_sel) draw_selection_span(a,f,x,yy,line,off,lo,hi);
            draw_text(a, f, color, x, yy, line);
        }
        yy += lineh; total += lineh;
        if (n == p) break;
        p = n;
    }
    return total > 0 ? total : lineh;
}

static const char *base_name(const char *path)
{
    const char *p;
    if (!path) return "";
    p = strrchr(path, '/');
    return p ? p + 1 : path;
}

/* ---------- Markdown message rendering ----------
 * Assistant messages are laid out with the shared markdown parser
 * (src/markdown.c). Display lines are wrapped into rows of styled runs; every
 * run keeps a raw source offset so text selection and hit-testing still
 * operate on the original message text. */
#define GUI_MD_MAX_LINES 4096
#define GUI_MD_MAX_ROWS 128
#define GUI_MD_MAX_SLICES (VS_MD_MAX_RUNS_PER_LINE * 2)

static VSMDLine *md_lines_scratch(void)
{
    static VSMDLine lines[GUI_MD_MAX_LINES];
    return lines;
}

typedef struct { const VSMDRun *run; int off; int len; } MDSlice;
typedef struct {
    MDSlice slices[GUI_MD_MAX_SLICES];
    int count;
    int h;
    int xoff;
    int raw_start;
} MDRow;

static XFontStruct *md_font_for(App *a, const VSMDRun *r)
{
    if (r->style == VS_MD_RUN_BOLD) return a->bold;
    if (r->style == VS_MD_RUN_CODE) return a->small;
    return a->font;
}

static int md_row_height(const VSMDLine *ln, int lineh)
{
    switch (ln->kind) {
    case VS_MD_LINE_HEADING: return lineh + (ln->level <= 1 ? 8 : ln->level == 2 ? 6 : 2);
    case VS_MD_LINE_CODE: return lineh - 4;
    case VS_MD_LINE_HR: return lineh - 6;
    default: return lineh;
    }
}

static int md_prefix_width(App *a, const VSMDLine *ln, XFontStruct *f)
{
    char b[16];
    if (ln->kind != VS_MD_LINE_LIST) return 0;
    if (!ln->ordered) return text_w(a, f, "\xe2\x80\xa2 ");
    snprintf(b, sizeof(b), "%d. ", ln->number);
    return text_w(a, f, b);
}

static int md_line_avail(const VSMDLine *ln, int maxw)
{
    if (ln->kind == VS_MD_LINE_QUOTE) return maxw - ln->level * 12;
    return maxw;
}

/* Wrap one display line into rows of run slices. Must be used identically
 * for measuring, drawing, and hit-testing so they never disagree. */
static int md_compute_rows(App *a, const VSMDLine *ln, int maxw, int lineh, MDRow *rows, int cap)
{
    int rh = md_row_height(ln, lineh);
    int n = 0, ri, curw = 0, started = 0;
    int heading = ln->kind == VS_MD_LINE_HEADING;
    MDRow *row;
    if (cap <= 0) return 0;
    row = &rows[0];
    memset(row, 0, sizeof(*row));
    row->h = rh;
    if (ln->kind == VS_MD_LINE_QUOTE) row->xoff = ln->level * 12;
    if (ln->kind == VS_MD_LINE_HR) return 1;
    if (ln->kind == VS_MD_LINE_CODE) {
        const VSMDRun *r = ln->run_count > 0 ? &ln->runs[0] : NULL;
        const char *t = r ? r->text : "";
        int len = r ? r->len : 0;
        int avail = maxw - 32;
        int off = 0;
        if (avail < 32) avail = 32;
        if (len == 0) {
            row->h = rh; row->xoff = 12; row->raw_start = r ? r->raw_off : 0;
            return 1;
        }
        while (off < len && n < cap) {
            int take = 0;
            /* Width is pixels, not bytes. Always retain a whole UTF-8
               character, even when a single glyph exceeds the row width. */
            while (off + take < len) {
                int next = (int)utf8_next(t + off, (size_t)(len - off), (size_t)take);
                int width = text_width_n(a, a->small, t + off, (size_t)next);
                if (take > 0 && width > avail) break;
                take = next;
                if (width >= avail) break;
            }
            row = &rows[n];
            memset(row, 0, sizeof(*row));
            row->h = rh; row->xoff = 12; row->count = 1;
            row->slices[0].run = r; row->slices[0].off = off; row->slices[0].len = take;
            row->raw_start = r ? r->raw_off + off : 0;
            n++;
            off += take;
        }
        if (n == 0) { memset(&rows[0], 0, sizeof(rows[0])); rows[0].h = rh; rows[0].xoff = 12; n = 1; }
        return n;
    }
    for (ri = 0; ri < ln->run_count; ri++) {
        const VSMDRun *run = &ln->runs[ri];
        XFontStruct *f = heading ? a->bold : md_font_for(a, run);
        const char *t = run->text;
        int len = run->len, i = 0;
        while (i < len) {
            /* Each slice covers the word plus its single trailing space, so
               inter-word spaces actually render.  On wrap the space stays on
               the previous row and the new row starts at the word. */
            int j = i, se, ww;
            while (j < len && t[j] != ' ' && t[j] != '\t') j++;
            se = (j < len) ? j + 1 : j;
            ww = text_width_n(a, f, t + i, (size_t)(se - i));
            if (started && curw > 0 && curw + ww > maxw) {
                n++;
                if (n >= cap) { n = cap; goto done; }
                row = &rows[n];
                memset(row, 0, sizeof(*row));
                row->h = rh;
                if (ln->kind == VS_MD_LINE_QUOTE) row->xoff = ln->level * 12;
                curw = 0; started = 0;
                /* Retry the overflowing word on the new row, not its end. */
                continue;
            }
            if (row->count > 0) {
                MDSlice *last = &row->slices[row->count - 1];
                if (last->run == run && last->off + last->len == i) {
                    last->len = se - last->off;
                } else if (row->count < GUI_MD_MAX_SLICES) {
                    row->slices[row->count].run = run;
                    row->slices[row->count].off = i;
                    row->slices[row->count].len = se - i;
                    row->count++;
                }
            } else {
                row->slices[0].run = run;
                row->slices[0].off = i;
                row->slices[0].len = se - i;
                row->count = 1;
                row->raw_start = run->raw_off + i;
            }
            curw += ww;
            started = 1;
            i = se;
        }
    }
done:
    /* n is the current row index, not the number of populated rows. Clearing
       row zero here erased every single-line answer; returning n also dropped
       the final row of wrapped answers. */
    return n < cap ? n + 1 : cap;
}

static int md_message_height(App *a, const char *s, int maxw, int lineh)
{
    VSMDLine *lines = md_lines_scratch();
    int n = vs_markdown_layout(s ? s : "", lines, GUI_MD_MAX_LINES);
    int h = 0, i;
    if (n <= 0) return lineh;
    for (i = 0; i < n; i++) {
        MDRow rows[GUI_MD_MAX_ROWS];
        int avail = md_line_avail(&lines[i], maxw);
        int rn = md_compute_rows(a, &lines[i], avail, lineh, rows, GUI_MD_MAX_ROWS);
        int r;
        if (lines[i].blank_before) h += 8;
        for (r = 0; r < rn; r++) h += rows[r].h;
    }
    return h > 0 ? h : lineh;
}

static void md_draw_message(App *a, int message_index, XFontStruct *base, unsigned long color,
                            int x, int y, int maxw, int lineh, int clip_top, int clip_bottom,
                            const char *s)
{
    VSMDLine *lines = md_lines_scratch();
    int n = vs_markdown_layout(s ? s : "", lines, GUI_MD_MAX_LINES);
    int i, yy = y;
    size_t lo = 0, hi = 0;
    int has_sel = a->selection.kind == SEL_MESSAGE && a->selection.message_index == message_index &&
                  selection_bounds(a, &lo, &hi);
    for (i = 0; i < n; i++) {
        VSMDLine *ln = &lines[i];
        MDRow rows[GUI_MD_MAX_ROWS];
        int avail = md_line_avail(ln, maxw);
        int rn = md_compute_rows(a, ln, avail, lineh, rows, GUI_MD_MAX_ROWS);
        int heading = ln->kind == VS_MD_LINE_HEADING;
        int r;
        if (ln->blank_before) yy += 8;
        for (r = 0; r < rn; r++) {
            MDRow *row = &rows[r];
            int rh = row->h;
            int tx, k;
            if (yy + rh < clip_top) { yy += rh; continue; }
            if (yy > clip_bottom + rh) return;
            if (ln->kind == VS_MD_LINE_HR) {
                XSetForeground(a->dpy, a->gc, a->c.border);
                XDrawLine(a->dpy, a->canvas, a->gc, x, yy + rh / 2, x + maxw, yy + rh / 2);
                yy += rh;
                continue;
            }
            if (ln->kind == VS_MD_LINE_CODE) {
                XSetForeground(a->dpy, a->gc, a->c.soft);
                XFillRectangle(a->dpy, a->canvas, a->gc, x, yy + 1, (unsigned int)maxw, (unsigned int)maxi(1, rh - 2));
                XSetForeground(a->dpy, a->gc, a->c.border);
                XFillRectangle(a->dpy, a->canvas, a->gc, x, yy + 1, 3, (unsigned int)maxi(1, rh - 2));
            }
            if (ln->kind == VS_MD_LINE_QUOTE) {
                XSetForeground(a->dpy, a->gc, a->c.accent);
                XFillRectangle(a->dpy, a->canvas, a->gc, x, yy, 3, (unsigned int)rh);
            }
            tx = x + row->xoff;
            if (ln->kind == VS_MD_LINE_LIST && r == 0) {
                char marker[16];
                const char *mk = "\xe2\x80\xa2 ";
                if (ln->ordered) { snprintf(marker, sizeof(marker), "%d. ", ln->number); mk = marker; }
                draw_text(a, base, a->c.muted, tx, yy + rh - base->descent, mk);
                tx += md_prefix_width(a, ln, base);
            }
            for (k = 0; k < row->count; k++) {
                MDSlice *sl = &row->slices[k];
                XFontStruct *f = ln->kind == VS_MD_LINE_CODE ? a->small :
                                 heading ? a->bold : md_font_for(a, sl->run);
                int baseline = yy + rh - f->descent - (rh - lineh) / 2;
                unsigned long col = color;
                int w = text_width_n(a, f, sl->run->text + sl->off, (size_t)sl->len);
                if (sl->run->style == VS_MD_RUN_CODE && !heading) {
                    int fh = f->ascent + f->descent;
                    XSetForeground(a->dpy, a->gc, a->c.soft);
                    XFillRectangle(a->dpy, a->canvas, a->gc, tx - 2, yy + (rh - fh) / 2 - 1,
                                   (unsigned int)(w + 5), (unsigned int)(fh + 2));
                }
                if (has_sel && sl->len > 0) {
                    int rs = sl->run->raw_off + sl->off;
                    int re = rs + sl->len;
                    int s0 = (int)lo > rs ? (int)lo - rs : 0;
                    int s1 = (int)hi < re ? (int)hi - rs : sl->len;
                    if (s1 > s0) {
                        size_t tn;
                        tn = utf8_floor(sl->run->text + sl->off, (size_t)sl->len, (size_t)s0);
                        s0 = (int)tn;
                        tn = utf8_floor(sl->run->text + sl->off + s0, (size_t)(sl->len - s0), (size_t)(s1 - s0));
                        s1 = s0 + (int)tn;
                        if (s1 > s0) {
                            int sx0 = tx + text_width_n(a, f, sl->run->text + sl->off, (size_t)s0);
                            int sw = text_width_n(a, f, sl->run->text + sl->off + s0, (size_t)(s1 - s0));
                            XSetForeground(a->dpy, a->gc, a->c.selection);
                            XFillRectangle(a->dpy, a->canvas, a->gc, sx0, baseline - f->ascent - 1,
                                           (unsigned int)maxi(1, sw), (unsigned int)(f->ascent + f->descent + 2));
                        }
                    }
                }
                if (sl->len > 0) {
                    char tmp[1024];
                    size_t tn;
                    tn = (size_t)sl->len;
                    if (tn >= sizeof(tmp)) tn = utf8_floor(sl->run->text + sl->off, (size_t)sl->len, sizeof(tmp) - 1);
                    memcpy(tmp, sl->run->text + sl->off, tn);
                    tmp[tn] = 0;
                    draw_text(a, f, col, tx, baseline, tmp);
                }
                tx += w;
            }
            yy += rh;
        }
    }
}

static size_t md_offset_at(App *a, const char *s, int maxw, int x, int row_top,
                           int px, int py, int lineh)
{
    VSMDLine *lines = md_lines_scratch();
    int n = vs_markdown_layout(s ? s : "", lines, GUI_MD_MAX_LINES);
    /* Match the row-top origin passed to md_draw_message(). */
    int i, yy = row_top;
    size_t best = 0;
    int found = 0;
    for (i = 0; i < n && !found; i++) {
        VSMDLine *ln = &lines[i];
        MDRow rows[GUI_MD_MAX_ROWS];
        int avail = md_line_avail(ln, maxw);
        int rn = md_compute_rows(a, ln, avail, lineh, rows, GUI_MD_MAX_ROWS);
        int heading = ln->kind == VS_MD_LINE_HEADING;
        int r;
        if (ln->blank_before) yy += 8;
        for (r = 0; r < rn && !found; r++) {
            MDRow *row = &rows[r];
            int rh = row->h;
            if (py >= yy && py < yy + rh) {
                int tx = x + row->xoff;
                int k;
                if (ln->kind == VS_MD_LINE_LIST && r == 0) tx += md_prefix_width(a, ln, a->font);
                if (px < tx) { best = (size_t)row->raw_start; found = 1; break; }
                for (k = 0; k < row->count && !found; k++) {
                    MDSlice *sl = &row->slices[k];
                    XFontStruct *f = ln->kind == VS_MD_LINE_CODE ? a->small :
                                     heading ? a->bold : md_font_for(a, sl->run);
                    int w = text_width_n(a, f, sl->run->text + sl->off, (size_t)sl->len);
                    if (px < tx + w) {
                        size_t pos = (size_t)sl->off;
                        size_t end = (size_t)(sl->off + sl->len);
                        while (pos < end) {
                            size_t nxt = utf8_next(sl->run->text, (size_t)sl->run->len, pos);
                            int cw = text_width_n(a, f, sl->run->text + pos, nxt - pos);
                            if (px < tx + cw) { best = (size_t)sl->run->raw_off + pos; found = 1; break; }
                            tx += cw;
                            pos = nxt;
                        }
                        if (!found) { best = (size_t)(sl->run->raw_off + sl->len); found = 1; }
                    } else {
                        tx += w;
                    }
                }
                if (!found && row->count > 0) {
                    MDSlice *sl = &row->slices[row->count - 1];
                    best = (size_t)(sl->run->raw_off + sl->off + sl->len);
                    found = 1;
                } else if (!found) {
                    best = (size_t)row->raw_start;
                    found = 1;
                }
            }
            yy += rh;
        }
    }
    if (!found && s) best = strlen(s);
    return best;
}

static void free_messages(App *a)
{
    int i;
    for (i = 0; i < a->message_count; i++) free(a->messages[i].text);
    memset(a->messages, 0, sizeof(a->messages));
    a->message_count = 0;
}

static int content_x(App *a, int *cw);
static int message_total_height(App *a, int cw);

/* Only auto-scroll live activity when the user is already reading the tail. */
static int chat_near_bottom(App *a)
{
    int cw, chat_top, chat_bottom, maxscroll;
    if(!a)return 0;
    content_x(a,&cw);chat_top=UI_TOPBAR_H+10;chat_bottom=a->height-UI_COMPOSER_H+5;
    maxscroll=maxi(0,message_total_height(a,cw)-(chat_bottom-chat_top));
    return (maxscroll-a->scroll_y)<160;
}

/* Return the inserted index even when an old row is evicted at the cap. */
static int add_message(App *a, int role, const char *text)
{
    int i, keep, saved_scroll;
    UIMessage *m;
    keep=!chat_near_bottom(a);saved_scroll=a->scroll_y;
    if (a->message_count >= UI_MAX_MESSAGES) {
        free(a->messages[0].text);
        for (i = 1; i < a->message_count; i++) a->messages[i - 1] = a->messages[i];
        a->message_count--;
        if(a->live_trace_message==0)a->live_trace_message=-1;else if(a->live_trace_message>0)a->live_trace_message--;
        if(a->live_response_message==0)a->live_response_message=-1;else if(a->live_response_message>0)a->live_response_message--;
        if(a->selection.kind==SEL_MESSAGE){if(a->selection.message_index==0)selection_clear(a);else a->selection.message_index--;}
    }
    m = &a->messages[a->message_count];
    memset(m, 0, sizeof(*m));
    m->role = role;
    m->text = ui_dup(text ? text : "");
    if (m->text) { m->text_len=strlen(m->text);m->text_cap=m->text_len+1;m->layout_valid=0;a->message_count++;a->content_gen++; }
    if(keep){a->auto_scroll=0;a->scroll_y=saved_scroll;}else a->auto_scroll=1;
    return m->text ? a->message_count-1 : -1;
}

static void trace_summary(const VSContext *c, char *out, size_t cap)
{
    int i, models, tools, mcps, errors; unsigned long steps;
    models=tools=mcps=errors=0;if(!out||cap==0)return;if(!c){snprintf(out,cap,"Activity");return;}
    vs_trace_lock();
    for(i=0;i<c->trace_count;i++){const char *k=c->trace[i].kind;if(!strcmp(k,"model-request"))models++;else if(!strcmp(k,"tool-read")||!strcmp(k,"tool-run")||!strcmp(k,"tool-write")||!strcmp(k,"tool-image")||!strcmp(k,"tool-output")||!strcmp(k,"tool-batch"))tools++;else if(!strcmp(k,"mcp-call"))mcps++;if(strstr(k,"error"))errors++;}
    steps=(unsigned long)c->trace_count+c->trace_dropped;
    vs_trace_unlock();
    if(errors>0)snprintf(out,cap,"Activity  |  %lu steps  |  %d model  |  %d tool  |  %d MCP  |  %d error%s",steps,models,tools,mcps,errors,errors==1?"":"s");
    else snprintf(out,cap,"Activity  |  %lu steps  |  %d model  |  %d tool  |  %d MCP",steps,models,tools,mcps);
}

static void trace_summary_message(UIMessage *m)
{
    if(!m)return;
    if(m->trace_errors>0)snprintf(m->summary,sizeof(m->summary),"Activity  |  %lu steps  |  %d model  |  %d tool  |  %d MCP  |  %d error%s",m->trace_steps,m->trace_models,m->trace_tools,m->trace_mcps,m->trace_errors,m->trace_errors==1?"":"s");
    else snprintf(m->summary,sizeof(m->summary),"Activity  |  %lu steps  |  %d model  |  %d tool  |  %d MCP",m->trace_steps,m->trace_models,m->trace_tools,m->trace_mcps);
}

static int begin_trace_message(App *a)
{
    int index=add_message(a,UI_ROLE_TRACE,"");UIMessage *m;if(index<0)return -1;m=&a->messages[index];m->collapsed=1;snprintf(m->summary,sizeof(m->summary),"Activity  |  starting...");return index;
}

static int append_trace_text(UIMessage *m,const char *text)
{
    size_t addn,need,cap;char *n;if(!m||!text)return -1;addn=strlen(text);if(!addn)return 0;
    need=m->text_len+addn+1;
    if(need>m->text_cap){cap=m->text_cap?m->text_cap:1024;while(cap<need){if(cap>((size_t)-1)/2)return -1;cap*=2;}n=(char*)realloc(m->text,cap);if(!n)return -1;m->text=n;m->text_cap=cap;}
    memcpy(m->text+m->text_len,text,addn);m->text_len+=addn;m->text[m->text_len]=0;m->layout_valid=0;return 0;
}

static int worker_write_event(App *a,const UIWorkerEvent *ev)
{
    const char *p=(const char*)ev;size_t left=sizeof(*ev);ssize_t n;
    if(!a||a->worker_pipe[1]<0)return -1;
    while(left){n=write(a->worker_pipe[1],p,left);if(n<0){if(errno==EINTR)continue;return -1;}if(n==0)return -1;p+=n;left-=(size_t)n;}return 0;
}

/* Called on the worker thread.  Payload text is copied on the worker and the
   main X11 thread takes ownership after reading the small pipe event. */
static int gui_live_stream(void *userdata,const char *data,size_t len)
{
    App *a=(App*)userdata;UIWorkerEvent ev;
    if(!a||!data||!len)return 0;
    if(len>VS_AGENT_TOOL_RESULT_MAX)return -1;
    memset(&ev,0,sizeof(ev));ev.type=3;ev.detail=(char*)malloc(len+1);
    if(!ev.detail)return -1;memcpy(ev.detail,data,len);ev.detail[len]=0;
    if(worker_write_event(a,&ev)!=0){free(ev.detail);return -1;}return 0;
}

static void gui_live_trace(void *userdata,int step,const char *kind,const char *detail)
{
    App *a=(App*)userdata;UIWorkerEvent ev;size_t limit=8192;if(!a)return;memset(&ev,0,sizeof(ev));ev.type=1;ev.step=step;ev.kind=ui_dup(kind?kind:"activity");
    if(kind&&(!strcmp(kind,"model-input")||!strcmp(kind,"tool-output")||!strcmp(kind,"model-output")))limit=4096;
    ev.detail=vs_compact_text_limit(detail?detail:"",limit,"GUI activity preview shortened; large events are retained only in bounded form");
    if(!ev.kind||!ev.detail||worker_write_event(a,&ev)!=0){free(ev.kind);free(ev.detail);}
}

static void *agent_worker_main(void *userdata)
{
    App *a=(App*)userdata;char *reply;UIWorkerEvent ev;
    reply=vs_agent_turn(&a->ctx,a->worker_user?a->worker_user:"");
    pthread_mutex_lock(&a->worker_lock);a->worker_reply=reply;pthread_mutex_unlock(&a->worker_lock);
    memset(&ev,0,sizeof(ev));ev.type=2;(void)worker_write_event(a,&ev);return NULL;
}

static int trace_kind_in_body(const char *k)
{
    if(!k)return 1;
    if(!strcmp(k,"narration"))return 0; /* narration renders as its own assistant bubble */
    if(!strcmp(k,"model-input")||!strcmp(k,"model-output")||!strcmp(k,"model-request")||
       !strcmp(k,"model-wait")||!strcmp(k,"model-result")||!strcmp(k,"http-wait")||
       !strcmp(k,"http-result")||!strcmp(k,"usage"))return 0;
    return 1;
}

static void apply_worker_trace(App *a,const UIWorkerEvent *ev)
{
    UIMessage *m;char prefix[96];const char *k,*d;
    int follow;
    if(!a||!ev)return;
    k=ev->kind?ev->kind:"activity";d=ev->detail?ev->detail:"";
    /* Each model request owns one response bubble. Stream chunks, the
       narration preview and the final reply all update that same bubble,
       even when activity rows are inserted between them. A later request
       starts a new response rather than appending to the previous one. */
    if(!strcmp(k,"model-request"))a->live_response_message=-1;
    follow=chat_near_bottom(a);
    /* Keep counters and live status label accurate even for compacted kinds. */
    if(trace_kind_in_body(k)){
        if(a->live_trace_message<0||a->live_trace_message>=a->message_count||
           a->messages[a->live_trace_message].role!=UI_ROLE_TRACE||
           a->live_trace_message<a->message_count-1){
            a->live_trace_message=begin_trace_message(a);
        }
    }
    if(a->live_trace_message<0||a->live_trace_message>=a->message_count||a->messages[a->live_trace_message].role!=UI_ROLE_TRACE)return;
    m=&a->messages[a->live_trace_message];
    if(trace_kind_in_body(k)){
        snprintf(prefix,sizeof(prefix),"%d. [%s] ",ev->step,k[0]?k:"activity");
        (void)append_trace_text(m,prefix);(void)append_trace_text(m,d);(void)append_trace_text(m,"\n");
        a->content_gen++;
    }
    m->trace_steps=(unsigned long)ev->step;
    if(!strcmp(k,"model-request"))m->trace_models++;
    else if(!strcmp(k,"tool-read")||!strcmp(k,"tool-run")||!strcmp(k,"tool-write")||!strcmp(k,"tool-image")||!strcmp(k,"tool-output")||!strcmp(k,"tool-batch"))m->trace_tools++;
    else if(!strcmp(k,"mcp-call"))m->trace_mcps++;
    if(strstr(k,"error"))m->trace_errors++;
    trace_summary_message(m);
    /* Compact trace events still change the visible header counters. Keep the
       cached chat frame in sync even when no body text was appended. */
    a->content_gen++;
    snprintf(a->status,sizeof(a->status),"Activity %d: [%s] %.380s",ev->step,k[0]?k:"activity",d);
    if(follow){a->auto_scroll=1;}else a->auto_scroll=0;
}

static void finish_worker(App *a)
{
    char *reply=NULL;int i;
    if(!a||!a->worker_started)return;
    a->content_gen++;
    pthread_join(a->worker_thread,NULL);a->worker_started=0;
    pthread_mutex_lock(&a->worker_lock);reply=a->worker_reply;a->worker_reply=NULL;pthread_mutex_unlock(&a->worker_lock);
    for(i=0;i<a->message_count;i++)if(a->messages[i].role==UI_ROLE_TRACE){
        UIMessage *m=&a->messages[i];
        trace_summary_message(m);
        /* Completion must not close a disclosure the user is reading, nor
           change the height of earlier turns. Preserve its existing state. */
        m->layout_valid=0;
    }
    vs_set_trace_callback(&a->ctx,NULL,NULL);
    vs_set_stream_callback(&a->ctx,NULL,NULL);
    a->live_trace_message=-1;
    {char *clean=vs_protocol_strip(reply?reply:"The provider did not return a response.");
     if(!clean)clean=ui_dup("");
     if(a->live_response_message>=0&&a->live_response_message<a->message_count&&
        a->messages[a->live_response_message].role==UI_ROLE_ASSISTANT){
         UIMessage *m=&a->messages[a->live_response_message];
         /* A protocol-only final reply must not erase already visible streamed
            text. Allocate first so a failed replacement also preserves it. */
         if(clean&&clean[0]){
             char *replacement=ui_dup(clean);
             if(replacement){free(m->text);m->text=replacement;m->text_len=strlen(replacement);m->text_cap=m->text_len+1;m->layout_valid=0;a->content_gen++;}
         }
         vs_protocol_strip_init(&m->strip);
     }else if(clean&&clean[0]){
         int dup_last=0,j;
         /* Activity rows can follow the streamed answer. Compare against the
            latest answer in this turn, not just the last transcript row. */
         for(j=a->message_count-1;j>=0;j--){
             if(a->messages[j].role==UI_ROLE_USER)break;
             if(a->messages[j].role!=UI_ROLE_ASSISTANT)continue;
             if(!a->messages[j].text||!a->messages[j].text[0])continue;
             dup_last=!strcmp(a->messages[j].text,clean);
             break;
         }
         if(!dup_last)add_message(a,UI_ROLE_ASSISTANT,clean);
     }
     free(clean);}
    /* Protocol-only streams can leave empty assistant placeholders, and an
       empty Activity card can precede the answer rather than trail it. */
    for(i=a->message_count-1;i>=0;i--){
        UIMessage *m=&a->messages[i];
        if(m->role!=UI_ROLE_USER&&(!m->text||m->text_len==0)){
            free(m->text);
            memmove(&a->messages[i],&a->messages[i+1],(size_t)(a->message_count-i-1)*sizeof(UIMessage));
            a->message_count--;memset(&a->messages[a->message_count],0,sizeof(UIMessage));
            if(a->selection.kind==SEL_MESSAGE){if(a->selection.message_index==i)selection_clear(a);else if(a->selection.message_index>i)a->selection.message_index--;}
            a->content_gen++;
        }
    }
    a->live_response_message=-1;a->pending_plan_choice=a->ctx.workflow.phase==VS_WORKFLOW_AWAITING_ACCEPT;a->pending_question_choice=a->ctx.pending_question&&a->ctx.question_option_count>0;a->question_selected=0;a->question_revision=a->ctx.pending_question_revision;free(reply);free(a->worker_user);a->worker_user=NULL;
    vs_clear_attachments(&a->ctx);a->worker_busy=0;vs_cancel_clear(&a->ctx);a->status[0]=0;
    if(chat_near_bottom(a))a->auto_scroll=1;
    a->content_gen++;
}

static void append_narration_bubble(App *a,const char *detail)
{
    if(!detail||!*detail)return;
    /* Narration is a whitespace-normalized preview of the same model reply,
       not another answer. Activity cards may separate it from its stream, so
       use response ownership rather than last-message/string comparisons. The
       canonical reply replaces this preview when the worker finishes. */
    if(a->live_response_message>=0&&a->live_response_message<a->message_count&&
       a->messages[a->live_response_message].role==UI_ROLE_ASSISTANT){
        UIMessage *m=&a->messages[a->live_response_message];
        /* A protocol-only stream can own an empty placeholder. Fill it rather
           than dropping useful narration or allocating a second answer. */
        if(!m->text||!m->text[0]){
            char *preview=ui_dup(detail);
            if(preview){free(m->text);m->text=preview;m->text_len=strlen(preview);m->text_cap=m->text_len+1;m->layout_valid=0;a->content_gen++;}
        }
        return;
    }
    a->live_response_message=add_message(a,UI_ROLE_ASSISTANT,detail);
}

static void process_worker_pipe(App *a)
{
    UIWorkerEvent ev;ssize_t n;size_t got;
    for(;;){got=0;memset(&ev,0,sizeof(ev));while(got<sizeof(ev)){n=read(a->worker_pipe[0],((char*)&ev)+got,sizeof(ev)-got);if(n<0){if(errno==EINTR)continue;if(errno==EAGAIN||errno==EWOULDBLOCK)return;return;}if(n==0)return;got+=(size_t)n;}
        if(ev.type==1){
            vs_trace_phase(ev.kind,ev.detail,a->busy_label,sizeof(a->busy_label));
            if(ev.kind&&!strcmp(ev.kind,"narration"))append_narration_bubble(a,ev.detail);
            else apply_worker_trace(a,&ev);
            free(ev.kind);free(ev.detail);
        }else if(ev.type==3){
            int follow=chat_near_bottom(a);
            if(a->live_response_message<0||a->live_response_message>=a->message_count||
               a->messages[a->live_response_message].role!=UI_ROLE_ASSISTANT)
                a->live_response_message=add_message(a,UI_ROLE_ASSISTANT,"");
            if(a->live_response_message>=0&&a->live_response_message<a->message_count){append_stream_sanitized(&a->messages[a->live_response_message],ev.detail?ev.detail:"",ev.detail?strlen(ev.detail):0);a->content_gen++;}
            if(!follow)a->auto_scroll=0;
            free(ev.detail);
        }else if(ev.type==2){finish_worker(a);return;}
        else if(ev.type==4){integration_finish_refresh(a,ev.step);return;}
        if(a->worker_pipe[0]<0)return;
    }
}

static void remove_attachment(App *a, int idx)
{
    int i;if(a&&a->worker_busy)return;
    if (idx < 0 || idx >= a->ctx.attachment_count) return;
    for (i = idx + 1; i < a->ctx.attachment_count; i++)
        a->ctx.attachments[i - 1] = a->ctx.attachments[i];
    a->ctx.attachment_count--;
}

static int sidebar_compact(const App *a);
static int sidebar_w(const App *a);

static int content_x(App *a, int *cw)
{
    int mainw, w, sbw;
    sbw = sidebar_w(a);
    mainw = a->width - sbw;
    w = mainw - (sidebar_compact(a) ? 36 : 64);
    if (w > 780) w = 780;
    if (w < 420) w = maxi(300, mainw - 20);
    if (cw) *cw = w;
    return sbw + (mainw - w) / 2;
}

static int trace_body_height(App *a, const UIMessage *m, int cw)
{
    int w;
    if (!m || m->collapsed) return 0;
    w = cw - 70;
    if (w < 120) w = 120;
    return wrapped_height(a, a->small, m->text ? m->text : "", w, 18);
}

static int message_step_height(App *a, int index, int cw)
{
    UIMessage *m;
    int maxbubble, th, step;
    if (index < 0 || index >= a->message_count) return 0;
    m = &a->messages[index];
    if(m->layout_valid && m->layout_cw==cw && m->layout_collapsed==m->collapsed)return m->layout_step_height;
    maxbubble = (cw * 72) / 100;
    if (m->role == UI_ROLE_USER) {
        th = wrapped_height(a, a->font, m->text, maxbubble - 28, 20);step=th+34;
    } else if (m->role == UI_ROLE_TRACE) {
        th = trace_body_height(a, m, cw);step=m->collapsed ? 48 : 62 + th;
    } else {
        th = md_message_height(a, m->text ? m->text : "", cw - 50, 20);step=maxi(th + 20, 46) + 18;
    }
    m->layout_valid=1;m->layout_cw=cw;m->layout_collapsed=m->collapsed;m->layout_text_height=th;m->layout_step_height=step;return step;
}

static int message_total_height(App *a, int cw)
{
    int i, h;
    h = 8;
    for (i = 0; i < a->message_count; i++) h += message_step_height(a, i, cw);
    return h;
}

static int sidebar_compact(const App *a)
{
    return a && (a->width <= 1100 || a->height <= 800);
}

static int sidebar_w(const App *a)
{
    return sidebar_compact(a) ? UI_SIDEBAR_COMPACT_W : UI_SIDEBAR_W;
}

static int protocol_switchable(const App *a)
{
    return vs_provider_supports_protocol(a->ctx.provider.kind,VS_PROTOCOL_OPENAI) &&
           vs_provider_supports_protocol(a->ctx.provider.kind,VS_PROTOCOL_ANTHROPIC);
}

/* Keep primary navigation minimal. Provider credentials belong in
   Authentication, and tools and connectors belong in Integrations. */
static int build_sidebar_nav(const App *a, VSGuiNavEntry *e, int max_entries, char labels[][64], char vals[][192])
{
    (void)a; (void)labels; (void)vals;
    if (max_entries < 6) return 0;
    e[0]=(VSGuiNavEntry){0,VS_GUI_ACT_NEW_CHAT,"+  New chat",NULL,0,100};
    e[1]=(VSGuiNavEntry){0,VS_GUI_ACT_PROVIDER,"Authentication",NULL,0,95};
    e[2]=(VSGuiNavEntry){0,VS_GUI_ACT_MCP,"Integrations",NULL,0,95};
    e[3]=(VSGuiNavEntry){0,VS_GUI_ACT_PLANS,"Plans",NULL,0,80};
    e[4]=(VSGuiNavEntry){0,VS_GUI_ACT_GRAPH_FILES,"Graph",NULL,0,70};
    e[5]=(VSGuiNavEntry){0,VS_GUI_ACT_GLOBAL_CONFIG,"Settings",NULL,0,85};
    return 6;
}

static void draw_nav_card(App *a,const VSGuiNavEntry *e,const VSGuiNavSlot *s,int compact)
{
    VSGuiRect r=s->rect;
    if(s->is_section){
        draw_text(a,a->small,a->c.muted,r.x+4,r.y+15,e->label);
        return;
    }
    fill_round(a,r.x,r.y,r.w,r.h,7,a->c.panel);
    stroke_round(a,r.x,r.y,r.w,r.h,7,e->active?a->c.border:a->c.sidebar);
    if(s->two_line){
        int lh=r.h>=38?14:12,vh=r.h>=38?31:27;
        draw_ellipsis(a,a->small,a->c.muted,r.x+9,r.y+lh,r.w-18,e->label);
        draw_ellipsis(a,a->font,a->c.text,r.x+9,r.y+vh,r.w-18,(e->value&&*e->value)?e->value:"-");
    }else{
        draw_ellipsis(a,a->font,e->active?a->c.text:a->c.muted,r.x+9,r.y+r.h/2+(compact?4:5),r.w-18,e->label);
    }
}

static void draw_sidebar(App *a)
{
    char b[256],labels[2][64],vals[8][192];
    VSGuiNavEntry e[40];VSGuiNavSlot slots[40];
    int i,n,sbw,margin,compact;
    sbw=sidebar_w(a);compact=sidebar_compact(a);margin=compact?10:14;
    XSetForeground(a->dpy, a->gc, a->c.sidebar);
    XFillRectangle(a->dpy, a->canvas, a->gc, 0, 0, (unsigned int)sbw, (unsigned int)a->height);
    XSetForeground(a->dpy, a->gc, a->c.border);
    XDrawLine(a->dpy, a->canvas, a->gc, sbw - 1, 0, sbw - 1, a->height);
    n=build_sidebar_nav(a,e,40,labels,vals);
    (void)vs_gui_nav_layout(e,n,sbw,a->height,60,slots);
    for(i=0;i<n&&i<40;i++)if(slots[i].visible)draw_nav_card(a,&e[i],&slots[i],compact);

    /* Footer: token and cache accounting pinned to bottom-left. */
    if(a->height>220){
        if(a->worker_busy){
            draw_ellipsis(a,a->small,a->c.text,margin,a->height-42,sbw-margin*2,"Tokens updating...");
            draw_ellipsis(a,a->small,a->c.muted,margin,a->height-26,sbw-margin*2,"Agent operation in progress");
            draw_ellipsis(a,a->small,a->c.muted,margin,a->height-10,sbw-margin*2,"Cache active");
        }else{
            if(a->ctx.conversation_usage_responses>0)snprintf(b,sizeof(b),"Tokens %lu total",a->ctx.conversation_total_tokens);else snprintf(b,sizeof(b),"Tokens not reported yet");
            draw_ellipsis(a,a->small,a->c.text,margin,a->height-42,sbw-margin*2,b);
            snprintf(b,sizeof(b),"%lu input / %lu output",a->ctx.conversation_input_tokens,a->ctx.conversation_output_tokens);
            draw_ellipsis(a,a->small,a->c.muted,margin,a->height-26,sbw-margin*2,b);
            snprintf(b,sizeof(b),"Cache %lu hit / %lu miss",a->ctx.file_cache_hits,a->ctx.file_cache_misses);
            draw_ellipsis(a,a->small,a->c.muted,margin,a->height-10,sbw-margin*2,b);
        }
    }
}

static void draw_topbar(App *a)
{
    char b[256];
    int cw, cx = content_x(a, &cw);
    XSetForeground(a->dpy, a->gc, a->c.bg);
    XFillRectangle(a->dpy, a->canvas, a->gc, sidebar_w(a), 0,
                   (unsigned int)(a->width-sidebar_w(a)), UI_TOPBAR_H);
    draw_text(a,a->bold,a->c.text,cx,34,"VibeSolaris");
    if(a->worker_busy) snprintf(b,sizeof(b),"%s · %lds",a->busy_label[0]?a->busy_label:"Working",(long)(time(NULL)-a->busy_since));
    else snprintf(b,sizeof(b),"%lu tokens",a->ctx.conversation_total_tokens);
    draw_ellipsis(a,a->small,a->c.muted,cx+130,34,cw-130,b);
}

static void draw_empty_state(App *a, int chat_top, int chat_bottom, int cx, int cw)
{
    int y, cardw, gap;
    y = chat_top + (chat_bottom - chat_top) / 2 - 86;
    draw_text(a, a->bold, a->c.text, cx + (cw - text_w(a, a->bold, "What are you working on?")) / 2,
              y, "What are you working on?");
    draw_text(a, a->font, a->c.muted,
              cx + (cw - text_w(a, a->font, "Ask about code, attach a file, or let the agent work in this directory.")) / 2,
              y + 28, "Ask about code, attach a file, or let the agent work in this directory.");
    cardw = (cw - 16) / 2;
    gap = 16;
    fill_round(a, cx, y + 55, cardw, 64, 10, a->c.sidebar);
    stroke_round(a, cx, y + 55, cardw, 64, 10, a->c.border);
    draw_text(a, a->bold, a->c.text, cx + 14, y + 79, "Attach files or images");
    draw_text(a, a->small, a->c.muted, cx + 14, y + 99, "Use + or drag files here; up to 16 attachments");
    fill_round(a, cx + cardw + gap, y + 55, cardw, 64, 10, a->c.sidebar);
    stroke_round(a, cx + cardw + gap, y + 55, cardw, 64, 10, a->c.border);
    draw_text(a, a->bold, a->c.text, cx + cardw + gap + 14, y + 79, "Agent mode");
    draw_text(a, a->small, a->c.muted, cx + cardw + gap + 14, y + 99, "Read, run commands, and edit files");
}

static void draw_scrollbar(App *a, int chat_top, int chat_bottom, int total)
{
    int viewport = chat_bottom - chat_top;
    int maxscroll = maxi(0, total - viewport);
    if (maxscroll > 0) {
        int trackh, thumbh, thumby;
        trackh = viewport - 8;
        thumbh = maxi(28, (trackh * viewport) / maxi(viewport, total));
        thumby = chat_top + 4 + ((trackh - thumbh) * a->scroll_y) / maxscroll;
        fill_round(a, a->width - 8, thumby, 4, thumbh, 2, a->c.border);
    }
}

/* Draw messages with vertical visibility restricted to [clip_top, clip_bottom].
   When painting into a buffer whose other rows are already correct (blit
   scrolling), the caller must also set matching GC clip rectangles. */
static void draw_messages_clip(App *a, int chat_top, int chat_bottom, int cx, int cw, int clip_top, int clip_bottom)
{
    int total, viewport, maxscroll, i, y, maxbubble, tw, th, bw, bx, by;
    int panel_x, panel_w, panel_h, body_h;
    char role[16];
    viewport = chat_bottom - chat_top;
    total = message_total_height(a, cw);
    maxscroll = maxi(0, total - viewport);
    if (a->auto_scroll) {
        a->scroll_y = maxscroll;
        a->auto_scroll = 0;
    }
    if (a->scroll_y < 0) a->scroll_y = 0;
    if (a->scroll_y > maxscroll) a->scroll_y = maxscroll;
    y = chat_top + 8 - a->scroll_y;
    maxbubble = (cw * 72) / 100;
    for (i = 0; i < a->message_count; i++) {
        (void)message_step_height(a,i,cw);
        if (a->messages[i].role == UI_ROLE_USER) {
            th = a->messages[i].layout_text_height;
            if (!strchr(a->messages[i].text, '\n')) {
                tw = text_w(a, a->font, a->messages[i].text) + 28;
                bw = mini(maxbubble, maxi(76, tw));
            } else bw = maxbubble;
            bx = cx + cw - bw;
            by = y + 5;
            if (by + th + 20 >= clip_top && by <= clip_bottom) {
                fill_round(a, bx, by, bw, th + 20, 14, a->c.soft);
                draw_wrapped_message(a, i, a->font, a->c.text, bx + 14, by + 18, bw - 28, 20,
                                     clip_top, clip_bottom, a->messages[i].text);
            }
        } else if (a->messages[i].role == UI_ROLE_TRACE) {
            panel_x = cx + 42;
            panel_w = cw - 42;
            body_h = a->messages[i].layout_text_height;
            panel_h = a->messages[i].collapsed ? 34 : 48 + body_h;
            by = y + 2;
            if (by + panel_h >= clip_top && by <= clip_bottom) {
                fill_round(a, panel_x, by, panel_w, panel_h, 10, a->c.sidebar);
                stroke_round(a, panel_x, by, panel_w, panel_h, 10, a->c.border);
                draw_text(a, a->bold, a->c.muted, panel_x + 12, by + 22,
                          a->messages[i].collapsed ? ">" : "v");
                draw_ellipsis(a, a->small, a->c.muted, panel_x + 31, by + 22,
                              panel_w - 43, a->messages[i].summary[0] ? a->messages[i].summary : "Activity");
                if (!a->messages[i].collapsed) {
                    XSetForeground(a->dpy, a->gc, a->c.border);
                    XDrawLine(a->dpy, a->canvas, a->gc, panel_x + 12, by + 34, panel_x + panel_w - 12, by + 34);
                    draw_wrapped_message(a, i, a->small, a->c.muted, panel_x + 14, by + 52,
                                         panel_w - 28, 18, clip_top, clip_bottom, a->messages[i].text);
                }
            }
        } else {
            th = a->messages[i].layout_text_height;
            if (y + maxi(th, 26) + 28 >= clip_top && y <= clip_bottom) {
                fill_round(a, cx, y + 4, 28, 28, 14, a->c.accent);
                draw_text(a, a->bold, a->c.panel, cx + 9, y + 24, "V");
                strcpy(role, "VibeSolaris");
                draw_text(a, a->bold, a->c.text, cx + 42, y + 18, role);
                md_draw_message(a, i, a->font, a->c.text, cx + 42, y + 40, cw - 50, 20,
                                clip_top, clip_bottom, a->messages[i].text);
            }
        }
        y += message_step_height(a, i, cw);
    }
}

static void draw_messages(App *a, int chat_top, int chat_bottom, int cx, int cw)
{
    XRectangle clip;
    if (chat_bottom <= chat_top || a->width <= sidebar_w(a)) return;
    /* Visibility tests only cull whole rows: panels and glyphs crossing the
       viewport edge still need a real GC clip, including during full paints. */
    clip.x = (short)sidebar_w(a);
    clip.y = (short)chat_top;
    clip.width = (unsigned short)(a->width - sidebar_w(a));
    clip.height = (unsigned short)(chat_bottom - chat_top);
    XSetClipRectangles(a->dpy, a->gc, 0, 0, &clip, 1, Unsorted);
    draw_messages_clip(a, chat_top, chat_bottom, cx, cw, chat_top, chat_bottom);
    draw_scrollbar(a, chat_top, chat_bottom, message_total_height(a, cw));
    XSetClipMask(a->dpy, a->gc, None);
}

#include "gui_attachments.inc"

static void draw_plus_icon(App *a, int cx, int cy, unsigned long color)
{
    XSetForeground(a->dpy, a->gc, color);
    XDrawLine(a->dpy, a->canvas, a->gc, cx - 5, cy, cx + 5, cy);
    XDrawLine(a->dpy, a->canvas, a->gc, cx, cy - 5, cx, cy + 5);
}

static void draw_send_icon(App *a, int cx, int cy, unsigned long color)
{
    XPoint p[3];
    p[0].x = (short)(cx - 5); p[0].y = (short)(cy + 5);
    p[1].x = (short)(cx + 6); p[1].y = (short)cy;
    p[2].x = (short)(cx - 5); p[2].y = (short)(cy - 5);
    XSetForeground(a->dpy, a->gc, color);
    XFillPolygon(a->dpy, a->canvas, a->gc, p, 3, Convex, CoordModeOrigin);
}

static void draw_stop_icon(App *a, int cx, int cy, unsigned long color)
{
    XSetForeground(a->dpy, a->gc, color);
    XFillRectangle(a->dpy, a->canvas, a->gc, cx - 5, cy - 5, 10, 10);
}

/* Both painting and hit testing use the cursor's wrapped viewport.  Walk the
   entire input instead of keeping a truncated tail of wrapped rows. */
static const char *input_visible_start(App *a, int maxw, int max_lines)
{
    const char *p = a->input, *n;
    char line[1024];
    size_t cursor = a->input_cursor;
    int row = 0, cursor_row = 0, first, i;
    if (max_lines < 1) max_lines = 1;
    for (;;) {
        n = p;
        if (*p && !wrap_line(a, a->font, p, maxw, line, sizeof(line), &n)) break;
        if (cursor >= (size_t)(p - a->input)) cursor_row = row;
        row++;
        if (n == p || (!*n && n[-1] != '\n')) break;
        p = n;
    }
    /* Wheel navigation owns the viewport until the next edit/caret move. */
    first = a->input_scroll_row;
    if (!a->input_scroll_manual) {
        if (cursor_row < first) first = cursor_row;
        if (cursor_row >= first + max_lines) first = cursor_row - max_lines + 1;
    }
    if (first > row - max_lines) first = row - max_lines;
    if (first < 0) first = 0;
    a->input_scroll_row = first;
    p = a->input;
    for (i = 0; i < first; i++) {
        if (!wrap_line(a, a->font, p, maxw, line, sizeof(line), &n) || n == p) break;
        p = n;
    }
    return p;
}

static void draw_input_text(App *a, int x, int y, int maxw, int max_lines)
{
    const char *p, *n;
    char line[1024];
    int i, baseline, last;
    size_t lo=0, hi=0;
    int has_sel = a->selection.kind == SEL_INPUT && selection_bounds(a,&lo,&hi);
    if (!a->input[0]) {
        a->input_scroll_row = 0;
        a->input_scroll_manual = 0;
        if (!has_sel) draw_caret(a, x, y);
        draw_text(a, a->font, a->c.muted, x + 5, y, "Message VibeSolaris...");
        return;
    }
    p = input_visible_start(a, maxw, max_lines);
    for (i = 0; i < max_lines; i++) {
        size_t off = (size_t)(p - a->input), noff, llen, rel;
        n = p; line[0] = 0;
        if (*p && !wrap_line(a, a->font, p, maxw, line, sizeof(line), &n)) break;
        noff = (size_t)(n - a->input); llen = strlen(line);
        last = n == p || (!*n && n[-1] != '\n');
        baseline = y + i * 19;
        if (has_sel) draw_selection_span(a,a->font,x,baseline,line,off,lo,hi);
        draw_text(a,a->font,a->c.text,x,baseline,line);
        /* A wrap/newline boundary belongs to the next row, except at EOF. */
        if (!has_sel && a->input_cursor >= off &&
            (a->input_cursor < noff || last)) {
            rel = a->input_cursor - off;
            if (rel > llen) rel = llen;
            draw_caret(a,x+text_width_n(a,a->font,line,rel)+1,baseline);
        }
        if (last) break;
        p = n;
    }
}

#include "gui_chrome.inc"

static void draw_composer(App *a, int cx, int cw)
{
    int py, ph, chips_y, text_y, plusx;
    char b[256];
    py = a->height - 190;
    ph = 158;
    if(a->pending_plan_choice&&!a->worker_busy){int bw=(cw-54)/2,by=py-42;fill_round(a,cx+8,by,bw,32,8,a->c.accent);stroke_round(a,cx+8,by,bw,32,8,a->c.border);draw_text(a,a->small,a->c.panel,cx+24,by+21,"Yes — accept plan");fill_round(a,cx+30+bw,by,bw,32,8,a->c.soft);stroke_round(a,cx+30+bw,by,bw,32,8,a->c.border);draw_text(a,a->small,a->c.text,cx+46+bw,by+21,"No — reject plan");}
    else if(a->pending_question_choice&&!a->worker_busy){int i,count=a->ctx.question_option_count;if(count>VS_NEED_USER_MAX_OPTIONS)count=VS_NEED_USER_MAX_OPTIONS;if(count>0){int bw=(cw-((count+1)*10))/count,by=py-42;for(i=0;i<count;i++){int bx=cx+10+i*(bw+10);fill_round(a,bx,by,bw,32,8,i==a->question_selected?a->c.accent:a->c.soft);stroke_round(a,bx,by,bw,32,8,a->c.border);draw_ellipsis(a,a->small,i==a->question_selected?a->c.panel:a->c.text,bx+4,by+21,bw-8,a->ctx.question_options[i]);}}}
    fill_round(a, cx, py, cw, ph, 16, a->c.panel);
    stroke_round(a, cx, py, cw, ph, 16, a->xdnd_hover ? a->c.accent : a->c.border);

    chips_y = py + 9;
    if (ui_attachment_count(a) > 0) {
        draw_attachment_chips(a, cx + 13, chips_y, cw - 26);
        text_y = py + 91;
    } else text_y = py + 27;
    draw_input_text(a, cx + 48, text_y, cw - 62,
                    ui_attachment_count(a) > 0 ? 2 : 5);

    /* Keep the composer viewport discoverable for long prompts. */
    {
        const char *p = a->input, *next;
        char row_text[1024];
        int rows = 0, visible = ui_attachment_count(a) > 0 ? 2 : 5;
        int track_y = text_y - 13, track_h = visible * 19;
        for (;;) {
            next = p;
            if (*p && !wrap_line(a, a->font, p, cw - 62, row_text, sizeof(row_text), &next)) break;
            rows++;
            if (next == p || (!*next && next[-1] != '\n')) break;
            p = next;
        }
        a->input_scroll_max = rows > visible ? rows - visible : 0;
        a->input_scroll_x = cx + cw - 10;
        a->input_scroll_y = track_y;
        a->input_scroll_h = track_h;
        a->input_scroll_thumb_h = 0;
        if (rows > visible) {
            int thumb_h = track_h * visible / rows;
            int thumb_y;
            if (thumb_h < 12) thumb_h = 12;
            a->input_scroll_thumb_h = thumb_h;
            thumb_y = track_y + (track_h - thumb_h) * a->input_scroll_row / (rows - visible);
            fill_round(a, cx + cw - 10, track_y, 5, track_h, 2, a->c.soft);
            fill_round(a, cx + cw - 10, thumb_y, 5, thumb_h, 2, a->c.muted);
        }
    }

    plusx = cx + 25;
    fill_round(a, plusx - 14, py + ph - 34, 28, 28, 14, a->c.soft);
    draw_plus_icon(a, plusx, py + ph - 20, a->c.text);

    draw_composer_controls(a, cx, cw, py);

    if(a->input[0]=='/' && !a->worker_busy && !a->slash_dismissed && a->input_cursor==a->input_len){
        const char *m[16];int mn=slash_matches(a->input,m,16),si,visible=mn>8?8:mn;if(mn>0){if(a->slash_selected>=mn)a->slash_selected=mn-1;int sh=36+visible*20,sy=py-sh-8;fill_round(a,cx+34,sy,cw-68,sh,10,a->c.panel);stroke_round(a,cx+34,sy,cw-68,sh,10,a->c.border);draw_text(a,a->small,a->c.muted,cx+46,sy+17,"Up/Down select  ·  Enter insert  ·  Esc close");for(si=0;si<visible;si++)draw_ellipsis(a,a->small,si==a->slash_selected?a->c.accent:a->c.text,cx+46,sy+38+si*20,cw-92,m[si]);if(mn>visible)draw_ellipsis(a,a->small,a->c.muted,cx+46,sy+38+visible*20,cw-92,"… more");}
    }

    if (a->status[0]) {
        draw_ellipsis(a, a->small, a->c.muted, cx, a->height - 13, cw, a->status);
    } else {
        if(a->worker_busy)snprintf(b,sizeof(b),"Type + Enter queues a message after this action  -  Esc or Stop button cancels");
        else snprintf(b, sizeof(b), "Mode: %s  -  Shift+Tab cycle  -  Enter send  -  Ctrl/Meta+V paste text/files/images  -  Ctrl+O attach  -  drop files to attach",vs_workflow_mode_name(a->ctx.workflow.mode));
        draw_ellipsis(a, a->small, a->c.muted, cx, a->height - 13, cw, b);
    }
}

static const char *oauth_field_label(int f)
{
    switch (f) {
        case 0: return "OAuth Client ID";
        case 1: return "Authorisation URL";
        case 2: return "Token URL";
        case 3: return "Scopes";
        case 4: return "Loopback redirect URI";
        default: return "OAuth setting";
    }
}

static const char *oauth_field_value(const VSOAuthConfig *o, int f)
{
    switch (f) {
        case 0: return o->client_id;
        case 1: return o->authorize_url;
        case 2: return o->token_url;
        case 3: return o->scopes;
        case 4: return o->redirect_uri;
        default: return "";
    }
}

static void oauth_field_store(VSOAuthConfig *o, int f, const char *v)
{
    char *dst;
    size_t cap;
    dst = NULL; cap = 0;
    if (f == 0) { dst = o->client_id; cap = sizeof(o->client_id); }
    else if (f == 1) { dst = o->authorize_url; cap = sizeof(o->authorize_url); }
    else if (f == 2) { dst = o->token_url; cap = sizeof(o->token_url); }
    else if (f == 3) { dst = o->scopes; cap = sizeof(o->scopes); }
    else if (f == 4) { dst = o->redirect_uri; cap = sizeof(o->redirect_uri); }
    if (dst && cap) {
        size_t n;
        if (!v) v = "";
        n = strlen(v);
        if (n >= cap) n = cap - 1;
        memcpy(dst, v, n);
        dst[n] = 0;
    }
}

static void open_modal(App *a, ModalType m, const char *initial);
static void auth_geometry(App *a, int *x, int *y, int *w, int *h);

static void modal_geometry(App *a, int *x, int *y, int *w, int *h)
{
    int dh;
    VSGuiRect r;
    if (a->modal == MODAL_PROVIDER || a->modal == MODAL_AUTH_DETAIL) {
        auth_geometry(a, x, y, w, h);
        return;
    }
    if (a->modal == MODAL_INTEGRATIONS) {
        vs_gui_modal_rect(900, 620, a->width, a->height, UI_TOPBAR_H, &r);
        *x = r.x; *y = r.y; *w = r.w; *h = r.h;
        return;
    }
    if (a->modal == MODAL_PROVIDER) dh = 352;
    else if (a->modal == MODAL_PROTOCOL) dh = 224;
    else if (a->modal == MODAL_ACCOUNT) dh = 390;
    else if (a->modal == MODAL_OAUTH_CONFIG) dh = 430;
    else if (a->modal == MODAL_GLOBAL_CONFIG) dh = 304;
    else dh = 188;
    vs_gui_modal_rect(580, dh, a->width, a->height, UI_TOPBAR_H, &r);
    *x = r.x; *y = r.y; *w = r.w; *h = r.h;
}

/* Shared rect computation for modal action buttons (draw + hit-test parity). */
static void modal_acct_btn_rects(int x,int y,int w,VSGuiRect *settings,VSGuiRect *key,VSGuiRect *danger,VSGuiRect *close)
{
    int off,cw;
    vs_gui_row_cell(w-48,2,12,0,&off,&cw);settings->x=x+24+off;settings->y=y+232;settings->w=cw;settings->h=38;
    vs_gui_row_cell(w-48,2,12,1,&off,&cw);key->x=x+24+off;key->y=y+232;key->w=cw;key->h=38;
    vs_gui_row_cell(w-48,2,12,0,&off,&cw);danger->x=x+24+off;danger->y=y+286;danger->w=cw;danger->h=36;
    vs_gui_row_cell(w-48,2,12,1,&off,&cw);close->x=x+24+off;close->y=y+286;close->w=cw;close->h=36;
}

static void modal_cfg_btn_rects(int x,int y,int w,int h,VSGuiRect *load,VSGuiRect *save,VSGuiRect *close)
{
    int off,cw;
    vs_gui_row_cell(w-48,2,12,0,&off,&cw);load->x=x+24+off;load->y=y+180;load->w=cw;load->h=38;
    vs_gui_row_cell(w-48,2,12,1,&off,&cw);save->x=x+24+off;save->y=y+180;save->w=cw;save->h=38;
    vs_gui_row_cell(w-48,2,12,1,&off,&cw);close->x=x+24+off;close->y=y+h-48;close->w=cw;close->h=32;
}

#include "gui_auth.inc"
#include "gui_integrations.inc"

static void draw_modal(App *a)
{
    int x, y, w, h, i, by;
    const char *title, *hint;
    char masked[256];
    if (a->modal == MODAL_NONE) return;

    XSetForeground(a->dpy, a->gc, a->c.overlay);
    XFillRectangle(a->dpy, a->canvas, a->gc, sidebar_w(a), UI_TOPBAR_H,
                   (unsigned int)(a->width - sidebar_w(a)),
                   (unsigned int)(a->height - UI_TOPBAR_H));
    modal_geometry(a, &x, &y, &w, &h);
    fill_round(a, x, y, w, h, 14, a->c.panel);
    stroke_round(a, x, y, w, h, 14, a->c.border);

    if (a->modal == MODAL_PROVIDER || a->modal == MODAL_AUTH_DETAIL) {
        draw_auth_modal(a, x, y, w, h);
        return;
    }

    if (a->modal == MODAL_PROTOCOL) {
        const char *names[2] = {"OpenAI-compatible", "Anthropic Messages"};
        VSProtocolKind protocols[2] = {VS_PROTOCOL_OPENAI, VS_PROTOCOL_ANTHROPIC};
        draw_text(a, a->bold, a->c.text, x + 24, y + 34, "Choose API protocol");
        draw_ellipsis(a, a->small, a->c.muted, x + 24, y + 55, w - 48,
                  "Qwen, GLM, DeepSeek, and custom endpoints can switch protocols.");
        for (i = 0; i < 2; i++) {
            int enabled = vs_provider_supports_protocol(a->ctx.provider.kind, protocols[i]);
            by = y + 78 + i * 52;
            fill_round(a, x + 24, by, w - 48, 40, 8, i == a->protocol_sel ? a->c.soft : a->c.panel);
            stroke_round(a, x + 24, by, w - 48, 40, 8, i == a->protocol_sel ? a->c.accent : a->c.border);
            draw_text(a, a->font, enabled ? a->c.text : a->c.muted, x + 38, by + 25, names[i]);
        }
        return;
    }

    if (a->modal == MODAL_ACCOUNT) {
        const char *stext;
        unsigned long scolor;
        int claude = a->oauth_provider == VS_OAUTH_CLAUDE;
        const char *cfg_label = claude ? "Configure Claude OAuth" : "Configure ChatGPT OAuth";
        const char *signin_label = claude ? "Sign in with Claude / Anthropic" : "Sign in with ChatGPT / OpenAI";
        stext = oauth_status_label(&a->ctx, a->oauth_provider);
        scolor = vs_oauth_is_signed_in_for(&a->ctx, a->oauth_provider) ? a->c.accent_dark : a->c.text;
        draw_text(a, a->bold, a->c.text, x + 24, y + 35, claude ? "Claude / Anthropic authentication" : "ChatGPT / OpenAI authentication");
        draw_text(a, a->small, a->c.muted, x + 24, y + 58,
                  claude ? "OAuth 2.0 PKCE with the client ID Anthropic issues to VibeSolaris." : "OAuth 2.0 Authorisation Code + PKCE for a native desktop client.");
        draw_text(a, a->small, a->c.muted, x + 24, y + 77,
                  claude ? "Claude Code and claude.ai subscription logins are refused; API keys still work." : "VibeSolaris never asks for your ChatGPT password and does not read browser cookies.");

        fill_round(a, x + 24, y + 94, w - 48, 58, 9, a->c.soft);
        stroke_round(a, x + 24, y + 94, w - 48, 58, 9, a->c.border);
        draw_text(a, a->small, a->c.muted, x + 38, y + 115, "OAuth status");
        draw_text(a, a->bold, scolor, x + 38, y + 138, stext);

        fill_round(a, x + 24, y + 169, w - 48, 44, 9,
                   (!vs_oauth_is_configured_for(&a->ctx, a->oauth_provider) || !vs_oauth_is_signed_in_for(&a->ctx, a->oauth_provider)) ? a->c.accent : a->c.soft);
        if (a->oauth_flow.active) {
            draw_text(a, a->bold, a->c.panel,
                      x + 24 + ((w - 48) - text_w(a, a->bold, "Waiting for browser callback...")) / 2,
                      y + 197, "Waiting for browser callback...");
        } else if (!vs_oauth_is_configured_for(&a->ctx, a->oauth_provider)) {
            draw_text(a, a->bold, a->c.panel,
                      x + 24 + ((w - 48) - text_w(a, a->bold, cfg_label)) / 2,
                      y + 197, cfg_label);
        } else if (vs_oauth_is_signed_in_for(&a->ctx, a->oauth_provider)) {
            draw_text(a, a->bold, a->c.text,
                      x + 24 + ((w - 48) - text_w(a, a->bold, "OAuth session active")) / 2,
                      y + 197, "OAuth session active");
        } else {
            draw_text(a, a->bold, a->c.panel,
                      x + 24 + ((w - 48) - text_w(a, a->bold, signin_label)) / 2,
                      y + 197, signin_label);
        }

        {
            VSGuiRect bs,bk,bd,bc;
            modal_acct_btn_rects(x,y,w,&bs,&bk,&bd,&bc);
            fill_round(a,bs.x,bs.y,bs.w,bs.h,8,a->c.panel);
            stroke_round(a,bs.x,bs.y,bs.w,bs.h,8,a->c.border);
            draw_ellipsis(a,a->font,a->c.text,bs.x+14,bs.y+25,bs.w-28,"OAuth settings");
            fill_round(a,bk.x,bk.y,bk.w,bk.h,8,a->c.panel);
            stroke_round(a,bk.x,bk.y,bk.w,bk.h,8,a->c.border);
            draw_ellipsis(a,a->font,a->c.text,bk.x+14,bk.y+25,bk.w-28,"API key");
            if (a->oauth_flow.active || app_oauth_cfg(a)->access_token[0]) {
                fill_round(a,bd.x,bd.y,bd.w,bd.h,8,a->c.panel);
                stroke_round(a,bd.x,bd.y,bd.w,bd.h,8,a->c.danger);
                draw_ellipsis(a,a->font,a->c.danger,bd.x+14,bd.y+23,bd.w-28,a->oauth_flow.active?"Cancel login":"Sign out");
            }
            fill_round(a,bc.x,bc.y,bc.w,bc.h,8,a->c.panel);
            stroke_round(a,bc.x,bc.y,bc.w,bc.h,8,a->c.border);
            draw_ellipsis(a,a->font,a->c.text,bc.x+14,bc.y+23,bc.w-28,"Close");
        }

        draw_ellipsis(a, a->small, a->c.muted, x + 24, y + 347, w - 48,
                      "OAuth credentials are not bundled; enter only values officially issued for VibeSolaris.");
        return;
    }

    if (a->modal == MODAL_OAUTH_CONFIG) {
        draw_text(a, a->bold, a->c.text, x + 24, y + 34, a->oauth_provider == VS_OAUTH_CLAUDE ? "Claude OAuth / PKCE settings" : "OAuth / PKCE settings");
        draw_text(a, a->small, a->c.muted, x + 24, y + 55,
                  "Use the exact values supplied when VibeSolaris is registered as a native/public OAuth client.");
        draw_text(a, a->small, a->c.muted, x + 24, y + 73,
                  "Click a field to edit it. Settings and tokens are saved under ~/.vibesolaris with mode 0600.");
        for (i = 0; i < 5; i++) {
            by = y + 88 + i * 54;
            fill_round(a, x + 24, by, w - 48, 44, 8, i == a->oauth_field ? a->c.soft : a->c.panel);
            stroke_round(a, x + 24, by, w - 48, 44, 8, i == a->oauth_field ? a->c.accent : a->c.border);
            draw_text(a, a->small, a->c.muted, x + 36, by + 15, oauth_field_label(i));
            draw_ellipsis(a, a->font, a->c.text, x + 36, by + 34, w - 72,
                          oauth_field_value(app_oauth_cfg(a), i)[0] ? oauth_field_value(app_oauth_cfg(a), i) : "(not set)");
        }
        fill_round(a, x + 24, y + h - 50, 160, 32, 8, a->c.panel);
        stroke_round(a, x + 24, y + h - 50, 160, 32, 8, a->c.border);
        draw_text(a, a->font, a->c.text, x + 45, y + h - 29, "Back to authentication");
        fill_round(a, x + w - 105, y + h - 50, 81, 32, 8, a->c.accent);
        draw_text(a, a->font, a->c.panel, x + w - 86, y + h - 29, "Save");
        return;
    }

    if (a->modal == MODAL_GLOBAL_CONFIG) {
        char pathbuf[VS_MAX_PATH];
        int per_user = vs_secure_config_is_per_user();
        if (vs_secure_config_path(pathbuf,sizeof(pathbuf)) != 0) snprintf(pathbuf,sizeof(pathbuf),"(path unavailable)");
        draw_text(a,a->bold,a->c.text,x+24,y+35,per_user ? "Encrypted per-user configuration" : "Encrypted system configuration");
        draw_text(a,a->small,a->c.muted,x+24,y+58,per_user ? "System config is not writable; settings are stored privately in your home directory." : "Provider settings and API keys are stored in the writable system configuration.");
        draw_text(a,a->small,a->c.muted,x+24,y+79,"AES-256-CBC + HMAC-SHA256; key and config default to mode 0600.");
        {
            VSGuiRect bl,bs,bc;
            modal_cfg_btn_rects(x,y,w,h,&bl,&bs,&bc);
            fill_round(a,x+24,y+96,w-48,64,8,a->c.soft);
            stroke_round(a,x+24,y+96,w-48,64,8,a->c.border);
            draw_text(a,a->small,a->c.muted,x+36,y+114,per_user ? "User config" : "System config");
            draw_ellipsis(a,a->font,a->c.text,x+36,y+135,w-72,pathbuf);
            draw_ellipsis(a,a->small,vs_global_config_exists()?a->c.accent_dark:a->c.muted,x+36,y+154,w-72,
                          vs_global_config_exists()?"Encrypted config present":"Encrypted config not found");
            fill_round(a,bl.x,bl.y,bl.w,bl.h,8,a->c.panel);
            stroke_round(a,bl.x,bl.y,bl.w,bl.h,8,a->c.border);
            draw_ellipsis(a,a->font,a->c.text,bl.x+14,bl.y+24,bl.w-28,"Load config");
            fill_round(a,bs.x,bs.y,bs.w,bs.h,8,a->c.accent);
            draw_ellipsis(a,a->font,a->c.panel,bs.x+14,bs.y+24,bs.w-28,"Save config");
            fill_round(a,bc.x,bc.y,bc.w,bc.h,8,a->c.panel);
            stroke_round(a,bc.x,bc.y,bc.w,bc.h,8,a->c.border);
            draw_ellipsis(a,a->font,a->c.text,bc.x+12,bc.y+21,bc.w-24,"Close");
            draw_ellipsis(a,a->small,a->c.muted,x+24,y+h-27,(bc.x-14)-(x+24),per_user ? "Per-user fallback: ~/.vibesolaris (no root required)." : "Using writable /etc/vibesolaris system storage.");
        }
        return;
    }

    if (a->modal == MODAL_INTEGRATIONS) {
        draw_integrations_modal(a, x, y, w, h);
        return;
    }
    title = "Edit setting";
    hint = "Type a value and press Enter.";
    if (a->modal == MODAL_INTEGRATION_EDIT) {
        title = integration_field_label();
        hint = "Apply updates the draft. Save in Integrations to persist changes.";
    }
    if (a->modal == MODAL_ATTACH) { title = "Attach file or image"; hint = "Enter an absolute or relative path."; }
    else if (a->modal == MODAL_MODEL) { title = "Model"; hint = a->ctx.provider.kind==VS_PROVIDER_DEEPSEEK ? "DeepSeek options: deepseek-v4-pro or deepseek-v4-flash." : "Enter the provider model ID."; }
    else if (a->modal == MODAL_EFFORT) { title = "Reasoning effort"; hint = "Enter default, low, medium, high, xhigh, max, or ultracode."; }
    else if (a->modal == MODAL_KEY) { title = "API key"; hint = vs_secure_config_is_per_user() ? "Autosaved encrypted in ~/.vibesolaris/config.enc." : "Autosaved encrypted in /etc/vibesolaris/config.enc."; }
    else if (a->modal == MODAL_BASE) { title = "API URL / Base URL"; hint = "Enter a provider base URL or a full request URL; VibeSolaris adds the protocol path when needed."; }
    else if (a->modal == MODAL_PROXY) { title = "HTTP proxy"; hint = "Enter ip:port or user:pass@ip:port. Enter off to disable the saved proxy."; }
    else if (a->modal == MODAL_OAUTH_EDIT) { title = oauth_field_label(a->oauth_field); hint = "Enter the exact OAuth application value issued for VibeSolaris."; }
    draw_ellipsis(a, a->bold, a->c.text, x + 24, y + 35, w - 48, title);
    draw_ellipsis(a, a->small, a->c.muted, x + 24, y + 57, w - 48, hint);
    fill_round(a, x + 24, y + 76, w - 48, 40, 8, a->c.bg);
    stroke_round(a, x + 24, y + 76, w - 48, 40, 8, a->c.accent);
    {
        const char *shown;
        size_t lo=0,hi=0,cur;
        int has_sel = a->selection.kind==SEL_MODAL && selection_bounds(a,&lo,&hi);
        if (modal_masks_text(a) && a->modal_len) {
            size_t n,j;n=a->modal_len;if(n>sizeof(masked)-1)n=sizeof(masked)-1;
            for(j=0;j<n;j++) masked[j]='*';
            masked[n]=0;shown=masked;
        } else shown=a->modal_text;
        if(has_sel) draw_selection_span(a,a->font,x+35,y+101,shown,0,lo,hi);
        draw_ellipsis(a,a->font,a->c.text,x+35,y+101,w-70,shown);
        if(a->cursor_visible && !has_sel){
            int caret;cur=a->modal_cursor;if(cur>strlen(shown))cur=strlen(shown);
            caret=x+35+text_width_n(a,a->font,shown,cur)+1;if(caret>x+w-38)caret=x+w-38;
            draw_caret(a,caret,y+101);
        }
    }

    fill_round(a, x + w - 190, y + 132, 72, 34, 8, a->c.panel);
    stroke_round(a, x + w - 190, y + 132, 72, 34, 8, a->c.border);
    draw_text(a, a->font, a->c.text, x + w - 174, y + 154, "Cancel");
    fill_round(a, x + w - 106, y + 132, 82, 34, 8, a->c.accent);
    draw_text(a, a->font, a->c.panel, x + w - 88, y + 154,
              a->modal == MODAL_ATTACH ? "Attach" : "Apply");
}

static int ensure_back_buffer(App *a)
{
    if (a->back_buffer && a->back_w == a->width && a->back_h == a->height) {
        a->canvas = a->back_buffer;
        return 1;
    }
    if (a->back_buffer) {
        XFreePixmap(a->dpy, a->back_buffer);
        a->back_buffer = (Pixmap)0;
    }
    a->back_buffer = XCreatePixmap(a->dpy, a->win, (unsigned int)a->width, (unsigned int)a->height,
                                   (unsigned int)DefaultDepth(a->dpy, a->screen));
    if (!a->back_buffer) {
        a->canvas = a->win;
        a->back_w = a->back_h = 0;
        return 0;
    }
    a->back_w = a->width;
    a->back_h = a->height;
    a->canvas = a->back_buffer;
    return 1;
}

/* Paint every region into the back buffer, then present one complete frame.
   Keeping chat panels and surrounding chrome in the same frame avoids stale
   trace pixels when thinking sections grow, collapse, or cross the viewport. */
static void full_paint(App *a)
{
    int cx, cw, chat_top, chat_bottom, buffered;
    buffered = ensure_back_buffer(a);
    XSetForeground(a->dpy, a->gc, a->c.bg);
    XFillRectangle(a->dpy, a->canvas, a->gc, 0, 0, (unsigned int)a->width, (unsigned int)a->height);
    draw_sidebar(a);
    draw_topbar(a);
    cx = content_x(a, &cw);
    chat_top = UI_TOPBAR_H + 10;
    chat_bottom = a->height - UI_COMPOSER_H + 5;
    if (a->message_count == 0) draw_empty_state(a, chat_top, chat_bottom, cx, cw);
    else draw_messages(a, chat_top, chat_bottom, cx, cw);
    draw_composer(a, cx, cw);
    draw_graph_overlay(a);
    draw_modal(a);
    if (buffered) {
        XCopyArea(a->dpy, a->back_buffer, a->win, a->gc, 0, 0,
                  (unsigned int)a->width, (unsigned int)a->height, 0, 0);
    }
    XFlush(a->dpy);
}

/* Compose each dirty frame completely before presenting it. Partial frame
   drawing can overwrite cached chat pixels, and nested text clips do not
   preserve an enclosing damage clip. Prefer a coherent back-buffer frame to
   reusing clipped trace headers/bodies while scrolling or streaming. */
static void redraw(App *a)
{
    int chat_top, chat_bottom, cw, viewport, total, maxscroll;
    if (!a) return;
    chat_top = UI_TOPBAR_H + 10;
    chat_bottom = a->height - UI_COMPOSER_H + 5;
    (void)content_x(a, &cw);
    viewport = chat_bottom - chat_top;
    total = message_total_height(a, cw);
    maxscroll = maxi(0, total - viewport);
    if (a->auto_scroll) {
        a->scroll_y = maxscroll;
        a->auto_scroll = 0;
    }
    if (a->scroll_y < 0) a->scroll_y = 0;
    if (a->scroll_y > maxscroll) a->scroll_y = maxscroll;
    full_paint(a);
    a->painted_valid = 1;
    a->painted_w = a->width;
    a->painted_h = a->height;
    a->painted_scroll_y = a->scroll_y;
    a->painted_gen = a->content_gen;
    a->painted_overlay = (a->modal != MODAL_NONE) || a->graph_open || a->input[0] == '/';
}

static void open_modal(App *a, ModalType m, const char *initial)
{
    int i;
    if (m == MODAL_MCP) m = MODAL_INTEGRATIONS;
    if (m == MODAL_INTEGRATIONS) {
        if (a->worker_busy) {
            snprintf(a->status, sizeof(a->status), "Wait for the active task before opening Integrations");
            return;
        }
        integration_load(a, a->ctx.mcp_server_count ? 0 : -1);
    }
    a->modal = m;
    a->cursor_visible = 1;
    selection_clear(a);
    a->modal_text[0] = 0;
    a->modal_len = 0;
    if (initial) {
        strncpy(a->modal_text, initial, sizeof(a->modal_text) - 1);
        a->modal_text[sizeof(a->modal_text) - 1] = 0;
        a->modal_len = strlen(a->modal_text);
        a->modal_cursor = a->modal_len;
    } else {
        a->modal_cursor = 0;
    }
    if (a->oauth_flow.active) a->oauth_provider = a->oauth_flow.provider;
    if (m == MODAL_PROVIDER) {
        a->provider_sel = auth_provider_index(a);
    } else if (m == MODAL_AUTH_DETAIL) {
        a->auth_focus = AUTH_KEY;
    } else if (m == MODAL_PROTOCOL) {
        a->protocol_sel = a->ctx.provider.protocol == VS_PROTOCOL_ANTHROPIC ? 1 : 0;
    } else if (m == MODAL_OAUTH_CONFIG) {
        if (a->oauth_field < 0 || a->oauth_field > 4) a->oauth_field = 0;
    }
}

static void apply_modal(App *a)
{
    /* Integration fields update only the draft, never generic settings. */
    if (a->modal == MODAL_INTEGRATION_EDIT) {
        (void)integration_apply_field(a);
        return;
    }
    int rc;
    char b[256];
    if ((a->worker_busy || a->oauth_flow.active) &&
        (a->modal == MODAL_MODEL || a->modal == MODAL_EFFORT || a->modal == MODAL_KEY ||
         a->modal == MODAL_BASE || a->modal == MODAL_PROXY ||
         a->modal == MODAL_PROTOCOL || a->modal == MODAL_PROVIDER ||
         a->modal == MODAL_OAUTH_EDIT)) {
        snprintf(a->status, sizeof(a->status), "Finish the current action or cancel login before changing settings");
        return;
    }
    if (a->modal == MODAL_ATTACH) {
        rc = vs_attach(&a->ctx, a->modal_text);
        if (rc == 0) snprintf(a->status, sizeof(a->status), "Attached: %.220s", base_name(a->modal_text));
        else snprintf(a->status, sizeof(a->status), "Could not attach: %.210s", a->modal_text);
    } else if (a->modal == MODAL_MODEL) {
        vs_set_model(&a->ctx,a->modal_text);
        if (vs_persist_settings(&a->ctx) == 0)
            snprintf(a->status, sizeof(a->status), "Model set to %s and saved for %s", a->ctx.provider.model, a->ctx.provider.name);
        else
            snprintf(a->status, sizeof(a->status), "Model changed to %s, but config save failed", a->ctx.provider.model);
    } else if (a->modal == MODAL_EFFORT) {
        static const char *levels[] = { "default", "low", "medium", "high", "xhigh", "max", "ultracode" };
        int effort;
        for (effort = 0; effort < 7; effort++)
            if (!strcmp(a->modal_text, levels[effort])) break;
        if (effort == 7) {
            snprintf(a->status, sizeof(a->status), "Use default, low, medium, high, xhigh, max, or ultracode");
            return;
        }
        a->ctx.effort = effort;
        if (vs_persist_settings(&a->ctx) == 0)
            snprintf(a->status, sizeof(a->status), "Reasoning effort set to %s and saved", levels[effort]);
        else
            snprintf(a->status, sizeof(a->status), "Reasoning effort set to %s for this session, but config save failed", levels[effort]);
    } else if (a->modal == MODAL_KEY) {
        vs_set_api_key(&a->ctx, a->modal_text);
        if (vs_persist_settings(&a->ctx) == 0)
            snprintf(a->status, sizeof(a->status), "API key updated and saved for %s", a->ctx.provider.name);
        else
            snprintf(a->status, sizeof(a->status), "API key updated for %s, but config save failed", a->ctx.provider.name);
    } else if (a->modal == MODAL_BASE) {
        vs_set_base_url(&a->ctx, a->modal_text);
        if (vs_persist_settings(&a->ctx) == 0)
            snprintf(a->status, sizeof(a->status), "API URL updated and saved for %s", a->ctx.provider.name);
        else
            snprintf(a->status, sizeof(a->status), "API URL updated for %s, but config save failed", a->ctx.provider.name);
    } else if (a->modal == MODAL_PROXY) {
        char pb[512];
        if(vs_set_proxy(&a->ctx,a->modal_text)==0){
            vs_proxy_redacted(&a->ctx,pb,sizeof(pb));
            if (vs_persist_settings(&a->ctx) == 0)
                snprintf(a->status,sizeof(a->status),"Proxy: %.480s (saved)",pb);
            else
                snprintf(a->status,sizeof(a->status),"Proxy: %.480s (not saved)",pb);
        }
        else strcpy(a->status,"Proxy must be ip:port or user:pass@ip:port");
    } else if (a->modal == MODAL_PROTOCOL) {
        if (vs_set_protocol(&a->ctx, a->protocol_sel ? "anthropic" : "openai") == 0) {
            if (vs_persist_settings(&a->ctx) == 0)
                snprintf(a->status, sizeof(a->status), "Protocol set to %s and saved", vs_protocol_name(a->ctx.provider.protocol));
            else
                snprintf(a->status, sizeof(a->status), "Protocol set to %s, but config save failed", vs_protocol_name(a->ctx.provider.protocol));
        }
        else strcpy(a->status, "That protocol is not supported by this provider");
    } else if (a->modal == MODAL_PROVIDER) {
        vs_set_provider(&a->ctx, provider_names[a->provider_sel]);
        if (vs_persist_settings(&a->ctx) == 0)
            snprintf(a->status, sizeof(a->status), "Provider set to %s and saved", provider_labels[a->provider_sel]);
        else
            snprintf(a->status, sizeof(a->status), "Provider set to %s, but config save failed", provider_labels[a->provider_sel]);
    } else if (a->modal == MODAL_MCP) {
        char tmp[sizeof(a->modal_text)],*name,*transport,*target,*auth,*p1,*p2,*p3;
        strncpy(tmp,a->modal_text,sizeof(tmp)-1);tmp[sizeof(tmp)-1]=0;
        name=tmp;p1=strchr(name,'|');if(!p1){strcpy(a->status,"MCP format: NAME|stdio|COMMAND or NAME|http|URL|TOKEN");a->modal=MODAL_NONE;return;}*p1=0;transport=p1+1;p2=strchr(transport,'|');if(!p2){strcpy(a->status,"MCP format is incomplete");a->modal=MODAL_NONE;return;}*p2=0;target=p2+1;auth=NULL;p3=strchr(target,'|');if(p3){*p3=0;auth=p3+1;}
        if(!strcmp(transport,"stdio")||!strcmp(transport,"stdin"))rc=vs_mcp_add_stdio(&a->ctx,name,target);else if(!strcmp(transport,"http")||!strcmp(transport,"remote"))rc=vs_mcp_add_http(&a->ctx,name,target,auth);else rc=-1;
        if(rc==0){(void)vs_mcp_refresh_all(&a->ctx,1);snprintf(a->status,sizeof(a->status),"MCP server %.120s saved to encrypted config",name);}else strcpy(a->status,"Could not add MCP server");
    } else if (a->modal == MODAL_OAUTH_EDIT) {
        oauth_field_store(app_oauth_cfg(a), a->oauth_field, a->modal_text);
        if (app_oauth_save(a) == 0) {
            (void)vs_persist_settings(&a->ctx);
            snprintf(a->status, sizeof(a->status), "%s saved", oauth_field_label(a->oauth_field));
        }
        else
            snprintf(a->status, sizeof(a->status), "%s updated, but OAuth profile save failed", oauth_field_label(a->oauth_field));
        a->modal = MODAL_OAUTH_CONFIG;
        return;
    }
    a->modal = MODAL_NONE;
}

static void set_edit_cursor(App *a, SelectionKind kind, size_t oldpos, size_t newpos, int extend)
{
    if (extend) {
        if (a->selection.kind != kind) {
            a->selection.kind = kind;
            a->selection.message_index = -1;
            a->selection.anchor = oldpos;
        }
        a->selection.cursor = newpos;
    } else selection_clear(a);
    if (kind == SEL_INPUT) {
        a->input_cursor = newpos;
        a->input_scroll_manual = 0;
    } else a->modal_cursor = newpos;
    a->painted_valid = 0;
    a->dirty = 1;
}

static int insert_edit_text(App *a, SelectionKind kind, const char *text, size_t n)
{
    char *buf; size_t *lenp,*curp,cap,len,cur;
    if (!text || !n) return 0;
    if (kind == SEL_INPUT) { buf=a->input;lenp=&a->input_len;curp=&a->input_cursor;cap=sizeof(a->input); }
    else { buf=a->modal_text;lenp=&a->modal_len;curp=&a->modal_cursor;cap=sizeof(a->modal_text); }
    delete_edit_selection(a,kind);
    len=*lenp;cur=*curp;if(cur>len)cur=len;
    if(kind==SEL_INPUT)slash_reset(a);
    if(len+n>=cap){size_t maxn=cap-len-1;n=utf8_floor(text,n,maxn);}
    if(!n)return 0;
    memmove(buf+cur+n,buf+cur,len-cur+1);memcpy(buf+cur,text,n);
    *lenp=len+n;*curp=cur+n;selection_clear(a);
    if (kind == SEL_INPUT) a->input_scroll_manual = 0;
    a->cursor_visible = 1;
    a->painted_valid = 0;
    a->dirty = 1;
    return 1;
}


static int modal_accepts_text(const App *a)
{
    return a->modal == MODAL_ATTACH || a->modal == MODAL_MODEL || a->modal == MODAL_EFFORT ||
           a->modal == MODAL_KEY ||
           a->modal == MODAL_BASE || a->modal == MODAL_PROXY || a->modal == MODAL_OAUTH_EDIT ||
           a->modal == MODAL_INTEGRATION_EDIT;
}

static SelectionKind active_edit_target(const App *a)
{
    return modal_accepts_text(a) ? SEL_MODAL : SEL_INPUT;
}

/* Clipboard data is bounded independently from editor text. */
#define GUI_PASTE_BINARY_MAX (20u * 1024u * 1024u)
static int attach_dropped_uri_list(App *, const unsigned char *, size_t);
/* Keep clipboard images alive for retries/history, but remove private files on exit.
   A session cap also bounds files retained after attachment cards are removed. */
#define GUI_CLIPBOARD_FILES_MAX 64
#define GUI_CLIPBOARD_TOTAL_MAX (64u * 1024u * 1024u)
static char clipboard_temp_dir[VS_MAX_PATH];
static char clipboard_temp_files[GUI_CLIPBOARD_FILES_MAX][VS_MAX_PATH];
static size_t clipboard_temp_count, clipboard_temp_bytes;

static void cleanup_clipboard_files(void)
{
    size_t i;
    for (i = 0; i < clipboard_temp_count; i++) unlink(clipboard_temp_files[i]);
    if (clipboard_temp_dir[0]) rmdir(clipboard_temp_dir);
}

static int attach_clipboard_png(App *a, const unsigned char *data, size_t len)
{
    static const unsigned char signature[8] = {137,80,78,71,13,10,26,10};
    char path[VS_MAX_PATH];
    unsigned long width, height;
    size_t off = 0;
    int fd, failed = 0;
    if (!a) return 0;
    a->painted_valid = 0; a->dirty = 1;
    if (a->worker_busy) {
        snprintf(a->status, sizeof(a->status), "Attachments are locked while the agent is working");
        return 0;
    }
    if (!data || len < 33 || len > GUI_PASTE_BINARY_MAX ||
        memcmp(data, signature, 8) || memcmp(data + 8, "\0\0\0\rIHDR", 8)) {
        snprintf(a->status, sizeof(a->status), "Clipboard does not contain a valid bounded PNG image");
        return 0;
    }
    width = ((unsigned long)data[16] << 24) | ((unsigned long)data[17] << 16) | ((unsigned long)data[18] << 8) | data[19];
    height = ((unsigned long)data[20] << 24) | ((unsigned long)data[21] << 16) | ((unsigned long)data[22] << 8) | data[23];
    if (!width || !height || width > 16384 || height > 16384 || width * height > 64000000UL) {
        snprintf(a->status, sizeof(a->status), "Clipboard image dimensions are too large or invalid");
        return 0;
    }
    if (clipboard_temp_count >= GUI_CLIPBOARD_FILES_MAX || len > GUI_CLIPBOARD_TOTAL_MAX - clipboard_temp_bytes) {
        snprintf(a->status, sizeof(a->status), "Clipboard image session limit reached; restart to release saved images");
        return 0;
    }
    if (!clipboard_temp_dir[0]) {
        strcpy(clipboard_temp_dir, "/tmp/vibesolaris-gui-XXXXXX");
        if (!mkdtemp(clipboard_temp_dir)) {
            clipboard_temp_dir[0] = 0;
            snprintf(a->status, sizeof(a->status), "Could not create private clipboard directory");
            return 0;
        }
        if (atexit(cleanup_clipboard_files) != 0) {
            rmdir(clipboard_temp_dir); clipboard_temp_dir[0] = 0;
            snprintf(a->status, sizeof(a->status), "Could not register clipboard cleanup");
            return 0;
        }
    }
    if (snprintf(path, sizeof(path), "%s/clipboard-%lu.png", clipboard_temp_dir,
                 (unsigned long)clipboard_temp_count + 1) >= (int)sizeof(path)) return 0;
    fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) failed = 1;
    else {
        while (off < len) {
            ssize_t n = write(fd, data + off, len - off);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) { failed = 1; break; }
            off += (size_t)n;
        }
        if (close(fd) != 0) failed = 1;
    }
    if (failed) {
        if (fd >= 0) unlink(path);
        snprintf(a->status, sizeof(a->status), "Could not save clipboard image");
        return 0;
    }
    if (vs_attach(&a->ctx, path) != 0) {
        unlink(path);
        snprintf(a->status, sizeof(a->status), "Could not attach clipboard image (attachment limit or unreadable image)");
        return 0;
    }
    strcpy(clipboard_temp_files[clipboard_temp_count++], path);
    clipboard_temp_bytes += len;
    snprintf(a->status, sizeof(a->status), "Attached clipboard image");
    return 1;
}

static void paste_reset(App *a)
{
    free(a->paste_data);
    a->paste_data = NULL;
    a->paste_len = a->paste_cap = 0;
    a->paste_incr = 0;
    a->paste_failed = 0;
}

static int paste_append(App *a, const unsigned char *data, size_t n)
{
    char *tmp;
    size_t need, cap;
    if (!data || !n) return 0;
    size_t limit = (a->paste_requested_target == a->png_atom || a->paste_requested_target == a->uri_list_atom) ? GUI_PASTE_BINARY_MAX : (size_t)(UI_INPUT_MAX * 2);
    if (a->paste_failed) return -1;
    if (a->paste_len > limit || n > limit - a->paste_len) { a->paste_failed = 1; return -1; }
    if (!n) return 0;
    need = a->paste_len + n + 1;
    if (need > a->paste_cap) {
        cap = a->paste_cap ? a->paste_cap : 1024;
        while (cap < need) cap *= 2;
        tmp = (char *)realloc(a->paste_data, cap);
        if (!tmp) { a->paste_failed = 1; return -1; }
        a->paste_data = tmp;
        a->paste_cap = cap;
    }
    memcpy(a->paste_data + a->paste_len, data, n);
    a->paste_len += n;
    a->paste_data[a->paste_len] = 0;
    return 0;
}

static void paste_commit(App *a)
{
    char clean[UI_INPUT_MAX];
    size_t i, j;
    SelectionKind target = a->paste_target;
    if (a->paste_failed) {
        snprintf(a->status, sizeof(a->status), "Clipboard data is too large or invalid");
        a->painted_valid = 0; a->dirty = 1;
        paste_reset(a); return;
    }
    if (a->paste_requested_target == a->uri_list_atom || a->paste_requested_target == a->png_atom) {
        if (a->paste_requested_target == a->uri_list_atom)
            attach_dropped_uri_list(a, (unsigned char *)a->paste_data, a->paste_len);
        else attach_clipboard_png(a, (unsigned char *)a->paste_data, a->paste_len);
        a->painted_valid = 0; a->dirty = 1;
        paste_reset(a); return;
    }
    if (!a->paste_data || !a->paste_len) { paste_reset(a); return; }
    j = 0;
    for (i = 0; i < a->paste_len && j < sizeof(clean) - 1; i++) {
        unsigned char ch = (unsigned char)a->paste_data[i];
        if (ch == 0) continue;
        if (ch == '\r') {
            if (i + 1 < a->paste_len && a->paste_data[i + 1] == '\n') continue;
            ch = '\n';
        }
        clean[j++] = (char)ch;
    }
    clean[j] = 0;
    if (target == SEL_MODAL && !modal_accepts_text(a)) target = SEL_INPUT;
    insert_edit_text(a, target, clean, j);
    snprintf(a->status, sizeof(a->status), "Pasted %lu byte%s", (unsigned long)j, j == 1 ? "" : "s");
    a->cursor_visible = 1;
    /* Clipboard completion is asynchronous (including the final INCR chunk).
       Refresh the editor even when no new key or pointer event follows it. */
    a->painted_valid = 0;
    a->dirty = 1;
    paste_reset(a);
}

static void request_paste(App *a, Atom selection)
{
    paste_reset(a);
    a->paste_target = active_edit_target(a);
    a->paste_selection = selection;
    a->paste_requested_target = (selection == a->clipboard_atom && a->paste_target == SEL_INPUT) ? a->targets_atom : a->utf8_atom;
    XDeleteProperty(a->dpy, a->win, a->paste_atom);
    XConvertSelection(a->dpy, selection, a->paste_requested_target, a->paste_atom, a->win, CurrentTime);
    XFlush(a->dpy);
}

static void handle_paste_selection(App *a, XSelectionEvent *se)
{
    Atom type;
    int format;
    unsigned long nitems, after;
    unsigned char *data = NULL;
    if (se->selection != a->paste_selection || se->property == None) {
        if (se->selection == a->paste_selection && (a->paste_requested_target == a->utf8_atom || a->paste_requested_target == a->targets_atom)) {
            a->paste_requested_target = a->paste_requested_target == a->targets_atom ? a->utf8_atom : XA_STRING;
            XConvertSelection(a->dpy, a->paste_selection, a->paste_requested_target, a->paste_atom, a->win, CurrentTime);
            XFlush(a->dpy);
        }
        return;
    }
    if (XGetWindowProperty(a->dpy, a->win, se->property, 0, (long)(GUI_PASTE_BINARY_MAX / 4 + 1), True,
                           AnyPropertyType, &type, &format, &nitems, &after, &data) != Success) return;
    if (a->paste_requested_target == a->targets_atom) {
        Atom chosen = a->utf8_atom;
        unsigned long i;
        if (type == XA_ATOM && format == 32 && !after && nitems <= 4096) {
            Atom *offered = (Atom *)data;
            for (i = 0; i < nitems; i++) if (offered[i] == a->png_atom) chosen = a->png_atom;
            for (i = 0; i < nitems; i++) if (offered[i] == a->uri_list_atom) chosen = a->uri_list_atom;
        }
        if (data) XFree(data);
        a->paste_requested_target = chosen;
        XConvertSelection(a->dpy, a->paste_selection, chosen, a->paste_atom, a->win, CurrentTime);
        XFlush(a->dpy);
        return;
    }
    if (type == a->incr_atom) {
        a->paste_incr = 1;
        if (data) XFree(data);
        return;
    }
    if (after || format != 8 || type != a->paste_requested_target) a->paste_failed = 1;
    if (!a->paste_failed && data && nitems) paste_append(a, data, (size_t)nitems);
    if (data) XFree(data);
    paste_commit(a);
}

static void handle_paste_property(App *a, XPropertyEvent *pe)
{
    Atom type;
    int format;
    unsigned long nitems, after;
    unsigned char *data = NULL;
    if (!a->paste_incr || pe->atom != a->paste_atom || pe->state != PropertyNewValue) return;
    if (XGetWindowProperty(a->dpy, a->win, a->paste_atom, 0, (long)(GUI_PASTE_BINARY_MAX / 4 + 1), True,
                           AnyPropertyType, &type, &format, &nitems, &after, &data) != Success) return;
    if (after || format != 8 || type != a->paste_requested_target) a->paste_failed = 1;
    if (!a->paste_failed && nitems) paste_append(a, data, (size_t)nitems);
    if (data) XFree(data);
    if (nitems == 0) paste_commit(a);
}

static int hexval(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int uri_to_path(const char *uri, char *out, size_t cap)
{
    const char *p;
    size_t j = 0;
    int h1, h2, encoded = 0;
    if (!uri || !*uri || !out || cap < 2) return -1;
    p = uri;
    if (!strncmp(p, "file://", 7)) {
        p += 7; encoded = 1;
        if (*p && *p != '/') {
            if (!strncmp(p, "localhost/", 10)) p += 9;
            else return -1; /* remote host: do not silently fetch/network-mount */
        }
    } else if (!strncmp(p, "file:", 5)) { p += 5; encoded = 1; }
    else if (*p != '/') return -1;
    if (*p != '/' || p[1] == '/') return -1;
    while (*p) {
        unsigned char ch;
        if (j + 1 >= cap) return -1; /* Never attach a truncated path. */
        if (encoded && *p == '%') {
            if (!p[1] || !p[2] || (h1 = hexval((unsigned char)p[1])) < 0 ||
                (h2 = hexval((unsigned char)p[2])) < 0) return -1;
            ch = (unsigned char)((h1 << 4) | h2);
            if (!ch) return -1;
            p += 3;
        } else ch = (unsigned char)*p++;
        out[j++] = (char)ch;
    }
    out[j] = 0;
    return j ? 0 : -1;
}

static int attach_dropped_uri_list(App *a, const unsigned char *data, size_t len)
{
    if(a && a->worker_busy){
        snprintf(a->status,sizeof(a->status),"Attachments are locked while the agent is working");
        a->painted_valid = 0; a->dirty = 1;
        return 0;
    }
    char *copy, *line, *next, path[VS_MAX_PATH];
    int added = 0, skipped = 0;
    struct stat st;
    if (!a) return 0;
    a->painted_valid = 0; a->dirty = 1;
    if (!data || !len || len > GUI_PASTE_BINARY_MAX || memchr(data, 0, len)) {
        snprintf(a->status, sizeof(a->status), "Invalid or oversized file list");
        return 0;
    }
    copy = (char *)malloc(len + 1);
    if (!copy) return 0;
    memcpy(copy, data, len); copy[len] = 0;
    line = copy;
    /* Empty URI-list lines are ignorable, not an end-of-list marker. */
    while (line) {
        char *end;
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        end = line + strlen(line);
        while (end > line && (end[-1] == '\r' || end[-1] == '\n')) *--end = 0;
        if (*line && *line != '#') {
            if (uri_to_path(line, path, sizeof(path)) == 0 && stat(path, &st) == 0 &&
                S_ISREG(st.st_mode) && vs_attach(&a->ctx, path) == 0) added++;
            else skipped++;
        }
        line = next;
    }
    free(copy);
    if (added) snprintf(a->status, sizeof(a->status), "Attached %d file%s%s", added, added == 1 ? "" : "s", skipped ? " (some items skipped)" : "");
    else strcpy(a->status, "No readable regular files were found in the file list");
    return added;
}

static void xdnd_send_status(App *a)
{
    XEvent e;
    if (!a->xdnd_source) return;
    memset(&e, 0, sizeof(e));
    e.xclient.type = ClientMessage;
    e.xclient.display = a->dpy;
    e.xclient.window = a->xdnd_source;
    e.xclient.message_type = a->xdnd_status_atom;
    e.xclient.format = 32;
    e.xclient.data.l[0] = (long)a->win;
    e.xclient.data.l[1] = a->xdnd_accept ? 1L : 0L;
    e.xclient.data.l[2] = 0;
    e.xclient.data.l[3] = 0;
    e.xclient.data.l[4] = a->xdnd_accept ? (long)a->xdnd_action_copy_atom : (long)None;
    XSendEvent(a->dpy, a->xdnd_source, False, NoEventMask, &e);
    XFlush(a->dpy);
}

static void xdnd_send_finished(App *a, int success)
{
    XEvent e;
    if (!a->xdnd_source) return;
    memset(&e, 0, sizeof(e));
    e.xclient.type = ClientMessage;
    e.xclient.display = a->dpy;
    e.xclient.window = a->xdnd_source;
    e.xclient.message_type = a->xdnd_finished_atom;
    e.xclient.format = 32;
    e.xclient.data.l[0] = (long)a->win;
    e.xclient.data.l[1] = success ? 1L : 0L;
    e.xclient.data.l[2] = success ? (long)a->xdnd_action_copy_atom : (long)None;
    XSendEvent(a->dpy, a->xdnd_source, False, NoEventMask, &e);
    XFlush(a->dpy);
    a->xdnd_pending = 0;
    a->xdnd_hover = 0;
}

static int xdnd_choose_type(App *a, XClientMessageEvent *ce)
{
    Atom offered[3];
    Atom *list = NULL, actual;
    int format, i, n = 0;
    unsigned long count = 0, after = 0;
    unsigned char *prop = NULL;
    if (ce->data.l[1] & 1L) {
        if (XGetWindowProperty(a->dpy, (Window)ce->data.l[0], a->xdnd_type_list_atom, 0, 1024, False,
                               XA_ATOM, &actual, &format, &count, &after, &prop) == Success && prop && format == 32) {
            list = (Atom *)prop;
            n = (int)count;
        }
    } else {
        offered[0] = (Atom)ce->data.l[2]; offered[1] = (Atom)ce->data.l[3]; offered[2] = (Atom)ce->data.l[4];
        list = offered; n = 3;
    }
    a->xdnd_type = None;
    for (i = 0; i < n; i++) if (list[i] == a->uri_list_atom) { a->xdnd_type = a->uri_list_atom; break; }
    if (prop) XFree(prop);
    return a->xdnd_type != None;
}

static void handle_xdnd_client(App *a, XClientMessageEvent *ce)
{
    /* Drag feedback changes outside keyboard/clipboard events. */
    a->painted_valid = 0;
    a->dirty = 1;
    if (ce->message_type == a->xdnd_enter_atom) {
        a->xdnd_source = (Window)ce->data.l[0];
        a->xdnd_version = (int)((unsigned long)ce->data.l[1] >> 24);
        a->xdnd_accept = xdnd_choose_type(a, ce);
        a->xdnd_hover = a->xdnd_accept;
    } else if (ce->message_type == a->xdnd_position_atom) {
        if ((Window)ce->data.l[0] != a->xdnd_source) return;
        xdnd_send_status(a);
    } else if (ce->message_type == a->xdnd_leave_atom) {
        a->xdnd_hover = 0;
        a->xdnd_accept = 0;
        a->xdnd_source = (Window)0;
    } else if (ce->message_type == a->xdnd_drop_atom) {
        Time t;
        if ((Window)ce->data.l[0] != a->xdnd_source || !a->xdnd_accept || a->xdnd_type == None) {
            xdnd_send_finished(a, 0);
            return;
        }
        t = a->xdnd_version >= 1 ? (Time)ce->data.l[2] : CurrentTime;
        a->xdnd_pending = 1;
        XConvertSelection(a->dpy, a->xdnd_selection_atom, a->xdnd_type, a->xdnd_property_atom, a->win, t);
        XFlush(a->dpy);
    }
}

static void handle_xdnd_selection(App *a, XSelectionEvent *se)
{
    Atom type;
    int format, added = 0;
    unsigned long nitems, after;
    unsigned char *data = NULL;
    if (!a->xdnd_pending || se->selection != a->xdnd_selection_atom) return;
    if (se->property != None && XGetWindowProperty(a->dpy, a->win, se->property, 0, (long)(GUI_PASTE_BINARY_MAX / 4 + 1), True,
                                                    AnyPropertyType, &type, &format, &nitems, &after, &data) == Success) {
        if (data && !after && nitems <= GUI_PASTE_BINARY_MAX && format == 8 && type == a->uri_list_atom)
            added = attach_dropped_uri_list(a, data, (size_t)nitems);
    }
    if (data) XFree(data);
    xdnd_send_finished(a, added > 0);
    /* Selection delivery completes asynchronously after the drop event. */
    a->painted_valid = 0;
    a->dirty = 1;
}

static void new_chat(App *a)
{
    VSExecutionMode mode;
    if(a->worker_busy){snprintf(a->status,sizeof(a->status),"Wait for the current agent operation to finish before starting a new chat");return;}
    mode=a->ctx.workflow.mode;
    free_messages(a);
    vs_history_clear(&a->ctx);
    vs_clear_attachments(&a->ctx);
    vs_workflow_init(&a->ctx.workflow);a->ctx.workflow.mode=mode;vs_workflow_clear_pending_task(&a->ctx);
    a->ctx.pending_question=0;a->ctx.pending_question_revision=0;a->ctx.question[0]=0;a->ctx.question_option_count=0;memset(a->ctx.question_options,0,sizeof(a->ctx.question_options));
    a->pending_plan_choice=0;a->pending_question_choice=0;a->question_selected=0;a->question_revision=0;slash_reset(a);
    a->input[0] = 0;
    a->input_len = 0;
    a->input_cursor = 0;
    selection_clear(a);
    a->scroll_y = 0;
    strcpy(a->status, "New chat");
}

static void request_stop(App *a)
{
    if(!a||!a->worker_busy)return;
    if(vs_cancel_requested(&a->ctx)){strcpy(a->status,"Stop already requested; waiting for the current operation to abort");return;}
    vs_cancel_request(&a->ctx);
    strcpy(a->status,"Stopping agent... current HTTP/MCP/command operation is being cancelled");
    a->auto_scroll=1;
}

static int start_question_answer(App *a, int index)
{
    char *prompt,*shown;int flags,trace_index,count;char saved_options[VS_NEED_USER_MAX_OPTIONS][VS_NEED_USER_OPTION_MAX];
    if(!a||a->worker_busy||!a->ctx.pending_question||a->question_revision!=a->ctx.pending_question_revision||index<0||index>=a->ctx.question_option_count)return -1;
    count=a->ctx.question_option_count;memcpy(saved_options,a->ctx.question_options,sizeof(saved_options));
    shown=ui_dup(a->ctx.question_options[index]);if(!shown)return -1;prompt=ui_dup(shown);if(!prompt){free(shown);return -1;}
    add_message(a,UI_ROLE_USER,shown);free(shown);a->ctx.pending_question=0;a->ctx.question_option_count=0;a->pending_question_choice=0;
    vs_cancel_clear(&a->ctx);trace_index=begin_trace_message(a);a->live_trace_message=trace_index;a->worker_user=prompt;a->worker_reply=NULL;a->live_response_message=-1;a->worker_busy=1;a->busy_since=(long)time(NULL);strcpy(a->busy_label,"Thinking");vs_set_trace_callback(&a->ctx,gui_live_trace,a);vs_set_stream_callback(&a->ctx,gui_live_stream,a);strcpy(a->status,"Working...");a->auto_scroll=1;redraw(a);XFlush(a->dpy);
    if(vs_thread_create_large_stack(&a->worker_thread,agent_worker_main,a)!=0){a->worker_busy=0;a->worker_user=NULL;free(prompt);vs_set_trace_callback(&a->ctx,NULL,NULL);vs_set_stream_callback(&a->ctx,NULL,NULL);a->ctx.pending_question=1;a->ctx.question_option_count=count;memcpy(a->ctx.question_options,saved_options,sizeof(saved_options));a->pending_question_choice=1;strcpy(a->status,"Could not start answer worker");return -1;}
    a->worker_started=1;flags=fcntl(a->worker_pipe[0],F_GETFL,0);if(flags>=0)(void)fcntl(a->worker_pipe[0],F_SETFL,flags|O_NONBLOCK);return 0;
}

static int start_continuation_worker(App *a, const char *task)
{
    int flags,trace_index;char *prompt;
    if(!a||!task||!*task||a->worker_busy||a->worker_pipe[0]<0||a->worker_pipe[1]<0)return -1;
    prompt=ui_dup(task);if(!prompt)return -1;
    vs_cancel_clear(&a->ctx);trace_index=begin_trace_message(a);a->live_trace_message=trace_index;
    a->worker_user=prompt;a->worker_reply=NULL;a->live_response_message=-1;a->worker_busy=1;a->busy_since=(long)time(NULL);strcpy(a->busy_label,"Continuing");vs_set_trace_callback(&a->ctx,gui_live_trace,a);vs_set_stream_callback(&a->ctx,gui_live_stream,a);strcpy(a->status,"Continuing...");a->auto_scroll=1;redraw(a);XFlush(a->dpy);
    if(vs_thread_create_large_stack(&a->worker_thread,agent_worker_main,a)!=0){a->worker_busy=0;a->worker_user=NULL;free(prompt);vs_set_trace_callback(&a->ctx,NULL,NULL);vs_set_stream_callback(&a->ctx,NULL,NULL);strcpy(a->status,"Could not start continuation worker");return -1;}
    a->worker_started=1;flags=fcntl(a->worker_pipe[0],F_GETFL,0);if(flags>=0)(void)fcntl(a->worker_pipe[0],F_SETFL,flags|O_NONBLOCK);return 0;
}

static void accept_plan_and_resume(App *a)
{
    char task[VS_ACTIVE_TASK_MAX];
    if(!a||a->worker_busy)return;
    if(vs_workflow_accept(&a->ctx.workflow)!=0){snprintf(a->status,sizeof(a->status),"No proposed plan is awaiting acceptance");return;}
    a->pending_plan_choice=0;
    if(vs_workflow_take_pending_task(&a->ctx,task,sizeof(task))!=0){snprintf(a->status,sizeof(a->status),"Plan accepted; no continuation is available");return;}
    a->ctx.suppress_history_once=1;
    if(start_continuation_worker(a,task)!=0){a->ctx.suppress_history_once=0;vs_workflow_clear_pending_task(&a->ctx);}
}

static void send_message(App *a)
{
    char *usercopy,*worker_prompt=NULL;int trace_index,flags;char info[1024];
    if(a->worker_busy){
        if(a->input_len>0&&a->input[0]!='/'){
            int qrc=vs_agent_enqueue_user_input(&a->ctx,a->input);
            if(qrc==0){
                add_message(a,UI_ROLE_USER,a->input);
                a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);slash_reset(a);
                snprintf(a->status,sizeof(a->status),"Queued - sent to the model right after the current action (%d pending)",vs_agent_steering_count(&a->ctx));
            }else if(qrc==-2){
                snprintf(a->status,sizeof(a->status),"Steering queue full (max %d pending); wait for the current action to finish",VS_MAX_STEERING_QUEUE);
            }else snprintf(a->status,sizeof(a->status),"Could not queue message right now");
        }else if(a->input[0]=='/'){
            snprintf(a->status,sizeof(a->status),"Slash commands are paused while the agent works; type a plain message + Enter to steer after this action");
        }else{
            snprintf(a->status,sizeof(a->status),"Agent is working - type a message + Enter to steer after the current action (Esc or Stop button cancels)");
        }
        return;
    }
    if(!a->input_len)return;
    if(vs_workflow_matches_plan_consent(&a->ctx,a->input)){
        a->input[0]=0;a->input_len=a->input_cursor=0;
        selection_clear(a);slash_reset(a);
        accept_plan_and_resume(a);
        return;
    }

    /* Workflow commands use the shared host-side state machine, never model prose. */
    if(!strcmp(a->input,"/mode auto")||!strcmp(a->input,"/mode plan")||!strcmp(a->input,"/mode manual")||!strcmp(a->input,"/mode status")){if(!strcmp(a->input,"/mode status")){snprintf(info,sizeof(info),"Execution mode: %s.",vs_workflow_mode_name(a->ctx.workflow.mode));add_message(a,UI_ROLE_ASSISTANT,info);}else{if(a->worker_busy){snprintf(a->status,sizeof(a->status),"Workflow mode cannot change during execution");return;}a->ctx.workflow.mode=!strcmp(a->input,"/mode manual")?VS_MODE_MANUAL:(!strcmp(a->input,"/mode plan")?VS_MODE_PLAN:VS_MODE_AUTO);a->ctx.workflow.action_approved=0;a->ctx.workflow.pending_request[0]=0;snprintf(info,sizeof(info),"Execution mode: %s; phase remains unchanged.",vs_workflow_mode_name(a->ctx.workflow.mode));add_message(a,UI_ROLE_ASSISTANT,info);}a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);slash_reset(a);return;}
    if(!strcmp(a->input,"/plan")){int i;char plan[4096];size_t used=0;if(!a->ctx.workflow.task_count)snprintf(plan,sizeof(plan),"No plan is currently proposed; execution is not authorized.");else{used=(size_t)snprintf(plan,sizeof(plan),"%s — revision %lu [%s]\n",a->ctx.workflow.title,a->ctx.workflow.revision,a->ctx.workflow.phase==VS_WORKFLOW_AWAITING_ACCEPT?"awaiting acceptance":(a->ctx.workflow.phase==VS_WORKFLOW_AWAITING_ACTION?"awaiting action approval":(vs_workflow_authorized(&a->ctx.workflow)?"accepted":"not accepted")));for(i=0;i<a->ctx.workflow.task_count&&used<sizeof(plan)-128;i++){VSTaskRecord *t=&a->ctx.workflow.tasks[i];used+=(size_t)snprintf(plan+used,sizeof(plan)-used,"%s- %s [%s]%s\n",t->parent_id?"  ":"",t->title,t->status==VS_TASK_COMPLETED?"done":(t->status==VS_TASK_RUNNING?"running":(t->status==VS_TASK_FAILED?"failed":(t->status==VS_TASK_BLOCKED?"blocked":"planned"))),t->dependency_count?" (dependencies listed in TUI /plan view)":"");}snprintf(plan+strlen(plan),sizeof(plan)-strlen(plan),"Execution is serial; sibling tasks do not run in parallel.");}add_message(a,UI_ROLE_ASSISTANT,plan);a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);return;}
    if(!strcmp(a->input,"/plan accept")||!strcmp(a->input,"/plan reject")||!strcmp(a->input,"/plan revise")||!strcmp(a->input,"/plan approve-action")){int rc=-1;if(a->worker_busy){snprintf(a->status,sizeof(a->status),"Workflow state cannot change while the agent is running");return;}if(!strcmp(a->input,"/plan accept")){accept_plan_and_resume(a);rc=0;}else if(!strcmp(a->input,"/plan approve-action"))rc=vs_workflow_approve_action(&a->ctx.workflow);else{vs_workflow_reject(&a->ctx.workflow);vs_workflow_clear_pending_task(&a->ctx);a->pending_plan_choice=0;rc=0;}if(rc<0)snprintf(info,sizeof(info),"No matching plan/action is awaiting this operation.");else if(!strcmp(a->input,"/plan approve-action"))snprintf(info,sizeof(info),"Next manual action approved; continuing when you send the next task.");else if(!strcmp(a->input,"/plan accept"))snprintf(info,sizeof(info),"Plan accepted; continuing...");else snprintf(info,sizeof(info),"Plan approval cleared; request or propose a revised plan.");if(rc>=0)add_message(a,UI_ROLE_ASSISTANT,info);a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);return;}
    /* Lightweight slash commands stay local to the GUI. They should feel like
       UI actions, not consume an LLM round just to open a panel or show stats. */
    if(!strcmp(a->input,"/graph files")){open_graph(a,VS_GRAPH_FILES);a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);return;}
    if(!strcmp(a->input,"/graph fields")){open_graph(a,VS_GRAPH_FIELDS);a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);return;}
    if(!strcmp(a->input,"/clear")){new_chat(a);return;}
    if(!strcmp(a->input,"/usage")){
        snprintf(info,sizeof(info),"Conversation usage: %lu input + %lu output = %lu tokens across %lu provider response%s; %lu cached read + %lu cached written (shared across OpenAI/Anthropic accounting). Last provider response: %ld input, %ld output, %ld total.",a->ctx.conversation_input_tokens,a->ctx.conversation_output_tokens,a->ctx.conversation_total_tokens,a->ctx.conversation_usage_responses,a->ctx.conversation_usage_responses==1?"":"s",a->ctx.conversation_cached_tokens,a->ctx.conversation_cache_write_tokens,a->ctx.provider_input_tokens,a->ctx.provider_output_tokens,a->ctx.provider_total_tokens);
        add_message(a,UI_ROLE_ASSISTANT,info);a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);return;
    }
    if(!strcmp(a->input,"/trace")){
        trace_summary(&a->ctx,info,sizeof(info));add_message(a,UI_ROLE_ASSISTANT,info);a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);return;
    }
    if(!strcmp(a->input,"/help")){
        add_message(a,UI_ROLE_ASSISTANT,"Quick commands: /web QUERY searches online; /graph files opens the dependency graph; /graph fields opens the C/C++ struct-field graph; /usage shows token use; /cost shows detailed cost tracking; /trace summarizes recent activity; /clear starts a clean chat; /resume restores this project's saved conversation; /conversations lists saved conversations; /plans shows plan history; /custom-commands list lists custom .md commands from ~/.vibesolaris/commands (type /name to run one); /rewind [N]|mark LABEL|to LABEL|list manages rewind points; /checkpoint create|rollback|list snapshots and restores the working tree; /loop start|stop|pause|resume|status manages periodic task execution; /permission list|allow TOOL|deny TOOL sets tool permission rules that the agent enforces; /auto-mode on|off|status|rules toggles the risk classifier that blocks dangerous commands; /mcp list|refresh|tools|add-stdio|add-http|remove manages MCP servers. Press Tab while typing / to complete. Ctrl+G opens the file graph and Ctrl+Shift+G opens the field graph.");
        a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);return;
    }
    /* Enhanced cost command */
    if(!strcmp(a->input,"/cost")){
        char *report = vs_generate_cost_report(&a->ctx);
        if (report) {
            add_message(a,UI_ROLE_ASSISTANT,report);
            free(report);
        } else {
            snprintf(info,sizeof(info),"Cost tracking: Input=%lu Output=%lu Total=%lu Cost=$%.4f",
                a->ctx.total_input_tokens, a->ctx.total_output_tokens,
                a->ctx.total_input_tokens + a->ctx.total_output_tokens,
                a->ctx.total_cost_usd);
            add_message(a,UI_ROLE_ASSISTANT,info);
        }
        a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);return;
    }
    /* Security review command */
    if(!strncmp(a->input,"/security-review",16)){
        char *arg = a->input[16] ? a->input + 17 : ".";
        char *scope = "recursive";
        char *space = strchr(arg, ' ');
        if (space) {
            *space = 0;
            scope = space + 1;
        }
        char *report = vs_security_review(arg, scope);
        if (report) {
            add_message(a,UI_ROLE_ASSISTANT,report);
            free(report);
        }
        a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);return;
    }
    /* Budget commands */
    if(!strncmp(a->input,"/budget ",8)){
        char *arg = a->input + 8;
        if(!strncmp(arg,"set ",4)){
            float limit = atof(arg + 4);
            if(vs_cost_set_budget(&a->ctx, 0.0f, limit) == 0){
                snprintf(info,sizeof(info),"Budget set: session limit $%.2f", limit);
                add_message(a,UI_ROLE_ASSISTANT,info);
            } else {
                add_message(a,UI_ROLE_ASSISTANT,"Failed to set budget");
            }
        } else if(!strcmp(arg,"status")){
            char *status = vs_cost_budget_status(&a->ctx);
            if(status){
                add_message(a,UI_ROLE_ASSISTANT,status);
                free(status);
            }
        } else {
            add_message(a,UI_ROLE_ASSISTANT,"Usage: /budget set LIMIT | /budget status");
        }
        a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);return;
    }
    /* Schedule commands */
    if(!strncmp(a->input,"/schedule ",10)){
        char *arg = a->input + 10;
        if(!strcmp(arg,"list")){
            char *list = vs_schedule_list();
            if(list){
                add_message(a,UI_ROLE_ASSISTANT,list);
                free(list);
            }
        } else if(!strcmp(arg,"status")){
            char *status = vs_schedule_status();
            if(status){
                add_message(a,UI_ROLE_ASSISTANT,status);
                free(status);
            }
        } else if(!strncmp(arg,"remove ",7)){
            int id = atoi(arg + 7);
            if(vs_schedule_remove(id) == 0){
                vs_schedule_save();
                add_message(a,UI_ROLE_ASSISTANT,"Scheduled task removed");
            } else {
                add_message(a,UI_ROLE_ASSISTANT,"Task not found");
            }
        } else {
            add_message(a,UI_ROLE_ASSISTANT,"Usage: /schedule list|status|remove ID");
        }
        a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);return;
    }
    /* Workflow commands */
    if(!strncmp(a->input,"/workflow ",10)){
        char *arg = a->input + 10;
        if(!strncmp(arg,"run ",4)){
            char *path = arg + 4;
            char *report = vs_workflow_run(&a->ctx, path);
            if (report) {
                add_message(a,UI_ROLE_ASSISTANT,report);
                free(report);
            }
        } else if(!strncmp(arg,"validate ",9)){
            char *path = arg + 9;
            char *report = vs_workflow_validate(path);
            if (report) {
                add_message(a,UI_ROLE_ASSISTANT,report);
                free(report);
            }
        } else {
            add_message(a,UI_ROLE_ASSISTANT,"Usage: /workflow run FILE | /workflow validate FILE");
        }
        a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);return;
    }
    /* Loop commands */
    if(!strncmp(a->input,"/loop ",6)){
        char *arg=a->input+6;
        if(!strncmp(arg,"start ",6)){
            char *prompt_start = strchr(arg + 6, '"');
            if (!prompt_start) {
                add_message(a,UI_ROLE_ASSISTANT,"Usage: /loop start \"prompt\" interval_seconds [max_iterations]");
            } else {
                prompt_start++;
                char *prompt_end = strchr(prompt_start, '"');
                if (!prompt_end) {
                    add_message(a,UI_ROLE_ASSISTANT,"Usage: /loop start \"prompt\" interval_seconds [max_iterations]");
                } else {
                    *prompt_end = 0;
                    char *interval_str = prompt_end + 1;
                    while (*interval_str == ' ') interval_str++;
                    int interval = atoi(interval_str);
                    int max_iter = 0;
                    char *max_str = strchr(interval_str, ' ');
                    if (max_str) max_iter = atoi(max_str + 1);
                    if (vs_loop_start(&a->ctx, prompt_start, interval, max_iter) == 0) {
                        snprintf(info,sizeof(info),"Loop started: %s every %d seconds", prompt_start, interval);
                        add_message(a,UI_ROLE_ASSISTANT,info);
                    } else {
                        add_message(a,UI_ROLE_ASSISTANT,"Failed to start loop");
                    }
                }
            }
        } else if(!strcmp(arg,"stop")){
            if(vs_loop_stop(&a->ctx)==0){
                add_message(a,UI_ROLE_ASSISTANT,"Loop stopped");
            } else {
                add_message(a,UI_ROLE_ASSISTANT,"No loop is running");
            }
        } else if(!strcmp(arg,"pause")){
            if(vs_loop_pause(&a->ctx)==0){
                add_message(a,UI_ROLE_ASSISTANT,"Loop paused");
            } else {
                add_message(a,UI_ROLE_ASSISTANT,"No running loop to pause");
            }
        } else if(!strcmp(arg,"resume")){
            if(vs_loop_resume(&a->ctx)==0){
                add_message(a,UI_ROLE_ASSISTANT,"Loop resumed");
            } else {
                add_message(a,UI_ROLE_ASSISTANT,"No paused loop to resume");
            }
        } else if(!strcmp(arg,"status")){
            char *status = vs_loop_status(&a->ctx);
            if (status) {
                add_message(a,UI_ROLE_ASSISTANT,status);
                free(status);
            }
        } else {
            add_message(a,UI_ROLE_ASSISTANT,"Usage: /loop start \"prompt\" interval|stop|pause|resume|status");
        }
        a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);return;
    }
    /* Conversation persistence, same semantics as the TUI /resume family. */
    if(!strcmp(a->input,"/conversations")){char *l=vs_conversation_list(64);add_message(a,UI_ROLE_ASSISTANT,l?l:"(no saved conversations)");free(l);a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);return;}
    if(!strncmp(a->input,"/resume ",8)){const char *rid=a->input+8;if(vs_conversation_load(&a->ctx,rid)==0){char note[2048];snprintf(info,sizeof(info),"Resumed conversation %s (%d message(s)).",rid,a->ctx.history_count);add_message(a,UI_ROLE_ASSISTANT,info);if(vs_project_plan_context_note(&a->ctx,note,sizeof(note))==0){vs_history_add(&a->ctx,"system",note);add_message(a,UI_ROLE_ASSISTANT,note);}}else{snprintf(info,sizeof(info),"No saved conversation named \"%s\" (see /conversations).",rid);add_message(a,UI_ROLE_ASSISTANT,info);}a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);return;}
    if(!strcmp(a->input,"/resume")){char cid[96];vs_conversation_id_for_cwd(a->ctx.cwd,cid,sizeof(cid));if(vs_conversation_load(&a->ctx,cid)==0){char note[2048];snprintf(info,sizeof(info),"Resumed this project's conversation (%d message(s)).",a->ctx.history_count);add_message(a,UI_ROLE_ASSISTANT,info);if(vs_project_plan_context_note(&a->ctx,note,sizeof(note))==0){vs_history_add(&a->ctx,"system",note);add_message(a,UI_ROLE_ASSISTANT,note);}}else{snprintf(info,sizeof(info),"No saved conversation for this project yet (%s); it is saved automatically as you work.",cid);add_message(a,UI_ROLE_ASSISTANT,info);}a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);return;}
    if(!strcmp(a->input,"/plans")){char *l=vs_project_plans_list(&a->ctx);add_message(a,UI_ROLE_ASSISTANT,l?l:"No plan history.");free(l);a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);return;}
    /* Rewind, checkpoints, permissions, MCP, and Auto Mode management — the
       same local commands the TUI has had; mutating forms refuse to run
       while the agent worker is busy, like /mode does. */
    if(!strncmp(a->input,"/rewind",7)&&(a->input[7]==0||a->input[7]==' ')){
        const char *arg=a->input[7]?a->input+8:"";
        if(a->worker_busy&&(arg[0]==0||strcmp(arg,"list"))){snprintf(a->status,sizeof(a->status),"Rewind cannot change history while the agent is running");return;}
        if(!strcmp(arg,"list")){char *r=vs_rewind_list(&a->ctx.rewind,20);add_message(a,UI_ROLE_ASSISTANT,r?r:"No rewind state.");free(r);}
        else if(!strncmp(arg,"mark ",5)){int idx=vs_rewind_mark(&a->ctx.rewind,arg+5);a->ctx.rewind.last_history_count=a->ctx.history_count;if(idx>=0)snprintf(info,sizeof(info),"Rewind marker '%s' set at position %d.",arg+5,idx);else snprintf(info,sizeof(info),"Could not set rewind marker '%s' (limit reached).",arg+5);add_message(a,UI_ROLE_ASSISTANT,info);}
        else if(!strncmp(arg,"to ",3)){int removed=vs_rewind_to_marker(&a->ctx.rewind,&a->ctx,arg+3);if(removed>0)snprintf(info,sizeof(info),"Rewound to marker '%s' (%d message(s) removed).",arg+3,removed);else snprintf(info,sizeof(info),"No rewind marker named '%s'.",arg+3);add_message(a,UI_ROLE_ASSISTANT,info);}
        else{long n=1;char *end=0;if(arg[0]){n=strtol(arg,&end,10);if(end==arg||*end||n<1){snprintf(info,sizeof(info),"Usage: /rewind [N] | /rewind mark LABEL | /rewind to LABEL | /rewind list");add_message(a,UI_ROLE_ASSISTANT,info);a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);return;}}if(n>1000)n=1000;{int removed=vs_rewind_undo(&a->ctx.rewind,&a->ctx,(int)n);if(removed>0)snprintf(info,sizeof(info),"Rewound %d message(s).",removed);else snprintf(info,sizeof(info),"Nothing to rewind.");add_message(a,UI_ROLE_ASSISTANT,info);}}
        a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);slash_reset(a);return;
    }
    if(!strncmp(a->input,"/checkpoint",11)&&(a->input[11]==0||a->input[11]==' ')){
        const char *arg=a->input[11]?a->input+12:"";
        if(!strcmp(arg,"list")||arg[0]==0){char *r=vs_checkpoint_list(&a->ctx.checkpoints,16);add_message(a,UI_ROLE_ASSISTANT,r?r:"No checkpoints.");free(r);}
        else if(!strcmp(arg,"create")){if(a->worker_busy){snprintf(a->status,sizeof(a->status),"Checkpoint cannot be created while the agent is running");return;}int rc=vs_checkpoint_create(&a->ctx.checkpoints,"manual checkpoint");if(rc>=0)snprintf(info,sizeof(info),"Checkpoint created: %s",a->ctx.checkpoints.entries[rc].id);else snprintf(info,sizeof(info),"No changes to checkpoint (working tree clean).");add_message(a,UI_ROLE_ASSISTANT,info);}
        else if(!strcmp(arg,"rollback")){if(a->worker_busy){snprintf(a->status,sizeof(a->status),"Checkpoint rollback cannot run while the agent is running");return;}int rc=vs_checkpoint_rollback(&a->ctx.checkpoints,NULL);if(rc==0)snprintf(info,sizeof(info),"Rolled back to previous checkpoint.");else snprintf(info,sizeof(info),"No checkpoint to rollback.");add_message(a,UI_ROLE_ASSISTANT,info);}
        else{snprintf(info,sizeof(info),"Usage: /checkpoint create|rollback|list");add_message(a,UI_ROLE_ASSISTANT,info);}
        a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);slash_reset(a);return;
    }
    if(!strncmp(a->input,"/permission ",12)){
        char *arg=a->input+12;
        if(!strcmp(arg,"list")||!arg[0]){char *r=vs_permission_list(&a->ctx.permissions,64);add_message(a,UI_ROLE_ASSISTANT,r?r:"No permission rules configured.");free(r);}
        else if(!strncmp(arg,"allow ",6)){if(a->worker_busy){snprintf(a->status,sizeof(a->status),"Permission rules cannot change while the agent is running");return;}if(vs_permission_add_rule(&a->ctx.permissions,arg+6,1)==0){vs_permission_persist_default(&a->ctx.permissions);snprintf(info,sizeof(info),"Permission allowed: %s",arg+6);add_message(a,UI_ROLE_ASSISTANT,info);}else{snprintf(info,sizeof(info),"Permission rule limit reached.");add_message(a,UI_ROLE_ASSISTANT,info);}}
        else if(!strncmp(arg,"deny ",5)){if(a->worker_busy){snprintf(a->status,sizeof(a->status),"Permission rules cannot change while the agent is running");return;}if(vs_permission_add_rule(&a->ctx.permissions,arg+5,0)==0){vs_permission_persist_default(&a->ctx.permissions);snprintf(info,sizeof(info),"Permission denied: %s",arg+5);add_message(a,UI_ROLE_ASSISTANT,info);}else{snprintf(info,sizeof(info),"Permission rule limit reached.");add_message(a,UI_ROLE_ASSISTANT,info);}}
        else{snprintf(info,sizeof(info),"Usage: /permission list|allow TOOL|deny TOOL");add_message(a,UI_ROLE_ASSISTANT,info);}
        a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);return;
    }
    if(!strncmp(a->input,"/auto-mode",10)&&(a->input[10]==0||a->input[10]==' ')){
        const char *arg=a->input[10]?a->input+11:"";
        if(!strcmp(arg,"on")){a->ctx.auto_mode.enabled=1;vs_auto_mode_persist(&a->ctx.auto_mode);snprintf(info,sizeof(info),"Auto Mode enabled: blocked tools are refused and risky tools are logged before execution.");add_message(a,UI_ROLE_ASSISTANT,info);}
        else if(!strcmp(arg,"off")){a->ctx.auto_mode.enabled=0;vs_auto_mode_persist(&a->ctx.auto_mode);snprintf(info,sizeof(info),"Auto Mode disabled.");add_message(a,UI_ROLE_ASSISTANT,info);}
        else if(!strcmp(arg,"rules")){char *r=vs_auto_mode_list_rules(&a->ctx.auto_mode,32);add_message(a,UI_ROLE_ASSISTANT,r?r:"Auto Mode rules unavailable.");free(r);}
        else{snprintf(info,sizeof(info),"Auto Mode is %s (%d rule(s)). Usage: /auto-mode on|off|status|rules",a->ctx.auto_mode.enabled?"enabled":"disabled",a->ctx.auto_mode.rule_count);add_message(a,UI_ROLE_ASSISTANT,info);}
        a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);return;
    }
    if(!strncmp(a->input,"/mcp ",5)){
        char *arg=a->input+5;
        if(!strcmp(arg,"list")){int i;char buf[4096];size_t used=0;buf[0]=0;if(!a->ctx.mcp_server_count)snprintf(buf,sizeof(buf),"No MCP servers configured.");for(i=0;i<a->ctx.mcp_server_count&&used<sizeof(buf)-160;i++){used+=(size_t)snprintf(buf+used,sizeof(buf)-used,"%d: %s [%s] %s%s\n",i,a->ctx.mcp_servers[i].name,a->ctx.mcp_servers[i].transport==VS_MCP_HTTP?"http":"stdio",a->ctx.mcp_servers[i].target,a->ctx.mcp_servers[i].enabled?"":" (disabled)");}add_message(a,UI_ROLE_ASSISTANT,buf);}
        else if(!strcmp(arg,"tools")){int i;char *buf=(char*)malloc(8192);size_t used=0;if(!buf)return;if(!a->ctx.mcp_tool_count)(void)vs_mcp_refresh_all(&a->ctx,0);if(!a->ctx.mcp_tool_count)snprintf(buf,8192,"No MCP tools discovered.");else buf[0]=0;for(i=0;i<a->ctx.mcp_tool_count&&used<8000;i++){used+=(size_t)snprintf(buf+used,8192-used,"%s.%s - %s\n",a->ctx.mcp_tools[i].server,a->ctx.mcp_tools[i].name,a->ctx.mcp_tools[i].description);}add_message(a,UI_ROLE_ASSISTANT,buf);free(buf);}
        else if(!strcmp(arg,"refresh")){integration_refresh(a);}
        else if(!strncmp(arg,"add-stdio ",10)||!strncmp(arg,"add-stdin ",10)){char *p=arg+10,*sp;if(a->worker_busy){snprintf(a->status,sizeof(a->status),"MCP servers cannot change while the agent is running");return;}sp=strchr(p,' ');if(!sp){snprintf(info,sizeof(info),"Usage: /mcp add-stdio NAME COMMAND");add_message(a,UI_ROLE_ASSISTANT,info);}else{*sp=0;if(vs_mcp_add_stdio(&a->ctx,p,sp+1)==0){snprintf(info,sizeof(info),"stdio MCP saved: %s",p);add_message(a,UI_ROLE_ASSISTANT,info);}else{snprintf(info,sizeof(info),"MCP add failed.");add_message(a,UI_ROLE_ASSISTANT,info);}}}
        else if(!strncmp(arg,"add-http ",9)){char *p=arg+9,*sp,*url,*tok=0,*sp2;if(a->worker_busy){snprintf(a->status,sizeof(a->status),"MCP servers cannot change while the agent is running");return;}sp=strchr(p,' ');if(!sp){snprintf(info,sizeof(info),"Usage: /mcp add-http NAME URL [TOKEN]");add_message(a,UI_ROLE_ASSISTANT,info);}else{*sp=0;url=sp+1;sp2=strchr(url,' ');if(sp2){*sp2=0;tok=sp2+1;}if(vs_mcp_add_http(&a->ctx,p,url,tok)==0){snprintf(info,sizeof(info),"remote MCP saved: %s",p);add_message(a,UI_ROLE_ASSISTANT,info);}else{snprintf(info,sizeof(info),"MCP add failed.");add_message(a,UI_ROLE_ASSISTANT,info);}}}
        else if(!strncmp(arg,"remove ",7)){if(a->worker_busy){snprintf(a->status,sizeof(a->status),"MCP servers cannot change while the agent is running");return;}if(vs_mcp_remove(&a->ctx,arg+7)==0){snprintf(info,sizeof(info),"MCP server removed: %s",arg+7);add_message(a,UI_ROLE_ASSISTANT,info);}else{snprintf(info,sizeof(info),"MCP server not found: %s",arg+7);add_message(a,UI_ROLE_ASSISTANT,info);}}
        else{snprintf(info,sizeof(info),"Usage: /mcp list|refresh|tools|add-stdio NAME COMMAND|add-http NAME URL [TOKEN]|remove NAME");add_message(a,UI_ROLE_ASSISTANT,info);}
        a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);return;
    }
    if(!strcmp(a->input,"/custom-commands list")){char *r=vs_custom_slash_list(&a->ctx.custom_slash,20);add_message(a,UI_ROLE_ASSISTANT,r?r:"No custom commands loaded.");free(r);a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);return;}
    /* Custom .md commands from ~/.vibesolaris/commands (same rule as the
       TUI): built-ins take precedence, so /web and /subagent are excluded
       here; a matched custom command runs locally with $ARGUMENTS
       substitution. */
    if(a->input[0]=='/'&&strncmp(a->input,"/subagent ",10)&&strncmp(a->input,"/web ",5)){
        char *cr=vs_custom_slash_try_line(&a->ctx.custom_slash,a->input);
        if(cr){add_message(a,UI_ROLE_ASSISTANT,cr);free(cr);a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);return;}
    }

    if(a->worker_pipe[0]<0||a->worker_pipe[1]<0){snprintf(a->status,sizeof(a->status),"Background worker pipe is unavailable");return;}
    usercopy=ui_dup(a->input);if(!usercopy)return;
    if(!strncmp(a->input,"/web ",5)&&a->input[5]){
        size_t z=strlen(a->input+5)+256;worker_prompt=(char*)malloc(z);
        if(!worker_prompt){free(usercopy);return;}
        snprintf(worker_prompt,z,"Search the web for the following request. Use web_search first, web_fetch only on relevant result pages, then give a concise sourced answer. Request: %s",a->input+5);
    }else if(!strncmp(a->input,"/subagent ",10)&&a->input[10]){worker_prompt=vs_subagent_request_prompt(a->input+10);}
    else if(a->input[0]=='/'){
        /* Unknown slash commands are rejected like the TUI instead of being
           forwarded to the model as a prompt (which burned a provider round
           and confused the model).  Only reachable for inputs that matched
           no built-in, no custom .md command, /web, or /subagent above. */
        free(usercopy);
        snprintf(info,sizeof(info),"Unknown command: %s — type /help to see available commands.",a->input);
        add_message(a,UI_ROLE_ASSISTANT,info);
        a->input[0]=0;a->input_len=a->input_cursor=0;selection_clear(a);return;
    }
    else worker_prompt=ui_dup(a->input);
    if(!worker_prompt){free(usercopy);return;}
    vs_cancel_clear(&a->ctx);
    add_message(a,UI_ROLE_USER,usercopy);free(usercopy);trace_index=begin_trace_message(a);a->live_trace_message=trace_index;
    a->worker_user=worker_prompt;a->worker_reply=NULL;a->worker_busy=1;a->busy_since=(long)time(NULL);strcpy(a->busy_label,"Thinking");vs_set_trace_callback(&a->ctx,gui_live_trace,a);vs_set_stream_callback(&a->ctx,gui_live_stream,a);strcpy(a->status,"Working...");
    a->input[0]=0;a->input_len=0;a->input_cursor=0;selection_clear(a);a->auto_scroll=1;redraw(a);XFlush(a->dpy);
    if(vs_thread_create_large_stack(&a->worker_thread,agent_worker_main,a)!=0){a->worker_busy=0;a->worker_user=NULL;free(worker_prompt);vs_cancel_clear(&a->ctx);vs_set_trace_callback(&a->ctx,NULL,NULL);vs_set_stream_callback(&a->ctx,NULL,NULL);strcpy(a->status,"Could not start background agent worker");return;}
    a->worker_started=1;
    /* Non-blocking read side lets the event loop drain all available activity
       packets without ever stalling X11. */
    flags=fcntl(a->worker_pipe[0],F_GETFL,0);if(flags>=0)(void)fcntl(a->worker_pipe[0],F_SETFL,flags|O_NONBLOCK);
}

static void handle_modal_key(App *a, XKeyEvent *ke)
{
    KeySym k; char b[64]; int n; unsigned int st; int extend;
    n = lookup_utf8(a, ke, b, sizeof(b), &k); st=ke->state; extend=(st&ShiftMask)!=0;
    {
        int handled = auth_key(a, k, st);
        if (handled) {
            if (handled == 2) {
                const char *url = auth_console_url(a);
                if (url && vs_open_url(url) != 0)
                    snprintf(a->status, sizeof(a->status), "Could not open browser. Open the provider console manually.");
            }
            return;
        }
    }
    if (k == XK_Escape) {
        selection_clear(a);
        if (a->modal == MODAL_INTEGRATION_EDIT) { integration_cancel_field(a); return; }
        if (a->modal == MODAL_INTEGRATIONS) { integration_clear_draft(); a->modal = MODAL_NONE; return; }
        if (a->modal == MODAL_OAUTH_EDIT) a->modal = MODAL_OAUTH_CONFIG;
        else if (a->modal == MODAL_OAUTH_CONFIG) a->modal = MODAL_ACCOUNT;
        else a->modal = MODAL_NONE;
        return;
    }
    if (a->modal == MODAL_INTEGRATIONS) {
        UIIntegrationDraft *d = &integration_draft;
        /* The overview is not a text editor. Keep all keys out of the
         * generic editor path, including when the worker owns MCP state. */
        if (a->worker_busy) return;
        if (!d->loaded) integration_load(a, a->ctx.mcp_server_count ? 0 : -1);
        if (shortcut_mod(st) && (k == XK_s || k == XK_S)) integration_save(a);
        else if (shortcut_mod(st) && (k == XK_n || k == XK_N)) integration_load(a, -1);
        else if (shortcut_mod(st) && (k == XK_r || k == XK_R)) integration_refresh(a);
        else if (k == XK_Up && d->selected > 0) {
            integration_load(a, d->selected - 1);
            if (d->selected < d->list_offset) d->list_offset = d->selected;
        } else if (k == XK_Down && d->selected + 1 < a->ctx.mcp_server_count) {
            integration_load(a, d->selected + 1);
            d->list_offset = d->selected;
        } else if (k == XK_Left || k == XK_Right) {
            d->transport = k == XK_Right;
            d->field = 0;
            d->remove_pending = 0;
        } else if (k == XK_Tab || k == XK_ISO_Left_Tab) {
            int row = d->field == 0 ? 0 : d->field == 3 ? 2 : 1;
            int count = d->transport ? 3 : 2;
            row = (row + ((extend || k == XK_ISO_Left_Tab) ? count - 1 : 1)) % count;
            d->field = row == 0 ? 0 : row == 1 ? (d->transport ? 2 : 1) : 3;
        } else if (k == XK_Return || k == XK_KP_Enter) {
            size_t capacity;
            d->remove_pending = 0;
            open_modal(a, MODAL_INTEGRATION_EDIT, integration_field_value(&capacity));
        }
        return;
    }
    if (a->modal == MODAL_ACCOUNT) {
        if (a->worker_busy) {
            snprintf(a->status, sizeof(a->status), "Authentication settings are locked while the agent is working");
            return;
        }
        if (k == XK_Return || k == XK_KP_Enter) {
            if (a->oauth_flow.active) return;
            if (!vs_oauth_is_configured_for(&a->ctx, a->oauth_provider)) open_modal(a, MODAL_OAUTH_CONFIG, "");
            else if (!vs_oauth_is_signed_in_for(&a->ctx, a->oauth_provider)) start_oauth_login(a);
        }
        return;
    }
    if (a->modal == MODAL_OAUTH_CONFIG) {
        if (a->worker_busy || a->oauth_flow.active) {
            snprintf(a->status, sizeof(a->status), "Finish the current action or cancel login before changing settings");
            return;
        }
        if (k == XK_Up && a->oauth_field > 0) a->oauth_field--;
        else if (k == XK_Down && a->oauth_field < 4) a->oauth_field++;
        else if (k == XK_Return || k == XK_KP_Enter)
            open_modal(a, MODAL_OAUTH_EDIT, oauth_field_value(app_oauth_cfg(a), a->oauth_field));
        return;
    }
    if (a->modal == MODAL_PROTOCOL) {
        if ((k == XK_Up || k == XK_Left) && a->protocol_sel > 0) a->protocol_sel--;
        else if ((k == XK_Down || k == XK_Right) && a->protocol_sel < 1) a->protocol_sel++;
        else if (k == XK_Return || k == XK_KP_Enter) apply_modal(a);
        return;
    }
    if (a->modal == MODAL_PROVIDER) {
        if (k == XK_Left && a->provider_sel > 0) a->provider_sel--;
        else if (k == XK_Right && a->provider_sel < PROVIDER_COUNT - 1) a->provider_sel++;
        else if (k == XK_Up && a->provider_sel >= 2) a->provider_sel -= 2;
        else if (k == XK_Down && a->provider_sel + 2 < PROVIDER_COUNT) a->provider_sel += 2;
        else if (k == XK_Return || k == XK_KP_Enter) apply_modal(a);
        return;
    }
    if (shortcut_mod(st) && (k==XK_a||k==XK_A)) { select_all_edit(a); return; }
    if (shortcut_mod(st) && (k==XK_c||k==XK_C)) { own_selection(a,1); return; }
    if (shortcut_mod(st) && (k==XK_v||k==XK_V)) { request_paste(a,a->clipboard_atom); return; }
    if (shortcut_mod(st) && (k==XK_x||k==XK_X)) { own_selection(a,1); delete_edit_selection(a,SEL_MODAL); return; }
    if (k == XK_Return || k == XK_KP_Enter) { apply_modal(a); return; }
    if (k == XK_Left) {
        size_t old=a->modal_cursor,newp=utf8_prev(a->modal_text,old); set_edit_cursor(a,SEL_MODAL,old,newp,extend); return;
    }
    if (k == XK_Right) {
        size_t old=a->modal_cursor,newp=utf8_next(a->modal_text,a->modal_len,old); set_edit_cursor(a,SEL_MODAL,old,newp,extend); return;
    }
    if (k == XK_Home) { size_t old=a->modal_cursor;set_edit_cursor(a,SEL_MODAL,old,0,extend);return; }
    if (k == XK_End) { size_t old=a->modal_cursor;set_edit_cursor(a,SEL_MODAL,old,a->modal_len,extend);return; }
    if (k == XK_BackSpace) {
        if (!delete_edit_selection(a,SEL_MODAL) && a->modal_cursor>0) {
            size_t p=utf8_prev(a->modal_text,a->modal_cursor);size_t cut=a->modal_cursor-p;memmove(a->modal_text+p,a->modal_text+a->modal_cursor,a->modal_len-a->modal_cursor+1);
            a->modal_len-=cut;a->modal_cursor=p;
        }
        return;
    }
    if (k == XK_Delete) {
        if (!delete_edit_selection(a,SEL_MODAL) && a->modal_cursor<a->modal_len) {
            size_t np=utf8_next(a->modal_text,a->modal_len,a->modal_cursor);size_t cut=np-a->modal_cursor;memmove(a->modal_text+a->modal_cursor,a->modal_text+np,a->modal_len-np+1);
            a->modal_len-=cut;
        }
        return;
    }
    if (n > 0) insert_edit_text(a,SEL_MODAL,b,(size_t)n);
}

static void handle_key(App *a, XKeyEvent *ke)
{
    KeySym k; char b[64]; int n; unsigned int st; int extend;
    /* Backspace and cursor-only edits must invalidate the buffered frame too. */
    a->painted_valid=0;a->dirty=1;
    a->cursor_visible=1;n=lookup_utf8(a,ke,b,sizeof(b),&k);st=ke->state;extend=(st&ShiftMask)!=0;
    if (a->modal != MODAL_NONE) { handle_modal_key(a, ke); return; }
    if(a->graph_open && k==XK_Escape){a->graph_open=0;return;}
    if(shortcut_mod(st) && (k==XK_g||k==XK_G)){open_graph(a,(st&ShiftMask)?VS_GRAPH_FIELDS:VS_GRAPH_FILES);return;}
    if((k==XK_Tab||k==XK_ISO_Left_Tab) && (st&ShiftMask)){if(!a->worker_busy){vs_workflow_cycle_mode(&a->ctx.workflow);snprintf(a->status,sizeof(a->status),"Mode: %s",vs_workflow_mode_name(a->ctx.workflow.mode));}return;}
    if(a->pending_question_choice&&!a->worker_busy&&a->ctx.pending_question&&a->question_revision==a->ctx.pending_question_revision){int count=a->ctx.question_option_count;if(k==XK_Up||k==XK_Left){if(a->question_selected>0)a->question_selected--;return;}if(k==XK_Down||k==XK_Right){if(a->question_selected<count-1)a->question_selected++;return;}if(k==XK_Escape){a->pending_question_choice=0;return;}if(k==XK_Return||k==XK_KP_Enter){(void)start_question_answer(a,a->question_selected);return;}}
    if(!a->worker_busy&&a->input_cursor==a->input_len&&!a->slash_dismissed&&a->input[0]=='/'&&a->input[0]&&slash_matches(a->input,NULL,16)>0){const char *m[16];int mn=slash_matches(a->input,m,16);if(k==XK_Up||k==XK_Left){if(a->slash_selected>0)a->slash_selected--;return;}if(k==XK_Down||k==XK_Right){if(a->slash_selected<mn-1)a->slash_selected++;return;}if(k==XK_Escape){a->slash_dismissed=1;return;}if(k==XK_Return||k==XK_KP_Enter){gui_complete_slash(a,1);a->slash_dismissed=1;return;}}
    if(k==XK_Tab && a->input[0]=='/'){gui_complete_slash(a,0);return;}
    if(a->worker_busy && k==XK_Escape){request_stop(a);return;}
    if(a->worker_busy && shortcut_mod(st) && (k==XK_o||k==XK_O||k==XK_p||k==XK_P||k==XK_m||k==XK_M||k==XK_k||k==XK_K||k==XK_u||k==XK_U||k==XK_r||k==XK_R||k==XK_t||k==XK_T||k==XK_n||k==XK_N||k==XK_y||k==XK_Y)){snprintf(a->status,sizeof(a->status),"Connection/configuration changes are locked while the agent is working");return;}
    if (shortcut_mod(st) && (k==XK_a||k==XK_A)) { select_all_edit(a); return; }
    if (shortcut_mod(st) && (k==XK_c||k==XK_C)) { own_selection(a,1); if(a->clipboard_text)strcpy(a->status,"Copied selection"); return; }
    if (shortcut_mod(st) && (k==XK_v||k==XK_V)) { request_paste(a,a->clipboard_atom); return; }
    if (shortcut_mod(st) && (k==XK_x||k==XK_X)) { own_selection(a,1);delete_edit_selection(a,SEL_INPUT);return; }
    if (shortcut_mod(st) && (k==XK_o||k==XK_O)) { open_modal(a,MODAL_ATTACH,"");return; }
    if (shortcut_mod(st) && (k==XK_p||k==XK_P)) { open_modal(a,MODAL_PROVIDER,"");return; }
    if (shortcut_mod(st) && (k==XK_m||k==XK_M)) { open_modal(a,MODAL_MODEL,a->ctx.provider.model);return; }
    if (shortcut_mod(st) && (k==XK_k||k==XK_K)) { open_modal(a,MODAL_KEY,"");return; }
    if (shortcut_mod(st) && (k==XK_u||k==XK_U)) { open_modal(a,MODAL_BASE,a->ctx.provider.base_url);return; }
    if (shortcut_mod(st) && (k==XK_r||k==XK_R) && protocol_switchable(a)) { open_modal(a,MODAL_PROTOCOL,"");return; }
    if (shortcut_mod(st) && (k==XK_t||k==XK_T)) {
        a->ctx.cache_enabled=!a->ctx.cache_enabled;
        (void)vs_persist_settings(&a->ctx);
        return;
    }
    if (shortcut_mod(st) && (k==XK_n||k==XK_N)) { new_chat(a);return; }
    if (shortcut_mod(st) && (k==XK_y||k==XK_Y)) { new_chat(a);return; }
    if (shortcut_mod(st) && (k==XK_l||k==XK_L)) { a->input[0]=0;a->input_len=0;a->input_cursor=0;slash_reset(a);selection_clear(a);return; }
    if (k == XK_Left) { size_t old=a->input_cursor,newp=utf8_prev(a->input,old);slash_reset(a);set_edit_cursor(a,SEL_INPUT,old,newp,extend);return; }
    if (k == XK_Right) { size_t old=a->input_cursor,newp=utf8_next(a->input,a->input_len,old);slash_reset(a);set_edit_cursor(a,SEL_INPUT,old,newp,extend);return; }
    if (k == XK_Home) { size_t old=a->input_cursor;slash_reset(a);set_edit_cursor(a,SEL_INPUT,old,0,extend);return; }
    if (k == XK_End) { size_t old=a->input_cursor;slash_reset(a);set_edit_cursor(a,SEL_INPUT,old,a->input_len,extend);return; }
    if (k == XK_BackSpace) {
        if (!delete_edit_selection(a,SEL_INPUT) && a->input_cursor>0) {
            size_t p=utf8_prev(a->input,a->input_cursor);size_t cut=a->input_cursor-p;memmove(a->input+p,a->input+a->input_cursor,a->input_len-a->input_cursor+1);
            a->input_len-=cut;a->input_cursor=p;a->input_scroll_manual=0;slash_reset(a);
        }
        return;
    }
    if (k == XK_Delete) {
        if (!delete_edit_selection(a,SEL_INPUT) && a->input_cursor<a->input_len) {
            size_t np=utf8_next(a->input,a->input_len,a->input_cursor);size_t cut=np-a->input_cursor;memmove(a->input+a->input_cursor,a->input+np,a->input_len-np+1);
            a->input_len-=cut;a->input_scroll_manual=0;slash_reset(a);
        }
        return;
    }
    if ((k == XK_Return || k == XK_KP_Enter) && (st & ShiftMask)) { insert_edit_text(a,SEL_INPUT,"\n",1);return; }
    if (k == XK_Return || k == XK_KP_Enter) { send_message(a);return; }
    if (k == XK_Page_Up) { a->scroll_y-=260;a->auto_scroll=0;return; }
    if (k == XK_Page_Down) { a->scroll_y+=260;return; }
    if (n > 0) { if(a->selection.kind==SEL_MESSAGE)selection_clear(a);insert_edit_text(a,SEL_INPUT,b,(size_t)n);slash_reset(a); }
}

static size_t line_offset_for_x(App *a, XFontStruct *f,const char *line,int relx)
{
    size_t i,n=strlen(line),next;int prev=0,w;
    if(relx<=0)return 0;
    i=0;
    while(i<n){
        next=utf8_next(line,n,i);
        w=text_width_n(a,f,line,next);
        if(relx < prev + (w-prev)/2) return i;
        prev=w;
        i=next;
    }
    return n;
}

static size_t wrapped_offset_at(App *a, XFontStruct *f,const char *text,int maxw,int x,int first_baseline,
                                int px,int py,int lineh)
{
    const char *p,*n;char line[2048];int line_no=0,target;
    if(!text||!*text)return 0;
    target=(py-(first_baseline-f->ascent))/lineh;
    if(target<0)target=0;
    p=text;
    while(*p){
        size_t off;
        if(!wrap_line(a,f,p,maxw,line,sizeof(line),&n))break;
        off=(size_t)(p-text);
        if(line_no==target || !*n) return off+line_offset_for_x(a,f,line,px-x);
        line_no++;if(n==p)break;p=n;
    }
    return strlen(text);
}

static int trace_header_at(App *a, int px, int py, int *message_index)
{
    int cw, cx, chat_top, chat_bottom, total, viewport, maxscroll, y, i;
    cx = content_x(a, &cw);
    chat_top = UI_TOPBAR_H + 10;
    chat_bottom = a->height - UI_COMPOSER_H + 5;
    if (py < chat_top || py > chat_bottom) return 0;
    viewport = chat_bottom - chat_top;
    total = message_total_height(a, cw);
    maxscroll = maxi(0, total - viewport);
    if (a->scroll_y < 0) a->scroll_y = 0;
    if (a->scroll_y > maxscroll) a->scroll_y = maxscroll;
    y = chat_top + 8 - a->scroll_y;
    for (i = 0; i < a->message_count; i++) {
        if (a->messages[i].role == UI_ROLE_TRACE &&
            hit(px, py, cx + 42, y + 2, cw - 42, 34)) {
            if (message_index) *message_index = i;
            return 1;
        }
        y += message_step_height(a, i, cw);
    }
    return 0;
}

static int message_offset_at(App *a,int px,int py,int *message_index,size_t *offset)
{
    int cw,cx,chat_top,chat_bottom,total,viewport,maxscroll,y,maxbubble,i,th,tw,bw,bx,by;
    int tx,baseline,maxw,bottom;
    cx=content_x(a,&cw);chat_top=UI_TOPBAR_H+10;chat_bottom=a->height-UI_COMPOSER_H+5;
    if(py<chat_top||py>chat_bottom)return 0;
    viewport=chat_bottom-chat_top;total=message_total_height(a,cw);maxscroll=maxi(0,total-viewport);
    if(a->scroll_y<0)a->scroll_y=0;
    if(a->scroll_y>maxscroll)a->scroll_y=maxscroll;
    y=chat_top+8-a->scroll_y;maxbubble=(cw*72)/100;
    for(i=0;i<a->message_count;i++){
        if(a->messages[i].role==UI_ROLE_USER){
            th=wrapped_height(a, a->font,a->messages[i].text,maxbubble-28,20);
            if(!strchr(a->messages[i].text,'\n')){tw=text_w(a, a->font,a->messages[i].text)+28;bw=mini(maxbubble,maxi(76,tw));}else bw=maxbubble;
            bx=cx+cw-bw;by=y+5;tx=bx+14;baseline=by+18;maxw=bw-28;bottom=baseline+th+a->font->descent;
            if(py>=baseline-a->font->ascent-3&&py<=bottom&&px>=tx-4&&px<=tx+maxw+4){
                *message_index=i;*offset=wrapped_offset_at(a,a->font,a->messages[i].text,maxw,tx,baseline,px,py,20);return 1;
            }
        }else if(a->messages[i].role==UI_ROLE_TRACE){
            if(!a->messages[i].collapsed){
                th=trace_body_height(a,&a->messages[i],cw);tx=cx+56;baseline=y+54;maxw=cw-70;bottom=baseline+th+a->small->descent;
                if(py>=baseline-a->small->ascent-3&&py<=bottom&&px>=tx-4&&px<=tx+maxw+4){
                    *message_index=i;*offset=wrapped_offset_at(a,a->small,a->messages[i].text,maxw,tx,baseline,px,py,18);return 1;
                }
            }
        }else{
            th=md_message_height(a,a->messages[i].text?a->messages[i].text:"",cw-50,20);tx=cx+42;baseline=y+40;maxw=cw-50;bottom=baseline+th+a->font->descent;
            if(py>=baseline-a->font->ascent-3&&py<=bottom&&px>=tx-4&&px<=tx+maxw+4){
                *message_index=i;*offset=md_offset_at(a,a->messages[i].text,maxw,tx,baseline,px,py,20);return 1;
            }
        }
        y+=message_step_height(a,i,cw);
    }
    return 0;
}

static size_t input_offset_at(App *a,int px,int py,int cx,int cw)
{
    const char *p,*n;char line[1024];size_t result;
    int maxw=cw-62,x=cx+48,has_files=ui_attachment_count(a)>0;
    int rows=has_files?2:5,baseline=a->height-190+(has_files?91:27);
    int row=(py-(baseline-a->font->ascent))/19,i;
    if(row<0)row=0;
    if(row>=rows)row=rows-1;
    p=input_visible_start(a,maxw,rows);
    for(i=0;i<row;i++){
        n=p;
        if(!*p||!wrap_line(a,a->font,p,maxw,line,sizeof(line),&n)||n==p)break;
        p=n;
    }
    line[0]=0;
    if(*p)wrap_line(a,a->font,p,maxw,line,sizeof(line),&n);
    result=(size_t)(p-a->input)+line_offset_for_x(a,a->font,line,px-x);
    if(result>a->input_len)result=a->input_len;
    return result;
}

static void handle_modal_click(App *a, int px, int py)
{
    int x, y, w, h, i, by;
    {
        int handled = auth_click(a, px, py);
        if (handled) {
            if (handled == 2) {
                const char *url = auth_console_url(a);
                if (url && vs_open_url(url) != 0)
                    snprintf(a->status, sizeof(a->status), "Could not open browser. Open the provider console manually.");
            }
            return;
        }
    }
    modal_geometry(a, &x, &y, &w, &h);
    if (a->modal == MODAL_INTEGRATIONS) {
        (void)integrations_click(a, px, py, x, y, w, h);
        return;
    }
    if (a->modal == MODAL_PROTOCOL) {
        for (i = 0; i < 2; i++) {
            by = y + 78 + i * 52;
            if (hit(px, py, x + 24, by, w - 48, 40)) {
                a->protocol_sel = i;
                apply_modal(a);
                return;
            }
        }
        return;
    }
    if (a->modal == MODAL_ACCOUNT) {
        VSGuiRect bs,bk,bd,bc;
        modal_acct_btn_rects(x,y,w,&bs,&bk,&bd,&bc);
        if (hit(px, py, x + 24, y + 169, w - 48, 44)) {
            if (a->oauth_flow.active) return;
            if (!vs_oauth_is_configured_for(&a->ctx, a->oauth_provider)) open_modal(a, MODAL_OAUTH_CONFIG, "");
            else if (!vs_oauth_is_signed_in_for(&a->ctx, a->oauth_provider)) start_oauth_login(a);
        } else if (vs_gui_rect_contains(bs,px,py)) {
            open_modal(a, MODAL_OAUTH_CONFIG, "");
        } else if (vs_gui_rect_contains(bk,px,py)) {
            open_modal(a, MODAL_KEY, "");
        } else if (vs_gui_rect_contains(bd,px,py)) {
            if (a->oauth_flow.active) {
                vs_oauth_cancel(&a->oauth_flow);
                strcpy(a->status, "OAuth login cancelled");
            } else if (app_oauth_cfg(a)->access_token[0]) {
                vs_oauth_logout_for(&a->ctx, a->oauth_provider);
                strcpy(a->status, "OAuth tokens cleared");
            }
        } else if (vs_gui_rect_contains(bc,px,py)) {
            a->modal = MODAL_NONE;
        }
        return;
    }
    if (a->modal == MODAL_OAUTH_CONFIG) {
        for (i = 0; i < 5; i++) {
            by = y + 88 + i * 54;
            if (hit(px, py, x + 24, by, w - 48, 44)) {
                a->oauth_field = i;
                open_modal(a, MODAL_OAUTH_EDIT, oauth_field_value(app_oauth_cfg(a), i));
                return;
            }
        }
        if (hit(px, py, x + 24, y + h - 50, 160, 32)) {
            a->modal = MODAL_ACCOUNT;
        } else if (hit(px, py, x + w - 105, y + h - 50, 81, 32)) {
            if (app_oauth_save(a) == 0) { (void)vs_persist_settings(&a->ctx); strcpy(a->status, "OAuth profile + encrypted config saved"); }
            else strcpy(a->status, "Could not save OAuth profile");
            a->modal = MODAL_ACCOUNT;
        }
        return;
    }
    if (a->modal == MODAL_GLOBAL_CONFIG) {
        char msg[512];
        VSGuiRect bl,bs,bc;
        modal_cfg_btn_rects(x,y,w,h,&bl,&bs,&bc);
        msg[0]=0;
        if (vs_gui_rect_contains(bl,px,py)) {
            if(vs_global_config_load(&a->ctx,msg,sizeof(msg))==0) snprintf(a->status,sizeof(a->status),"%s",msg);
            else snprintf(a->status,sizeof(a->status),"Global load failed: %.450s",msg[0]?msg:"unknown error");
            a->modal=MODAL_NONE;
        } else if (vs_gui_rect_contains(bs,px,py)) {
            if(vs_global_config_save(&a->ctx,msg,sizeof(msg))==0) snprintf(a->status,sizeof(a->status),"%s",msg);
            else snprintf(a->status,sizeof(a->status),"Global save failed: %.450s",msg[0]?msg:"unknown error");
            a->modal=MODAL_NONE;
        } else if (vs_gui_rect_contains(bc,px,py)) a->modal=MODAL_NONE;
        return;
    }

    if (hit(px,py,x+24,y+76,w-48,40)) {
        const char *shown=a->modal_text;
        char masked_local[sizeof(a->modal_text)];size_t j;
        if(modal_masks_text(a)){for(j=0;j<a->modal_len&&j<sizeof(masked_local)-1;j++)masked_local[j]='*';masked_local[j]=0;shown=masked_local;}
        a->modal_cursor=line_offset_for_x(a,a->font,shown,px-(x+35));
        if(a->modal_cursor>a->modal_len)a->modal_cursor=a->modal_len;
        selection_clear(a);a->selection.kind=SEL_MODAL;a->selection.anchor=a->selection.cursor=a->modal_cursor;
        return;
    }

    if (hit(px, py, x + w - 190, y + 132, 72, 34)) {
        if (a->modal == MODAL_INTEGRATION_EDIT) { integration_cancel_field(a); return; }
        if (a->modal == MODAL_OAUTH_EDIT) a->modal = MODAL_OAUTH_CONFIG;
        else a->modal = MODAL_NONE;
    } else if (hit(px, py, x + w - 106, y + 132, 82, 34)) apply_modal(a);
}

/* Scrollbar geometry is recorded by the painter so pointer hit testing uses
   the exact same attachment-dependent viewport and wrapped row count. */
static int input_scrollbar_motion(App *a, int y)
{
    int travel = a->input_scroll_h - a->input_scroll_thumb_h;
    int offset = y - a->input_scroll_y - a->input_scroll_grab;
    if (!a->input_scroll_dragging || travel <= 0 || a->input_scroll_max <= 0) return 0;
    if (offset < 0) offset = 0;
    if (offset > travel) offset = travel;
    a->input_scroll_row = (offset * a->input_scroll_max + travel / 2) / travel;
    a->input_scroll_manual = 1;
    a->painted_valid = 0; a->dirty = 1;
    return 1;
}

static int input_scrollbar_press(App *a, int x, int y)
{
    int thumb_y, travel = a->input_scroll_h - a->input_scroll_thumb_h;
    if (a->modal || a->graph_open || a->input_scroll_max <= 0 || travel <= 0 ||
        x < a->input_scroll_x - 3 || x >= a->input_scroll_x + 8 ||
        y < a->input_scroll_y || y >= a->input_scroll_y + a->input_scroll_h) return 0;
    thumb_y = a->input_scroll_y + travel * a->input_scroll_row / a->input_scroll_max;
    a->input_scroll_dragging = 1;
    a->input_scroll_grab = y >= thumb_y && y < thumb_y + a->input_scroll_thumb_h
                         ? y - thumb_y : a->input_scroll_thumb_h / 2;
    input_scrollbar_motion(a, y);
    return 1;
}

static void handle_click(App *a, XButtonEvent *be)
{
    int x,y,cw,cx,panel_y,panel_h,idx,is_claude,mi;size_t off;
    x=be->x;y=be->y;a->cursor_visible=1;
    a->painted_valid=0;a->dirty=1;
    if(be->button==Button4 || be->button==Button5){
        cx=content_x(a,&cw);
        if(a->modal!=MODAL_NONE)return;
        if(hit(x,y,cx,a->height-UI_COMPOSER_H,cw,UI_COMPOSER_H)){
            a->input_scroll_manual=1;
            a->input_scroll_row+=be->button==Button4 ? -3 : 3;
            if(a->input_scroll_row<0)a->input_scroll_row=0;
        }else{
            a->scroll_y+=be->button==Button4 ? -72 : 72;
            a->auto_scroll=0;
        }
        a->painted_valid=0;a->dirty=1;
        return;
    }
    if(be->button==Button2){request_paste(a,XA_PRIMARY);return;}
    if(be->button!=Button1)return;
    if(a->modal!=MODAL_NONE){handle_modal_click(a,x,y);return;}
    if(a->graph_open && x>=sidebar_w(a) && y>=58){if(handle_graph_click(a,x,y))return;}
    if(a->worker_busy && x<sidebar_w(a)){snprintf(a->status,sizeof(a->status),"Connection/configuration controls are locked while the agent is working");return;}

    is_claude=a->ctx.provider.kind==VS_PROVIDER_CLAUDE;
    if(x<sidebar_w(a)){
        char labels[2][64],vals[8][192];
        VSGuiNavEntry e[40];VSGuiNavSlot slots[40];
        int i,n,vis;
        n=build_sidebar_nav(a,e,40,labels,vals);
        vis=vs_gui_nav_layout(e,n,sidebar_w(a),a->height,60,slots);
        (void)vis;
        for(i=0;i<n;i++){
            int act;
            if(!slots[i].visible||slots[i].is_section||!vs_gui_rect_contains(slots[i].rect,x,y))continue;
            act=slots[i].action;
            switch(act){
            case VS_GUI_ACT_NEW_CHAT:new_chat(a);break;
            case VS_GUI_ACT_PROVIDER:open_modal(a,MODAL_PROVIDER,"");break;
            case VS_GUI_ACT_MODEL:open_modal(a,MODAL_MODEL,a->ctx.provider.model);break;
            case VS_GUI_ACT_PROTOCOL:
                if(protocol_switchable(a))open_modal(a,MODAL_PROTOCOL,"");
                else snprintf(a->status,sizeof(a->status),"%s uses the %s protocol",a->ctx.provider.name,vs_protocol_name(a->ctx.provider.protocol));
                break;
            case VS_GUI_ACT_BASE_URL:open_modal(a,MODAL_BASE,a->ctx.provider.base_url);break;
            case VS_GUI_ACT_PROXY:open_modal(a,MODAL_PROXY,"");break;
            case VS_GUI_ACT_OAUTH:open_modal(a,MODAL_PROVIDER,"");break;
            case VS_GUI_ACT_INTEGRATIONS:open_modal(a,MODAL_INTEGRATIONS,"");break;
            case VS_GUI_ACT_API_KEY:open_modal(a,MODAL_KEY,"");break;
            case VS_GUI_ACT_MCP:open_modal(a,MODAL_MCP,"");break;
            case VS_GUI_ACT_PLANS:
                strcpy(a->input,"/plans");a->input_len=a->input_cursor=6;selection_clear(a);send_message(a);break;
            case VS_GUI_ACT_GRAPH_FILES:open_graph(a,VS_GRAPH_FILES);break;
            case VS_GUI_ACT_WEB_SEARCH:
                strcpy(a->input,"/web ");a->input_len=a->input_cursor=5;selection_clear(a);break;
            case VS_GUI_ACT_CACHE_TOGGLE:
                a->ctx.cache_enabled=!a->ctx.cache_enabled;(void)vs_persist_settings(&a->ctx);
                strcpy(a->status,a->ctx.cache_enabled?"Prompt cache enabled":"Prompt cache disabled");break;
            case VS_GUI_ACT_CACHE_CLEAR:vs_cache_clear(&a->ctx);strcpy(a->status,"Local cache and cache statistics cleared");break;
            case VS_GUI_ACT_GLOBAL_CONFIG:open_modal(a,MODAL_GLOBAL_CONFIG,"");break;
            default:break;
            }
            return;
        }
        return;
    }

    cx=content_x(a,&cw);panel_y=a->height-190;panel_h=158;
    if(a->pending_plan_choice&&!a->worker_busy&&y>=panel_y-42&&y<panel_y-10){int bw=(cw-54)/2;if(hit(x,y,cx+8,panel_y-42,bw,32)){accept_plan_and_resume(a);redraw(a);return;}if(hit(x,y,cx+30+bw,panel_y-42,bw,32)){vs_workflow_reject(&a->ctx.workflow);vs_workflow_clear_pending_task(&a->ctx);a->pending_plan_choice=0;snprintf(a->status,sizeof(a->status),"Plan rejected.");redraw(a);return;}}
    if(a->pending_question_choice&&!a->worker_busy&&y>=panel_y-42&&y<panel_y-10){int count=a->ctx.question_option_count,i,bw;if(count>VS_NEED_USER_MAX_OPTIONS)count=VS_NEED_USER_MAX_OPTIONS;if(count>0){bw=(cw-((count+1)*10))/count;for(i=0;i<count;i++){int bx=cx+10+i*(bw+10);if(hit(x,y,bx,panel_y-42,bw,32)){a->question_selected=i;(void)start_question_answer(a,i);redraw(a);return;}}}}
    if (trace_header_at(a, x, y, &mi)) {
        a->messages[mi].collapsed = !a->messages[mi].collapsed;
        a->messages[mi].layout_valid = 0;
        a->content_gen++;
        selection_clear(a);
        a->auto_scroll = 0;
        return;
    }
    idx=chip_at(a,x,y,cx,cw);if(idx>=0){if(a->worker_busy)strcpy(a->status,"Attachments are locked while the agent is working");else remove_attachment(a,idx);return;}
    if(hit(x,y,cx+11,panel_y+panel_h-34,28,28)){if(a->worker_busy)strcpy(a->status,"Attachments are locked while the agent is working");else open_modal(a,MODAL_ATTACH,"");return;}
    {
        int control = composer_control_at(x,y,cx,cw,panel_y);
        if(control == GUI_COMPOSER_MODEL){
            if(a->worker_busy)strcpy(a->status,"Model is locked while the agent is working");
            else open_modal(a,MODAL_MODEL,a->ctx.provider.model);
            return;
        }
        if(control == GUI_COMPOSER_EFFORT){
            if(a->worker_busy || a->oauth_flow.active)strcpy(a->status,"Finish the current action or cancel login before changing reasoning effort");
            else open_modal(a,MODAL_EFFORT,a->ctx.effort ? vs_effort_label(a->ctx.effort) : "default");
            return;
        }
        if(control == GUI_COMPOSER_SEND){if(a->worker_busy)request_stop(a);else send_message(a);return;}
    }

    if(y>=panel_y&&y<=panel_y+panel_h){
        off=input_offset_at(a,x,y,cx,cw);a->input_cursor=off;
        a->selection.kind=SEL_INPUT;a->selection.message_index=-1;a->selection.anchor=off;a->selection.cursor=off;a->selection.dragging=1;
        return;
    }
    if(message_offset_at(a,x,y,&mi,&off)){
        a->selection.kind=SEL_MESSAGE;a->selection.message_index=mi;a->selection.anchor=off;a->selection.cursor=off;a->selection.dragging=1;
        return;
    }
    selection_clear(a);
}

static int handle_motion(App *a,XMotionEvent *me)
{
    int cw,cx,mi;size_t off,old;
    if(!a->selection.dragging)return 0;
    old=a->selection.cursor;
    if(a->selection.kind==SEL_INPUT){
        cx=content_x(a,&cw);off=input_offset_at(a,me->x,me->y,cx,cw);a->selection.cursor=off;a->input_cursor=off;
    }else if(a->selection.kind==SEL_MESSAGE){
        if(message_offset_at(a,me->x,me->y,&mi,&off)&&mi==a->selection.message_index)a->selection.cursor=off;
    }
    if(old != a->selection.cursor){
        if(a->selection.kind==SEL_MESSAGE)a->content_gen++;
        a->painted_valid=0;
        a->dirty=1;
    }
    return old != a->selection.cursor;
}

static void handle_release(App *a,XButtonEvent *be)
{
    (void)be;
    if(a->selection.dragging){a->selection.dragging=0;if(selection_bounds(a,0,0))own_selection(a,0);}
}

static void init_app(App *a, int argc, char **argv)
{
    XSetWindowAttributes attrs;
    XSizeHints hints;
    memset(a, 0, sizeof(*a));
    a->worker_pipe[0]=a->worker_pipe[1]=-1;
    pthread_mutex_init(&a->worker_lock,NULL);
    if(pipe(a->worker_pipe)!=0){a->worker_pipe[0]=a->worker_pipe[1]=-1;}
    signal(SIGPIPE,SIG_IGN);
    if (!setlocale(LC_CTYPE, "") || MB_CUR_MAX <= 1) {
        if (!setlocale(LC_CTYPE, "C.UTF-8")) (void)setlocale(LC_CTYPE, "en_US.UTF-8");
    }
    vs_init(&a->ctx);
    /* vs_init loads legacy settings before the shared GUI/TUI configuration.
     * Reapplying the legacy store here would reset the saved protocol/model.
     * The historical positional path was ignored by vs_load_config. */
    (void)argc;
    (void)argv;
    a->width = 1080;
    a->height = 760;
    a->auto_scroll = 1;
    a->cursor_visible = 1;
    a->oauth_flow.listener_fd = -1;
    a->live_trace_message = -1;
    a->graph_selected = -1;
    a->graph_mode = VS_GRAPH_FILES;
    selection_clear(a);
    a->dpy = XOpenDisplay(NULL);
    if (!a->dpy) return;
    a->screen = DefaultScreen(a->dpy);
    {
        int sw = DisplayWidth(a->dpy, a->screen);
        int sh = DisplayHeight(a->dpy, a->screen);
        if (sw > 0 && a->width > sw - 24) a->width = maxi(760, sw - 24);
        if (sh > 0 && a->height > sh - 40) a->height = maxi(560, sh - 40);
    }
    init_colors(a);
    attrs.background_pixel = a->c.bg;
    a->win = XCreateWindow(a->dpy, RootWindow(a->dpy, a->screen), 12, 20,
                           (unsigned int)a->width, (unsigned int)a->height, 0,
                           CopyFromParent, InputOutput, CopyFromParent,
                           CWBackPixel, &attrs);
    XStoreName(a->dpy, a->win, "VibeSolaris");
    XSelectInput(a->dpy, a->win, ExposureMask | KeyPressMask | ButtonPressMask | ButtonReleaseMask |
                 PointerMotionMask | StructureNotifyMask | PropertyChangeMask | FocusChangeMask);
    a->canvas = a->win;
    a->has_focus = 1;
    a->gc = XCreateGC(a->dpy, a->win, 0, NULL);
    a->font = load_font(a, "-*-helvetica-medium-r-normal--14-*-*-*-*-*-*-*", "fixed");
    a->bold = load_font(a, "-*-helvetica-bold-r-normal--14-*-*-*-*-*-*-*", "fixed");
    a->small = load_font(a, "-*-helvetica-medium-r-normal--12-*-*-*-*-*-*-*", "fixed");
    if (XSupportsLocale()) {
        const char *fs_regular;
        const char *fs_bold;
        const char *fs_small;
        XSetLocaleModifiers("");
        fs_regular = getenv("VIBESOLARIS_FONTSET");
        fs_bold = getenv("VIBESOLARIS_FONTSET_BOLD");
        fs_small = getenv("VIBESOLARIS_FONTSET_SMALL");
        if (!fs_regular || !*fs_regular) fs_regular = "-misc-fixed-medium-r-normal--14-*-*-*-*-*-iso10646-1,-*-helvetica-medium-r-normal--14-*-*-*-*-*-*-*";
        if (!fs_bold || !*fs_bold) fs_bold = "-misc-fixed-bold-r-normal--14-*-*-*-*-*-iso10646-1,-*-helvetica-bold-r-normal--14-*-*-*-*-*-*-*";
        if (!fs_small || !*fs_small) fs_small = "-misc-fixed-medium-r-normal--12-*-*-*-*-*-iso10646-1,-*-helvetica-medium-r-normal--12-*-*-*-*-*-*-*";
        a->font_set = load_font_set(a, fs_regular);
        a->bold_set = load_font_set(a, fs_bold);
        a->small_set = load_font_set(a, fs_small);
    }
    a->xim = XOpenIM(a->dpy, NULL, NULL, NULL);
    if (a->xim) {
        a->xic = XCreateIC(a->xim,
                           XNInputStyle, XIMPreeditNothing | XIMStatusNothing,
                           XNClientWindow, a->win,
                           XNFocusWindow, a->win,
                           NULL);
        if (a->xic) {
            long im_events = 0;
            XSetICFocus(a->xic);
            (void)XGetICValues(a->xic, XNFilterEvents, &im_events, NULL);
            if (im_events) XSelectInput(a->dpy, a->win, ExposureMask | KeyPressMask | ButtonPressMask | ButtonReleaseMask |
                                        PointerMotionMask | StructureNotifyMask | PropertyChangeMask | FocusChangeMask | im_events);
        }
    }
    a->wm_delete = XInternAtom(a->dpy, "WM_DELETE_WINDOW", False);
    a->clipboard_atom = XInternAtom(a->dpy, "CLIPBOARD", False);
    a->utf8_atom = XInternAtom(a->dpy, "UTF8_STRING", False);
    a->targets_atom = XInternAtom(a->dpy, "TARGETS", False);
    a->paste_atom = XInternAtom(a->dpy, "VIBESOLARIS_PASTE", False);
    a->incr_atom = XInternAtom(a->dpy, "INCR", False);
    a->png_atom = XInternAtom(a->dpy, "image/png", False);
    a->xdnd_aware_atom = XInternAtom(a->dpy, "XdndAware", False);
    a->xdnd_enter_atom = XInternAtom(a->dpy, "XdndEnter", False);
    a->xdnd_position_atom = XInternAtom(a->dpy, "XdndPosition", False);
    a->xdnd_status_atom = XInternAtom(a->dpy, "XdndStatus", False);
    a->xdnd_leave_atom = XInternAtom(a->dpy, "XdndLeave", False);
    a->xdnd_drop_atom = XInternAtom(a->dpy, "XdndDrop", False);
    a->xdnd_finished_atom = XInternAtom(a->dpy, "XdndFinished", False);
    a->xdnd_selection_atom = XInternAtom(a->dpy, "XdndSelection", False);
    a->xdnd_action_copy_atom = XInternAtom(a->dpy, "XdndActionCopy", False);
    a->xdnd_type_list_atom = XInternAtom(a->dpy, "XdndTypeList", False);
    a->uri_list_atom = XInternAtom(a->dpy, "text/uri-list", False);
    a->xdnd_property_atom = XInternAtom(a->dpy, "VIBESOLARIS_XDND", False);
    {
        unsigned long xdnd_version = 5;
        XChangeProperty(a->dpy, a->win, a->xdnd_aware_atom, XA_ATOM, 32, PropModeReplace,
                        (unsigned char *)&xdnd_version, 1);
    }
    XSetWMProtocols(a->dpy, a->win, &a->wm_delete, 1);
    memset(&hints, 0, sizeof(hints));
    hints.flags = PMinSize;
    hints.min_width = 760;
    hints.min_height = 560;
    XSetWMNormalHints(a->dpy, a->win, &hints);
    XMapWindow(a->dpy, a->win);
}

static void destroy_app(App *a)
{
    if (a->oauth_flow.active) vs_oauth_cancel(&a->oauth_flow);
    if(a->worker_started){
        vs_cancel_request(&a->ctx);
        while(a->worker_started){fd_set rf;struct timeval tv;int rc;FD_ZERO(&rf);FD_SET(a->worker_pipe[0],&rf);tv.tv_sec=0;tv.tv_usec=200000;rc=select(a->worker_pipe[0]+1,&rf,NULL,NULL,&tv);if(rc>0&&FD_ISSET(a->worker_pipe[0],&rf))process_worker_pipe(a);}
    }
    vs_set_trace_callback(&a->ctx,NULL,NULL);
    vs_set_stream_callback(&a->ctx,NULL,NULL);
    free(a->worker_reply);free(a->worker_user);
    if(a->worker_pipe[0]>=0)close(a->worker_pipe[0]);
    if(a->worker_pipe[1]>=0)close(a->worker_pipe[1]);
    pthread_mutex_destroy(&a->worker_lock);
    free_messages(a);
    free(a->clipboard_text);
    free(a->paste_data);
    if (a->back_buffer) XFreePixmap(a->dpy, a->back_buffer);
    if (a->xic) XDestroyIC(a->xic);
    if (a->xim) XCloseIM(a->xim);
    if (a->font_set) XFreeFontSet(a->dpy, a->font_set);
    if (a->bold_set) XFreeFontSet(a->dpy, a->bold_set);
    if (a->small_set) XFreeFontSet(a->dpy, a->small_set);
    if (a->font) XFreeFont(a->dpy, a->font);
    if (a->bold) XFreeFont(a->dpy, a->bold);
    if (a->small) XFreeFont(a->dpy, a->small);
    if (a->gc) XFreeGC(a->dpy, a->gc);
    if (a->win) XDestroyWindow(a->dpy, a->win);
    if (a->dpy) XCloseDisplay(a->dpy);
    vs_shutdown(&a->ctx);
}

int main(int argc, char **argv)
{
    App a;
    XEvent ev;
    fd_set rfds;
    struct timeval tv;
    int xfd, rc, running, maxfd, orc;
    char oauth_msg[512];
    init_app(&a, argc, argv);
    if (!a.dpy) {
        fprintf(stderr, "VibeSolaris GUI: cannot open X display\n");
        vs_shutdown(&a.ctx);
        return 1;
    }
    xfd = ConnectionNumber(a.dpy);
    running = 1;
    while (running) {
        while (XPending(a.dpy)) {
            XNextEvent(a.dpy, &ev);
            if (XFilterEvent(&ev, None)) continue;
            if (ev.type == ClientMessage && ev.xclient.message_type == XInternAtom(a.dpy, "WM_PROTOCOLS", False) &&
                (Atom)ev.xclient.data.l[0] == a.wm_delete) {
                running = 0;
                break;
            }
            if (ev.type == ClientMessage && (ev.xclient.message_type == a.xdnd_enter_atom ||
                                             ev.xclient.message_type == a.xdnd_position_atom ||
                                             ev.xclient.message_type == a.xdnd_leave_atom ||
                                             ev.xclient.message_type == a.xdnd_drop_atom)) {
                handle_xdnd_client(&a, &ev.xclient);
                a.dirty = 1;
            } else if (ev.type == ConfigureNotify) {
                a.width = ev.xconfigure.width;
                a.height = ev.xconfigure.height;
                a.painted_valid = 0;
                a.dirty = 1;
            } else if (ev.type == Expose) {
                if (ev.xexpose.count == 0) { a.painted_valid = 0; a.dirty = 1; }
            } else if (ev.type == KeyPress) {
                handle_key(&a, &ev.xkey);
                a.dirty = 1;
            } else if (ev.type == ButtonPress) {
                if (ev.xbutton.button != Button1 ||
                    !input_scrollbar_press(&a, ev.xbutton.x, ev.xbutton.y))
                    handle_click(&a, &ev.xbutton);
                a.dirty = 1;
            } else if (ev.type == MotionNotify) {
                XEvent last = ev;
                while (XCheckTypedWindowEvent(a.dpy, a.win, MotionNotify, &ev)) last = ev;
                if (a.input_scroll_dragging) input_scrollbar_motion(&a, last.xmotion.y);
                else if (handle_motion(&a, &last.xmotion)) a.dirty = 1;
            } else if (ev.type == ButtonRelease) {
                if (a.input_scroll_dragging && ev.xbutton.button == Button1) {
                    input_scrollbar_motion(&a, ev.xbutton.y);
                    a.input_scroll_dragging = 0;
                } else handle_release(&a, &ev.xbutton);
                a.dirty = 1;
            } else if (ev.type == SelectionRequest) {
                handle_selection_request(&a, &ev.xselectionrequest);
            } else if (ev.type == SelectionNotify) {
                if (ev.xselection.selection == a.xdnd_selection_atom) handle_xdnd_selection(&a, &ev.xselection);
                else handle_paste_selection(&a, &ev.xselection);
                /* Clipboard edits arrive asynchronously, outside KeyPress.
                 * Invalidate the cached frame as well as scheduling a redraw. */
                a.painted_valid = 0;
                a.dirty = 1;
            } else if (ev.type == PropertyNotify) {
                handle_paste_property(&a, &ev.xproperty);
                /* INCR clipboard transfers can arrive in many chunks.  The editor
                   is only changed by paste_commit(), so repaint once at completion
                   instead of repainting the whole chat for every clipboard chunk. */
                if (!a.paste_incr && ev.xproperty.atom == a.paste_atom) a.dirty = 1;
            } else if (ev.type == FocusIn) {
                a.has_focus = 1; a.cursor_visible = 1; if (a.xic) XSetICFocus(a.xic); a.dirty = 1;
            } else if (ev.type == FocusOut) {
                a.has_focus = 0; a.cursor_visible = 0; if (a.xic) XUnsetICFocus(a.xic); a.dirty = 1;
            }
        }
        if (!running) break;
        if (a.dirty) {
            a.dirty = 0;
            redraw(&a);
        }

        FD_ZERO(&rfds);
        FD_SET(xfd, &rfds);
        maxfd = xfd;
        if (a.oauth_flow.active && a.oauth_flow.listener_fd >= 0) {
            FD_SET(a.oauth_flow.listener_fd, &rfds);
            if (a.oauth_flow.listener_fd > maxfd) maxfd = a.oauth_flow.listener_fd;
        }
        if(a.worker_pipe[0]>=0){FD_SET(a.worker_pipe[0],&rfds);if(a.worker_pipe[0]>maxfd)maxfd=a.worker_pipe[0];}
        tv.tv_sec = 0;
        tv.tv_usec = a.worker_busy ? 150000 : 500000;
        rc = select(maxfd + 1, &rfds, (fd_set *)0, (fd_set *)0, &tv);
        if(rc>0&&a.worker_pipe[0]>=0&&FD_ISSET(a.worker_pipe[0],&rfds)){process_worker_pipe(&a);a.dirty=1;}
        if (a.oauth_flow.active) {
            oauth_msg[0] = 0;
            orc = vs_oauth_poll(&a.ctx, &a.oauth_flow, oauth_msg, sizeof(oauth_msg));
            if (orc != 0) {
                snprintf(a.status, sizeof(a.status), "%s", oauth_msg[0] ? oauth_msg : (orc > 0 ? "OAuth login completed" : "OAuth login failed"));
                a.dirty = 1;
            }
        }
        if (rc == 0) {
            if (a.worker_busy) {
                /* Keep the busy spinner and elapsed-time label alive without
                   repainting the whole window at 7 Hz; stream/trace events
                   mark dirty on their own when content actually changes. */
                if ((++a.spin_tick & 3) == 0) a.dirty = 1;
            } else if (a.has_focus) {
                a.cursor_visible = !a.cursor_visible;
                a.dirty = 1;
            }
        } else if (rc < 0 && errno != EINTR) {
            break;
        }
    }
    destroy_app(&a);
    return 0;
}