/* SPDX-License-Identifier: Unlicense */
/* Stub implementations for missing config functions */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>
#include <limits.h>
#include <stdint.h>

/* Load configuration from file */
int vs_load_config(VSContext *ctx, const char *path) {
    if (!ctx) return -1;

    /* Load settings from settings store */
    const char *val;

    /* Load provider - use vs_set_provider to properly set provider.kind */
    val = vs_settings_get(&ctx->settings, "provider");
    if (val) {
        vs_set_provider(ctx, val);  /* Use vs_set_provider instead of strncpy */
    }

    /* Protocol and effort are shared by both frontends, not TUI-only defaults. */
    val = vs_settings_get(&ctx->settings, "protocol");
    if (val) (void)vs_set_protocol(ctx, val);
    val = vs_settings_get(&ctx->settings, "effort");
    if (val) {
        char *end;
        long effort = strtol(val, &end, 10);
        if (end != val && *end == '\0' && effort >= 0 && effort <= 6)
            ctx->effort = (int)effort;
    }

    /* Load model */
    val = vs_settings_get(&ctx->settings, "model");
    if (val) {
        strncpy(ctx->provider.model, val, sizeof(ctx->provider.model) - 1);
        ctx->provider.model[sizeof(ctx->provider.model) - 1] = 0;
    }

    /* Load base URL */
    val = vs_settings_get(&ctx->settings, "base_url");
    if (val) {
        strncpy(ctx->provider.base_url, val, sizeof(ctx->provider.base_url) - 1);
        ctx->provider.base_url[sizeof(ctx->provider.base_url) - 1] = 0;
    }

        /* Load cache setting */
    val = vs_settings_get(&ctx->settings, "cache_enabled");
    if (val) {
        ctx->cache_enabled = (strcmp(val, "true") == 0 || strcmp(val, "1") == 0);
    }

    /* Load native tools setting */
    val = vs_settings_get(&ctx->settings, "native_tools_enabled");
    if (val) {
        ctx->native_tools_enabled = (strcmp(val, "true") == 0 || strcmp(val, "1") == 0);
    }

    /* Load Anthropic auth mode */
    val = vs_settings_get(&ctx->settings, "anthropic_auth");
    if (val) {
        ctx->provider_anthropic_auth[(int)ctx->provider.kind] = atoi(val);
    }

    (void)path; /* path parameter not used, settings store has its own paths */
    return 0;
}

/* Save configuration to a requested plain-text legacy export.  Secrets are
 * deliberately omitted except for the API key used by the historical export;
 * Claude OAuth access and refresh tokens are never written here. */
static int config_write_plain(const VSContext *ctx, const char *path)
{
    FILE *f;
    char *text;
    if (!ctx || !path || !*path) return -1;
    text = vs_config_serialize(ctx);
    if (!text) return -1;
    f = fopen(path, "w");
    if (!f) { memset(text, 0, strlen(text)); free(text); return -1; }
    /* The serialized form is line-oriented key=value text.  Filter the two
     * Claude session credentials from the legacy, human-readable export. */
    {
        const char *line = text;
        while (*line) {
            const char *end = strchr(line, '\n');
            size_t n = end ? (size_t)(end - line) : strlen(line);
            if (strncmp(line, "claude_oauth_access_token=", 26) != 0 &&
                strncmp(line, "claude_oauth_refresh_token=", 27) != 0) {
                if (fwrite(line, 1, n, f) != n || fputc('\n', f) == EOF) {
                    fclose(f); memset(text, 0, strlen(text)); free(text); return -1;
                }
            }
            line = end ? end + 1 : line + n;
        }
    }
    if (fclose(f) != 0) { memset(text, 0, strlen(text)); free(text); return -1; }
    memset(text, 0, strlen(text));
    free(text);
    return 0;
}

int vs_save_config(const VSContext *ctx, const char *path)
{
    return config_write_plain(ctx, path);
}

