/* SPDX-License-Identifier: Unlicense */
/* Included by gui.c after App and the GUI drawing helpers.
 * Scope: integration draft, configuration actions, field editing and rendering.
 * Saving does not refresh, launch a command, or contact a URL. Updating/removing
 * a saved server can stop its existing process through the MCP API. The parent
 * must serialize context access against its worker thread. Rendering, selection
 * and draft loading below never read the live MCP context while worker_busy:
 * discovery can import servers as well as mutate their connection/tool state.
 */
/* Parent modal geometry must reserve this space to avoid overlapping fields. */
#define UI_INTEGRATIONS_MIN_W 620
#define UI_INTEGRATIONS_MIN_H 540
#define UI_INTEGRATION_NAME_MAX 64
#define UI_INTEGRATION_VALUE_MAX (VS_MAX_PATH * 2)

typedef struct {
    int selected;                  /* -1: new server */
    int transport;                 /* 0: stdio, 1: HTTP */
    int field;                     /* name, command, URL, bearer token */
    int loaded;
    int remove_pending;
    int list_offset;
    char name[UI_INTEGRATION_NAME_MAX];
    char original_name[UI_INTEGRATION_NAME_MAX];
    char command[UI_INTEGRATION_VALUE_MAX];
    char url[UI_INTEGRATION_VALUE_MAX];
    char token[512];
    char status[256];
} UIIntegrationDraft;

static UIIntegrationDraft integration_draft;

/* Names are safe to display while editing. Commands and URLs can embed
 * credentials, so mask them as well as explicit bearer tokens. */
static int integration_field_is_secret(void)
{
    return integration_draft.field != 0;
}

static int integration_nonblank(const char *text)
{
    if (!text) return 0;
    for (; *text; text++)
        if (*text != ' ' && *text != '\t' && *text != '\r' && *text != '\n') return 1;
    return 0;
}

static int integration_has_control(const char *text)
{
    const unsigned char *p = (const unsigned char *)text;
    for (; *p; p++) if (*p < 32 || *p == 127) return 1;
    return 0;
}

static const char *integration_validation(const UIIntegrationDraft *d)
{
    const char *p;
    if (!integration_nonblank(d->name)) return "A server name is required.";
    if (integration_has_control(d->name)) return "The name cannot contain control characters.";
    if (d->name[0] == ' ' || d->name[strlen(d->name) - 1] == ' ')
        return "Remove leading or trailing spaces from the name.";
    if (!d->transport) {
        if (!integration_nonblank(d->command)) return "A stdio command is required.";
        if (integration_has_control(d->command)) return "Use a single-line command.";
    } else {
        if (strncmp(d->url, "https://", 8) && strncmp(d->url, "http://", 7))
            return "The HTTP URL must start with https:// or http://.";
        p = strstr(d->url, "://") + 3;
        if (!*p || *p == '/' || *p == '?' || *p == '#') return "The URL needs a host.";
        for (p = d->url; *p; p++) {
            if ((unsigned char)*p <= 32 || (unsigned char)*p == 127)
                return "The URL cannot contain spaces or control characters.";
            if (*p == '\\') return "Use forward slashes in the server URL.";
        }
        p = strstr(d->url, "://") + 3;
        for (; *p && *p != '/' && *p != '?' && *p != '#'; p++)
            if (*p == '@') return "Use the token field, not credentials in the URL.";
        if (strchr(d->url, '#')) return "Remove the URL fragment.";
        if (integration_has_control(d->token)) return "The token cannot contain control characters.";
    }
    return NULL;
}

static void integration_clear_draft(void)
{
    /* Explicitly clear the previous token rather than retaining it when a
     * different server or a new draft is selected. */
    volatile unsigned char *p = (volatile unsigned char *)&integration_draft;
    size_t n = sizeof(integration_draft);
    while (n--) *p++ = 0;
    integration_draft.selected = -1;
    integration_draft.loaded = 1;
}

static void open_modal(App *a, ModalType m, const char *initial);

/* The parent modal_is_sensitive predicate protects field-editor contents.
 * Cancel destroys the temporary buffer but retains the unsaved draft. */
static void integration_cancel_field(App *a)
{
    volatile unsigned char *p = (volatile unsigned char *)a->modal_text;
    size_t n = sizeof(a->modal_text);
    while (n--) *p++ = 0;
    a->modal_len = a->modal_cursor = 0;
    a->modal = MODAL_INTEGRATIONS;
}

static void integration_status(App *a, const char *text)
{
    snprintf(integration_draft.status, sizeof(integration_draft.status), "%s", text);
    snprintf(a->status, sizeof(a->status), "%s", text);
}

