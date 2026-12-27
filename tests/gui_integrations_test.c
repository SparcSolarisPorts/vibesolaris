/* SPDX-License-Identifier: Unlicense */
/* Standalone, headless test: cc -Iinclude -I/opt/X11/include
 * tests/gui_integrations_test.c -o /tmp/gui_integrations_test */
#include "vibesolaris.h"
#include <X11/Xlib.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <stdint.h>
#include <sys/mman.h>
#include <unistd.h>

typedef enum { MODAL_NONE, MODAL_INTEGRATIONS, MODAL_INTEGRATION_EDIT } ModalType;
typedef struct {
    VSContext ctx;
    int worker_busy, worker_started, worker_pipe[2];
    pthread_t worker_thread;
    ModalType modal;
    char modal_text[VS_MAX_PATH * 2], status[512];
    size_t modal_len, modal_cursor;
    XFontStruct *font;
    struct { unsigned long accent, soft, text, muted, panel; } c;
} App;
static int persists, refreshes, adds, removes, persist_failure, add_failure;
static int refresh_failure, remove_failure;
static int geometry_check, bounds_w, bounds_h, drawn_texts;
static const char *forbidden_text;
static void draw_text(App *a, XFontStruct *f, unsigned long c, int x, int y, const char *s)
{
    (void)a; (void)f; (void)c;
    if (geometry_check) { assert(x >= 0 && y >= 0 && x <= bounds_w && y <= bounds_h); }
    if (forbidden_text) assert(!strstr(s, forbidden_text));
    drawn_texts++;
}
static void fill_round(App *a, int x, int y, int w, int h, int r, unsigned long c)
{
    (void)a; (void)r; (void)c;
    if (geometry_check) { assert(w > 0 && h > 0 && x >= 0 && y >= 0); assert(x + w <= bounds_w && y + h <= bounds_h); }
}
static int test_text_width(XFontStruct *f, const char *s, int n)
{ (void)f; (void)s; return n * 8; }
#define XTextWidth test_text_width
int vs_persist_settings(VSContext *c) { (void)c; persists++; return persist_failure ? -1 : 0; }
static int test_upsert(VSContext *c, const char *name, const char *target, const char *token, int http)
{
    int i;
    adds++;
    if (add_failure) return -1;
    for (i = 0; i < c->mcp_server_count; i++) if (!strcmp(c->mcp_servers[i].name, name)) break;
    if (i == c->mcp_server_count) {
        if (i >= VS_MAX_MCP_SERVERS) return -1;
        c->mcp_server_count++;
    }
    snprintf(c->mcp_servers[i].name, sizeof(c->mcp_servers[i].name), "%s", name);
    snprintf(c->mcp_servers[i].target, sizeof(c->mcp_servers[i].target), "%s", target);
    snprintf(c->mcp_servers[i].auth, sizeof(c->mcp_servers[i].auth), "%s", token ? token : "");
    c->mcp_servers[i].transport = http ? VS_MCP_HTTP : VS_MCP_STDIO;
    c->mcp_servers[i].enabled = 1;
    return 0;
}
int vs_mcp_add_stdio(VSContext *c, const char *name, const char *cmd)
{ return test_upsert(c, name, cmd, NULL, 0); }
int vs_mcp_add_http(VSContext *c, const char *name, const char *url, const char *token)
{ return test_upsert(c, name, url, token, 1); }
int vs_mcp_remove(VSContext *c, const char *name)
{
    int i;
    removes++;
    if (remove_failure) return -1;
    for (i = 0; i < c->mcp_server_count; i++) if (!strcmp(c->mcp_servers[i].name, name)) break;
    if (i == c->mcp_server_count) return -1;
    memmove(c->mcp_servers + i, c->mcp_servers + i + 1,
            (size_t)(c->mcp_server_count - i - 1) * sizeof(c->mcp_servers[0]));
    c->mcp_server_count--;
    return 0;
}
int vs_mcp_refresh_all(VSContext *c, int force)
{ (void)c; assert(force == 1); refreshes++; return refresh_failure ? -1 : 3; }
typedef struct { int type, step; } UIWorkerEvent;
static void *(*pending_worker)(void *);
static void *pending_userdata;
static UIWorkerEvent refresh_event;
static int thread_failure, joins;
int vs_thread_create_large_stack(pthread_t *thread, void *(*fn)(void *), void *userdata)
{
    (void)thread;
    if (thread_failure) return -1;
    assert(!pending_worker);
    pending_worker = fn;
    pending_userdata = userdata;
    return 0;
}
void vs_cancel_clear(VSContext *c) { (void)c; }
static int test_thread_join(pthread_t thread, void **result)
{ (void)thread; (void)result; joins++; return 0; }
#define pthread_join test_thread_join
static int worker_write_event(App *a, const UIWorkerEvent *ev)
{ (void)a; refresh_event = *ev; return 0; }
#include "../src/gui_integrations.inc"
static void complete_refresh(App *a)
{
    void *(*fn)(void *) = pending_worker;
    assert(fn && a->worker_busy && a->worker_started);
    pending_worker = NULL;
    refresh_event.type = 0;
    fn(pending_userdata);
    assert(refresh_event.type == 4);
    integration_finish_refresh(a, refresh_event.step);
    assert(!a->worker_busy && !a->worker_started);
}
static void open_modal(App *a, ModalType m, const char *initial)
{
    a->modal = m;
    snprintf(a->modal_text, sizeof(a->modal_text), "%s", initial ? initial : "");
    a->modal_len = a->modal_cursor = strlen(a->modal_text);
}
/* Make accidental live-context reads fail deterministically, without relying
 * on timing a real discovery thread. All complete context pages are guarded;
 * the UI/worker fields after ctx remain accessible. */
