/* SPDX-License-Identifier: Unlicense */
/* Integration contract: gui.c owns OAuth begin/poll/cancel and persistence.
 * Keep oauth_provider bound to oauth_flow.provider while a login is active;
 * provider navigation must never redirect an in-flight callback to a new slot.
 * API-key input remains in the parent's masked MODAL_KEY editor. Never render
 * credential values here or invent OAuth registration defaults.
 */
/* Included by gui.c after modal_geometry(), before draw_modal().
 * Integration contract: MODAL_AUTH_DETAIL, App.auth_focus, and forward
 * declaration of open_modal().  auth_click returns 2 for an explicit console
 * link request; the caller opens auth_console_url() with its browser helper.
 * auth_key() uses the same return convention. Dispatch both handlers before
 * generic modal text handling and use auth_geometry() for drawing/hit tests.
 * Initialize provider_sel = auth_provider_index(a) when opening the chooser.
 * Parent editors must mask keys/proxy credentials and lock commits while
 * worker_busy or oauth_flow.active, not only lock entry to the editor.
 * No credentials, client IDs, or provider endpoint defaults live in this UI.
 */

enum { AUTH_KEY, AUTH_ENDPOINT, AUTH_PROTOCOL, AUTH_PROXY, AUTH_ACCOUNT,
       AUTH_CONSOLE, AUTH_BACK, AUTH_CLOSE, AUTH_ACTION_COUNT };

static int auth_provider_index(const App *a)
{
    int i;
    const char *name = a->ctx.provider.name;
    /* Highlight the canonical entry when configuration retains an alias. */
    if (!strcmp(name, "anthropic")) name = "claude";
    else if (!strcmp(name, "google")) name = "gemini";
    else if (!strcmp(name, "zhipu")) name = "glm";
    for (i = 0; i < PROVIDER_COUNT; i++)
        if (!strcmp(name, provider_names[i])) return i;
    return 0;
}

static const char *auth_console_url(const App *a)
{
    const char *p = a->ctx.provider.name;
    if (!strcmp(p, "openai")) return "https://platform.openai.com/api-keys";
    if (!strcmp(p, "anthropic") || !strcmp(p, "claude")) return "https://console.anthropic.com/settings/keys";
    if (!strcmp(p, "gemini") || !strcmp(p, "google")) return "https://aistudio.google.com/apikey";
    if (!strcmp(p, "qwen")) return "https://bailian.console.aliyun.com/";
    if (!strcmp(p, "glm") || !strcmp(p, "glm-coding") || !strcmp(p, "zhipu")) return "https://open.bigmodel.cn/";
    if (!strcmp(p, "kimi")) return "https://platform.moonshot.cn/console/api-keys";
    if (!strcmp(p, "ernie")) return "https://console.bce.baidu.com/qianfan/";
    if (!strcmp(p, "deepseek")) return "https://platform.deepseek.com/api_keys";
    if (!strcmp(p, "openrouter")) return "https://openrouter.ai/settings/keys";
    if (!strcmp(p, "groq")) return "https://console.groq.com/keys";
    if (!strcmp(p, "mistral")) return "https://console.mistral.ai/";
    if (!strcmp(p, "xai")) return "https://console.x.ai/";
    return NULL;
}

static int auth_has_account(const App *a)
{
    return !strcmp(a->ctx.provider.name, "openai") ||
           !strcmp(a->ctx.provider.name, "anthropic") ||
           !strcmp(a->ctx.provider.name, "claude");
}

static int auth_can_switch_protocol(const App *a)
{
    return vs_provider_supports_protocol(a->ctx.provider.kind, VS_PROTOCOL_OPENAI) &&
           vs_provider_supports_protocol(a->ctx.provider.kind, VS_PROTOCOL_ANTHROPIC);
}

