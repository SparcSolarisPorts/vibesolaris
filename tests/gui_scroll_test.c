/* SPDX-License-Identifier: Unlicense */
#include "../src/gui_scroll.h"
#include <stdio.h>
#include <string.h>

static int failures=0;
static void check(int ok,const char *name)
{
    if(ok)printf("ok: %s\n",name);
    else {printf("FAIL: %s\n",name);failures++;}
}

static int plan_is(const VSGUIBlitPlan *p,int delta,int src,int dst,int sh,int bt,int bb)
{
    return p->delta==delta && p->shift_src==src && p->shift_dst==dst &&
           p->shift_h==sh && p->band_top==bt && p->band_bot==bb;
}

int main(void)
{
    VSGUIBlitPlan p;
    int bh=100, d;

    /* Degenerate inputs. */
    memset(&p,0x7f,sizeof(p));
    vs_gui_blit_plan(0,bh,&p);
    check(plan_is(&p,0,0,0,0,0,0),"zero delta does nothing");
    vs_gui_blit_plan(10,0,&p);
    check(plan_is(&p,0,0,0,0,0,0),"zero-height region does nothing");
    vs_gui_blit_plan(-10,-5,&p);
    check(plan_is(&p,0,0,0,0,0,0),"negative height does nothing");

    /* Content moving up (scrolling down). */
    vs_gui_blit_plan(10,bh,&p);
    check(plan_is(&p,10,10,0,90,90,100),"d>0 preserves lower rows, exposes bottom band");
    /* Content moving down (scrolling up). */
    vs_gui_blit_plan(-10,bh,&p);
    check(plan_is(&p,-10,0,10,90,0,10),"d<0 preserves upper rows, exposes top band");

    /* Oversized deltas clamp to a full-region redraw. */
    vs_gui_blit_plan(250,bh,&p);
    check(plan_is(&p,100,100,0,0,0,100),"d>bh clamps to full redraw band");
    vs_gui_blit_plan(-250,bh,&p);
    check(plan_is(&p,-100,0,100,0,0,100),"d<-bh clamps to full redraw band");

    /* Boundary: one-pixel scroll. */
    vs_gui_blit_plan(1,bh,&p);
    check(plan_is(&p,1,1,0,99,99,100),"d=1 shifts all but one row");
    vs_gui_blit_plan(-1,bh,&p);
    check(plan_is(&p,-1,0,1,99,0,1),"d=-1 shifts all but one row");

    /* Partition invariant across every delta: shifted rows and the redraw
       band exactly tile [0,bh), and the shift offset matches the delta. */
    {
        int all_ok=1;
        for(d=-bh-5;d<=bh+5;d++){
            vs_gui_blit_plan(d,bh,&p);
            if(p.shift_dst-p.shift_src!=-p.delta)all_ok=0;
            if(p.shift_h<0||p.band_top<0||p.band_bot>bh)all_ok=0;
            if(p.band_bot-p.band_top!= (p.delta? (p.delta>0?p.delta:-p.delta) : 0))all_ok=0;
            if(p.delta==0){if(p.shift_h!=0||p.band_top!=0||p.band_bot!=0)all_ok=0;}
            else{
                int ad=p.delta>0?p.delta:-p.delta;
                /* preserved region has height bh-|delta| and moves by -delta */
                if(p.shift_h!=bh-ad)all_ok=0;
                if(p.shift_dst-p.shift_src!=-p.delta)all_ok=0;
                if(p.delta>0){
                    /* band sits at the bottom edge above nothing: [shift_h, bh) */
                    if(p.shift_dst!=0||p.band_top!=p.shift_h||p.band_bot!=bh)all_ok=0;
                }else{
                    /* band sits at the top edge: [0, shift_dst) */
                    if(p.shift_src!=0||p.band_top!=0||p.band_bot!=p.shift_dst)all_ok=0;
                }
            }
        }
        check(all_ok,"shift region and band tile [0,bh) for every delta");
    }

    /* Larger region, wheel-tick sized delta. */
    vs_gui_blit_plan(72,800,&p);
    check(plan_is(&p,72,72,0,728,728,800),"typical wheel tick on an 800px chat region");

    if(failures){printf("%d FAILURES\n",failures);return 1;}
    printf("all gui scroll tests passed\n");
    return 0;
}
