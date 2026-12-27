/* SPDX-License-Identifier: Unlicense */
/* Pure geometry and navigation/button registry for the Xlib GUI.
 * No X11 headers here: shared by src/gui.c (draw + hit-test) and headless tests. */
#ifndef VS_GUI_LAYOUT_H
#define VS_GUI_LAYOUT_H

typedef struct VSGuiRect {
    int x, y, w, h;
} VSGuiRect;

/* Semantic actions emitted by sidebar cards and topbar quick-action buttons.
 * src/gui.c dispatches every id to a real handler (no dead placeholder rows). */
enum {
    VS_GUI_ACT_NONE = 0,
    VS_GUI_ACT_NEW_CHAT,
    VS_GUI_ACT_PROVIDER,
    VS_GUI_ACT_MODEL,
    VS_GUI_ACT_PROTOCOL,
    VS_GUI_ACT_BASE_URL,
    VS_GUI_ACT_PROXY,
    VS_GUI_ACT_OAUTH,
    VS_GUI_ACT_API_KEY,
    VS_GUI_ACT_CACHE_TOGGLE,
    VS_GUI_ACT_CACHE_CLEAR,
    VS_GUI_ACT_GLOBAL_CONFIG,
    VS_GUI_ACT_MCP,
    VS_GUI_ACT_PLANS,
    VS_GUI_ACT_GRAPH_FILES,
    VS_GUI_ACT_GRAPH_FIELDS,
    VS_GUI_ACT_WEB_SEARCH,
    VS_GUI_ACT_INTEGRATIONS
};

typedef struct VSGuiNavEntry {
    int is_section;          /* 1 = section caption, 0 = clickable card */
    int action;              /* VS_GUI_ACT_* (0 for sections) */
    const char *label;       /* card title or section caption */
    const char *value;       /* optional second line; NULL/"" for 1-line card */
    int active;              /* highlight accent */
    int priority;            /* higher survives tiny windows; sections inherit children */
} VSGuiNavEntry;

typedef struct VSGuiNavSlot {
    int visible;
    int is_section;
    int action;
    int two_line;
    VSGuiRect rect;          /* card rect; for sections, caption text area (baseline at y+15) */
} VSGuiNavSlot;

/* Lay out sidebar entries between y=8 and win_h - footer_reserve without any
 * overlap.  When space is tight, gaps and card heights shrink smoothly first,
 * then lowest-priority optional cards are dropped (with their now-empty section
 * captions).  Returns number of visible slots. */
int vs_gui_nav_layout(const VSGuiNavEntry *entries, int count,
                      int sidebar_w, int win_h, int footer_reserve,
                      VSGuiNavSlot *slots_out);

/* Topbar quick-action buttons starting at start_x, vertically centered in
 * topbar_h, each height=28.  Returns x coordinate immediately after the last
 * button (plus trailing gap). */
int vs_gui_topbar_buttons(int start_x, int topbar_h, const int *widths, int count,
                          int gap, VSGuiRect *rects_out);

/* Clamp a modal dialog inside the window and below the topbar. */
void vs_gui_modal_rect(int desired_w, int desired_h, int win_w, int win_h,
                       int topbar_h, VSGuiRect *out);

/* Exact partition of [0, inner_w] into count columns with fixed gaps; cell idx
 * receives *off_out and *w_out such that off >= 0, off+w <= inner_w and cells
 * never overlap for 0 <= idx < count. */
void vs_gui_row_cell(int inner_w, int count, int gap, int idx, int *off_out, int *w_out);

/* Shared composer controls, measured from the available content rectangle.
 * Controls occupy a 30px-high row below the input. At normal desktop widths,
 * effort is 132px and Send is 76px, separated by 6px gaps; model takes the rest.
 * Smaller widths shrink controls without overlap; negative width becomes zero.
 * Output pointers may be NULL. Use these same rectangles for hit testing. */
void vs_gui_composer_controls(int x, int y, int width,
                              VSGuiRect *model, VSGuiRect *effort, VSGuiRect *send);

int vs_gui_rect_contains(VSGuiRect r, int px, int py);

#endif /* VS_GUI_LAYOUT_H */