static void check_busy_context_is_unreadable(App *a)
{
    long page_size = sysconf(_SC_PAGESIZE);
    uintptr_t first, end;
    UIIntegrationDraft saved_draft = integration_draft;
    int w = UI_INTEGRATIONS_MIN_W, h = UI_INTEGRATIONS_MIN_H;
    int ex = w / 3 + 12;
    assert(page_size > 0 && a->worker_busy);
    first = ((uintptr_t)&a->ctx + (uintptr_t)page_size - 1) / (uintptr_t)page_size * (uintptr_t)page_size;
    end = ((uintptr_t)(&a->ctx + 1)) / (uintptr_t)page_size * (uintptr_t)page_size;
    assert(first <= (uintptr_t)&a->ctx.mcp_servers[0]);
    assert((uintptr_t)(&a->ctx.mcp_tool_count + 1) <= end);
    assert(mprotect((void *)first, (size_t)(end - first), PROT_NONE) == 0);
    a->modal = MODAL_INTEGRATIONS;
    integration_load(a, 0);
    assert(!memcmp(&saved_draft, &integration_draft, sizeof(saved_draft)));
    draw_integrations_modal(a, 0, 0, w, h);
    /* Selection, paging, adding and field editors cannot navigate a live list. */
    integrations_click(a, 30, 80, 0, 0, w, h);
    integrations_click(a, 30, h - 180, 0, 0, w, h);
    integrations_click(a, 150, h - 150, 0, 0, w, h);
    integrations_click(a, ex + 10, 68 + 85 + 10, 0, 0, w, h);
    assert(a->modal == MODAL_INTEGRATIONS);
    assert(!memcmp(&saved_draft, &integration_draft, sizeof(saved_draft)));
    /* Even a fresh/cleared draft must not trigger lazy list loading. */
    integration_clear_draft();
    integration_draft.loaded = 0;
    draw_integrations_modal(a, 0, 0, w, h);
    integrations_click(a, 30, 80, 0, 0, w, h);
    assert(!integration_draft.loaded);
    /* Direct action entry points must also reject access before examining
     * counts, server identity or tool state, not merely rely on click gating. */
    integration_save(a);
    integration_remove(a);
    integration_toggle_enabled(a);
    integration_refresh(a);
    assert(a->worker_busy && a->worker_started);
    assert(!integration_draft.loaded);
    /* Close is still usable while discovery owns the context. */
    integrations_click(a, w - 70, 20, 0, 0, w, h);
    assert(a->modal == MODAL_NONE);
    /* Reopening during discovery must remain a safe loading view, including
     * when the caller leaves draft loading deferred until the first draw. */
    open_modal(a, MODAL_INTEGRATIONS, NULL);
    integration_draft.loaded = 0;
    draw_integrations_modal(a, 0, 0, w, h);
    integrations_click(a, 30, 80, 0, 0, w, h);
    assert(!integration_draft.loaded && a->modal == MODAL_INTEGRATIONS);
    integrations_click(a, w - 70, 20, 0, 0, w, h);
    assert(a->modal == MODAL_NONE);
    assert(mprotect((void *)first, (size_t)(end - first), PROT_READ | PROT_WRITE) == 0);
    integration_draft = saved_draft;
}

