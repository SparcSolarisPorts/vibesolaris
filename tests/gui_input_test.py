#!/usr/bin/env python3
"""Headless composer viewport regression using the production GUI functions.

Compile the real viewport, painter and hit test with deterministic monospace
wrapping/metrics, without requiring X11. Run: python3 tests/gui_input_test.py
"""
from pathlib import Path
import os
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / "src/gui.c").read_text()


def function(signature):
    start = source.index(signature)
    end = source.index("\n}", start) + 2
    return source[start:end] + "\n"


limit = re.search(r"#define\s+UI_INPUT_MAX\s+([^\n]+)", source).group(1)
harness = r'''
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#define SEL_INPUT 1
typedef struct { int ascent; } XFontStruct;
typedef struct {
    char input[UI_INPUT_MAX]; size_t input_len, input_cursor;
    XFontStruct *font;
    int input_scroll_row, input_scroll_manual, height, attachment_count;
    int input_scroll_x, input_scroll_y, input_scroll_h, input_scroll_thumb_h;
    int input_scroll_max, input_scroll_dragging, input_scroll_grab;
    int modal, graph_open, dirty, painted_valid;
    struct { int kind; } selection;
    struct { unsigned long muted, text; } c;
} App;
static int ui_attachment_count(const App *a) { return a->attachment_count; }
static char painted[16][1024];
static int painted_count, caret_count, caret_x, caret_y;
static int selection_bounds(App *a,size_t *lo,size_t *hi) {
    (void)a; *lo=0; *hi=1; return 1;
}
static int text_width_n(App *a,XFontStruct *f,const char *s,size_t n) {
    (void)a; (void)f; (void)s; return (int)n;
}
static void draw_caret(App *a,int x,int y) {
    (void)a; caret_count++; caret_x=x; caret_y=y;
}
static void draw_text(App *a,XFontStruct *f,unsigned long c,int x,int y,const char *s) {
    (void)a; (void)f; (void)c; (void)x; (void)y;
    assert(painted_count<16); snprintf(painted[painted_count++],1024,"%s",s);
}
static void draw_selection_span(App *a,XFontStruct *f,int x,int y,const char *s,size_t off,size_t lo,size_t hi) {
    (void)a; (void)f; (void)x; (void)y; (void)s; (void)off; (void)lo; (void)hi;
}
/* ASCII metrics leave production wrapping and viewport control flow intact. */
static size_t utf8_next(const char *s,size_t len,size_t n) {
    (void)s; return n<len?n+1:len;
}
static size_t utf8_floor(const char *s,size_t len,size_t n) {
    (void)s; return n<len?n:len;
}
static size_t line_offset_for_x(App *a,XFontStruct *f,const char *s,int x) {
    size_t n=strlen(s); (void)a; (void)f;
    return x<0?0:((size_t)x>n?n:(size_t)x);
}
'''
tests = r'''
static void reset(void) { painted_count=caret_count=0; caret_x=caret_y=-1; }
static void input(App *a,const char *s,size_t cursor) {
    snprintf(a->input,sizeof(a->input),"%s",s); a->input_len=strlen(a->input);
    a->input_cursor=cursor; a->selection.kind=0;
    a->input_scroll_row=0; a->input_scroll_manual=0; reset();
}
/* Match production's five-row composer, or two rows below attachments. */
static int rows(const App *a) { return a->attachment_count ? 2 : 5; }
static int baseline(const App *a) { return a->height-190+(a->attachment_count ? 91 : 27); }
static void paint(App *a,int width) {
    reset(); draw_input_text(a,48,baseline(a),width,rows(a));
}
static size_t click_row(App *a,int x,int row,int width) {
    return input_offset_at(a,48+x,baseline(a)-a->font->ascent+row*19+1,0,width+62);
}
static size_t click(App *a,int x,int width) { return click_row(a,x,0,width); }
int main(void) {
    App a={0}; XFontStruct font={10}; size_t i; int row;
    a.font=&font; a.height=720;
    input(&a,"",0); paint(&a,4);
    assert(caret_count==1 && caret_x==48 && click(&a,0,4)==0);
    input(&a,"abcdefghijklmnopqrstuvwxABCDEFGH",1); paint(&a,4);
    assert(painted_count==5 && !strcmp(painted[0],"abcd"));
    assert(caret_count==1 && caret_x==50 && caret_y==baseline(&a));
    for(row=0;row<5;row++) {
        assert(click_row(&a,2,row,4)==(size_t)(row*4+2));
        assert(click_row(&a,-10,row,4)==(size_t)(row*4));
        assert(click_row(&a,100,row,4)==(size_t)(row*4+4));
    }
    assert(click_row(&a,0,-10,4)==0 && click_row(&a,0,100,4)==16);
    a.input_cursor=a.input_len; paint(&a,4);
    assert(a.input_scroll_row==3 && !strcmp(painted[0],"mnop"));
    assert(caret_count==1 && caret_y==baseline(&a)+4*19 && caret_x==53);
    assert(click_row(&a,2,4,4)==30);
    /* Match wheel's manual mode: moving the viewport must not follow the caret. */
    a.input_scroll_manual=1; a.input_scroll_row-=3; paint(&a,4);
    assert(a.input_scroll_row==0 && !strcmp(painted[0],"abcd") && caret_count==0);
    assert(click_row(&a,2,3,4)==14 && a.input_scroll_manual==1);
    a.input_scroll_row=99999; paint(&a,4);
    assert(a.input_scroll_row==3 && caret_count==1);
    a.input_scroll_row=-999; paint(&a,4);
    assert(a.input_scroll_row==0 && caret_count==0);
    /* Editing/navigation clears manual mode, restoring caret-follow in either direction. */
    a.input_scroll_manual=0; paint(&a,4);
    assert(a.input_scroll_row==3 && caret_count==1);
    a.input_cursor=4; paint(&a,4);
    assert(a.input_scroll_row==1 && caret_count==1 && caret_y==baseline(&a));
    assert(click(&a,0,4)==4);
    /* Attachments use exactly two rows and a different vertical origin. */
    a.attachment_count=1;
    input(&a,"abcdefghijklmnop",9); paint(&a,4);
    assert(painted_count==2 && !strcmp(painted[0],"efgh") && !strcmp(painted[1],"ijkl"));
    assert(caret_count==1 && caret_y==baseline(&a)+19 && caret_x==50);
    assert(click_row(&a,2,0,4)==6 && click_row(&a,2,1,4)==10);
    assert(click_row(&a,0,100,4)==8);
    a.attachment_count=0;
    input(&a,"ab\n",3); paint(&a,4);
    assert(painted_count==2 && !strcmp(painted[0],"ab") && !strcmp(painted[1],""));
    assert(caret_count==1 && caret_x==49 && caret_y==baseline(&a)+19);
    assert(click_row(&a,0,1,4)==3 && click_row(&a,100,0,4)==2);
    input(&a,"\n\n",1); paint(&a,4);
    assert(painted_count==3 && caret_count==1 && caret_y==baseline(&a)+19);
    assert(click_row(&a,0,0,4)==0 && click_row(&a,0,1,4)==1 && click_row(&a,0,2,4)==2);
    /* No 64-row cap or eight-row retention: exercise the full 8192-byte buffer. */
    assert(sizeof(a.input)==8192);
    for(i=0;i<sizeof(a.input)-1;i++)a.input[i]=(char)('a'+i%26);
    a.input[i]=0; a.input_len=i; a.input_cursor=i; paint(&a,1);
    assert(painted_count==5 && caret_count==1 && painted[4][0]==a.input[i-1]);
    assert(click_row(&a,0,4,1)==i-1 && click_row(&a,2,4,1)==i);
    a.input_cursor=17; paint(&a,1);
    assert(painted[0][0]==a.input[17] && caret_count==1 && click(&a,0,1)==17);
    /* Deleting most of a scrolled input must clamp the viewport immediately,
       repaint only surviving text, and keep the new caret on screen. */
    a.input_len=3; a.input_cursor=3; a.input[3]=0;
    a.input_scroll_manual=0; paint(&a,1);
    assert(a.input_scroll_row==0 && painted_count==3 && caret_count==1);
    assert(!strcmp(painted[0],"a") && !strcmp(painted[2],"c"));
    assert(caret_y==baseline(&a)+2*19);
    /* A shortened buffer also clamps a manually scrolled viewport. */
    a.input_scroll_manual=1; a.input_scroll_row=100; paint(&a,1);
    assert(a.input_scroll_row==0 && painted_count==3 && caret_count==1);
    input(&a,"",0); paint(&a,1);
    assert(a.input_scroll_row==0 && a.input_scroll_manual==0 && caret_count==1);
    input(&a,"abcdefghijklmnopqrstuvwx",17); paint(&a,1);
    a.selection.kind=SEL_INPUT; paint(&a,1);
    /* Caret-follow exposes the five rows ending at row 17 (rows 13..17).
       Selecting text suppresses the caret without shifting that viewport. */
    assert(caret_count==0 && a.input_scroll_row==13 && painted[0][0]==a.input[13]);
    /* Thumb dragging preserves manual scrolling and clamps beyond the track. */
    a.input_scroll_x=500; a.input_scroll_y=100; a.input_scroll_h=95;
    a.input_scroll_thumb_h=19; a.input_scroll_max=20; a.input_scroll_row=0;
    assert(!input_scrollbar_press(&a,490,110));
    assert(!input_scrollbar_press(&a,500,99));
    assert(!input_scrollbar_press(&a,500,195));
    a.modal=1; assert(!input_scrollbar_press(&a,500,110)); a.modal=0;
    a.graph_open=1; assert(!input_scrollbar_press(&a,500,110)); a.graph_open=0;
    a.painted_valid=1; a.dirty=0;
    assert(input_scrollbar_press(&a,500,110) && a.input_scroll_grab==10);
    assert(a.input_scroll_dragging && a.input_scroll_manual && a.dirty && !a.painted_valid);
    assert(input_scrollbar_motion(&a,1000) && a.input_scroll_row==20);
    assert(input_scrollbar_motion(&a,-1000) && a.input_scroll_row==0);
    a.input_scroll_dragging=0; assert(!input_scrollbar_motion(&a,150));
    /* Clicking the track centers the thumb and starts a drag. */
    assert(input_scrollbar_press(&a,500,194));
    assert(a.input_scroll_grab==9 && a.input_scroll_row==20);
    a.input_scroll_dragging=0; a.input_scroll_max=0;
    assert(!input_scrollbar_press(&a,500,110));
    a.input_scroll_max=20; a.input_scroll_thumb_h=a.input_scroll_h;
    assert(!input_scrollbar_press(&a,500,110));
    puts("GUI input viewport and interactive scrollbar regressions passed"); return 0;
}
'''
functions = "\n".join(function(signature) for signature in (
    "static int wrap_line(",
    "static const char *input_visible_start(",
    "static void draw_input_text(",
    "static size_t input_offset_at(",
    "static int input_scrollbar_motion(",
    "static int input_scrollbar_press(",
))
with tempfile.TemporaryDirectory(prefix="vs-gui-input-") as directory:
    cfile = Path(directory) / "gui_input.c"
    binary = Path(directory) / "gui_input"
    cfile.write_text("#define UI_INPUT_MAX " + limit + "\n" + harness + functions + tests)
    subprocess.run([os.environ.get("CC", "cc"), "-std=c99", "-Wall", "-Wextra", "-Werror", str(cfile), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
