/* SPDX-License-Identifier: Unlicense */
#include "vibesolaris.h"
#include "model_capabilities.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static int tests, passed;
static void check(int condition, const char *message)
{
    tests++;
    if (condition) passed++;
    printf("  %s: %s\n", condition ? "ok" : "FAIL", message);
}

int main(void)
{
    const VSModelCapabilities *astra;
    const VSModelCapabilities *luna;
    const VSModelCapabilities *gpt5;

    printf("Model capability tests:\n");
    astra = vs_get_model_capabilities("GPT-6-ASTRA-preview");
    luna = vs_get_model_capabilities("gpt-6-luna-2025");
    gpt5 = vs_get_model_capabilities("gpt-5-turbo");
    check(astra != NULL && astra->context_window == 1000000 &&
          astra->supports_responses_api && astra->supports_async_tools,
          "GPT-6 Astra capabilities are found case-insensitively");
    check(luna != NULL && vs_supports_reasoning_level(luna, "none") &&
          vs_supports_reasoning_level(luna, "max") &&
          !vs_supports_reasoning_level(luna, "invalid"),
          "GPT-6 Luna exposes only registered reasoning levels");
    check(gpt5 != NULL && !gpt5->supports_responses_api &&
          !gpt5->supports_reasoning_effort,
          "GPT-5 fallback capabilities disable unsupported features");
    check(vs_get_model_capabilities(NULL) == NULL &&
          vs_get_model_capabilities("unknown-model") == NULL,
          "unknown and NULL models return no capabilities");
    check(vs_supports_reasoning_level(NULL, "high") == 0 &&
          vs_supports_reasoning_level(astra, NULL) == 0,
          "reasoning checks reject NULL inputs");
    check(vs_select_api_protocol(astra, 1, "high") == VS_API_RESPONSES &&
          vs_select_api_protocol(astra, 1, "none") == VS_API_RESPONSES &&
          vs_select_api_protocol(NULL, 1, "high") == VS_API_CHAT_COMPLETIONS,
          "protocol selection respects tools and reasoning effort");
    check(vs_select_api_protocol(gpt5, 1, "high") == VS_API_CHAT_COMPLETIONS,
          "models without Responses support use Chat Completions");
    {
        VSContext *c = (VSContext *)calloc(1, sizeof(VSContext));
        const char *r;
        check(c != NULL, "context allocation for effort tests");
        if (c) {
            c->workflow.task_count = 3; /* planning heuristic would otherwise force "high" */
            c->effort = VS_EFFORT_LOW;
            r = vs_determine_reasoning_effort(c, luna);
            check(r && strcmp(r, "low") == 0, "explicit /effort low overrides planning heuristic");
            c->effort = VS_EFFORT_MAX;
            r = vs_determine_reasoning_effort(c, luna);
            check(r && strcmp(r, "max") == 0, "explicit effort max is sent when model supports max");
            c->effort = VS_EFFORT_ULTRACODE;
            r = vs_determine_reasoning_effort(c, luna);
            check(r != NULL && strcmp(r, "ultracode") != 0, "ultracode maps to a supported API reasoning level");
            c->effort = 0;
            r = vs_determine_reasoning_effort(c, luna);
            check(r && strcmp(r, "high") == 0, "default effort falls back to task heuristics");
            c->effort = VS_EFFORT_HIGH;
            r = vs_determine_reasoning_effort(c, gpt5);
            check(r == NULL, "explicit effort ignored on models without reasoning_effort support");
            free(c);
        }
    }
    printf("\nResult: %d/%d tests passed\n", passed, tests);
    return passed == tests ? 0 : 1;
}