static const char *auth_provider_note(const App *a, int line)
{
    const char *p = a->ctx.provider.name;
    if (!strcmp(p, "openai")) {
        if (!line) return "Use an OpenAI Platform API key for separately billed API access.";
        if (line == 1) return "ChatGPT sign-in is documented for Codex, not a general API login.";
        return "OAuth here requires official application registration for VibeSolaris.";
    }
    if (!strcmp(p, "anthropic") || !strcmp(p, "claude")) {
        if (!line) return "Use a Claude Console API key for this third-party application.";
        if (line == 1) return "Claude subscription OAuth is restricted to Anthropic's own products.";
        return "Account settings retain the existing registered-client safety checks.";
    }
    if (!strcmp(p, "gemini") || !strcmp(p, "google")) {
        if (!line) return "Create a Gemini API key in Google AI Studio for your project.";
        if (line == 1) return "Project quotas, billing and regional availability apply to API requests.";
        return "Google consumer sign-in is not configured by this provider screen.";
    }
    if (!strcmp(p, "qwen")) {
        if (!line) return "Use a DashScope / Alibaba Cloud Model Studio API key.";
        if (line == 1) return "Choose the endpoint for your account region and service access.";
        return "Match the selected protocol to the endpoint's supported API format.";
    }
    if (!strcmp(p, "glm") || !strcmp(p, "glm-coding") || !strcmp(p, "zhipu")) {
        if (!line) return "Use a Zhipu / GLM platform API key for the selected endpoint.";
        if (line == 1) return "General API and coding-plan endpoints may have different access rules.";
        return "Select only a protocol supported by your endpoint and account.";
    }
    if (!strcmp(p, "deepseek")) {
        if (!line) return "Create your API key in the DeepSeek developer platform.";
        if (line == 1) return "API balance and model access are separate from consumer chat access.";
        return "Match the request protocol and endpoint to your provider configuration.";
    }
    if (!strcmp(p, "kimi")) {
        if (!line) return "Create a Moonshot / Kimi API key in the developer console.";
        if (line == 1) return "Consumer Kimi subscriptions do not configure this API connection.";
        return "Use the endpoint region and models enabled for your API account.";
    }
    if (!strcmp(p, "ernie")) {
        if (!line) return "Use the API credentials issued by Baidu Qianfan for your account.";
        if (line == 1) return "Enable the requested models and billing in the Qianfan console.";
        return "Verify endpoint compatibility before sending prompts or attachments.";
    }
    if (!strcmp(p, "openrouter")) {
        if (!line) return "Create an OpenRouter API key and check your available credits.";
        if (line == 1) return "Requests may be routed to upstream model providers.";
        return "Review routing, retention and provider-specific data policies first.";
    }
    if (!strcmp(p, "groq") || !strcmp(p, "mistral") || !strcmp(p, "xai")) {
        if (!line) return "Use an API key from this provider's official developer console.";
        if (line == 1) return "API quotas and billing are separate from consumer chat products.";
        return "Select a model available to your account and configured endpoint.";
    }
    if (!strcmp(p, "ollama")) {
        if (!line) return "Connect to your local Ollama server using its configured API endpoint.";
        if (line == 1) return "A local server may not require a key. Remote hosts can require one.";
        return "Only expose a local model server to networks you trust.";
    }
    if (!line) return "Use credentials issued by the operator of your chosen API endpoint.";
    if (line == 1) return "The endpoint receives your prompts, attachments and authentication.";
    return "Check its API format, privacy policy, billing and model access first.";
}

static void auth_geometry(App *a, int *x, int *y, int *w, int *h)
{
    VSGuiRect r;
    int rows = (PROVIDER_COUNT + 1) / 2;
    int desired = a->modal == MODAL_PROVIDER ? 132 + rows * 58 : 560;
    vs_gui_modal_rect(680, desired, a->width, a->height, UI_TOPBAR_H, &r);
    *x = r.x; *y = r.y; *w = r.w; *h = r.h;
}

static void auth_button_rect(int x, int y, int w, int h, int action, VSGuiRect *r)
{
    /* Reserve the footer before dividing the available body into rows. */
    int off, cw, pitch = (h - 242) / AUTH_CONSOLE;
    if (pitch > 52) pitch = 52;
    if (pitch < 1) pitch = 1;
    if (action < AUTH_CONSOLE) {
        r->x = x + 24; r->y = y + 156 + action * pitch;
        r->w = w - 48; r->h = pitch > 6 ? pitch - 6 : 1;
    } else {
        vs_gui_row_cell(w - 48, 3, 10, action - AUTH_CONSOLE, &off, &cw);
        r->x = x + 24 + off; r->y = y + h - 54;
        r->w = cw; r->h = 34;
    }
}

