/* SPDX-License-Identifier: Unlicense */
/* Headless unit tests for GUI sidebar/topbar/modal geometry and button registry. */
#include "../src/gui_layout.h"
#include <stdio.h>
#include <string.h>

static int tests = 0, fails = 0;
#define CHECK(c, m) do { tests++; if (!(c)) { fails++; fprintf(stderr, "FAIL line %d: %s\n", __LINE__, (m)); } } while (0)

static void assert_no_overlap(const VSGuiNavSlot *s, int n, int sbw, int footer_top)
{
    int i, j, count_vis = 0;
    for (i = 0; i < n; i++) {
        if (!s[i].visible) continue;
        count_vis++;
        CHECK(s[i].rect.x >= 0 && s[i].rect.x + s[i].rect.w <= sbw, "slot inside sidebar horizontally");
        CHECK(s[i].rect.y >= 0 && s[i].rect.y + s[i].rect.h <= footer_top, "slot inside sidebar vertically above footer");
        for (j = i + 1; j < n; j++) {
            if (!s[j].visible) continue;
            CHECK(!vs_gui_rect_contains(s[i].rect, s[j].rect.x, s[j].rect.y) &&
                  !(s[j].rect.y < s[i].rect.y + s[i].rect.h && s[j].rect.y + s[j].rect.h > s[i].rect.y),
                  "visible slots never overlap");
        }
    }
    CHECK(count_vis > 0, "at least one visible slot");
}

static int build_sample_nav(VSGuiNavEntry *e, int with_oauth)
{
    int n = 0;
#define SEC(txt) do { e[n].is_section=1; e[n].action=0; e[n].label=(txt); e[n].value=NULL; e[n].active=0; e[n].priority=0; n++; } while (0)
#define BTN(act, txt, val, prio) do { e[n].is_section=0; e[n].action=(act); e[n].label=(txt); e[n].value=(val); e[n].active=1; e[n].priority=(prio); n++; } while (0)
    BTN(VS_GUI_ACT_NEW_CHAT, "+  New chat", NULL, 100);
    SEC("CONNECTION");
    BTN(VS_GUI_ACT_PROVIDER, "Provider", "Custom OpenAI", 95);
    BTN(VS_GUI_ACT_MODEL, "Model", "gpt-6.1-terra", 95);
    BTN(VS_GUI_ACT_PROTOCOL, "Protocol", "openai", 65);
    BTN(VS_GUI_ACT_BASE_URL, "API URL", "https://gateway.example/v1", 80);
    BTN(VS_GUI_ACT_PROXY, "Proxy", "off", 45);
    SEC("TOOLS & CONNECTORS");
    BTN(VS_GUI_ACT_MCP, "MCP servers", "2 server(s), 14 tool(s)", 88);
    BTN(VS_GUI_ACT_PLANS, "Plan history", "Saved project plans", 78);
    BTN(VS_GUI_ACT_GRAPH_FILES, "Code graph", "Files & structure", 72);
    BTN(VS_GUI_ACT_WEB_SEARCH, "Web search", "Search online", 70);
    SEC("AUTHENTICATION");
    if (with_oauth) {
        BTN(VS_GUI_ACT_OAUTH, "ChatGPT OAuth", "Signed out", 85);
        BTN(VS_GUI_ACT_API_KEY, "OpenAI API key", "Configured", 92);
    } else {
        BTN(VS_GUI_ACT_API_KEY, "API key", "Configured", 92);
    }
    SEC("CACHE & CONFIG");
    BTN(VS_GUI_ACT_CACHE_TOGGLE, "Prompt cache", "On", 75);
    BTN(VS_GUI_ACT_CACHE_CLEAR, "Cache data", "Clear local cache", 35);
    BTN(VS_GUI_ACT_GLOBAL_CONFIG, "User config", "Encrypted config", 60);
    SEC("PROJECT");
    BTN(VS_GUI_ACT_NONE, "Working directory", "/Users/Apple/git/vibesolaris", 30);
#undef SEC
#undef BTN
    return n;
}

