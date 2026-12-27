#!/usr/bin/env python3
"""Compile production attachment card paint/hit geometry with headless X11 stubs."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / "src/gui_attachments.inc").read_text()
harness = r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
typedef struct {
    int height, count;
    void *dpy, *gc, *small;
    unsigned long canvas;
    struct { unsigned long muted, text, soft, border; } c;
    struct { struct { int is_image; char path[256]; } attachments[64]; } ctx;
} App;
static struct { int x,y,w,h; } cards[64];
static int card_count, label_count;
static int ui_attachment_count(App *a) { return a->count; }
static const char *base_name(const char *s) {
    const char *p=strrchr(s,'/'); return p?p+1:s;
}
static void fill_round(App *a,int x,int y,int w,int h,int r,unsigned long c) {
    (void)a; (void)r; (void)c; assert(card_count<64);
    cards[card_count].x=x; cards[card_count].y=y;
    cards[card_count].w=w; cards[card_count++].h=h;
}
static void stroke_round(App *a,int x,int y,int w,int h,int r,unsigned long c) {
    (void)a; (void)x; (void)y; (void)w; (void)h; (void)r; (void)c;
}
static void draw_text(App *a,void *f,unsigned long c,int x,int y,const char *s) {
    (void)a; (void)f; (void)c; (void)x; (void)y; assert(s[0]); label_count++;
}
static void draw_ellipsis(App *a,void *f,unsigned long c,int x,int y,int w,const char *s) {
    assert(w>0); draw_text(a,f,c,x,y,s);
}
static void XSetForeground(void *dpy,void *gc,unsigned long c) {
    (void)dpy; (void)gc; (void)c;
}
static void XDrawLine(void *dpy,unsigned long canvas,void *gc,int x1,int y1,int x2,int y2) {
    (void)dpy; (void)canvas; (void)gc; (void)x1; (void)y1; (void)x2; (void)y2;
}
'''
tests = r'''
int main(void) {
    App a={0}; int count,width,i,j,px,py,shown,expected,cx=100,cw;
    a.height=800;
    for(i=0;i<64;i++) {
        snprintf(a.ctx.attachments[i].path,256,"/tmp/attachment_%d.txt",i);
        a.ctx.attachments[i].is_image=i%2;
    }
    /* Sweep all threshold widths and attachment counts, including an empty row,
       an impossibly narrow composer, one-slot overflow, and a full row. */
    for(count=0;count<=64;count++) for(width=-1;width<=601;width++) {
        AttachmentCardLayout layout=attachment_card_layout(count,width);
        a.count=count; card_count=label_count=0; cw=width+26;
        shown=draw_attachment_chips(&a,cx+13,a.height-190+9,width);
        assert(shown==layout.shown);
        assert(card_count==layout.shown+(layout.hidden>0));
        assert(label_count==3*card_count);
        for(i=0;i<card_count;i++) {
            assert(cards[i].w==64 && cards[i].h==64);
            assert(cards[i].x>=cx+13 && cards[i].x+64<=cx+13+width);
            assert(cards[i].y==a.height-190+9);
            assert(cards[i].y+64<a.height-190+91-10);
            /* The visible card body is not a destructive hit; the explicit x is.
               The overflow tile removes the next hidden item at any point. */
            expected=i<shown?-1:shown;
            assert(chip_at(&a,cards[i].x+10,cards[i].y+30,cx,cw)==expected);
            assert(chip_at(&a,cards[i].x+54,cards[i].y+10,cx,cw)==i);
            assert(chip_at(&a,cards[i].x+64,cards[i].y+10,cx,cw)==-1);
            assert(chip_at(&a,cards[i].x+54,cards[i].y-1,cx,cw)==-1);
            assert(chip_at(&a,cards[i].x+54,cards[i].y+64,cx,cw)==-1);
        }
    }
    /* Exhaustive per-pixel draw/hit equivalence for a representative overflow
       row; includes spacing, title area, removal target edges and old chip y. */
    a.count=12; cw=300; card_count=label_count=0;
    shown=draw_attachment_chips(&a,cx+13,a.height-190+9,cw-26);
    for(py=600;py<800;py++) for(px=cx;px<cx+cw;px++) {
        expected=-1;
        for(j=0;j<card_count;j++) {
            int x=cards[j].x,y=cards[j].y;
            if(j<shown) { x+=44; if(px>=x && px<x+20 && py>=y && py<y+20) expected=j; }
            else if(px>=x && px<x+64 && py>=y && py<y+64) expected=shown;
        }
        assert(chip_at(&a,px,py,cx,cw)==expected);
    }
    /* Repeated overflow removal eventually exposes the final normal cards. */
    a.count=64; cw=170;
    while(a.count>2) {
        assert(chip_at(&a,cx+13+72+30,a.height-190+9+30,cx,cw)==1);
        a.count--;
    }
    assert(chip_at(&a,cx+13+72+30,a.height-190+9+30,cx,cw)==-1);
    puts("GUI attachment card regressions passed"); return 0;
}
'''
with tempfile.TemporaryDirectory(prefix="vs-gui-attachments-") as directory:
    cfile = Path(directory) / "gui_attachments.c"
    binary = Path(directory) / "gui_attachments"
    cfile.write_text(harness + source + tests)
    subprocess.run([os.environ.get("CC", "cc"), "-std=c99", "-Wall", "-Wextra", "-Werror", str(cfile), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