/* Set provider */
int vs_set_provider(VSContext *ctx, const char *name) {
    if (!ctx || !name) return -1;

    /* Copy provider name */
    strncpy(ctx->provider.name, name, sizeof(ctx->provider.name) - 1);
    ctx->provider.name[sizeof(ctx->provider.name) - 1] = 0;

    /* Set provider kind based on name */
    if (strcmp(name, "openai") == 0) {
        ctx->provider.kind = VS_PROVIDER_OPENAI;
    } else if (strcmp(name, "claude") == 0) {
        ctx->provider.kind = VS_PROVIDER_CLAUDE;
    } else if (strcmp(name, "gemini") == 0) {
        ctx->provider.kind = VS_PROVIDER_GEMINI;
    } else if (strcmp(name, "glm") == 0) {
        ctx->provider.kind = VS_PROVIDER_GLM;
    } else if (strcmp(name, "glm-coding") == 0) {
        ctx->provider.kind = VS_PROVIDER_GLM_CODING;
    } else if (strcmp(name, "kimi") == 0) {
        ctx->provider.kind = VS_PROVIDER_KIMI;
    } else if (strcmp(name, "qwen") == 0) {
        ctx->provider.kind = VS_PROVIDER_QWEN;
    } else if (strcmp(name, "ernie") == 0) {
        ctx->provider.kind = VS_PROVIDER_ERNIE;
    } else if (strcmp(name, "deepseek") == 0) {
        ctx->provider.kind = VS_PROVIDER_DEEPSEEK;
    } else if (strcmp(name, "custom") == 0) {
        ctx->provider.kind = VS_PROVIDER_CUSTOM;
    } else {
        return -1; /* Unknown provider */
    }

    /* Set default protocol for provider */
    if (ctx->provider.kind == VS_PROVIDER_CLAUDE) {
        ctx->provider.protocol = VS_PROTOCOL_ANTHROPIC;
    } else if (ctx->provider.kind == VS_PROVIDER_GEMINI) {
        ctx->provider.protocol = VS_PROTOCOL_GEMINI;
    } else {
        /* Most providers use OpenAI-compatible protocol */
        ctx->provider.protocol = VS_PROTOCOL_OPENAI;
    }

    return 0;
}

/* Set model */
void vs_set_model(VSContext *ctx, const char *model) {
    if (!ctx || !model) return;
    strncpy(ctx->provider.model, model, sizeof(ctx->provider.model) - 1);
    ctx->provider.model[sizeof(ctx->provider.model) - 1] = 0;
}

/* Set API key */
void vs_set_api_key(VSContext *ctx, const char *key) {
    if (!ctx || !key) return;
    strncpy(ctx->provider.api_key, key, sizeof(ctx->provider.api_key) - 1);
    ctx->provider.api_key[sizeof(ctx->provider.api_key) - 1] = 0;
    if (ctx->provider.kind == VS_PROVIDER_CUSTOM) {
        strncpy(ctx->provider_api_keys[VS_PROVIDER_CUSTOM], key,
                sizeof(ctx->provider_api_keys[0]) - 1);
        ctx->provider_api_keys[VS_PROVIDER_CUSTOM][sizeof(ctx->provider_api_keys[0]) - 1] = 0;
    }
}

/* Set base URL */
void vs_set_base_url(VSContext *ctx, const char *url) {
    if (!ctx || !url) return;
    strncpy(ctx->provider.base_url, url, sizeof(ctx->provider.base_url) - 1);
    ctx->provider.base_url[sizeof(ctx->provider.base_url) - 1] = 0;
    if (ctx->provider.kind == VS_PROVIDER_CUSTOM) {
        strncpy(ctx->provider_openai_urls[VS_PROVIDER_CUSTOM], url,
                sizeof(ctx->provider_openai_urls[0]) - 1);
        ctx->provider_openai_urls[VS_PROVIDER_CUSTOM][sizeof(ctx->provider_openai_urls[0]) - 1] = 0;
        strncpy(ctx->provider_anthropic_urls[VS_PROVIDER_CUSTOM], url,
                sizeof(ctx->provider_anthropic_urls[0]) - 1);
        ctx->provider_anthropic_urls[VS_PROVIDER_CUSTOM][sizeof(ctx->provider_anthropic_urls[0]) - 1] = 0;
    }
}

/* Set protocol */
int vs_set_protocol(VSContext *ctx, const char *protocol) {
    if (!ctx || !protocol) return -1;
    if (strcmp(protocol, "openai") == 0) {
        ctx->provider.protocol = VS_PROTOCOL_OPENAI;
    } else if (strcmp(protocol, "anthropic") == 0) {
        ctx->provider.protocol = VS_PROTOCOL_ANTHROPIC;
    }
    return 0;
}

/* Set proxy */
int vs_set_proxy(VSContext *ctx, const char *proxy) {
    if (!ctx) return -1;
    if (proxy && *proxy) {
        strncpy(ctx->proxy, proxy, sizeof(ctx->proxy) - 1);
        ctx->proxy[sizeof(ctx->proxy) - 1] = 0;
    } else {
        ctx->proxy[0] = 0;
    }
    return 0;
}

/* Get protocol name */
const char *vs_protocol_name(VSProtocolKind protocol) {
    switch (protocol) {
        case VS_PROTOCOL_OPENAI: return "openai";
        case VS_PROTOCOL_ANTHROPIC: return "anthropic";
        default: return "unknown";
    }
}

/* Get redacted proxy string */
void vs_proxy_redacted(const VSContext *ctx, char *out, size_t cap) {
    if (!ctx || !out || cap == 0) return;

    const char *proxy = ctx->proxy;
    if (!proxy || !*proxy) {
        out[0] = 0;
        return;
    }

    /* Copy and redact password */
    strncpy(out, proxy, cap - 1);
    out[cap - 1] = 0;

    char *at = strchr(out, '@');
    if (at) {
        char *colon = strchr(out, ':');
        if (colon && colon < at) {
            /* Found user:pass@host format, redact password */
            char *p = colon + 1;
            while (p < at) {
                *p++ = '*';
            }
        }
    }
}

