/* SPDX-License-Identifier: Unlicense */
#ifndef VIBESOLARIS_GUI_SCROLL_H
#define VIBESOLARIS_GUI_SCROLL_H

/* Pure geometry for blit (copy-scroll) of the GUI chat region.  All fields
   are y offsets relative to the top of the chat region.  The invariant the
   plan guarantees: the shifted region [shift_dst, shift_dst + shift_h) and
   the exposed band [band_top, band_bot) partition [0, bh) exactly, and every
   shifted pixel corresponds to old-frame content moved by -delta. */
typedef struct {
    int delta;      /* clamped scroll delta (pixels of content movement) */
    int shift_src;  /* source y of the preserved region */
    int shift_dst;  /* destination y of the preserved region */
    int shift_h;    /* height of the preserved region (0 = nothing to copy) */
    int band_top;   /* top of the band that must be redrawn */
    int band_bot;   /* bottom (exclusive) of the redraw band */
} VSGUIBlitPlan;

void vs_gui_blit_plan(int d, int bh, VSGUIBlitPlan *plan);

#endif