static void integration_load(App *a, int index)
{
    UIIntegrationDraft *d = &integration_draft;
    int offset = d->list_offset;
    if (a->worker_busy) return;
    integration_clear_draft();
    d->list_offset = offset;
    if (index >= 0 && index < a->ctx.mcp_server_count) {
        const VSMcpServer *s = &a->ctx.mcp_servers[index];
        d->selected = index;
        d->transport = s->transport == VS_MCP_HTTP;
        snprintf(d->name, sizeof(d->name), "%s", s->name);
        snprintf(d->original_name, sizeof(d->original_name), "%s", s->name);
        snprintf(d->transport ? d->url : d->command, sizeof(d->url), "%s", s->target);
        snprintf(d->token, sizeof(d->token), "%s", s->auth);
    }
}

static const char *integration_field_label(void)
{
    static const char *labels[] = { "Server name", "Command", "HTTP URL", "Bearer token" };
    return labels[integration_draft.field >= 0 && integration_draft.field <= 3 ? integration_draft.field : 0];
}

static char *integration_field_value(size_t *capacity)
{
    UIIntegrationDraft *d = &integration_draft;
    *capacity = d->field == 3 ? sizeof(d->token) : sizeof(d->command);
    switch (d->field) {
    case 1: return d->command;
    case 2: return d->url;
    case 3: return d->token;
    default: *capacity = sizeof(d->name); return d->name;
    }
}

/* Call from apply_modal before its generic close path. Keep the editor open on
 * invalid input. Token editors must use the existing masked/password rendering,
 * and must not export their text through selection/clipboard helpers. */
static int integration_apply_field(App *a)
{
    size_t capacity;
    char *dst = integration_field_value(&capacity);
    if (strlen(a->modal_text) >= capacity || integration_has_control(a->modal_text)) {
        snprintf(a->status, sizeof(a->status), "Use a single line of fewer than %lu bytes", (unsigned long)capacity);
        return 0;
    }
    snprintf(dst, capacity, "%s", a->modal_text);
    integration_cancel_field(a);
    integration_draft.remove_pending = 0;
    return 1;
}

static void integration_save(App *a)
{
    UIIntegrationDraft *d = &integration_draft;
    const char *error = integration_validation(d);
    int i, rc, old = d->selected, was_enabled = 1;
    /* A Save attempt is a new action, even if validation fails. Never carry
     * a destructive confirmation across an unrelated configuration action. */
    d->remove_pending = 0;
    if (a->worker_busy) { integration_status(a, "Wait for the active task before changing MCP configuration."); return; }
    if (error) { integration_status(a, error); return; }
    if (strlen(d->name) >= sizeof(a->ctx.mcp_servers[0].name) ||
        strlen(d->transport ? d->url : d->command) >= sizeof(a->ctx.mcp_servers[0].target) ||
        (d->transport && strlen(d->token) >= sizeof(a->ctx.mcp_servers[0].auth))) {
        integration_status(a, "A field exceeds the MCP configuration storage limit."); return;
    }
    if (old >= 0 && (old >= a->ctx.mcp_server_count || strcmp(d->original_name, a->ctx.mcp_servers[old].name))) {
        integration_status(a, "Server configuration changed. Select the server again."); return;
    }
    for (i = 0; i < a->ctx.mcp_server_count; i++)
        if (i != old && !strcmp(d->name, a->ctx.mcp_servers[i].name)) {
            integration_status(a, "Another MCP server already uses that name."); return;
        }
    if (old < 0 && a->ctx.mcp_server_count >= VS_MAX_MCP_SERVERS) {
        integration_status(a, "The MCP server limit has been reached. Remove a server first."); return;
    }
    /* Rename in place before the name-keyed upsert. No other entry can collide
     * after the check above, and editing works even at the server limit. */
    if (old >= 0) {
        was_enabled = a->ctx.mcp_servers[old].enabled;
        snprintf(a->ctx.mcp_servers[old].name, sizeof(a->ctx.mcp_servers[old].name), "%s", d->name);
    }
    rc = d->transport ? vs_mcp_add_http(&a->ctx, d->name, d->url, d->token)
                      : vs_mcp_add_stdio(&a->ctx, d->name, d->command);
    if (rc != 0) {
        if (old >= 0) snprintf(a->ctx.mcp_servers[old].name, sizeof(a->ctx.mcp_servers[old].name), "%s", d->original_name);
        integration_status(a, "Could not update MCP configuration."); return;
    }
    if (old < 0) old = a->ctx.mcp_server_count - 1;
    a->ctx.mcp_servers[old].enabled = was_enabled;
    /* Upserts invalidate the discovery cache without making any request. */
    a->ctx.mcp_tool_count = 0;
    for (i = 0; i < a->ctx.mcp_server_count; i++) a->ctx.mcp_servers[i].tools_loaded = 0;
    rc = vs_persist_settings(&a->ctx); /* MCP APIs currently ignore persistence errors. */
    integration_load(a, old);
    integration_status(a, rc == 0 ? "Saved. No connection started. Refresh explicitly to discover tools."
                                  : "Changed in memory, but saving settings failed. Retry Save.");
}