/* Append to a bounded, growable JSON buffer. */
typedef struct {
    char *data;
    size_t len;
    size_t cap;
    int failed;
} VSConfigBuffer;

static int config_buffer_reserve(VSConfigBuffer *b, size_t extra)
{
    size_t need, cap;
    char *next;
    if (!b || b->failed || extra > SIZE_MAX - b->len - 1) return -1;
    need = b->len + extra + 1;
    if (need <= b->cap) return 0;
    cap = b->cap ? b->cap : 256;
    while (cap < need) {
        if (cap > SIZE_MAX / 2) { cap = need; break; }
        cap *= 2;
    }
    next = (char *)realloc(b->data, cap);
    if (!next) { b->failed = 1; return -1; }
    b->data = next;
    b->cap = cap;
    return 0;
}

static int config_buffer_add(VSConfigBuffer *b, const char *text)
{
    size_t n;
    if (!b || !text) return -1;
    n = strlen(text);
    if (config_buffer_reserve(b, n) != 0) return -1;
    memcpy(b->data + b->len, text, n);
    b->len += n;
    b->data[b->len] = 0;
    return 0;
}

static int config_buffer_add_json_string(VSConfigBuffer *b, const char *text)
{
    char *escaped;
    int rc;
    escaped = vs_json_escape(text ? text : "");
    if (!escaped) { if (b) b->failed = 1; return -1; }
    rc = config_buffer_add(b, "\"");
    if (rc == 0) rc = config_buffer_add(b, escaped);
    if (rc == 0) rc = config_buffer_add(b, "\"");
    memset(escaped, 0, strlen(escaped));
    free(escaped);
    return rc;
}

static int config_buffer_add_field(VSConfigBuffer *b, const char *name,
                                   const char *value, int *first)
{
    if (!*first && config_buffer_add(b, ",\n") != 0) return -1;
    if (config_buffer_add(b, "  ") != 0 || config_buffer_add_json_string(b, name) != 0 ||
        config_buffer_add(b, ": ") != 0 || config_buffer_add_json_string(b, value) != 0)
        return -1;
    *first = 0;
    return 0;
}

static int config_buffer_add_bool(VSConfigBuffer *b, const char *name, int value, int *first)
{
    if (!*first && config_buffer_add(b, ",\n") != 0) return -1;
    if (config_buffer_add(b, "  ") != 0 || config_buffer_add_json_string(b, name) != 0 ||
        config_buffer_add(b, value ? ": true" : ": false") != 0)
        return -1;
    *first = 0;
    return 0;
}

static int config_buffer_add_int(VSConfigBuffer *b, const char *name, int value, int *first)
{
    char number[32];
    if (snprintf(number, sizeof(number), "%d", value) < 0) return -1;
    if (!*first && config_buffer_add(b, ",\n") != 0) return -1;
    if (config_buffer_add(b, "  ") != 0 || config_buffer_add_json_string(b, name) != 0 ||
        config_buffer_add(b, ": ") != 0 || config_buffer_add(b, number) != 0)
        return -1;
    *first = 0;
    return 0;
}

/* Persist non-secret settings locally and all configuration, including the API
 * key, in the encrypted per-user configuration. */
int vs_persist_settings(VSContext *ctx)
{
    char number[32];
    char error[128];
    int local_rc, global_rc;
    if (!ctx) return -1;

    if (ctx->provider.name[0])
        (void)vs_settings_set(&ctx->settings, "provider", ctx->provider.name, VS_SETTINGS_LAYER_LOCAL);
    if (ctx->provider.model[0])
        (void)vs_settings_set(&ctx->settings, "model", ctx->provider.model, VS_SETTINGS_LAYER_LOCAL);
    if (ctx->provider.base_url[0])
        (void)vs_settings_set(&ctx->settings, "base_url", ctx->provider.base_url, VS_SETTINGS_LAYER_LOCAL);
    (void)vs_settings_set(&ctx->settings, "cache_enabled",
                          ctx->cache_enabled ? "true" : "false", VS_SETTINGS_LAYER_LOCAL);
    (void)vs_settings_set(&ctx->settings, "native_tools_enabled",
                          ctx->native_tools_enabled ? "true" : "false", VS_SETTINGS_LAYER_LOCAL);
    (void)snprintf(number, sizeof(number), "%d",
                   ctx->provider_anthropic_auth[(int)ctx->provider.kind]);
    (void)vs_settings_set(&ctx->settings, "anthropic_auth", number, VS_SETTINGS_LAYER_LOCAL);

    (void)vs_settings_set(&ctx->settings, "protocol",
                          vs_protocol_name(ctx->provider.protocol), VS_SETTINGS_LAYER_LOCAL);
    local_rc = vs_settings_save_local(&ctx->settings);
    memset(error, 0, sizeof(error));
    global_rc = vs_global_config_save(ctx, error, sizeof(error));
    memset(error, 0, sizeof(error));
    return (local_rc == 0 && global_rc == 0) ? 0 : -1;
}

