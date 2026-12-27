/* SPDX-License-Identifier: Unlicense */
/* Include after draw_input_text() and before draw_composer().
 * gui.c owns modal dispatch and effort persistence. These helpers deliberately
 * share geometry between painting and hit testing, without mutating settings.
 */
enum {
    GUI_COMPOSER_NONE,
    GUI_COMPOSER_MODEL,
    GUI_COMPOSER_EFFORT,
    GUI_COMPOSER_SEND
};

static int composer_control_at(int px, int py, int cx, int cw, int panel_y)
{
    VSGuiRect model, effort, send;
    vs_gui_composer_controls(cx + 48, panel_y + 124, cw - 58,
                             &model, &effort, &send);
    if (vs_gui_rect_contains(model, px, py)) return GUI_COMPOSER_MODEL;
    if (vs_gui_rect_contains(effort, px, py)) return GUI_COMPOSER_EFFORT;
    if (vs_gui_rect_contains(send, px, py)) return GUI_COMPOSER_SEND;
    return GUI_COMPOSER_NONE;
}

static void draw_composer_controls(App *a, int cx, int cw, int panel_y)
{
    VSGuiRect model, effort, send;
    char label[256];
    vs_gui_composer_controls(cx + 48, panel_y + 124, cw - 58,
                             &model, &effort, &send);
    fill_round(a, model.x, model.y, model.w, model.h, 7, a->c.soft);
    /* Keep the selected value visible at the minimum window width. */
    snprintf(label, sizeof(label), "%s%s", model.w >= 220 ? "Model: " : "",
             a->ctx.provider.model[0] ? a->ctx.provider.model : "Choose model");
    draw_ellipsis(a, a->small, a->c.text, model.x + 8, model.y + 20,
                  model.w - 16, label);
    fill_round(a, effort.x, effort.y, effort.w, effort.h, 7, a->c.soft);
    snprintf(label, sizeof(label), "Effort: %s",
             a->ctx.effort ? vs_effort_label(a->ctx.effort) : "default");
    draw_ellipsis(a, a->small, a->c.text, effort.x + 8, effort.y + 20,
                  effort.w - 16, label);
    fill_round(a, send.x, send.y, send.w, send.h, 7,
               a->worker_busy ? a->c.danger :
               ((a->input_len || ui_attachment_count(a)) ? a->c.accent : a->c.border));
    draw_ellipsis(a, a->small, a->c.panel, send.x + 8, send.y + 20,
                  send.w - 16, a->worker_busy ? "Stop" : "Send");
}
