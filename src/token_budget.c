/* SPDX-License-Identifier: Unlicense */
/* Token Budget System - Configurable, feature-based (matching Codex) */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* Token budget configuration - user configurable, not hardcoded */
typedef struct {
    int enabled;
    long custom_capacity;       /* 0 = use model default */
    long monitor_threshold;     /* When to start monitoring */
    long compact_threshold;     /* When to trigger compaction */
    long checkpoint_threshold;  /* Remaining tokens before checkpoint */
    long wrap_threshold;        /* Remaining tokens before wrap up */
    int use_history_notes;      /* Extension flag */
} VSTokenBudgetConfig;

/* Model defaults - only used if custom_capacity is 0 */
typedef struct {
    const char *model_pattern;
    long default_capacity;
} ModelDefaultCapacity;

static const ModelDefaultCapacity MODEL_DEFAULTS[] = {
    {"gpt-6", 200000},
    {"gpt-5", 200000},
    {"gpt-4o", 128000},
    {"gpt-4-turbo", 128000},
    {"gpt-4", 8192},
    {"claude-3-opus", 200000},
    {"claude-3-sonnet", 200000},
    {"claude-3-haiku", 200000},
    {"claude-3.5", 200000},
    {"gemini-1.5-pro", 1000000},
    {"gemini-1.5-flash", 1000000},
    {"gemini-2.0", 1000000},
    {"minimax-m4", 1000000},
    {"minimax-m3", 500000},
    {"abab", 1000000},
    {"deepseek", 64000},
    {NULL, 0}
};

/* Get model default capacity */
static long get_model_default_capacity(const char *model) {
    if (!model) return 100000;  /* Fallback */

    char lower[256];
    int i, j;
    for (i = 0, j = 0; model[i] && j < 255; i++) {
        lower[j++] = tolower((unsigned char)model[i]);
    }
    lower[j] = 0;

    for (i = 0; MODEL_DEFAULTS[i].model_pattern; i++) {
        if (strstr(lower, MODEL_DEFAULTS[i].model_pattern)) {
            return MODEL_DEFAULTS[i].default_capacity;
        }
    }

    return 100000;  /* Fallback for unknown models */
}

/* Initialize token budget with defaults */
void vs_token_budget_init(VSContext *ctx) {
    if (!ctx) return;

    VSTokenBudgetConfig *budget = &ctx->token_budget_config;
    budget->enabled = 1;
    budget->custom_capacity = 0;  /* Use model default */
    budget->use_history_notes = 0;

    /* Set default thresholds based on model capacity */
    long capacity = get_model_default_capacity(ctx->provider.model);
    budget->monitor_threshold = (long)(capacity * 0.80);    /* 80% */
    budget->compact_threshold = (long)(capacity * 0.85);    /* 85% */
    budget->checkpoint_threshold = (long)(capacity * 0.15); /* 15% remaining */
    budget->wrap_threshold = (long)(capacity * 0.075);      /* 7.5% remaining */
}

/* Enable/disable token budget feature */
int vs_token_budget_set_enabled(VSContext *ctx, int enabled) {
    if (!ctx) return -1;
    ctx->token_budget_config.enabled = enabled;
    return 0;
}

/* Set custom capacity (0 = use model default) */
int vs_token_budget_set_capacity(VSContext *ctx, long capacity) {
    if (!ctx) return -1;
    ctx->token_budget_config.custom_capacity = capacity;

    /* Recalculate thresholds */
    long effective = capacity > 0 ? capacity : get_model_default_capacity(ctx->provider.model);
    ctx->token_budget_config.monitor_threshold = (long)(effective * 0.80);
    ctx->token_budget_config.compact_threshold = (long)(effective * 0.85);
    ctx->token_budget_config.checkpoint_threshold = (long)(effective * 0.15);
    ctx->token_budget_config.wrap_threshold = (long)(effective * 0.075);

    return 0;
}