/* Serialize the complete configuration for the encrypted store.  The
 * line-oriented representation is intentionally easy to migrate from the
 * original config format; values are bounded by their destination fields when
 * read below.  This function is consumed by the encrypted store, not by the
 * plaintext export helper, so OAuth session tokens are retained here. */
static int config_add_line(VSConfigBuffer *b, const char *name, const char *value)
{
    if (config_buffer_add(b, name) != 0 || config_buffer_add(b, "=") != 0 ||
        config_buffer_add(b, value ? value : "") != 0 || config_buffer_add(b, "\n") != 0)
        return -1;
    return 0;
}

static int config_add_number_line(VSConfigBuffer *b, const char *name, long value)
{
    char number[64];
    if (snprintf(number, sizeof(number), "%ld", value) < 0) return -1;
    return config_add_line(b, name, number);
}

static int config_add_oauth(VSConfigBuffer *b, const char *prefix,
                            const VSOAuthConfig *o, int include_tokens)
{
    char key[96];
#define OAUTH_LINE(field, value) do { \
        if (snprintf(key, sizeof(key), "%s_%s", prefix, #field) < 0 || \
            config_add_line(b, key, (value)) != 0) return -1; \
    } while (0)
    OAUTH_LINE(client_id, o->client_id);
    OAUTH_LINE(authorize_url, o->authorize_url);
    OAUTH_LINE(token_url, o->token_url);
    OAUTH_LINE(scopes, o->scopes);
    OAUTH_LINE(redirect_uri, o->redirect_uri);
    if (include_tokens) {
        OAUTH_LINE(access_token, o->access_token);
        OAUTH_LINE(refresh_token, o->refresh_token);
    }
    OAUTH_LINE(token_type, o->token_type);
    {
        long expiry = (long)o->expires_at;
        if (snprintf(key, sizeof(key), "%s_expires_at", prefix) < 0 ||
            config_add_number_line(b, key, expiry) != 0) return -1;
    }
#undef OAUTH_LINE
    return 0;
}

char *vs_config_serialize(const VSContext *ctx)
{
    VSConfigBuffer b = { NULL, 0, 0, 0 };
    int i;
    if (!ctx) return strdup("");
#define LINE(name, value) do { if (config_add_line(&b, (name), (value)) != 0) goto fail; } while (0)
    LINE("provider", ctx->provider.name);
    LINE("model", ctx->provider.model);
    LINE("base_url", ctx->provider.base_url);
    LINE("api_key", ctx->provider.api_key);
    LINE("protocol", vs_protocol_name(ctx->provider.protocol));
    if (config_add_number_line(&b, "effort", ctx->effort) != 0) goto fail;
    LINE("cache_enabled", ctx->cache_enabled ? "true" : "false");
    LINE("native_tools_enabled", ctx->native_tools_enabled ? "true" : "false");
    LINE("proxy_enabled", ctx->proxy_enabled ? "true" : "false");
    for (i = 0; i < VS_PROVIDER_SLOT_COUNT; i++) {
        char key[96], number[32];
        snprintf(key, sizeof(key), "provider_api_key_%d", i); LINE(key, ctx->provider_api_keys[i]);
        snprintf(key, sizeof(key), "provider_openai_url_%d", i); LINE(key, ctx->provider_openai_urls[i]);
        snprintf(key, sizeof(key), "provider_anthropic_url_%d", i); LINE(key, ctx->provider_anthropic_urls[i]);
        snprintf(key, sizeof(key), "provider_protocol_%d", i);
        snprintf(number, sizeof(number), "%d", (int)ctx->provider_protocols[i]); LINE(key, number);
        snprintf(key, sizeof(key), "anthropic_auth_%d", i);
        snprintf(number, sizeof(number), "%d", ctx->provider_anthropic_auth[i]); LINE(key, number);
    }
    LINE("api_key_custom", ctx->provider_api_keys[VS_PROVIDER_CUSTOM]);
    LINE("openai_url_custom", ctx->provider_openai_urls[VS_PROVIDER_CUSTOM]);
    LINE("anthropic_url_custom", ctx->provider_anthropic_urls[VS_PROVIDER_CUSTOM]);
    LINE("protocol_custom", vs_protocol_name(ctx->provider_protocols[VS_PROVIDER_CUSTOM]));
    LINE("anthropic_auth_custom", ctx->provider_anthropic_auth[VS_PROVIDER_CUSTOM] ? "x-api-key" : "bearer");
    if (config_add_oauth(&b, "oauth", &ctx->oauth, 1) != 0 ||
        config_add_oauth(&b, "claude_oauth", &ctx->claude_oauth, 1) != 0) goto fail;
#undef LINE
    return b.data ? b.data : strdup("");
fail:
    if (b.data) { memset(b.data, 0, b.cap); free(b.data); }
    return NULL;
}

