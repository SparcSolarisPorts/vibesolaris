/* SPDX-License-Identifier: Unlicense */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void vs_token_budget_init(VSContext *ctx);
int vs_token_budget_set_enabled(VSContext *ctx, int enabled);
int vs_token_budget_set_capacity(VSContext *ctx, long capacity);
int vs_token_budget_set_thresholds(VSContext *, int, int, int, int);
long vs_token_budget_capacity(VSContext *ctx);
long vs_token_budget_usage(VSContext *ctx);
long vs_token_budget_remaining(VSContext *ctx);
int vs_token_budget_enabled(VSContext *ctx);
int vs_token_budget_should_monitor(VSContext *ctx);
int vs_token_budget_should_compact(VSContext *ctx);
int vs_token_budget_should_checkpoint(VSContext *ctx);
int vs_token_budget_should_wrap(VSContext *ctx);
int vs_token_budget_save_config(VSContext *, const char *);
int vs_token_budget_load_config(VSContext *, const char *);
char *vs_token_budget_status(VSContext *ctx);

static int tests, passed;
static void check(int condition, const char *message)
{
    tests++;
    if (condition) passed++;
    printf("  %s: %s\n", condition ? "ok" : "FAIL", message);
}

int main(void)
{
    static VSContext ctx, loaded;
    char path[] = "/tmp/vibesolaris-token-budget.XXXXXX";
    char *status;
    int fd;

    memset(&ctx, 0, sizeof(ctx));
    memset(&loaded, 0, sizeof(loaded));
    snprintf(ctx.provider.model, sizeof(ctx.provider.model), "GPT-4o-mini");
    printf("Token budget tests:\n");

    vs_token_budget_init(&ctx);
    check(vs_token_budget_capacity(&ctx) == 128000 &&
          vs_token_budget_enabled(&ctx) == 1,
          "model default capacity and enabled state are initialized");
    check(vs_token_budget_set_capacity(&ctx, 1000) == 0 &&
          vs_token_budget_capacity(&ctx) == 1000,
          "custom capacity is applied");
    check(vs_token_budget_set_thresholds(&ctx, 50, 70, 20, 10) == 0,
          "percentage thresholds accept valid values");
    check(vs_token_budget_set_thresholds(&ctx, -1, 50, 20, 10) == -1 &&
          vs_token_budget_set_thresholds(&ctx, 50, 101, 20, 10) == -1,
          "invalid threshold percentages are rejected");

    ctx.total_input_tokens = 500;
    ctx.total_output_tokens = 0;
    check(vs_token_budget_usage(&ctx) == 500 &&
          vs_token_budget_remaining(&ctx) == 500 &&
          vs_token_budget_should_monitor(&ctx) == 1 &&
          vs_token_budget_should_compact(&ctx) == 0,
          "usage and inclusive monitor threshold are calculated correctly");
    ctx.total_input_tokens = 700;
    check(vs_token_budget_should_compact(&ctx) == 1,
          "compaction threshold is inclusive");
    ctx.total_input_tokens = 800;
    check(vs_token_budget_should_checkpoint(&ctx) == 1 &&
          vs_token_budget_should_wrap(&ctx) == 0,
          "checkpoint uses remaining-token threshold");
    ctx.total_input_tokens = 900;
    check(vs_token_budget_should_wrap(&ctx) == 1,
          "wrap threshold is inclusive");
    check(vs_token_budget_set_enabled(&ctx, 0) == 0 &&
          !vs_token_budget_should_monitor(&ctx) &&
          !vs_token_budget_should_compact(&ctx) &&
          !vs_token_budget_should_checkpoint(&ctx) &&
          !vs_token_budget_should_wrap(&ctx),
          "disabled budgets suppress all threshold actions");
    check(vs_token_budget_set_enabled(NULL, 1) == -1 &&
          vs_token_budget_capacity(NULL) == 0 &&
          vs_token_budget_status(NULL) == NULL,
          "NULL token budget arguments are safe");

    status = vs_token_budget_status(&ctx);
    check(status != NULL && strstr(status, "Token Budget Status") != NULL &&
          strstr(status, "Capacity: 1000") != NULL,
          "status report includes capacity and heading");
    free(status);

    fd = mkstemp(path);
    check(fd >= 0, "temporary token budget file can be created");
    if (fd >= 0) close(fd);
    check(vs_token_budget_save_config(&ctx, path) == 0 &&
          vs_token_budget_load_config(&loaded, path) == 0,
          "token budget configuration can be saved and loaded");
    check(loaded.token_budget_config.enabled == ctx.token_budget_config.enabled &&
          loaded.token_budget_config.custom_capacity == ctx.token_budget_config.custom_capacity &&
          loaded.token_budget_config.monitor_threshold == ctx.token_budget_config.monitor_threshold &&
          loaded.token_budget_config.wrap_threshold == ctx.token_budget_config.wrap_threshold,
          "saved token budget thresholds round-trip");
    unlink(path);

    printf("\nResult: %d/%d tests passed\n", passed, tests);
    return passed == tests ? 0 : 1;
}
