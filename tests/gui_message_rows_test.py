#!/usr/bin/env python3
"""Compile production markdown row/draw/hit-test functions without an X server.

Deterministic fonts have different, non-unit pixel metrics. Drawing calls are
recorded so selection geometry and hit testing can be compared with glyphs.
Run: python3 tests/gui_message_rows_test.py
"""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / "src/gui.c").read_text()

def extract(name, following):
    start = source.index(name)
    return source[start:source.index(following, start)]

functions = extract("static int md_compute_rows(", "\nstatic int md_message_height(")
functions += extract("static void md_draw_message(", "\nstatic size_t md_offset_at(")
functions += extract("static size_t md_offset_at(", "\nstatic void free_messages(")
harness = r'''
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#define GUI_MD_MAX_SLICES 32
#define GUI_MD_MAX_LINES 16
#define GUI_MD_MAX_ROWS 32
#define VS_MD_LINE_HEADING 1
#define VS_MD_LINE_QUOTE 2
#define VS_MD_LINE_HR 3
#define VS_MD_LINE_CODE 4
#define VS_MD_LINE_LIST 5
#define VS_MD_RUN_BOLD 1
#define VS_MD_RUN_CODE 2
#define SEL_MESSAGE 1
typedef struct { int ascent, descent, pixels; } XFontStruct;
typedef struct { const char *text; int len, raw_off, style; } VSMDRun;
typedef struct {
    int kind, level, run_count, ordered, number, blank_before;
    VSMDRun runs[16];
} VSMDLine;
typedef struct {
    XFontStruct *font, *bold, *small;
    void *dpy; int gc, canvas;
    struct { unsigned long border, soft, accent, muted, selection; } c;
    struct { int kind, message_index; } selection;
} App;
typedef struct { const VSMDRun *run; int off, len; } MDSlice;
typedef struct { MDSlice slices[GUI_MD_MAX_SLICES]; int count, h, xoff, raw_start; } MDRow;
static VSMDLine fixture, scratch[GUI_MD_MAX_LINES];
static struct { int x, y; XFontStruct *font; char text[128]; } glyphs[64];
static struct { int x, y; unsigned int w, h; } selections[64];
static int glyph_count, selection_count;
static unsigned long foreground;
static int maxi(int a, int b) { return a > b ? a : b; }
static size_t utf8_next(const char *s, size_t len, size_t pos) {
    if (pos >= len) return len;
    pos++;
    while (pos < len && ((unsigned char)s[pos] & 0xc0) == 0x80) pos++;
    return pos;
}
static size_t utf8_floor(const char *s, size_t len, size_t pos) {
    if (pos > len) pos = len;
    while (pos > 0 && pos < len && ((unsigned char)s[pos] & 0xc0) == 0x80) pos--;
    return pos;
}
static int text_width_n(App *a, XFontStruct *f, const char *t, size_t n) {
    size_t p = 0; int width = 0; (void)a;
    while (p < n) { p = utf8_next(t, n, p); width += f->pixels; }
    return width;
}
static XFontStruct *md_font_for(App *a, const VSMDRun *r) {
    return r->style == VS_MD_RUN_BOLD ? a->bold : r->style == VS_MD_RUN_CODE ? a->small : a->font;
}
static int md_row_height(const VSMDLine *ln, int h) {
    if (ln->kind == VS_MD_LINE_CODE) return h - 4;
    if (ln->kind == VS_MD_LINE_HEADING) return h + (ln->level <= 1 ? 8 : ln->level == 2 ? 6 : 2);
    if (ln->kind == VS_MD_LINE_HR) return h - 6;
    return h;
}
static int md_line_avail(const VSMDLine *ln, int w) { return w - (ln->kind == VS_MD_LINE_QUOTE ? ln->level * 12 : 0); }
static int md_prefix_width(App *a, const VSMDLine *ln, XFontStruct *f) { (void)a; (void)ln; return f->pixels * 2; }
static VSMDLine *md_lines_scratch(void) { return scratch; }
static int vs_markdown_layout(const char *s, VSMDLine *out, int cap) { (void)s; assert(cap > 0); out[0] = fixture; return 1; }
static int selection_bounds(App *a, size_t *lo, size_t *hi) { (void)a; *lo = 0; *hi = 10000; return 1; }
static void XSetForeground(void *d, int gc, unsigned long c) { (void)d; (void)gc; foreground = c; }
static void XDrawLine(void *d, int c, int gc, int x, int y, int x1, int y1) {
    (void)d; (void)c; (void)gc; (void)x; (void)y; (void)x1; (void)y1;
}
static void XFillRectangle(void *d, int c, int gc, int x, int y, unsigned int w, unsigned int h) {
    (void)d; (void)c; (void)gc;
    if (foreground == 99) {
        assert(selection_count < 64);
        selections[selection_count].x = x; selections[selection_count].y = y;
        selections[selection_count].w = w; selections[selection_count++].h = h;
    }
}
static void draw_text(App *a, XFontStruct *f, unsigned long c, int x, int y, const char *t) {
    (void)a; (void)c; assert(glyph_count < 64);
    glyphs[glyph_count].x = x; glyphs[glyph_count].y = y;
    glyphs[glyph_count].font = f;
    snprintf(glyphs[glyph_count++].text, 128, "%s", t);
}
'''
tests = r'''
static VSMDLine line(const char *s) {
    VSMDLine ln = {0}; ln.run_count = 1; ln.runs[0].text = s;
    ln.runs[0].len = (int)strlen(s); return ln;
}
static void check_draw(App *a, VSMDLine ln, int maxw, int expected_rows) {
    MDRow rows[32]; int n, r, top = 100;
    fixture = ln; glyph_count = selection_count = 0;
    n = md_compute_rows(a, &ln, md_line_avail(&ln, maxw), 20, rows, 32);
    assert(n == expected_rows);
    md_draw_message(a, 0, a->font, 0, 50, top, maxw, 20, 0, 1000, "fixture");
    assert(glyph_count == n && selection_count == n);
    if (ln.blank_before) top += 8;
    for (r = 0; r < n; r++) {
        XFontStruct *f = glyphs[r].font;
        int rh = rows[r].h;
        assert(glyphs[r].y == top + rh - f->descent - (rh - 20) / 2);
        assert(selections[r].y == glyphs[r].y - f->ascent - 1);
        assert(selections[r].h == (unsigned int)(f->ascent + f->descent + 2));
        assert(selections[r].x == glyphs[r].x);
        assert(selections[r].w == (unsigned int)text_width_n(a, f, glyphs[r].text, strlen(glyphs[r].text)));
        /* Both edges of each row must map to the row actually drawn there. */
        assert(md_offset_at(a, "fixture", maxw, 50, 100, glyphs[r].x, top, 20) == (size_t)rows[r].raw_start);
        assert(md_offset_at(a, "fixture", maxw, 50, 100, glyphs[r].x, top + rh - 1, 20) == (size_t)rows[r].raw_start);
        top += rh;
    }
}
int main(void) {
    XFontStruct normal = {12, 4, 1}, bold = {16, 5, 2}, code = {9, 3, 8};
    App a = {0}; MDRow rows[8]; VSMDLine ln; int n;
    a.font = &normal; a.bold = &bold; a.small = &code;
    a.selection.kind = SEL_MESSAGE; a.c.selection = 99;
    memset(rows, 0x5a, sizeof(rows)); ln = line("hello");
    n = md_compute_rows(&a, &ln, 80, 20, rows, 8);
    assert(n == 1 && rows[0].count == 1);
    assert(rows[0].slices[0].off == 0 && rows[0].slices[0].len == 5);
    ln = line("one two three");
    n = md_compute_rows(&a, &ln, 7, 20, rows, 8);
    assert(n == 3);
    assert(rows[0].slices[0].off == 0 && rows[0].slices[0].len == 4);
    assert(rows[1].slices[0].off == 4 && rows[1].slices[0].len == 4);
    assert(rows[2].slices[0].off == 8 && rows[2].slices[0].len == 5);
    check_draw(&a, ln, 7, 3);
    n = md_compute_rows(&a, &ln, 7, 20, rows, 1);
    assert(n == 1 && rows[0].count == 1 && rows[0].slices[0].len == 4);
    ln = line(""); n = md_compute_rows(&a, &ln, 7, 20, rows, 8);
    assert(n == 1 && rows[0].count == 0 && rows[0].h == 20);
    assert(md_compute_rows(&a, &ln, 7, 20, rows, 0) == 0);
    ln = line("first "); ln.run_count = 2;
    ln.runs[1].text = "second"; ln.runs[1].len = 6; ln.runs[1].raw_off = 6;
    n = md_compute_rows(&a, &ln, 7, 20, rows, 8);
    assert(n == 2 && rows[0].count == 1 && rows[1].count == 1);
    assert(rows[1].slices[0].run == &ln.runs[1] && rows[1].slices[0].len == 6);
    ln = line("heading two three"); ln.kind = VS_MD_LINE_HEADING;
    ln.blank_before = 1; check_draw(&a, ln, 18, 2);
    assert(glyphs[0].font == &bold);
    ln = line("quote"); ln.kind = VS_MD_LINE_QUOTE; ln.level = 2;
    n = md_compute_rows(&a, &ln, 80, 20, rows, 8);
    assert(n == 1 && rows[0].count == 1 && rows[0].xoff == 24);
    check_draw(&a, ln, 80, 1);
    /* Fenced code uses the small font even when parser run style is plain. */
    ln = line("abcdefghij"); ln.kind = VS_MD_LINE_CODE; ln.runs[0].raw_off = 4;
    n = md_compute_rows(&a, &ln, 64, 20, rows, 8);
    assert(n == 3 && rows[0].slices[0].len == 4 && rows[2].slices[0].len == 2);
    check_draw(&a, ln, 64, 3); assert(glyphs[0].font == &code);
    fixture = ln;
    assert(md_offset_at(&a, "fixture", 64, 50, 100, 71, 101, 20) == 5);
    /* Three-byte and four-byte characters must stay whole at pixel wraps. */
    ln = line("\xe7\x95\x8c\xf0\x9f\x99\x82" "ab" "\xe7\x95\x8c");
    ln.kind = VS_MD_LINE_CODE;
    n = md_compute_rows(&a, &ln, 64, 20, rows, 8);
    assert(n == 2 && rows[0].slices[0].len == 9 && rows[1].slices[0].off == 9);
    check_draw(&a, ln, 64, 2);
    /* Oversized single glyph still makes progress without splitting UTF-8. */
    code.pixels = 40;
    n = md_compute_rows(&a, &ln, 64, 20, rows, 8);
    assert(n == 5 && rows[0].slices[0].len == 3 && rows[1].slices[0].len == 4);
    check_draw(&a, ln, 64, 5);
    puts("GUI message row/draw/hit-test regressions passed");
    return 0;
}
'''
with tempfile.TemporaryDirectory(prefix="vs-gui-message-") as directory:
    cfile = Path(directory) / "message_rows.c"
    binary = Path(directory) / "message_rows"
    cfile.write_text(harness + functions + tests)
    subprocess.run([os.environ.get("CC", "cc"), "-std=c99", "-Wall", "-Wextra", "-Werror", str(cfile), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