static void integration_remove(App *a)
{
    UIIntegrationDraft *d = &integration_draft;
    int rc;
    if (a->worker_busy) { integration_status(a, "Wait for the active task before removing an MCP server."); return; }
    if (d->selected < 0 || d->selected >= a->ctx.mcp_server_count ||
        strcmp(d->original_name, a->ctx.mcp_servers[d->selected].name)) {
        integration_status(a, "Select a saved server to remove."); return;
    }
    if (!d->remove_pending) { d->remove_pending = 1; integration_status(a, "Click Confirm remove to delete this server configuration."); return; }
    if (vs_mcp_remove(&a->ctx, d->original_name) != 0) { integration_status(a, "Could not remove server."); return; }
    rc = vs_persist_settings(&a->ctx);
    integration_load(a, a->ctx.mcp_server_count ? 0 : -1);
    integration_status(a, rc == 0 ? "Server removed and settings saved." : "Removed in memory, but saving settings failed.");
}

/* Discovery shares the serialized worker slot, but has its own completion
 * event: it must not run agent finalization or manufacture a provider reply. */
static void *integration_refresh_worker(void *userdata)
{
    App *a = (App *)userdata;
    UIWorkerEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = 4;
    ev.step = vs_mcp_refresh_all(&a->ctx, 1);
    (void)worker_write_event(a, &ev);
    return NULL;
}

static void integration_finish_refresh(App *a, int rc)
{
    if (!a->worker_started) return;
    pthread_join(a->worker_thread, NULL);
    a->worker_started = 0;
    a->worker_busy = 0;
    vs_cancel_clear(&a->ctx);
    if (rc < 0) integration_status(a, "MCP refresh failed or was cancelled. Check server configuration and logs.");
    else {
        char status[160];
        snprintf(status, sizeof(status), "Refresh complete: %d tool(s) discovered across %d server(s).", rc, a->ctx.mcp_server_count);
        integration_status(a, status);
    }
}

static void integration_refresh(App *a)
{
    if (a->worker_busy) { integration_status(a, "Wait for the active task before refreshing MCP tools."); return; }
    integration_draft.remove_pending = 0;
    if (a->worker_pipe[0] < 0 || a->worker_pipe[1] < 0) {
        integration_status(a, "Cannot refresh: worker event pipe is unavailable."); return;
    }
    vs_cancel_clear(&a->ctx);
    a->worker_busy = 1;
    integration_status(a, "Refreshing MCP tools (may start configured commands or contact servers)...");
    if (vs_thread_create_large_stack(&a->worker_thread, integration_refresh_worker, a) != 0) {
        a->worker_busy = 0;
        integration_status(a, "Could not start MCP refresh worker.");
        return;
    }
    a->worker_started = 1;
}

static void integration_toggle_enabled(App *a)
{
    UIIntegrationDraft *d = &integration_draft;
    VSMcpServer *s;
    int i, rc;
    d->remove_pending = 0;
    if (a->worker_busy) { integration_status(a, "Wait for the active task before changing MCP configuration."); return; }
    if (d->selected < 0 || d->selected >= a->ctx.mcp_server_count ||
        strcmp(d->original_name, a->ctx.mcp_servers[d->selected].name)) {
        integration_status(a, "Select a saved server first."); return;
    }
    s = &a->ctx.mcp_servers[d->selected];
    s->enabled = !s->enabled;
    a->ctx.mcp_tool_count = 0;
    for (i = 0; i < a->ctx.mcp_server_count; i++) a->ctx.mcp_servers[i].tools_loaded = 0;
    rc = vs_persist_settings(&a->ctx);
    integration_status(a, rc != 0 ? "Changed in memory, but saving settings failed. Retry Save." :
                       s->enabled ? "Server enabled. Refresh explicitly to discover tools." :
                                    "Server disabled. Its tools are no longer available.");
}

static int integration_hit(int px, int py, int x, int y, int w, int h)
{
    return px >= x && px < x + w && py >= y && py < y + h;
}