int main(void)
{
    VSGuiNavEntry entries[64];
    VSGuiNavSlot slots[64];
    int n, vis, i;

    /* 1. 1024x768 (compact sidebar, 188px wide): ALL entries including new
       TOOLS & CONNECTORS section fit without overlap or dropping. */
    n = build_sample_nav(entries, 1);
    vis = vs_gui_nav_layout(entries, n, 188, 768, 60, slots);
    CHECK(vis == n, "1024x768 fits every navigation entry including connectors section");
    assert_no_overlap(slots, n, 188, 768 - 60);

    /* 2. 1024x768 without OAuth (smaller auth block) also fits everything. */
    n = build_sample_nav(entries, 0);
    vis = vs_gui_nav_layout(entries, n, 188, 768, 60, slots);
    CHECK(vis == n, "1024x768 non-OAuth provider fits every entry");
    assert_no_overlap(slots, n, 188, 768 - 60);

    /* 3. Standard and large desktops in normal wide mode. */
    {
        int widths[] = {228, 228};
        int heights[] = {800, 900};
        for (i = 0; i < 2; i++) {
            n = build_sample_nav(entries, 1);
            vis = vs_gui_nav_layout(entries, n, widths[i], heights[i], 60, slots);
            CHECK(vis == n, "wide desktop fits every entry");
            assert_no_overlap(slots, n, widths[i], heights[i] - 60);
        }
    }

    /* 4. Very short window degrades gracefully: New chat + Provider + Model kept,
       low-priority optional items dropped first, zero overlap, no orphan sections. */
    {
        int has_new = 0, has_model = 0, j;
        n = build_sample_nav(entries, 1);
        vis = vs_gui_nav_layout(entries, n, 188, 480, 60, slots);
        CHECK(vis < n && vis > 4, "480px height drops optional items rather than overlapping");
        assert_no_overlap(slots, n, 188, 480 - 60);
        for (j = 0; j < n; j++) if (slots[j].visible) {
            if (slots[j].action == VS_GUI_ACT_NEW_CHAT) has_new = 1;
            if (slots[j].action == VS_GUI_ACT_MODEL) has_model = 1;
        }
        CHECK(has_new && has_model, "New chat and Model survive tiny windows");
        for (j = 0; j < n; j++) if (slots[j].visible && slots[j].is_section) {
            int k, child_vis = 0;
            for (k = j + 1; k < n && !entries[k].is_section; k++) if (slots[k].visible) child_vis = 1;
            CHECK(child_vis, "no visible section caption with all children hidden");
        }
    }

    /* 5. Topbar quick action buttons never overlap and are vertically centered. */
    {
        int widths[4] = {64, 52, 68, 88};
        VSGuiRect r[4];
        int end = vs_gui_topbar_buttons(150, 58, widths, 4, 6, r);
        CHECK(r[0].x == 150 && r[0].h == 28 && r[0].y == 15, "topbar first button geometry");
        for (i = 1; i < 4; i++) CHECK(r[i].x >= r[i-1].x + r[i-1].w + 6, "topbar buttons spaced apart");
        CHECK(end == r[3].x + r[3].w + 6, "topbar end coordinate accounts for trailing gap");
    }

    /* 6. Modal rectangles stay below topbar and inside window on common and small sizes. */
    {
        int ws[4] = {1024, 1280, 800, 600};
        int hs[4] = {768, 800, 600, 480};
        for (i = 0; i < 4; i++) {
            VSGuiRect m;
            vs_gui_modal_rect(580, 430, ws[i], hs[i], 58, &m);
            CHECK(m.x >= 0 && m.x + m.w <= ws[i], "modal horizontally inside window");
            CHECK(m.y >= 58 + 8, "modal below topbar");
            CHECK(m.y + m.h <= hs[i] - 3, "modal bottom inside window");
        }
        {
            VSGuiRect m;
            vs_gui_modal_rect(580, 430, 360, 260, 58, &m);
            CHECK(m.x >= 0 && m.x + m.w <= 360 && m.y >= 0 && m.y + m.h <= 260, "tiny window modal clamped inside bounds");
        }
    }

    /* 7. Exact column partition for modal button rows. */
    {
        int inner;
        for (inner = 80; inner <= 700; inner += 37) {
            int count;
            for (count = 1; count <= 4; count++) {
                int prev_end = 0;
                for (i = 0; i < count; i++) {
                    int off = -1, w = -1;
                    vs_gui_row_cell(inner, count, 10, i, &off, &w);
                    CHECK(off >= prev_end && w > 0 && off + w <= inner, "row cell non-overlapping and inside inner width");
                    if (i == count - 1) CHECK(off + w == inner, "last row cell flush with inner right edge");
                    prev_end = off + w;
                }
            }
        }
    }

    /* 8. Shared composer geometry is ordered, bounded, and hit-testable even
       when resized below the supported desktop minimum. */
    {
        int width;
        for (width = -1; width <= 2048; width++) {
            VSGuiRect model, effort, send;
            int available = width < 0 ? 0 : width;
            vs_gui_composer_controls(23, 71, width, &model, &effort, &send);
            CHECK(model.x == 23 && model.y == 71 && model.h == 30, "composer model anchored to content row");
            CHECK(model.w >= 0 && effort.w >= 0 && send.w >= 0, "composer widths never negative");
            CHECK(model.x + model.w <= effort.x && effort.x + effort.w <= send.x, "composer controls never overlap");
            CHECK(send.x + send.w == 23 + available, "Send flush with content right edge");
            CHECK(effort.y == 71 && send.y == 71 && effort.h == 30 && send.h == 30, "composer controls share baseline and height");
            if (model.w > 0) {
                CHECK(vs_gui_rect_contains(model, model.x, model.y), "model left top is clickable");
                CHECK(!vs_gui_rect_contains(model, model.x + model.w, model.y), "model right boundary excluded");
            }
            if (effort.w > 0) {
                CHECK(vs_gui_rect_contains(effort, effort.x, effort.y), "effort left top is clickable");
                CHECK(!vs_gui_rect_contains(model, effort.x, effort.y), "effort does not trigger model");
            }
            if (send.w > 0) {
                CHECK(vs_gui_rect_contains(send, send.x, send.y), "Send left top is clickable");
                CHECK(!vs_gui_rect_contains(effort, send.x, send.y), "Send does not trigger effort");
                CHECK(!vs_gui_rect_contains(send, send.x, send.y + send.h), "Send bottom boundary excluded");
            }
        }
        /* 760px window minus 188px compact sidebar, 36px content margins,
           and 58px attachment/panel inset leaves 478px for this row. */
        {
            VSGuiRect model, effort, send;
            vs_gui_composer_controls(0, 0, 478, &model, &effort, &send);
            CHECK(model.w == 258 && effort.w == 132 && send.w == 76, "minimum desktop width keeps all controls readable");
        }
        vs_gui_composer_controls(0, 0, 478, NULL, NULL, NULL);
    }

    /* 9. All six primary destinations remain visible at minimum size. */
    {
        VSGuiNavEntry clean[] = {
            {0, VS_GUI_ACT_NEW_CHAT, "+  New chat", NULL, 0, 100},
            {0, VS_GUI_ACT_PROVIDER, "Authentication", NULL, 0, 95},
            {0, VS_GUI_ACT_MCP, "Integrations", NULL, 0, 95},
            {0, VS_GUI_ACT_PLANS, "Plans", NULL, 0, 80},
            {0, VS_GUI_ACT_GRAPH_FILES, "Graph", NULL, 0, 70},
            {0, VS_GUI_ACT_GLOBAL_CONFIG, "Settings", NULL, 0, 85}
        };
        vis = vs_gui_nav_layout(clean, 6, 188, 480, 60, slots);
        CHECK(vis == 6, "clean sidebar preserves all six primary destinations");
        assert_no_overlap(slots, 6, 188, 420);
    }

    if (fails) { fprintf(stderr, "%d/%d gui layout tests failed\n", fails, tests); return 1; }
    printf("all %d gui layout tests passed\n", tests);
    return 0;
}
