/* SPDX-License-Identifier: Unlicense */
#include "gui_scroll.h"

void vs_gui_blit_plan(int d, int bh, VSGUIBlitPlan *plan)
{
    if (!plan) return;
    plan->delta = 0;
    plan->shift_src = 0;
    plan->shift_dst = 0;
    plan->shift_h = 0;
    plan->band_top = 0;
    plan->band_bot = 0;
    if (bh <= 0 || d == 0) return;
    if (d > bh) d = bh;
    if (d < -bh) d = -bh;
    plan->delta = d;
    if (d > 0) {
        /* Content moves up: preserve the lower bh-d rows, expose the bottom. */
        plan->shift_src = d;
        plan->shift_dst = 0;
        plan->shift_h = bh - d;
        plan->band_top = bh - d;
        plan->band_bot = bh;
    } else {
        /* Content moves down: preserve the upper bh+d rows, expose the top. */
        plan->shift_src = 0;
        plan->shift_dst = -d;
        plan->shift_h = bh + d;
        plan->band_top = 0;
        plan->band_bot = -d;
    }
}