static int auth_action_enabled(const App *a, int action)
{
    if (action < 0 || action >= AUTH_ACTION_COUNT) return 0;
    if (action == AUTH_PROTOCOL) return auth_can_switch_protocol(a);
    if (action == AUTH_ACCOUNT) return auth_has_account(a);
    if (action == AUTH_CONSOLE) return auth_console_url(a) != NULL;
    return 1;
}

static void auth_select_provider(App *a, int index)
{
    if (index < 0 || index >= PROVIDER_COUNT) return;
    /* Reopening the active provider is navigation, not a configuration change.
     * In particular, let users return to Account to cancel an active login.
     * Compare canonical indices so retained provider aliases remain read-only.
     */
    if (index == auth_provider_index(a)) {
        a->provider_sel = index;
        a->auth_focus = AUTH_KEY;
        open_modal(a, MODAL_AUTH_DETAIL, NULL);
        return;
    }
    if (a->worker_busy || a->oauth_flow.active) {
        snprintf(a->status, sizeof(a->status), "Finish the current action or cancel login before switching providers");
        return;
    }
    if (vs_set_provider(&a->ctx, provider_names[index]) != 0) {
        snprintf(a->status, sizeof(a->status), "Could not select provider %s", provider_labels[index]);
        return;
    }
    if (vs_persist_settings(&a->ctx) == 0)
        snprintf(a->status, sizeof(a->status), "%s selected and saved", provider_labels[index]);
    else
        snprintf(a->status, sizeof(a->status), "%s selected, but configuration save failed", provider_labels[index]);
    a->provider_sel = auth_provider_index(a);
    a->auth_focus = AUTH_KEY;
    open_modal(a, MODAL_AUTH_DETAIL, NULL);
}

static int auth_activate(App *a, int action)
{
    if (!auth_action_enabled(a, action)) return 1;
    if (action == AUTH_BACK) { open_modal(a, MODAL_PROVIDER, NULL); return 1; }
    if (action == AUTH_CLOSE) { a->modal = MODAL_NONE; return 1; }
    if (action == AUTH_CONSOLE) return 2;
    if (a->worker_busy) {
        snprintf(a->status, sizeof(a->status), "Authentication settings are locked while the agent is working");
        return 1;
    }
    if (a->oauth_flow.active && action != AUTH_ACCOUNT) {
        snprintf(a->status, sizeof(a->status), "Finish or cancel the browser login before changing authentication settings");
        return 1;
    }
    if (action == AUTH_KEY) open_modal(a, MODAL_KEY, a->ctx.provider.api_key);
    else if (action == AUTH_ENDPOINT) open_modal(a, MODAL_BASE, a->ctx.provider.base_url);
    else if (action == AUTH_PROTOCOL) open_modal(a, MODAL_PROTOCOL, NULL);
    else if (action == AUTH_PROXY) open_modal(a, MODAL_PROXY, NULL);
    else if (action == AUTH_ACCOUNT) {
        /* Reopening account settings must retain the active callback's slot. */
        a->oauth_provider = a->oauth_flow.active ? a->oauth_flow.provider :
            (!strcmp(a->ctx.provider.name, "openai") ? VS_OAUTH_OPENAI : VS_OAUTH_CLAUDE);
        open_modal(a, MODAL_ACCOUNT, NULL);
    }
    return 1;
}