int main(void)
{
    App *a = calloc(1, sizeof(*a));
    UIIntegrationDraft *d = &integration_draft;
    int saved;
    assert(a);
    integration_clear_draft();
    assert(integration_validation(d));
    snprintf(d->name, sizeof(d->name), "local");
    snprintf(d->command, sizeof(d->command), "test-server --stdio");
    assert(!integration_validation(d));
    integration_save(a);
    assert(adds == 1 && persists == 1 && refreshes == 0);
    assert(a->ctx.mcp_server_count == 1 && d->selected == 0);
    a->ctx.mcp_servers[0].enabled = 0;
    snprintf(d->name, sizeof(d->name), "renamed");
    integration_save(a);
    assert(a->ctx.mcp_server_count == 1 && !a->ctx.mcp_servers[0].enabled);
    assert(!strcmp(a->ctx.mcp_servers[0].name, "renamed"));
    d->transport = 1;
    snprintf(d->url, sizeof(d->url), "https://example.invalid/mcp");
    snprintf(d->token, sizeof(d->token), "secret-value");
    integration_save(a);
    assert(!strcmp(a->ctx.mcp_servers[0].auth, "secret-value"));
    assert(refreshes == 0);
    snprintf(d->url, sizeof(d->url), "https://user:secret@example.invalid/mcp");
    assert(integration_validation(d));
    snprintf(d->url, sizeof(d->url), "https://example.invalid/mcp\r\nInjected: yes");
    assert(integration_validation(d));
    integration_load(a, 0);
    d->field = 3;
    open_modal(a, MODAL_INTEGRATION_EDIT, d->token);
    assert(a->modal == MODAL_INTEGRATION_EDIT && d->field == 3);
    snprintf(a->modal_text, sizeof(a->modal_text), "updated-secret");
    assert(integration_apply_field(a));
    assert(!strcmp(d->token, "updated-secret"));
    assert(a->modal == MODAL_INTEGRATIONS && !*a->modal_text);
    assert(!strcmp(integration_field_label(), "Bearer token"));
    open_modal(a, MODAL_INTEGRATION_EDIT, "discarded-secret");
    integration_cancel_field(a);
    assert(!*a->modal_text && a->modal_len == 0);
    saved = adds;
    a->worker_busy = 1;
    integration_save(a);
    integration_remove(a);
    integration_refresh(a);
    assert(adds == saved && removes == 0 && refreshes == 0);
    a->worker_busy = 0;
    integration_refresh(a);
    assert(refreshes == 0 && a->worker_busy && a->worker_started);
    check_busy_context_is_unreadable(a);
    /* Dispatch returns before discovery; mutations and duplicate refreshes
     * remain excluded until the completion event is consumed. */
    integration_save(a);
    integration_remove(a);
    integration_toggle_enabled(a);
    integration_refresh(a);
    assert(adds == saved && removes == 0 && refreshes == 0);
    complete_refresh(a);
    assert(refreshes == 1 && joins == 1 && strstr(d->status, "3 tool(s)"));
    persist_failure = 1;
    integration_save(a);
    assert(strstr(d->status, "saving settings failed"));
    persist_failure = 0;
    integration_remove(a);
    assert(removes == 0 && d->remove_pending);
    integration_remove(a);
    assert(removes == 1 && a->ctx.mcp_server_count == 0);
    assert(!*d->token);
    draw_integrations_modal(a, 0, 0, UI_INTEGRATIONS_MIN_W, UI_INTEGRATIONS_MIN_H);
    integrations_click(a, 10, 10, 0, 0, UI_INTEGRATIONS_MIN_W, UI_INTEGRATIONS_MIN_H);
    assert(refreshes == 1);
    /* The gap between transport buttons is not an interactive control. */
    {
        int w = UI_INTEGRATIONS_MIN_W, h = UI_INTEGRATIONS_MIN_H;
        int ex = w / 3 + 12;
        d->transport = 0;
        d->remove_pending = 1;
        integrations_click(a, ex + 94, 68 + 40, 0, 0, w, h);
        assert(d->transport == 0 && d->remove_pending == 1);
        integrations_click(a, ex + 98, 68 + 40, 0, 0, w, h);
        assert(d->transport == 1 && d->remove_pending == 0);
        integrations_click(a, ex + 89, 68 + 40, 0, 0, w, h);
        assert(d->transport == 0);
    }
    /* Rejected/stale edits must not mutate the configuration. */
    integration_clear_draft();
    snprintf(d->name, sizeof(d->name), "first");
    snprintf(d->command, sizeof(d->command), "test-server");
    integration_save(a);
    integration_load(a, -1);
    snprintf(d->name, sizeof(d->name), "second");
    snprintf(d->command, sizeof(d->command), "another-server");
    integration_save(a);
    integration_load(a, 0);
    snprintf(d->name, sizeof(d->name), "second");
    saved = adds;
    integration_save(a);
    assert(adds == saved && strstr(d->status, "already uses"));
    snprintf(d->name, sizeof(d->name), "renaming");
    add_failure = 1;
    integration_save(a);
    assert(!strcmp(a->ctx.mcp_servers[0].name, "first"));
    add_failure = 0;
    snprintf(a->ctx.mcp_servers[0].name, sizeof(a->ctx.mcp_servers[0].name), "external-change");
    saved = adds;
    integration_save(a);
    assert(adds == saved && strstr(d->status, "changed"));
    integration_load(a, 0);
    a->ctx.mcp_tool_count = 3;
    a->ctx.mcp_servers[0].tools_loaded = a->ctx.mcp_servers[1].tools_loaded = 1;
    integration_save(a);
    assert(a->ctx.mcp_tool_count == 0 && !a->ctx.mcp_servers[0].tools_loaded && !a->ctx.mcp_servers[1].tools_loaded);

    /* Reject CRLF/header injection and accidental credentials in URLs. */
    d->transport = 1;
    {
        const char *bad[] = { "https://", "https:///path", "ftp://example.invalid", "https://example.invalid/#fragment", "https://u:p@example.invalid/", "https://example.invalid/ bad" };
        size_t i;
        for (i = 0; i < sizeof(bad)/sizeof(bad[0]); i++) {
            snprintf(d->url, sizeof(d->url), "%s", bad[i]);
            assert(integration_validation(d));
        }
    }
    snprintf(d->url, sizeof(d->url), "https://example.invalid/mcp");
    snprintf(d->token, sizeof(d->token), "secret-value");
    d->field = 3;
    open_modal(a, MODAL_INTEGRATION_EDIT, "injected\r\nheader");
    assert(!integration_apply_field(a) && a->modal == MODAL_INTEGRATION_EDIT);
    assert(!strcmp(d->token, "secret-value"));
    integration_cancel_field(a);

    /* Control characters must be rejected in every persisted input, not only
     * URL/header fields. A failed validation must not dispatch an MCP write. */
    {
        UIIntegrationDraft clean = *d;
        saved = adds;
        snprintf(d->name, sizeof(d->name), "bad\r\nname");
        assert(integration_validation(d));
        integration_save(a);
        assert(adds == saved);
        *d = clean;
        d->transport = 0;
        snprintf(d->command, sizeof(d->command), "server\nsecond-command");
        assert(integration_validation(d));
        integration_save(a);
        assert(adds == saved);
        *d = clean;
        snprintf(d->token, sizeof(d->token), "bad%cvalue", 127);
        assert(integration_validation(d));
        integration_save(a);
        assert(adds == saved);
        *d = clean;
    }

    /* Geometry and secrets: drawing is bounded and never paints bearer data. */
    forbidden_text = "secret-value";
    geometry_check = 1;
    bounds_w = UI_INTEGRATIONS_MIN_W; bounds_h = UI_INTEGRATIONS_MIN_H;
    draw_integrations_modal(a, 0, 0, bounds_w, bounds_h);
    assert(drawn_texts > 0);
    bounds_w = 450; bounds_h = 300;
    draw_integrations_modal(a, 0, 0, bounds_w, bounds_h);
    saved = adds;
    integrations_click(a, 350, 120, 0, 0, bounds_w, bounds_h);
    assert(adds == saved && a->modal != MODAL_INTEGRATION_EDIT);
    geometry_check = 0;
    integrations_click(a, bounds_w - 70, 20, 0, 0, bounds_w, bounds_h);
    assert(a->modal == MODAL_NONE && !*d->token && d->selected == -1);
    forbidden_text = NULL;

    /* Capacity must reject additions without preventing in-place edits. */
    {
        int i;
        a->ctx.mcp_server_count = VS_MAX_MCP_SERVERS;
        for (i = 0; i < VS_MAX_MCP_SERVERS; i++) {
            snprintf(a->ctx.mcp_servers[i].name, sizeof(a->ctx.mcp_servers[i].name), "server-%d", i);
            snprintf(a->ctx.mcp_servers[i].target, sizeof(a->ctx.mcp_servers[i].target), "test-server");
            a->ctx.mcp_servers[i].transport = VS_MCP_STDIO;
        }
        integration_load(a, -1);
        snprintf(d->name, sizeof(d->name), "one-too-many");
        snprintf(d->command, sizeof(d->command), "test-server");
        saved = adds;
        integration_save(a);
        assert(adds == saved && strstr(d->status, "limit"));
        integration_load(a, VS_MAX_MCP_SERVERS - 1);
        snprintf(d->name, sizeof(d->name), "renamed-at-capacity");
        integration_save(a);
        assert(adds == saved + 1 && a->ctx.mcp_server_count == VS_MAX_MCP_SERVERS);
        assert(!strcmp(a->ctx.mcp_servers[VS_MAX_MCP_SERVERS - 1].name, "renamed-at-capacity"));
    }
    /* Entering a field editor cancels a pending remove confirmation, even
     * when that edit is cancelled. The next Remove must ask again. */
    integration_load(a, 0);
    a->modal = MODAL_INTEGRATIONS;
    integration_remove(a);
    assert(d->remove_pending);
    saved = removes;
    {
        int w = UI_INTEGRATIONS_MIN_W, h = UI_INTEGRATIONS_MIN_H;
        int ex = w / 3 + 12;
        integrations_click(a, ex + 10, 68 + 85 + 10, 0, 0, w, h);
        assert(a->modal == MODAL_INTEGRATION_EDIT && !d->remove_pending);
        integration_cancel_field(a);
        integration_remove(a);
        assert(removes == saved && d->remove_pending);
    }
    /* Paging is bounded and must not select or modify hidden entries. */
    {
        int w = UI_INTEGRATIONS_MIN_W, h = UI_INTEGRATIONS_MIN_H;
        int listw = w / 3 - 24;
        int visible = (h - 270) / 32;
        d->list_offset = 0;
        integrations_click(a, 20 + listw / 2 + 10, h - 150, 0, 0, w, h);
        assert(d->list_offset == (VS_MAX_MCP_SERVERS > visible ? visible : 0));
        integrations_click(a, 30, h - 150, 0, 0, w, h);
        assert(d->list_offset == 0 && removes == saved);
    }
    /* Backend failures are surfaced without falsely clearing the draft or
     * claiming discovery succeeded. Busy guards also cover confirmed removes. */
    integration_load(a, 0);
    integration_remove(a);
    assert(d->remove_pending);
    saved = removes;
    a->worker_busy = 1;
    integration_remove(a);
    assert(removes == saved && a->ctx.mcp_server_count == VS_MAX_MCP_SERVERS);
    a->worker_busy = 0;
    remove_failure = 1;
    integration_remove(a);
    assert(removes == saved + 1 && d->selected == 0);
    assert(a->ctx.mcp_server_count == VS_MAX_MCP_SERVERS && strstr(d->status, "Could not remove"));
    remove_failure = 0;
    saved = refreshes;
    refresh_failure = 1;
    integration_refresh(a);
    assert(refreshes == saved && a->worker_busy);
    complete_refresh(a);
    assert(refreshes == saved + 1 && strstr(d->status, "failed or was cancelled"));
    assert(!d->remove_pending);
    refresh_failure = 0;
    d->field = 0;
    open_modal(a, MODAL_INTEGRATION_EDIT, "");
    memset(a->modal_text, 'x', sizeof(d->name));
    a->modal_text[sizeof(d->name)] = 0;
    assert(!integration_apply_field(a) && a->modal == MODAL_INTEGRATION_EDIT);
    assert(!strcmp(d->name, "server-0"));
    integration_cancel_field(a);

    /* Large layouts use the same bounded rectangles as the minimum layout. */
    geometry_check = 1;
    bounds_w = 1200; bounds_h = 900;
    draw_integrations_modal(a, 0, 0, bounds_w, bounds_h);
    geometry_check = 0;
    integration_clear_draft();
    free(a);
    puts("gui integrations tests passed");
    return 0;
}
