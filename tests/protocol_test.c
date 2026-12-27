/* SPDX-License-Identifier: Unlicense */
#include "vibesolaris.h"
#include "protocol.h"
#include <stdio.h>
#include <string.h>

static int tests, passed;
static void check(int condition, const char *message)
{
    tests++;
    if (condition) passed++;
    printf("  %s: %s\n", condition ? "ok" : "FAIL", message);
}

int main(void)
{
    static VSContext ctx;
    const char *url;
    memset(&ctx, 0, sizeof(ctx));
    printf("Protocol tests:\n");

    check(vs_select_protocol(NULL, 1, "high") == VS_API_CHAT_COMPLETIONS,
          "NULL context falls back to Chat Completions");
    snprintf(ctx.provider.model, sizeof(ctx.provider.model), "gpt-6-astra");
    check(vs_select_protocol(&ctx, 1, "high") == VS_API_RESPONSES &&
          vs_select_protocol(&ctx, 1, "none") == VS_API_CHAT_COMPLETIONS,
          "GPT-6 protocol selection distinguishes reasoning modes");
    snprintf(ctx.provider.model, sizeof(ctx.provider.model), "gpt-5");
    check(vs_select_protocol(&ctx, 1, "high") == VS_API_CHAT_COMPLETIONS,
          "unsupported Responses models use Chat Completions");

    ctx.provider.kind = VS_PROVIDER_OPENAI;
    url = vs_get_endpoint_url(&ctx, VS_API_RESPONSES);
    check(url != NULL && strcmp(url, "https://api.openai.com/v1/responses") == 0,
          "OpenAI Responses endpoint is constructed correctly");
    url = vs_get_endpoint_url(&ctx, VS_API_CHAT_COMPLETIONS);
    check(url != NULL && strcmp(url, "https://api.openai.com/v1/chat/completions") == 0,
          "OpenAI Chat Completions endpoint is constructed correctly");

    ctx.provider.kind = VS_PROVIDER_CUSTOM;
    snprintf(ctx.provider.base_url, sizeof(ctx.provider.base_url), "https://example.test/api");
    url = vs_get_endpoint_url(&ctx, VS_API_RESPONSES);
    check(url != NULL && strstr(url, "/api/responses") != NULL,
          "custom provider endpoint uses configured base URL");
    check(vs_build_responses_api_body(&ctx, "system", "user", 0) == NULL,
          "unimplemented Responses body currently returns NULL explicitly");
    check(vs_get_endpoint_url(NULL, VS_API_RESPONSES) == NULL,
          "NULL context has no endpoint");
    printf("\nResult: %d/%d tests passed\n", passed, tests);
    return passed == tests ? 0 : 1;
}