static void config_skip_ws(const char **cursor)
{
    while (**cursor && isspace((unsigned char)**cursor)) (*cursor)++;
}

static int config_hex4(const char *s, unsigned *value)
{
    unsigned v = 0;
    int i, d;
    for (i = 0; i < 4; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else return -1;
        v = (v << 4) | (unsigned)d;
    }
    *value = v;
    return 0;
}

static int config_put_utf8(char *out, size_t cap, size_t *used, unsigned cp)
{
    unsigned char bytes[4];
    size_t n, i;
    if (cp <= 0x7f) { bytes[0] = (unsigned char)cp; n = 1; }
    else if (cp <= 0x7ff) { bytes[0] = (unsigned char)(0xc0 | (cp >> 6)); bytes[1] = (unsigned char)(0x80 | (cp & 63)); n = 2; }
    else if (cp <= 0xffff) { bytes[0] = (unsigned char)(0xe0 | (cp >> 12)); bytes[1] = (unsigned char)(0x80 | ((cp >> 6) & 63)); bytes[2] = (unsigned char)(0x80 | (cp & 63)); n = 3; }
    else if (cp <= 0x10ffff) { bytes[0] = (unsigned char)(0xf0 | (cp >> 18)); bytes[1] = (unsigned char)(0x80 | ((cp >> 12) & 63)); bytes[2] = (unsigned char)(0x80 | ((cp >> 6) & 63)); bytes[3] = (unsigned char)(0x80 | (cp & 63)); n = 4; }
    else return -1;
    if (*used > cap - 1 || n > cap - 1 - *used) return -1;
    for (i = 0; i < n; i++) out[(*used)++] = (char)bytes[i];
    out[*used] = 0;
    return 0;
}

static int config_read_string(const char **cursor, char *out, size_t cap)
{
    size_t used = 0;
    if (!cursor || !*cursor || !out || cap == 0 || **cursor != '"') return -1;
    (*cursor)++;
    while (**cursor) {
        unsigned char c = (unsigned char)*(*cursor)++;
        if (c == '"') { out[used] = 0; return 0; }
        if (c < 0x20) return -1;
        if (c != '\\') {
            if (used + 1 >= cap) return -1;
            out[used++] = (char)c;
            continue;
        }
        c = (unsigned char)*(*cursor)++;
        if (c == '"' || c == '\\' || c == '/') {
            if (used + 1 >= cap) return -1;
            out[used++] = (char)c;
        } else if (c == 'b' || c == 'f' || c == 'n' || c == 'r' || c == 't') {
            char translated = c == 'b' ? '\b' : c == 'f' ? '\f' : c == 'n' ? '\n' : c == 'r' ? '\r' : '\t';
            if (used + 1 >= cap) return -1;
            out[used++] = translated;
        } else if (c == 'u') {
            unsigned cp;
            if (config_hex4(*cursor, &cp) != 0) return -1;
            *cursor += 4;
            if (cp >= 0xd800 && cp <= 0xdfff) return -1;
            if (config_put_utf8(out, cap, &used, cp) != 0) return -1;
        } else return -1;
    }
    return -1;
}

static int config_skip_string(const char **cursor)
{
    char scratch[2];
    return config_read_string(cursor, scratch, sizeof(scratch)) == 0 ? 0 : -1;
}

static int config_read_bool(const char **cursor, int *value)
{
    if (strncmp(*cursor, "true", 4) == 0 && !isalnum((unsigned char)(*cursor)[4])) { *value = 1; *cursor += 4; return 0; }
    if (strncmp(*cursor, "false", 5) == 0 && !isalnum((unsigned char)(*cursor)[5])) { *value = 0; *cursor += 5; return 0; }
    return -1;
}

static int config_read_int(const char **cursor, int *value)
{
    char number[32];
    size_t n = 0;
    char *end;
    long parsed;
    if (**cursor == '-') number[n++] = *(*cursor)++;
    while (isdigit((unsigned char)**cursor)) {
        if (n + 1 >= sizeof(number)) return -1;
        number[n++] = *(*cursor)++;
    }
    if (n == 0 || (n == 1 && number[0] == '-')) return -1;
    number[n] = 0;
    parsed = strtol(number, &end, 10);
    if (*end || parsed < INT_MIN || parsed > INT_MAX) return -1;
    *value = (int)parsed;
    return 0;
}

static int config_skip_value(const char **cursor)
{
    if (**cursor == '"') return config_skip_string(cursor);
    if (strncmp(*cursor, "true", 4) == 0) { *cursor += 4; return 0; }
    if (strncmp(*cursor, "false", 5) == 0) { *cursor += 5; return 0; }
    if (strncmp(*cursor, "null", 4) == 0) { *cursor += 4; return 0; }
    while (**cursor && **cursor != ',' && **cursor != '}') {
        if (isspace((unsigned char)**cursor)) break;
        (*cursor)++;
    }
    return 0;
}

