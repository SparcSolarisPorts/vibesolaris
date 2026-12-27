/* Composer attachment cards. Include after the basic drawing helpers and before
   draw_composer(). Keep hit testing here so painting and clicks share geometry. */
#define UI_ATTACHMENT_CARD_SIZE 64
#define UI_ATTACHMENT_CARD_GAP 8

typedef struct {
    int slots;
    int shown;
    int hidden;
} AttachmentCardLayout;

static AttachmentCardLayout attachment_card_layout(int count, int maxw)
{
    AttachmentCardLayout layout = {0, 0, 0};
    if (count <= 0 || maxw < UI_ATTACHMENT_CARD_SIZE) return layout;
    layout.slots = 1 + (maxw - UI_ATTACHMENT_CARD_SIZE) /
                         (UI_ATTACHMENT_CARD_SIZE + UI_ATTACHMENT_CARD_GAP);
    layout.shown = count < layout.slots ? count : layout.slots;
    if (count > layout.slots) layout.shown--;
    layout.hidden = count - layout.shown;
    return layout;
}

static int attachment_card_contains(int px, int py, int x, int y, int w, int h)
{
    return px >= x && px < x + w && py >= y && py < y + h;
}

static void attachment_card_icon(App *a, int x, int y, int image)
{
    /* A document/image outline, not an externally loaded preview. */
    stroke_round(a, x, y, 22, 25, 3, a->c.muted);
    XSetForeground(a->dpy, a->gc, a->c.muted);
    if (image) {
        XDrawLine(a->dpy, a->canvas, a->gc, x + 4, y + 19, x + 10, y + 11);
        XDrawLine(a->dpy, a->canvas, a->gc, x + 10, y + 11, x + 18, y + 19);
        XDrawLine(a->dpy, a->canvas, a->gc, x + 5, y + 6, x + 7, y + 6);
    } else {
        XDrawLine(a->dpy, a->canvas, a->gc, x + 5, y + 7, x + 17, y + 7);
        XDrawLine(a->dpy, a->canvas, a->gc, x + 5, y + 12, x + 17, y + 12);
        XDrawLine(a->dpy, a->canvas, a->gc, x + 5, y + 17, x + 13, y + 17);
    }
}

static int draw_attachment_chips(App *a, int x, int y, int maxw)
{
    AttachmentCardLayout layout = attachment_card_layout(ui_attachment_count(a), maxw);
    int i, xx;
    char label[32];
    for (i = 0; i < layout.shown; i++) {
        xx = x + i * (UI_ATTACHMENT_CARD_SIZE + UI_ATTACHMENT_CARD_GAP);
        fill_round(a, xx, y, UI_ATTACHMENT_CARD_SIZE, UI_ATTACHMENT_CARD_SIZE, 8, a->c.soft);
        stroke_round(a, xx, y, UI_ATTACHMENT_CARD_SIZE, UI_ATTACHMENT_CARD_SIZE, 8, a->c.border);
        attachment_card_icon(a, xx + 8, y + 7, a->ctx.attachments[i].is_image);
        draw_text(a, a->small, a->c.muted, xx + 48, y + 14, "x");
        draw_ellipsis(a, a->small, a->c.muted, xx + 6, y + 43, 52,
                      a->ctx.attachments[i].is_image ? "IMAGE" : "FILE");
        draw_ellipsis(a, a->small, a->c.text, xx + 6, y + 57, 52,
                      base_name(a->ctx.attachments[i].path));
    }
    if (layout.hidden > 0) {
        xx = x + layout.shown * (UI_ATTACHMENT_CARD_SIZE + UI_ATTACHMENT_CARD_GAP);
        fill_round(a, xx, y, UI_ATTACHMENT_CARD_SIZE, UI_ATTACHMENT_CARD_SIZE, 8, a->c.soft);
        stroke_round(a, xx, y, UI_ATTACHMENT_CARD_SIZE, UI_ATTACHMENT_CARD_SIZE, 8, a->c.border);
        snprintf(label, sizeof(label), "+%d", layout.hidden);
        draw_ellipsis(a, a->small, a->c.text, xx + 6, y + 21, 52, label);
        draw_ellipsis(a, a->small, a->c.muted, xx + 6, y + 38, 52, "hidden");
        draw_ellipsis(a, a->small, a->c.text, xx + 6, y + 55, 52, "remove");
    }
    return layout.shown;
}

static int chip_at(App *a, int px, int py, int cx, int cw)
{
    AttachmentCardLayout layout = attachment_card_layout(ui_attachment_count(a), cw - 26);
    int i, x = cx + 13, y = a->height - 190 + 9;
    if (py < y || py >= y + UI_ATTACHMENT_CARD_SIZE) return -1;
    for (i = 0; i < layout.shown; i++) {
        /* Only the explicit top-right remove control deletes a visible card. */
        if (attachment_card_contains(px, py, x + 44, y, 20, 20)) return i;
        x += UI_ATTACHMENT_CARD_SIZE + UI_ATTACHMENT_CARD_GAP;
    }
    /* Overflow deliberately removes one hidden item per click. It does not open
       the path-entry modal, which has no attachment list/removal controls. This
       keeps every attachment removable without adding mutable scroll state. */
    if (layout.hidden > 0 &&
        attachment_card_contains(px, py, x, y, UI_ATTACHMENT_CARD_SIZE, UI_ATTACHMENT_CARD_SIZE))
        return layout.shown;
    return -1;
}
