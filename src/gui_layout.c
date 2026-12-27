/* SPDX-License-Identifier: Unlicense */
#include "gui_layout.h"
#include <stddef.h>

static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }

int vs_gui_rect_contains(VSGuiRect r, int px, int py)
{
    return r.w > 0 && r.h > 0 && px >= r.x && px < r.x + r.w && py >= r.y && py < r.y + r.h;
}

/* Effective priority of an entry: section headers are kept if any non-dropped
 * child of theirs survives. */
static int entry_min_height(const VSGuiNavEntry *e)
{
    if (e->is_section) return 18;
    if (e->value && e->value[0]) return 32;
    return 24;
}

static int entry_pref_height(const VSGuiNavEntry *e, int compact)
{
    if (e->is_section) return compact ? 22 : 26;
    if (e->action == VS_GUI_ACT_NEW_CHAT) return compact ? 34 : 40;
    if (e->value && e->value[0]) return compact ? 40 : 44;
    return compact ? 28 : 32;
}

static int total_needed(const VSGuiNavEntry *entries, const int *pref, const int *vis,
                        int count, int gap_after_section)
{
    int i, total = 0;
    for (i = 0; i < count; i++) {
        if (!vis[i]) continue;
        if (entries[i].is_section && total > 0) total += gap_after_section;
        total += pref[i];
        if (!entries[i].is_section) total += 4; /* inter-card breathing room */
    }
    return total;
}

/* Mark visible[i]=0 for lowest-priority non-section cards until predicate says
 * stop; hide section captions whose section ended up with zero visible cards. */
static void drop_lowest_priority(const VSGuiNavEntry *entries, int count, int *vis, int max_priority)
{
    int i, best = -1, best_prio = max_priority + 1;
    for (i = 0; i < count; i++) {
        if (!vis[i] || entries[i].is_section) continue;
        if (entries[i].action == VS_GUI_ACT_NEW_CHAT) continue; /* never drop New chat */
        if (entries[i].priority < best_prio) { best_prio = entries[i].priority; best = i; }
    }
    if (best >= 0 && best_prio <= max_priority) vis[best] = 0;

    /* Hide orphaned section captions. */
    for (i = 0; i < count; i++) {
        if (!entries[i].is_section || !vis[i]) continue;
        {
            int j, any = 0;
            for (j = i + 1; j < count && !entries[j].is_section; j++)
                if (vis[j]) { any = 1; break; }
            if (!any) vis[i] = 0;
        }
    }
}

int vs_gui_nav_layout(const VSGuiNavEntry *entries, int count,
                      int sidebar_w, int win_h, int footer_reserve,
                      VSGuiNavSlot *slots_out)
{
    int vis[64], pref[64];
    int i, compact, avail_h, top_y, guard, visible_count = 0, y, gap_after_section;

    if (!entries || !slots_out || count <= 0 || count > 64) return 0;
    for (i = 0; i < count; i++) {
        slots_out[i].visible = 0;
        slots_out[i].rect.x = slots_out[i].rect.y = slots_out[i].rect.w = slots_out[i].rect.h = 0;
    }
    if (sidebar_w < 80 || win_h < 160) return 0;

    compact = (win_h <= 800 || sidebar_w < 210);
    top_y = compact ? 8 : 12;
    avail_h = (win_h - (footer_reserve > 0 ? footer_reserve : 60)) - top_y;
    if (avail_h < 80) return 0;

    for (i = 0; i < count; i++) {
        vis[i] = 1;
        pref[i] = entry_pref_height(&entries[i], compact);
    }
    gap_after_section = compact ? 4 : 10;

    /* 1. Shrink preferred heights toward minimums first (keeps every control). */
    for (guard = 0; guard < 200 && total_needed(entries, pref, vis, count, gap_after_section) > avail_h; guard++) {
        int changed = 0;
        for (i = 0; i < count; i++) {
            int mh = entry_min_height(&entries[i]);
            if (vis[i] && pref[i] > mh) { pref[i]--; changed = 1; }
        }
        if (!changed) break;
    }

    /* 2. Still too tall: drop lowest-priority optional cards until it fits. */
    for (guard = 0; guard < count + 2 && total_needed(entries, pref, vis, count, gap_after_section) > avail_h; guard++) {
        int before = 0, after = 0, j;
        for (j = 0; j < count; j++) if (vis[j]) before++;
        drop_lowest_priority(entries, count, vis, 1000);
        for (j = 0; j < count; j++) if (vis[j]) after++;
        if (before == after) break;
    }

    /* 3. Assign non-overlapping rects. */
    {
        int x = (sidebar_w < 200) ? 8 : 10;
        int w = sidebar_w - 2 * x;
        y = top_y;
        for (i = 0; i < count; i++) {
            if (!vis[i]) continue;
            if (entries[i].is_section && y > top_y) y += gap_after_section;
            slots_out[i].visible = 1;
            slots_out[i].is_section = entries[i].is_section;
            slots_out[i].action = entries[i].action;
            slots_out[i].two_line = (!entries[i].is_section && entries[i].value && entries[i].value[0]) ? 1 : 0;
            slots_out[i].rect.x = x;
            slots_out[i].rect.y = y;
            slots_out[i].rect.w = imax(20, w);
            slots_out[i].rect.h = imax(12, pref[i]);
            y += pref[i];
            if (!entries[i].is_section) y += 4;
            visible_count++;
        }
        (void)total_needed(entries, pref, vis, count, gap_after_section);
    }
    (void)imin(0, 0);
    return visible_count;
}