static void config_copy_value(char *dst, size_t cap, const char *value)
{
    if (!dst || cap == 0) return;
    strncpy(dst, value ? value : "", cap - 1);
    dst[cap - 1] = 0;
}

static void config_apply_oauth_field(VSOAuthConfig *o, const char *field,
                                     const char *value)
{
    if (!o || !field) return;
#define OAUTH_COPY(name) if (strcmp(field, #name) == 0) { config_copy_value(o->name, sizeof(o->name), value); return; }
    OAUTH_COPY(client_id)
    OAUTH_COPY(authorize_url)
    OAUTH_COPY(token_url)
    OAUTH_COPY(scopes)
    OAUTH_COPY(redirect_uri)
    OAUTH_COPY(access_token)
    OAUTH_COPY(refresh_token)
    OAUTH_COPY(token_type)
#undef OAUTH_COPY
    if (strcmp(field, "expires_at") == 0) o->expires_at = (time_t)strtol(value, NULL, 10);
}

static void config_apply_legacy_field(VSContext *ctx, const char *key,
                                      const char *value)
{
    int index;
    const char *field;
    if (!ctx || !key || !value) return;
    if (strcmp(key, "provider") == 0) { (void)vs_set_provider(ctx, value); return; }
    if (strcmp(key, "model") == 0) { config_copy_value(ctx->provider.model, sizeof(ctx->provider.model), value); return; }
    if (strcmp(key, "base_url") == 0) { config_copy_value(ctx->provider.base_url, sizeof(ctx->provider.base_url), value); return; }
    if (strcmp(key, "api_key") == 0) { config_copy_value(ctx->provider.api_key, sizeof(ctx->provider.api_key), value); return; }
    if (strcmp(key, "protocol") == 0) { (void)vs_set_protocol(ctx, value); return; }
    if (strcmp(key, "effort") == 0) {
        char *end;
        long effort = strtol(value, &end, 10);
        if (end != value && *end == '\0' && effort >= 0 && effort <= 6)
            ctx->effort = (int)effort;
        return;
    }
    if (strcmp(key, "cache_enabled") == 0) { ctx->cache_enabled = strcmp(value, "true") == 0 || strcmp(value, "1") == 0; return; }
    if (strcmp(key, "native_tools_enabled") == 0) { ctx->native_tools_enabled = strcmp(value, "true") == 0 || strcmp(value, "1") == 0; return; }
    if (strcmp(key, "proxy_enabled") == 0) { ctx->proxy_enabled = strcmp(value, "true") == 0 || strcmp(value, "1") == 0; return; }
    if (strncmp(key, "oauth_", 6) == 0) { config_apply_oauth_field(&ctx->oauth, key + 6, value); return; }
    if (strncmp(key, "claude_oauth_", 13) == 0) { config_apply_oauth_field(&ctx->claude_oauth, key + 13, value); return; }
    if (strcmp(key, "api_key_custom") == 0) { config_copy_value(ctx->provider_api_keys[VS_PROVIDER_CUSTOM], sizeof(ctx->provider_api_keys[0]), value); return; }
    if (strcmp(key, "openai_url_custom") == 0) { config_copy_value(ctx->provider_openai_urls[VS_PROVIDER_CUSTOM], sizeof(ctx->provider_openai_urls[0]), value); return; }
    if (strcmp(key, "anthropic_url_custom") == 0) { config_copy_value(ctx->provider_anthropic_urls[VS_PROVIDER_CUSTOM], sizeof(ctx->provider_anthropic_urls[0]), value); return; }
    if (strcmp(key, "protocol_custom") == 0) { ctx->provider_protocols[VS_PROVIDER_CUSTOM] = strcmp(value, "anthropic") == 0 ? VS_PROTOCOL_ANTHROPIC : VS_PROTOCOL_OPENAI; return; }
    if (strcmp(key, "anthropic_auth_custom") == 0) { ctx->provider_anthropic_auth[VS_PROVIDER_CUSTOM] = strcmp(value, "x-api-key") == 0 || strcmp(value, "1") == 0; return; }
    if (sscanf(key, "provider_api_key_%d", &index) == 1 && index >= 0 && index < VS_PROVIDER_SLOT_COUNT) { config_copy_value(ctx->provider_api_keys[index], sizeof(ctx->provider_api_keys[0]), value); return; }
    if (sscanf(key, "provider_openai_url_%d", &index) == 1 && index >= 0 && index < VS_PROVIDER_SLOT_COUNT) { config_copy_value(ctx->provider_openai_urls[index], sizeof(ctx->provider_openai_urls[0]), value); return; }
    if (sscanf(key, "provider_anthropic_url_%d", &index) == 1 && index >= 0 && index < VS_PROVIDER_SLOT_COUNT) { config_copy_value(ctx->provider_anthropic_urls[index], sizeof(ctx->provider_anthropic_urls[0]), value); return; }
    if (sscanf(key, "provider_protocol_%d", &index) == 1 && index >= 0 && index < VS_PROVIDER_SLOT_COUNT) { ctx->provider_protocols[index] = (VSProtocolKind)strtol(value, NULL, 10); return; }
    if (sscanf(key, "anthropic_auth_%d", &index) == 1 && index >= 0 && index < VS_PROVIDER_SLOT_COUNT) { ctx->provider_anthropic_auth[index] = (int)strtol(value, NULL, 10); return; }
}