/* Clipping locally avoids relying on text helpers in the parent translation
 * unit and keeps long URLs, commands and server names inside their columns. */
static void integration_text(App *a, int x, int y, int width, unsigned long color, const char *text)
{
    char out[512];
    int n;
    if (width <= 0) return;
    snprintf(out, sizeof(out), "%s", text ? text : "");
    n = (int)strlen(out);
    while (n > 0 && XTextWidth(a->font, out, n) > width) out[--n] = 0;
    draw_text(a, a->font, color, x, y, out);
}

static void integration_button(App *a, int x, int y, int w, const char *label, int active)
{
    fill_round(a, x, y, w, 30, 6, active ? a->c.accent : a->c.soft);
    integration_text(a, x + 9, y + 21, w - 18, a->c.text, label);
}

static void draw_integrations_modal(App *a, int x, int y, int w, int h)
{
    UIIntegrationDraft *d = &integration_draft;
    int i, row, visible, left = x + 20, top = y + 68;
    int listw = w / 3 - 24, ex = x + w / 3 + 12, ew = w - w / 3 - 32;
    char line[256];
    const char *key = getenv("TAVILY_API_KEY"), *override = getenv("VIBESOLARIS_SEARCH_URL");
    /* Below the header footprint no drawing rectangle is safe. The parent
     * Escape handler must remain available to dismiss this modal. */
    if (w < 100 || h < 70) return;
    integration_text(a, left, y + 32, w - 110, a->c.text, "Integrations");
    integration_button(a, x + w - 80, y + 12, 60, "Close", 0);
    if (w < UI_INTEGRATIONS_MIN_W || h < UI_INTEGRATIONS_MIN_H) {
        integration_text(a, left, y + 68, w - 40, a->c.muted, "Enlarge the window to manage integrations.");
        return;
    }
    /* Keep Close available, but do not even inspect counts during discovery.
     * The worker owns the live MCP context until its completion is joined. */
    if (a->worker_busy) {
        integration_text(a, left, y + 68, w - 40, a->c.muted, "MCP configuration is unavailable while a task is running.");
        integration_text(a, left, y + h - 27, w - 40, a->c.text, d->status);
        return;
    }
    if (!d->loaded) integration_load(a, a->ctx.mcp_server_count ? 0 : -1);
    integration_text(a, left, y + 56, w - 40, a->c.muted, "MCP servers and built-in connectors");
    visible = (h - 270) / 32;
    if (visible < 1) visible = 1;
    if (d->list_offset > a->ctx.mcp_server_count - 1) d->list_offset = 0;
    for (row = 0, i = d->list_offset; i < a->ctx.mcp_server_count && row < visible; i++, row++) {
        fill_round(a, left, top + row * 32, listw, 29, 5, i == d->selected ? a->c.soft : a->c.panel);
        snprintf(line, sizeof(line), "%s [%s]", a->ctx.mcp_servers[i].name,
                 a->ctx.mcp_servers[i].transport == VS_MCP_HTTP ? "http" : "stdio");
        integration_text(a, left + 7, top + row * 32 + 20, listw - 14, a->c.text, line);
    }
    if (!a->ctx.mcp_server_count) integration_text(a, left, top + 20, listw, a->c.muted, "No MCP servers yet");
    integration_button(a, left, y + h - 194, listw, "+ Add MCP server", 0);
    integration_button(a, left, y + h - 158, listw / 2 - 3, "Previous", 0);
    integration_button(a, left + listw / 2 + 3, y + h - 158, listw / 2 - 3, "Next", 0);
    integration_text(a, ex, top + 17, ew, a->c.text, d->selected < 0 ? "New MCP server" : "Server details / edit");
    integration_button(a, ex, top + 29, 90, "stdio", !d->transport);
    integration_button(a, ex + 98, top + 29, 90, "HTTP", d->transport);
    for (row = 0; row < (d->transport ? 3 : 2); row++) {
        const char *label = row == 0 ? "Server name" : row == 1 ? (d->transport ? "HTTP URL" : "Command") : "Bearer token (optional)";
        /* URLs can contain query credentials, and stdio commands can embed
         * tokens in arguments. Keep credential-bearing configuration out of
         * the overview just as Authentication hides configured endpoints. */
        const char *value = row == 0 ? d->name : row == 1 ?
            (*(d->transport ? d->url : d->command) ? "Configured / click to edit" : "Click to edit") :
            (*d->token ? "******** (configured)" : "Not set");
        int fy = top + 78 + row * 60;
        integration_text(a, ex, fy, ew, a->c.muted, label);
        fill_round(a, ex, fy + 7, ew, 32, 5, a->c.soft);
        integration_text(a, ex + 8, fy + 28, ew - 16, a->c.text, *value ? value : "Click to edit");
    }
    if (d->selected >= 0 && d->selected < a->ctx.mcp_server_count) {
        VSMcpServer *s = &a->ctx.mcp_servers[d->selected];
        snprintf(line, sizeof(line), "%s / %s", s->enabled ? "Enabled" : "Disabled", s->tools_loaded ? "Tools discovered" : "Not refreshed");
        integration_text(a, ex, y + h - 194, ew - 100, a->c.muted, line);
        integration_button(a, ex + ew - 94, y + h - 222, 94, s->enabled ? "Disable" : "Enable", 0);
    }
    integration_button(a, ex, y + h - 180, 75, "Save", 1);
    integration_button(a, ex + 83, y + h - 180, 140, d->remove_pending ? "Confirm remove" : "Remove", 0);
    integration_button(a, ex + 231, y + h - 180, ew - 231, "Refresh all", 0);
    integration_text(a, left, y + h - 107, w - 40, a->c.muted, "Web search: Tavily with DuckDuckGo fallback (built in)");
    snprintf(line, sizeof(line), "TAVILY_API_KEY: %s | VIBESOLARIS_SEARCH_URL: %s (environment only)",
             key && *key ? "configured (hidden)" : "not set / keyless", override && *override ? "configured" : "not set");
    integration_text(a, left, y + h - 85, w - 40, a->c.muted, line);
    integration_text(a, left, y + h - 57, w - 40, a->c.muted, "Save config only. Refresh may launch stdio commands and make network requests.");
    integration_text(a, left, y + h - 27, w - 40, a->c.text, d->status);
}

