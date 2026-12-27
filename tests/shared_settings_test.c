/* SPDX-License-Identifier: Unlicense */
/* Exercise the common GUI/TUI startup and persistence path, without frontend
 * stubs. The Makefile runs this with an isolated HOME and config directory. */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static VSContext first, second, reopened;
static int failures;
#define CHECK(c, m) do { if (!(c)) { fprintf(stderr, "FAIL: %s\n", m); failures++; } else printf("ok: %s\n", m); } while (0)

static int stale_project(const char *dir)
{
    FILE *f;
    if (mkdir(dir, 0700) != 0 || chdir(dir) != 0 || mkdir(".claude", 0700) != 0)
        return -1;
    f = fopen(".claude/settings.json", "w");
    if (!f) return -1;
    fputs("{\"provider\":\"openai\",\"model\":\"stale-project-model\","
          "\"protocol\":\"openai\",\"base_url\":\"https://stale.invalid/v1\","
          "\"cache_enabled\":true,\"native_tools_enabled\":false,\"effort\":1}", f);
    return fclose(f);
}

static void check_saved(const VSContext *ctx, const char *provider,
                        VSProtocolKind protocol, const char *model,
                        const char *url, const char *key, int effort,
                        int cache, int native, int proxy)
{
    CHECK(strcmp(ctx->provider.name, provider) == 0, "saved provider overrides stale defaults");
    CHECK(ctx->provider.protocol == protocol, "saved protocol survives startup");
    CHECK(strcmp(ctx->provider.model, model) == 0, "saved model overrides stale defaults");
    CHECK(strcmp(ctx->provider.base_url, url) == 0, "saved URL overrides stale defaults");
    CHECK(strcmp(ctx->provider.api_key, key) == 0, "fake API key survives shared store");
    CHECK(ctx->effort == effort, "saved effort survives startup");
    CHECK(ctx->cache_enabled == cache, "saved cache setting survives startup");
    CHECK(ctx->native_tools_enabled == native, "saved native tools setting survives startup");
    CHECK(ctx->proxy_enabled == proxy, "saved proxy enablement survives startup");
}

int main(void)
{
    const char *home = getenv("HOME");
    const char *config = getenv("VIBESOLARIS_GLOBAL_CONFIG_DIR");
    char a[VS_MAX_PATH], b[VS_MAX_PATH], actual[VS_MAX_PATH];
    char *local;
    /* Refuse to run directly against the developer's actual configuration. */
    if (!home || !config || strncmp(config, home, strlen(home)) != 0 ||
        strcmp(config + strlen(home), "/shared") != 0 ||
        !strstr(home, "/vs-shared-settings.")) {
        fprintf(stderr, "Run via make test-shared-settings for isolated configuration\n");
        return 2;
    }
    snprintf(a, sizeof(a), "%s/project-a", home);
    snprintf(b, sizeof(b), "%s/project-b", home);
    if (stale_project(a) != 0 || stale_project(b) != 0 || chdir(a) != 0) {
        perror("prepare isolated projects");
        return 2;
    }
    CHECK(vs_secure_config_dir(actual, sizeof(actual)) == 0 && strcmp(actual, config) == 0,
          "encrypted configuration uses the temporary override");
    CHECK(!vs_global_config_exists(), "isolated shared store starts empty");
    vs_init(&first);
    CHECK(strcmp(first.provider.model, "stale-project-model") == 0,
          "legacy project defaults still load without a shared store");

    /* Representative GUI save, followed by TUI startup in another project. */
    CHECK(vs_set_provider(&first, "custom") == 0, "select custom provider");
    CHECK(vs_set_protocol(&first, "anthropic") == 0, "select Anthropic protocol");
    vs_set_base_url(&first, "https://gui-gateway.invalid/api");
    vs_set_api_key(&first, "fake-gui-test-key-not-a-secret");
    snprintf(first.provider.model, sizeof(first.provider.model), "gui-saved-model");
    first.effort = 6;
    first.cache_enabled = 0;
    first.native_tools_enabled = 1;
    first.proxy_enabled = 1;
    CHECK(vs_persist_settings(&first) == 0, "GUI-like save persists local and shared configuration");
    CHECK(vs_global_config_exists(), "shared store exists after persistence");
    local = vs_read_file(".claude/settings.local.json");
    CHECK(local && !strstr(local, "fake-gui-test-key-not-a-secret"), "fake GUI key is absent from plaintext settings");
    free(local);
    if (chdir(b) != 0) return 2;
    vs_init(&second);
    CHECK(strcmp(first.cwd, second.cwd) != 0, "reopen uses a different working directory");
    check_saved(&second, "custom", VS_PROTOCOL_ANTHROPIC, "gui-saved-model",
                "https://gui-gateway.invalid/api", "fake-gui-test-key-not-a-secret", 6, 0, 1, 1);

    /* Reverse direction also changes provider, protocol, effort, and booleans.
     * Project A retains its stale local settings from the first save. */
    CHECK(vs_set_provider(&second, "openai") == 0, "select OpenAI provider");
    CHECK(vs_set_protocol(&second, "openai") == 0, "select OpenAI protocol");
    vs_set_base_url(&second, "https://tui-gateway.invalid/v1");
    vs_set_api_key(&second, "fake-tui-test-key-not-a-secret");
    snprintf(second.provider.model, sizeof(second.provider.model), "tui-saved-model");
    second.effort = 2;
    second.cache_enabled = 1;
    second.native_tools_enabled = 0;
    second.proxy_enabled = 0;
    CHECK(vs_persist_settings(&second) == 0, "TUI-like save persists local and shared configuration");
    local = vs_read_file(".claude/settings.local.json");
    CHECK(local && !strstr(local, "fake-tui-test-key-not-a-secret"), "fake TUI key is absent from plaintext settings");
    free(local);
    if (chdir(a) != 0) return 2;
    vs_init(&reopened);
    check_saved(&reopened, "openai", VS_PROTOCOL_OPENAI, "tui-saved-model",
                "https://tui-gateway.invalid/v1", "fake-tui-test-key-not-a-secret", 2, 1, 0, 0);
    if (failures) {
        fprintf(stderr, "%d shared settings failure(s)\n", failures);
        return 1;
    }
    puts("all shared settings integration checks passed");
    return 0;
}