/* Parse only a bounded JSON object and apply recognized fields. */
int vs_config_apply_text(VSContext *ctx, const char *json)
{
    const char *cursor;
    char key[64], value[VS_MAX_PATH];
    char provider[sizeof(ctx->provider.name)] = {0};
    char model[sizeof(ctx->provider.model)] = {0};
    char base_url[sizeof(ctx->provider.base_url)] = {0};
    char api_key[sizeof(ctx->provider.api_key)] = {0};
    int have_provider = 0, have_model = 0, have_base_url = 0, have_api_key = 0;
    int have_cache = 0, have_native = 0, have_proxy = 0, have_auth = 0;
    int cache = 0, native = 0, proxy = 0, auth = 0;
    if (!ctx || !json) return -1;
    cursor = json;
    config_skip_ws(&cursor);
    if (*cursor != '{') {
        char *copy = strdup(cursor);
        char *save = NULL;
        char *line;
        if (!copy) return -1;
        for (line = strtok_r(copy, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
            char *eq = strchr(line, '=');
            if (!eq) continue;
            *eq++ = 0;
            if (*line && eq) {
                size_t n = strlen(eq);
                while (n && (eq[n - 1] == '\r' || eq[n - 1] == '\n')) eq[--n] = 0;
                config_apply_legacy_field(ctx, line, eq);
            }
        }
        free(copy);
        if (ctx->provider.kind == VS_PROVIDER_CUSTOM) {
            const char *url = ctx->provider.protocol == VS_PROTOCOL_ANTHROPIC ?
                ctx->provider_anthropic_urls[VS_PROVIDER_CUSTOM] : ctx->provider_openai_urls[VS_PROVIDER_CUSTOM];
            if (!*url) url = ctx->provider.protocol == VS_PROTOCOL_ANTHROPIC ?
                ctx->provider_openai_urls[VS_PROVIDER_CUSTOM] : ctx->provider_anthropic_urls[VS_PROVIDER_CUSTOM];
            config_copy_value(ctx->provider_openai_urls[VS_PROVIDER_CUSTOM], sizeof(ctx->provider_openai_urls[0]), url);
            config_copy_value(ctx->provider_anthropic_urls[VS_PROVIDER_CUSTOM], sizeof(ctx->provider_anthropic_urls[0]), url);
            config_copy_value(ctx->provider.base_url, sizeof(ctx->provider.base_url), url);
            config_copy_value(ctx->provider.api_key, sizeof(ctx->provider.api_key), ctx->provider_api_keys[VS_PROVIDER_CUSTOM]);
        }
        return 0;
    }
    if (*cursor++ != '{') return -1;
    for (;;) {
        config_skip_ws(&cursor);
        if (*cursor == '}') { cursor++; break; }
        if (config_read_string(&cursor, key, sizeof(key)) != 0) return -1;
        config_skip_ws(&cursor);
        if (*cursor++ != ':') return -1;
        config_skip_ws(&cursor);
        if (!strcmp(key, "provider")) { if (config_read_string(&cursor, provider, sizeof(provider)) != 0) return -1; have_provider = 1; }
        else if (!strcmp(key, "model")) { if (config_read_string(&cursor, model, sizeof(model)) != 0) return -1; have_model = 1; }
        else if (!strcmp(key, "base_url")) { if (config_read_string(&cursor, base_url, sizeof(base_url)) != 0) return -1; have_base_url = 1; }
        else if (!strcmp(key, "api_key")) { if (config_read_string(&cursor, api_key, sizeof(api_key)) != 0) return -1; have_api_key = 1; }
        else if (!strcmp(key, "cache_enabled")) { if (config_read_bool(&cursor, &cache) != 0) return -1; have_cache = 1; }
        else if (!strcmp(key, "native_tools_enabled")) { if (config_read_bool(&cursor, &native) != 0) return -1; have_native = 1; }
        else if (!strcmp(key, "proxy_enabled")) { if (config_read_bool(&cursor, &proxy) != 0) return -1; have_proxy = 1; }
        else if (!strcmp(key, "anthropic_auth")) { if (config_read_int(&cursor, &auth) != 0) return -1; have_auth = 1; }
        else if (config_skip_value(&cursor) != 0) return -1;
        config_skip_ws(&cursor);
        if (*cursor == ',') { cursor++; continue; }
        if (*cursor == '}') { cursor++; break; }
        return -1;
    }
    config_skip_ws(&cursor);
    if (*cursor != 0) return -1;
    if (have_provider && vs_set_provider(ctx, provider) != 0) return -1;
    if (have_model) memcpy(ctx->provider.model, model, sizeof(model));
    if (have_base_url) memcpy(ctx->provider.base_url, base_url, sizeof(base_url));
    if (have_api_key) memcpy(ctx->provider.api_key, api_key, sizeof(api_key));
    if (have_cache) ctx->cache_enabled = cache;
    if (have_native) ctx->native_tools_enabled = native;
    if (have_proxy) ctx->proxy_enabled = proxy;
    if (have_auth && (int)ctx->provider.kind >= 0 && (int)ctx->provider.kind < VS_PROVIDER_CUSTOM + 1)
        ctx->provider_anthropic_auth[(int)ctx->provider.kind] = auth;
    memset(value, 0, sizeof(value));
    memset(api_key, 0, sizeof(api_key));
    return 0;
}

/* Get model capabilities */
/* Check if provider supports protocol */
int vs_provider_supports_protocol(VSProviderKind kind, VSProtocolKind protocol) {
    /* Check actual protocol support by provider */

    switch (kind) {
        case VS_PROVIDER_OPENAI:
        case VS_PROVIDER_GLM:
        case VS_PROVIDER_GLM_CODING:
        case VS_PROVIDER_KIMI:
        case VS_PROVIDER_QWEN:
        case VS_PROVIDER_DEEPSEEK:
            /* OpenAI-compatible providers support OpenAI protocol */
            return (protocol == VS_PROTOCOL_OPENAI);

        case VS_PROVIDER_CLAUDE:
            /* Claude supports both Anthropic and OpenAI-compatible */
            return (protocol == VS_PROTOCOL_ANTHROPIC || protocol == VS_PROTOCOL_OPENAI);

        case VS_PROVIDER_GEMINI:
            /* Google Gemini has its own protocol */
            return (protocol == VS_PROTOCOL_GEMINI);

        case VS_PROVIDER_ERNIE:
            /* ERNIE - assume OpenAI-compatible */
            return (protocol == VS_PROTOCOL_OPENAI);

        case VS_PROVIDER_CUSTOM:
            /* Custom providers typically use OpenAI-compatible protocol */
            /* But can support any protocol - assume yes for flexibility */
            return 1;

        default:
            /* Unknown provider - assume compatible */
            return 1;
    }
}

/* Create a rewind marker */
int vs_rewind_mark(VSRewindStore *store, const char *label) {
    if (!store || !label) return -1;

    /* Check if we have space for another marker */
    if (store->marker_count >= VS_REWIND_MARKER_MAX) {
        return -1; /* No space */
    }

    /* Create new marker */
    VSRewindMarker *marker = &store->markers[store->marker_count];

    /* Copy label */
    strncpy(marker->label, label, sizeof(marker->label) - 1);
    marker->label[sizeof(marker->label) - 1] = 0;

    /* Save current history count */
    marker->history_count = store->last_history_count;
    marker->timestamp = time(NULL);

    store->marker_count++;
    return 0;
}

/* Rewind to a named marker */
int vs_rewind_to_marker(VSRewindStore *store, VSContext *ctx, const char *label) {
    if (!store || !ctx || !label) return -1;

    /* Find the marker */
    int i;
    for (i = 0; i < store->marker_count; i++) {
        if (strcmp(store->markers[i].label, label) == 0) {
            /* Found it - restore to this point */
            int target_count = store->markers[i].history_count;
            if (target_count < ctx->history_count) {
                ctx->history_count = target_count;
                /* Recalculate history bytes */
                ctx->history_bytes = 0;
                for (int j = 0; j < ctx->history_count; j++) {
                    ctx->history_bytes += strlen(ctx->history[j].content);
                }
            }
            return 0;
        }
    }

    return -1; /* Marker not found */
}

/* List available rewind markers */
char *vs_rewind_list(VSRewindStore *store, int max_lines) {
    if (!store) return strdup("(no rewind store)\n");

    if (store->marker_count == 0) {
        return strdup("(no rewind markers)\n");
    }

    /* Allocate buffer for list */
    char *list = malloc(4096);
    if (!list) return strdup("(out of memory)\n");

    int len = 0;
    len += snprintf(list + len, 4096 - len, "Rewind Markers:\n");
    len += snprintf(list + len, 4096 - len, "===============\n\n");

    int count = 0;
    for (int i = 0; i < store->marker_count && count < max_lines; i++) {
        VSRewindMarker *m = &store->markers[i];
        char time_str[64];
        struct tm *tm_info = localtime(&m->timestamp);
        strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M:%S", tm_info);

        len += snprintf(list + len, 4096 - len, "%d. %s (history: %d msgs, %s)\n",
                       i + 1, m->label, m->history_count, time_str);
        count++;
    }

    return list;
}