/* The caller has already painted the scrim and modal panel. */
static void draw_auth_modal(App *a, int x, int y, int w, int h)
{
    int i, off, cw, by, active = auth_provider_index(a);
    int rows = (PROVIDER_COUNT + 1) / 2, pitch = (h - 108) / rows;
    char value[1024];
    VSGuiRect r;
    if (pitch > 58) pitch = 58;
    draw_ellipsis(a, a->bold, a->c.text, x + 24, y + 34, w - 48,
                  a->modal == MODAL_PROVIDER ? "Authentication" : provider_labels[active]);
    if (a->modal == MODAL_PROVIDER) {
        draw_ellipsis(a, a->small, a->c.muted, x + 24, y + 56, w - 48,
                      "Choose a provider to activate it and manage its own credentials.");
        for (i = 0; i < PROVIDER_COUNT; i++) {
            vs_gui_row_cell(w - 48, 2, 12, i % 2, &off, &cw);
            by = y + 76 + (i / 2) * pitch;
            if (pitch <= 6 || by + pitch - 6 > y + h - 32) continue;
            fill_round(a, x + 24 + off, by, cw, pitch - 6, 8,
                       i == a->provider_sel ? a->c.soft : a->c.panel);
            stroke_round(a, x + 24 + off, by, cw, pitch - 6, 8,
                         i == a->provider_sel ? a->c.accent : a->c.border);
            if (pitch >= 50) {
                draw_ellipsis(a, a->font, a->c.text, x + 36 + off, by + 21, cw - 24, provider_labels[i]);
                draw_ellipsis(a, a->small, i == active ? a->c.accent_dark : a->c.muted,
                              x + 36 + off, by + 39, cw - 24,
                              i == active ? "Active provider / manage settings" : "Select and configure");
            } else {
                draw_ellipsis(a, a->small, i == active ? a->c.accent_dark : a->c.text,
                              x + 36 + off, by + (pitch + 4) / 2, cw - 24, provider_labels[i]);
            }
        }
        draw_ellipsis(a, a->small, a->c.muted, x + 24, y + h - 14, w - 48,
                      "Arrow keys select / Enter opens / Esc closes");
        return;
    }
    for (i = 0; i < 3; i++)
        draw_ellipsis(a, a->small, a->c.muted, x + 24, y + 60 + i * 19,
                      w - 48, auth_provider_note(a, i));
    draw_ellipsis(a, a->small, a->c.muted, x + 24, y + 131, w - 48,
                  "API keys stay masked here. Editors save through the existing settings controls.");
    for (i = 0; i < AUTH_ACTION_COUNT; i++) {
        const char *label;
        int enabled = auth_action_enabled(a, i);
        auth_button_rect(x, y, w, h, i, &r);
        if (i < AUTH_CONSOLE && r.y + r.h > y + h - 64) continue;
        fill_round(a, r.x, r.y, r.w, r.h, 8, i == a->auth_focus ? a->c.soft : a->c.panel);
        stroke_round(a, r.x, r.y, r.w, r.h, 8,
                     i == a->auth_focus && enabled ? a->c.accent : a->c.border);
        label = ""; value[0] = 0;
        switch (i) {
            case AUTH_KEY:
                label = "API key / edit";
                snprintf(value, sizeof(value), "%s", a->ctx.provider.api_key[0] ? "Configured (hidden)" : "Not set"); break;
            case AUTH_ENDPOINT:
                label = "API endpoint / edit";
                /* Endpoints can carry userinfo or query credentials. Never render them here. */
                snprintf(value, sizeof(value), "%s", a->ctx.provider.base_url[0] ? "Configured / open editor to inspect" : "Provider default / open editor to inspect"); break;
            case AUTH_PROTOCOL:
                label = "API protocol";
                snprintf(value, sizeof(value), "%s / %s", vs_protocol_name(a->ctx.provider.protocol),
                         enabled ? "change" : "fixed for this provider"); break;
            case AUTH_PROXY:
                label = "HTTP proxy / edit (shared across providers)";
                /* Proxy URLs may contain credentials outside userinfo, too. */
                snprintf(value, sizeof(value), "%s", "Open masked proxy settings to inspect or change"); break;
            case AUTH_ACCOUNT:
                label = auth_has_account(a) ? "OAuth / account settings" : "OAuth not available for this provider";
                snprintf(value, sizeof(value), "%s", auth_has_account(a) ? "Registered applications only / no subscription-token import" : "Use the provider's API credentials above"); break;
            case AUTH_CONSOLE: label = auth_console_url(a) ? "Open API console" : "No console link"; break;
            case AUTH_BACK: label = "All providers"; break;
            case AUTH_CLOSE: label = "Close"; break;
        }
        /* Short windows keep all actions visible on a single baseline. */
        if (i < AUTH_CONSOLE && r.h < 42) {
            char compact[1200];
            snprintf(compact, sizeof(compact), "%s / %s", label, value);
            draw_ellipsis(a, a->small, enabled ? a->c.text : a->c.muted,
                          r.x + 12, r.y + (r.h + 10) / 2, r.w - 24, compact);
        } else {
            draw_ellipsis(a, i < AUTH_CONSOLE ? a->small : a->font,
                          enabled ? a->c.text : a->c.muted, r.x + 12, r.y + (i < AUTH_CONSOLE ? 17 : 23), r.w - 24, label);
            if (i < AUTH_CONSOLE)
                draw_ellipsis(a, a->small, a->c.muted, r.x + 12, r.y + 36, r.w - 24, value);
        }
    }
    draw_ellipsis(a, a->small, a->c.muted, x + 24, y + h - 70, w - 48,
                  "Tab / arrows select, Enter opens. Esc returns to all providers.");
}

