/* SPDX-License-Identifier: Unlicense */
#include "vibesolaris.h"
#include "cost.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Budget helpers are implemented in cost.c but not yet declared in cost.h. */
int vs_cost_set_budget(VSContext *, float, float);
void vs_cost_check_budget(VSContext *);
char *vs_cost_budget_status(VSContext *);

static int tests;
static int passed;

static void check(int condition, const char *message)
{
    tests++;
    if (condition) passed++;
    printf("  %s: %s\n", condition ? "ok" : "FAIL", message);
}

int main(void)
{
    static VSContext ctx;
    static VSContext loaded;
    char path[] = "/tmp/vibesolaris-cost.XXXXXX";
    char *report;
    int fd;

    memset(&ctx, 0, sizeof(ctx));
    memset(&loaded, 0, sizeof(loaded));
    snprintf(ctx.provider.model, sizeof(ctx.provider.model), "gpt-6-astra");

    printf("Cost tests:\n");
    check(vs_get_model_pricing("GPT-6-ASTRA-preview") != NULL,
          "pricing lookup is case-insensitive and matches model suffixes");
    check(vs_get_model_pricing("not-a-real-model") == NULL,
          "unknown model has no pricing");
    check(vs_get_model_pricing(NULL) == NULL, "NULL model has no pricing");
    check(fabsf(vs_calculate_request_cost("gpt-6-astra", 1000000, 2000000,
                                          1000000, 1000000) - 140.25f) < 0.01f,
          "request cost includes input, output, and cache token rates");
    check(vs_calculate_request_cost("unknown", 100, 100, 100, 100) == 0.0f,
          "unknown model request cost is zero");

    vs_cost_init(&ctx);
    check(ctx.total_input_tokens == 0 && ctx.total_output_tokens == 0 &&
          ctx.request_count == 0 && vs_get_session_cost(&ctx) == 0.0f,
          "cost initialization clears all counters");
    vs_cost_update(&ctx, 1000000, 2000000, 3000000, 4000000);
    check(ctx.total_input_tokens == 1000000 && ctx.total_output_tokens == 2000000 &&
          ctx.total_cache_write_tokens == 3000000 &&
          ctx.total_cache_read_tokens == 4000000 && ctx.request_count == 1,
          "cost update records token categories and request count");
    check(fabsf(vs_get_session_cost(&ctx) - 152.25f) < 0.01f,
          "cost update records calculated session cost");

    report = vs_generate_cost_report(&ctx);
    check(report != NULL && strstr(report, "gpt-6-astra") != NULL &&
          strstr(report, "Requests:     1") != NULL,
          "cost report contains model and request totals");
    free(report);

    fd = mkstemp(path);
    check(fd >= 0, "temporary persistence file can be created");
    if (fd >= 0) close(fd);
    check(vs_save_cost_data(&ctx, path) == 0, "cost data can be saved");
    check(vs_load_cost_data(&loaded, path) == 0 &&
          loaded.total_input_tokens == ctx.total_input_tokens &&
          loaded.total_output_tokens == ctx.total_output_tokens &&
          loaded.total_cache_write_tokens == ctx.total_cache_write_tokens &&
          loaded.total_cache_read_tokens == ctx.total_cache_read_tokens &&
          loaded.request_count == ctx.request_count &&
          fabsf(loaded.total_cost_usd - ctx.total_cost_usd) < 0.01f,
          "saved cost data round-trips all tracker fields");
    unlink(path);

    check(vs_save_cost_data(NULL, path) == -1 &&
          vs_load_cost_data(NULL, path) == -1 &&
          vs_cost_set_budget(NULL, 1.0f, 1.0f) == -1,
          "cost persistence and budget APIs reject NULL contexts");
    check(vs_cost_set_budget(&ctx, 100.0f, 200.0f) == 0,
          "budget limits can be configured");
    ctx.total_cost_usd = 160.0f;
    ctx.cost_budget_warning_shown = 0;
    ctx.cost_budget_exceeded = 0;
    vs_cost_check_budget(&ctx);
    check(ctx.cost_budget_warning_shown == 1 && ctx.cost_budget_exceeded == 0,
          "budget warning is raised at 80 percent before the limit");
    ctx.total_cost_usd = 200.0f;
    vs_cost_check_budget(&ctx);
    check(ctx.cost_budget_exceeded == 1, "budget is marked exceeded at the limit");

    report = vs_cost_budget_status(&ctx);
    check(report != NULL && strstr(report, "BUDGET EXCEEDED") != NULL,
          "budget status reports an exceeded session");
    free(report);

    printf("\nResult: %d/%d tests passed\n", passed, tests);
    return passed == tests ? 0 : 1;
}
