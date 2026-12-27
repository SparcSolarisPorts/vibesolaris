#!/usr/bin/env python3
"""Exercise production frame dispatch and message viewport clipping headlessly."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / 'src/gui.c').read_text()


def function(signature):
    start = source.index(signature)
    # Skip forward declarations rather than capturing the next function body.
    while ';' in source[start:source.index('{', start)]:
        start = source.index(signature, start + len(signature))
    opening = source.index('{', start)
    depth = 1
    end = opening + 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end]


harness = r'''
#include <assert.h>
#include <stdio.h>
#define UI_TOPBAR_H 50
#define UI_COMPOSER_H 140
#define MODAL_NONE 0
#define None 0
#define Unsorted 0
typedef struct { short x,y; unsigned short width,height; } XRectangle;
typedef struct {
    int height,width,auto_scroll,scroll_y,painted_valid,painted_w,painted_h;
    int painted_scroll_y,painted_gen,content_gen,painted_overlay,modal,graph_open;
    void *dpy; int gc; char input[64];
} App;
static int frames, total = 1800, clipped, panels, scrollbars;
static XRectangle viewport;
static int maxi(int a,int b) { return a>b?a:b; }
static int sidebar_w(App *a) { (void)a; return 200; }
static int content_x(App *a,int *w) { *w=a->width-240; return 220; }
static int message_total_height(App *a,int w) { (void)a;(void)w;return total; }
static void full_paint(App *a) { (void)a; assert(!clipped); frames++; }
static void XSetClipRectangles(void *d,int gc,int x,int y,XRectangle *r,int n,int order) {
    (void)d;(void)gc;(void)x;(void)y;(void)order;
    assert(n==1); assert(!clipped); viewport=*r; clipped=1;
}
static void XSetClipMask(void *d,int gc,int mask) {
    (void)d;(void)gc;assert(mask==None);assert(clipped);clipped=0;
}
static void draw_messages_clip(App *a,int top,int bottom,int cx,int cw,int lo,int hi) {
    (void)cx;(void)cw;assert(clipped);assert(top==lo&&bottom==hi);
    assert(viewport.x==sidebar_w(a)); assert(viewport.y==top);
    assert(viewport.width==a->width-sidebar_w(a)); assert(viewport.height==bottom-top);
    panels++;
}
static void draw_scrollbar(App *a,int top,int bottom,int height) {
    (void)a;(void)top;(void)bottom;assert(clipped);assert(height==total);scrollbars++;
}
'''
tests = r'''
int main(void) {
    App a={0}; int i, before;
    a.width=1000; a.height=700;
    /* Identical frames must not switch to partial painting. */
    redraw(&a); redraw(&a); assert(frames==2);
    assert(a.painted_valid&&a.painted_w==1000&&a.painted_h==700);
    /* One-pixel scrolls, trace growth/collapse and resize all use full frames. */
    for(i=0;i<100;i++) {
        a.scroll_y=i; redraw(&a); assert(a.painted_scroll_y==i);
        a.content_gen++; total+=10; redraw(&a);
        a.scroll_y--; redraw(&a);
    }
    assert(frames==302);
    a.auto_scroll=1; redraw(&a);
    assert(a.scroll_y==total-(a.height-UI_COMPOSER_H+5-(UI_TOPBAR_H+10)));
    /* Collapsing a tall thinking panel clamps a manually scrolled viewport. */
    before=frames; total=10; redraw(&a);
    assert(a.scroll_y==0&&frames==before+1);
    total=1800; a.scroll_y=900; redraw(&a);
    total=100; before=frames; redraw(&a);
    assert(a.scroll_y==0&&frames==before+1);
    a.scroll_y=-100; a.height=800; redraw(&a); assert(a.scroll_y==0);
    a.modal=1; redraw(&a); assert(a.painted_overlay);
    a.modal=0; a.input[0]='/'; redraw(&a); assert(a.painted_overlay);
    a.input[0]=0; a.graph_open=1; redraw(&a); assert(a.painted_overlay);
    a.graph_open=0; redraw(&a); assert(!a.painted_overlay);
    draw_messages(&a,60,660,220,760); assert(!clipped&&panels==1&&scrollbars==1);
    before=panels;
    draw_messages(&a,60,60,220,760); assert(!clipped&&panels==before);
    a.width=200; draw_messages(&a,60,660,220,0); assert(!clipped&&panels==before);
    puts("GUI redraw and viewport clipping tests passed");
    return 0;
}
'''
with tempfile.TemporaryDirectory(prefix='gui-redraw-') as directory:
    src = Path(directory) / 'test.c'
    binary = Path(directory) / 'test'
    src.write_text(harness + function('static void draw_messages(App *a,') + '\n' +
                   function('static void redraw(App *a)') + tests)
    subprocess.run([os.environ.get('CC', 'cc'), '-std=c99', '-Wall', '-Wextra',
                    '-Werror', str(src), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