/* Returns 0 outside the auth UI, 1 handled, 2 open the official console URL. */
static int auth_click(App *a, int mx, int my)
{
    int x, y, w, h, i, off, cw, by, pitch;
    VSGuiRect r;
    if (a->modal != MODAL_PROVIDER && a->modal != MODAL_AUTH_DETAIL) return 0;
    auth_geometry(a, &x, &y, &w, &h);
    if (a->modal == MODAL_PROVIDER) {
        pitch = (h - 108) / ((PROVIDER_COUNT + 1) / 2);
        if (pitch > 58) pitch = 58;
        for (i = 0; i < PROVIDER_COUNT; i++) {
            vs_gui_row_cell(w - 48, 2, 12, i % 2, &off, &cw);
            by = y + 76 + (i / 2) * pitch;
            if (pitch > 6 && by + pitch - 6 <= y + h - 32 && mx >= x + 24 + off && mx < x + 24 + off + cw && my >= by && my < by + pitch - 6) {
                a->provider_sel = i; auth_select_provider(a, i); return 1;
            }
        }
        return 1;
    }
    for (i = 0; i < AUTH_ACTION_COUNT; i++) {
        auth_button_rect(x, y, w, h, i, &r);
        if (i < AUTH_CONSOLE && r.y + r.h > y + h - 64) continue;
        if (mx >= r.x && mx < r.x + r.w && my >= r.y && my < r.y + r.h) {
            a->auth_focus = i;
            return auth_activate(a, i);
        }
    }
    return 1;
}

static int auth_key(App *a, KeySym key, unsigned state)
{
    int step, count;
    if (a->modal != MODAL_PROVIDER && a->modal != MODAL_AUTH_DETAIL) return 0;
    if (key == XK_Escape) {
        if (a->modal == MODAL_AUTH_DETAIL) open_modal(a, MODAL_PROVIDER, NULL);
        else a->modal = MODAL_NONE;
        return 1;
    }
    if (a->modal == MODAL_PROVIDER) {
        if (a->provider_sel < 0 || a->provider_sel >= PROVIDER_COUNT)
            a->provider_sel = auth_provider_index(a);
        if (key == XK_Return || key == XK_KP_Enter) auth_select_provider(a, a->provider_sel);
        else if (key == XK_Left || key == XK_Right || key == XK_Up || key == XK_Down || key == XK_Tab || key == XK_ISO_Left_Tab) {
            step = key == XK_Up ? -2 : key == XK_Down ? 2 :
                   (key == XK_Left || key == XK_ISO_Left_Tab || (key == XK_Tab && (state & ShiftMask))) ? -1 : 1;
            a->provider_sel = (a->provider_sel + step + PROVIDER_COUNT) % PROVIDER_COUNT;
        }
        return 1;
    }
    if (a->auth_focus < 0 || a->auth_focus >= AUTH_ACTION_COUNT)
        a->auth_focus = AUTH_KEY;
    if (key == XK_Return || key == XK_KP_Enter || key == XK_space) return auth_activate(a, a->auth_focus);
    if (key == XK_Tab || key == XK_ISO_Left_Tab || key == XK_Up || key == XK_Down || key == XK_Left || key == XK_Right) {
        step = (key == XK_Up || key == XK_Left || key == XK_ISO_Left_Tab || (key == XK_Tab && (state & ShiftMask))) ? -1 : 1;
        for (count = 0; count < AUTH_ACTION_COUNT; count++) {
            a->auth_focus = (a->auth_focus + step + AUTH_ACTION_COUNT) % AUTH_ACTION_COUNT;
            if (auth_action_enabled(a, a->auth_focus)) break;
        }
    }
    return 1;
}