/* Set custom thresholds (percentage of capacity, 0-100) */
int vs_token_budget_set_thresholds(VSContext *ctx, int monitor_pct, int compact_pct,
                                   int checkpoint_pct, int wrap_pct) {
    if (!ctx) return -1;
    if (monitor_pct < 0 || monitor_pct > 100) return -1;
    if (compact_pct < 0 || compact_pct > 100) return -1;
    if (checkpoint_pct < 0 || checkpoint_pct > 100) return -1;
    if (wrap_pct < 0 || wrap_pct > 100) return -1;

    VSTokenBudgetConfig *budget = &ctx->token_budget_config;
    long capacity = budget->custom_capacity > 0 ?
                   budget->custom_capacity :
                   get_model_default_capacity(ctx->provider.model);

    budget->monitor_threshold = (capacity * monitor_pct) / 100;
    budget->compact_threshold = (capacity * compact_pct) / 100;
    budget->checkpoint_threshold = (capacity * checkpoint_pct) / 100;
    budget->wrap_threshold = (capacity * wrap_pct) / 100;

    return 0;
}

/* Get effective capacity */
long vs_token_budget_capacity(VSContext *ctx) {
    if (!ctx) return 0;
    if (ctx->token_budget_config.custom_capacity > 0) {
        return ctx->token_budget_config.custom_capacity;
    }
    return get_model_default_capacity(ctx->provider.model);
}

/* Get current token usage */
long vs_token_budget_usage(VSContext *ctx) {
    if (!ctx) return 0;
    return ctx->total_input_tokens + ctx->total_output_tokens;
}

/* Get remaining tokens */
long vs_token_budget_remaining(VSContext *ctx) {
    if (!ctx) return 0;
    long capacity = vs_token_budget_capacity(ctx);
    long usage = vs_token_budget_usage(ctx);
    return capacity - usage;
}

/* Check if budget feature is enabled */
int vs_token_budget_enabled(VSContext *ctx) {
    if (!ctx) return 0;
    return ctx->token_budget_config.enabled;
}

/* Check if we should monitor */
int vs_token_budget_should_monitor(VSContext *ctx) {
    if (!ctx || !ctx->token_budget_config.enabled) return 0;
    long usage = vs_token_budget_usage(ctx);
    return usage >= ctx->token_budget_config.monitor_threshold;
}

/* Check if compaction is needed */
int vs_token_budget_should_compact(VSContext *ctx) {
    if (!ctx || !ctx->token_budget_config.enabled) return 0;
    long usage = vs_token_budget_usage(ctx);
    return usage >= ctx->token_budget_config.compact_threshold;
}

/* Check if checkpoint is recommended */
int vs_token_budget_should_checkpoint(VSContext *ctx) {
    if (!ctx || !ctx->token_budget_config.enabled) return 0;
    long remaining = vs_token_budget_remaining(ctx);
    return remaining <= ctx->token_budget_config.checkpoint_threshold;
}

/* Check if wrap up is needed */
int vs_token_budget_should_wrap(VSContext *ctx) {
    if (!ctx || !ctx->token_budget_config.enabled) return 0;
    long remaining = vs_token_budget_remaining(ctx);
    return remaining <= ctx->token_budget_config.wrap_threshold;
}

/* Save token budget configuration */
int vs_token_budget_save_config(VSContext *ctx, const char *path) {
    if (!ctx || !path) return -1;

    FILE *f = fopen(path, "w");
    if (!f) return -1;

    VSTokenBudgetConfig *budget = &ctx->token_budget_config;
    fprintf(f, "# VibeSolaris Token Budget Configuration\n");
    fprintf(f, "enabled=%d\n", budget->enabled);
    fprintf(f, "custom_capacity=%ld\n", budget->custom_capacity);
    fprintf(f, "monitor_threshold=%ld\n", budget->monitor_threshold);
    fprintf(f, "compact_threshold=%ld\n", budget->compact_threshold);
    fprintf(f, "checkpoint_threshold=%ld\n", budget->checkpoint_threshold);
    fprintf(f, "wrap_threshold=%ld\n", budget->wrap_threshold);
    fprintf(f, "use_history_notes=%d\n", budget->use_history_notes);

    fclose(f);
    return 0;
}