/* All hit rectangles share the drawing geometry. Wheel callers can use the
 * previous/next paging behavior instead of introducing a second list layout. */
static int integrations_click(App *a, int px, int py, int x, int y, int w, int h)
{
    UIIntegrationDraft *d = &integration_draft;
    int row, visible = (h - 270) / 32;
    int left = x + 20, top = y + 68, listw = w / 3 - 24;
    int ex = x + w / 3 + 12, ew = w - w / 3 - 32;
    if (visible < 1) visible = 1;
    if (w < 100 || h < 70) return 1;
    if (integration_hit(px, py, x + w - 80, y + 12, 60, 30)) {
        integration_clear_draft(); a->modal = MODAL_NONE; return 1;
    }
    if (w < UI_INTEGRATIONS_MIN_W || h < UI_INTEGRATIONS_MIN_H) return 1;
    if (a->worker_busy) return 1;
    if (!d->loaded) integration_load(a, a->ctx.mcp_server_count ? 0 : -1);
    if (integration_hit(px, py, left, top, listw, visible * 32)) {
        row = d->list_offset + (py - top) / 32;
        if (row < a->ctx.mcp_server_count) integration_load(a, row);
    } else if (integration_hit(px, py, left, y + h - 194, listw, 30)) integration_load(a, -1);
    else if (integration_hit(px, py, left, y + h - 158, listw / 2 - 3, 30)) {
        d->list_offset -= visible; if (d->list_offset < 0) d->list_offset = 0;
    } else if (integration_hit(px, py, left + listw / 2 + 3, y + h - 158, listw / 2 - 3, 30)) {
        if (d->list_offset + visible < a->ctx.mcp_server_count) d->list_offset += visible;
    } else if (integration_hit(px, py, ex, top + 29, 90, 30) ||
               integration_hit(px, py, ex + 98, top + 29, 90, 30)) {
        d->transport = px >= ex + 98; d->remove_pending = 0;
    } else if (integration_hit(px, py, ex + ew - 94, y + h - 222, 94, 30)) integration_toggle_enabled(a);
    else if (integration_hit(px, py, ex, y + h - 180, 75, 30)) integration_save(a);
    else if (integration_hit(px, py, ex + 83, y + h - 180, 140, 30)) integration_remove(a);
    else if (integration_hit(px, py, ex + 231, y + h - 180, ew - 231, 30)) integration_refresh(a);
    else for (row = 0; row < (d->transport ? 3 : 2); row++) {
        if (integration_hit(px, py, ex, top + 85 + row * 60, ew, 32)) {
            size_t capacity;
            /* Starting an edit cancels destructive confirmation even when the
             * field editor is subsequently cancelled without applying. */
            d->remove_pending = 0;
            d->field = row == 0 ? 0 : row == 1 ? (d->transport ? 2 : 1) : 3;
            open_modal(a, MODAL_INTEGRATION_EDIT, integration_field_value(&capacity));
            break;
        }
    }
    return 1;
}