int vs_gui_topbar_buttons(int start_x, int topbar_h, const int *widths, int count,
                          int gap, VSGuiRect *rects_out)
{
    int i, x = start_x;
    if (!rects_out || count <= 0) return start_x;
    for (i = 0; i < count; i++) {
        int w = (widths && widths[i] > 0) ? widths[i] : 60;
        rects_out[i].x = x;
        rects_out[i].y = (topbar_h - 28) / 2;
        rects_out[i].w = w;
        rects_out[i].h = 28;
        x += w + (gap > 0 ? gap : 8);
    }
    return x;
}

void vs_gui_modal_rect(int desired_w, int desired_h, int win_w, int win_h,
                       int topbar_h, VSGuiRect *out)
{
    int avail_top, avail_h, w, h, x, y;
    if (!out) return;
    if (win_w < 40) win_w = 40;
    if (win_h < 40) win_h = 40;
    if (topbar_h < 0) topbar_h = 0;

    w = imin(desired_w, win_w - 32);
    if (w > win_w - 16) w = win_w - 16;
    if (w < 80) w = (win_w > 80) ? win_w - 4 : win_w;

    avail_top = imin(topbar_h + 8, win_h - 16);
    avail_h = win_h - avail_top - 8;
    h = imin(desired_h, avail_h);
    if (h < 80) h = imin(avail_h, 80);
    if (h < 1) h = 1;

    x = (win_w - w) / 2;
    if (x < 0) x = 0;
    y = avail_top + imax(0, (avail_h - h) / 2);
    if (y + h > win_h - 4) y = win_h - 4 - h;
    if (y < 0) y = 0;
    out->x = x; out->y = y; out->w = w; out->h = h;
}

void vs_gui_composer_controls(int x, int y, int width,
                              VSGuiRect *model, VSGuiRect *effort, VSGuiRect *send)
{
    int gap, sw, ew, mw;
    if (width < 0) width = 0;
    gap = width >= 96 ? 6 : 0;
    sw = imin(76, width / 3);
    ew = imin(132, (width - sw - 2 * gap) / 2);
    if (ew < 0) ew = 0;
    mw = width - sw - ew - 2 * gap;
    if (mw < 0) mw = 0;
    if (model) *model = (VSGuiRect){x, y, mw, 30};
    if (effort) *effort = (VSGuiRect){x + mw + gap, y, ew, 30};
    if (send) *send = (VSGuiRect){x + width - sw, y, sw, 30};
}

void vs_gui_row_cell(int inner_w, int count, int gap, int idx, int *off_out, int *w_out)
{
    int avail, base, off, w;
    if (inner_w < 1) inner_w = 1;
    if (count < 1) count = 1;
    if (gap < 0) gap = 0;
    if (idx < 0) idx = 0;
    if (idx >= count) idx = count - 1;
    avail = inner_w - gap * (count - 1);
    if (avail < count) { gap = 0; avail = inner_w; }
    base = avail / count;
    off = idx * (base + gap);
    w = (idx == count - 1) ? (inner_w - off) : base;
    if (w < 1) w = 1;
    if (off_out) *off_out = off;
    if (w_out) *w_out = w;
}