/* Load token budget configuration */
int vs_token_budget_load_config(VSContext *ctx, const char *path) {
    if (!ctx || !path) return -1;

    FILE *f = fopen(path, "r");
    if (!f) return -1;

    char line[512];
    VSTokenBudgetConfig *budget = &ctx->token_budget_config;

    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#') continue;

        if (strncmp(line, "enabled=", 8) == 0) {
            budget->enabled = atoi(line + 8);
        } else if (strncmp(line, "custom_capacity=", 16) == 0) {
            budget->custom_capacity = atol(line + 16);
        } else if (strncmp(line, "monitor_threshold=", 18) == 0) {
            budget->monitor_threshold = atol(line + 18);
        } else if (strncmp(line, "compact_threshold=", 18) == 0) {
            budget->compact_threshold = atol(line + 18);
        } else if (strncmp(line, "checkpoint_threshold=", 21) == 0) {
            budget->checkpoint_threshold = atol(line + 21);
        } else if (strncmp(line, "wrap_threshold=", 15) == 0) {
            budget->wrap_threshold = atol(line + 15);
        } else if (strncmp(line, "use_history_notes=", 18) == 0) {
            budget->use_history_notes = atoi(line + 18);
        }
    }

    fclose(f);
    return 0;
}

/* Get status report */
char *vs_token_budget_status(VSContext *ctx) {
    if (!ctx) return NULL;

    VSTokenBudgetConfig *budget = &ctx->token_budget_config;
    long capacity = vs_token_budget_capacity(ctx);
    long usage = vs_token_budget_usage(ctx);
    long remaining = vs_token_budget_remaining(ctx);
    float usage_pct = capacity > 0 ? ((float)usage / capacity) * 100.0f : 0.0f;

    char *report = malloc(2048);
    if (!report) return NULL;

    snprintf(report, 2048,
            "Token Budget Status\n"
            "===================\n\n"
            "Feature: %s\n"
            "Model: %s\n"
            "Capacity: %ld tokens %s\n"
            "Usage: %ld tokens (%.1f%%)\n"
            "Remaining: %ld tokens\n\n"
            "Thresholds:\n"
            "  Monitor: %ld tokens %s\n"
            "  Compact: %ld tokens %s\n"
            "  Checkpoint: %ld tokens remaining %s\n"
            "  Wrap up: %ld tokens remaining %s\n\n"
            "Extensions:\n"
            "  History notes: %s\n\n"
            "Status: %s\n",
            budget->enabled ? "Enabled" : "Disabled",
            ctx->provider.model ? ctx->provider.model : "unknown",
            capacity,
            budget->custom_capacity > 0 ? "(custom)" : "(model default)",
            usage,
            usage_pct,
            remaining,
            budget->monitor_threshold,
            usage >= budget->monitor_threshold ? "⚠️ REACHED" : "✓",
            budget->compact_threshold,
            usage >= budget->compact_threshold ? "⚠️ REACHED" : "✓",
            budget->checkpoint_threshold,
            remaining <= budget->checkpoint_threshold ? "⚠️ REACHED" : "✓",
            budget->wrap_threshold,
            remaining <= budget->wrap_threshold ? "⚠️ REACHED" : "✓",
            budget->use_history_notes ? "enabled" : "disabled",
            !budget->enabled ? "Disabled" :
            vs_token_budget_should_wrap(ctx) ? "⚠️ WRAP UP IMMEDIATELY" :
            vs_token_budget_should_checkpoint(ctx) ? "⚠️ CHECKPOINT RECOMMENDED" :
            vs_token_budget_should_compact(ctx) ? "⚠️ COMPACTION REQUIRED" :
            vs_token_budget_should_monitor(ctx) ? "⚠️ MONITORING" :
            "✓ NORMAL");

    return report;
}
