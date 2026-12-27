/* SPDX-License-Identifier: Unlicense */
/* Model-Specific Agent Strategies - Codex and MiniMax optimizations */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>

/* Token budget configuration per model */
typedef struct {
    const char *model_pattern;
    long total_capacity;
    long system_reserve;
    long working_context;
    long safety_buffer;
    long compaction_monitor;
    long compaction_trigger;
    long checkpoint_threshold;
    long wrap_threshold;
} ModelTokenBudget;

static const ModelTokenBudget TOKEN_BUDGETS[] = {
    /* GPT-5 (Codex) */
    {"gpt-5", 200000, 18000, 170000, 12000, 160000, 170000, 30000, 15000},

    /* GPT-4 */
    {"gpt-4", 128000, 15000, 105000, 8000, 100000, 110000, 20000, 10000},

    /* MiniMax M4 */
    {"minimax-m4", 1000000, 20000, 950000, 30000, 800000, 900000, 100000, 50000},
    {"abab", 1000000, 20000, 950000, 30000, 800000, 900000, 100000, 50000},

    /* MiniMax M3 */
    {"minimax-m3", 500000, 18000, 470000, 12000, 400000, 450000, 60000, 30000},

    /* Claude */
    {"claude", 200000, 18000, 170000, 12000, 160000, 170000, 30000, 15000},

    /* Terminator */
    {NULL, 0, 0, 0, 0, 0, 0, 0, 0}
};

/* Get token budget for a model */
const ModelTokenBudget *vs_get_token_budget(const char *model) {
    if (!model) return NULL;

    char lower[256];
    int i, j;
    for (i = 0, j = 0; model[i] && j < 255; i++) {
        lower[j++] = tolower((unsigned char)model[i]);
    }
    lower[j] = 0;

    for (i = 0; TOKEN_BUDGETS[i].model_pattern; i++) {
        if (strstr(lower, TOKEN_BUDGETS[i].model_pattern)) {
            return &TOKEN_BUDGETS[i];
        }
    }

    return NULL;
}

/* Check if compaction is needed */
int vs_should_compact(const VSContext *ctx) {
    if (!ctx) return 0;

    const ModelTokenBudget *budget = vs_get_token_budget(ctx->provider.model);
    if (!budget) return 0;

    long total_tokens = ctx->total_input_tokens + ctx->total_output_tokens;

    /* Monitor threshold reached */
    if (total_tokens >= budget->compaction_monitor) {
        return 1;
    }

    return 0;
}

/* Check if immediate compaction is required */
int vs_needs_urgent_compaction(VSContext *ctx) {
    if (!ctx) return 0;

    const ModelTokenBudget *budget = vs_get_token_budget(ctx->provider.model);
    if (!budget) return 0;

    long total_tokens = ctx->total_input_tokens + ctx->total_output_tokens;

    /* Compaction trigger reached */
    if (total_tokens >= budget->compaction_trigger) {
        return 1;
    }

    return 0;
}

/* Get remaining token budget */
long vs_tokens_remaining(VSContext *ctx) {
    if (!ctx) return 0;

    const ModelTokenBudget *budget = vs_get_token_budget(ctx->provider.model);
    if (!budget) return 0;

    long total_tokens = ctx->total_input_tokens + ctx->total_output_tokens;
    return budget->total_capacity - total_tokens;
}

/* Check if we should checkpoint and wrap up */
int vs_should_checkpoint(VSContext *ctx) {
    if (!ctx) return 0;

    const ModelTokenBudget *budget = vs_get_token_budget(ctx->provider.model);
    if (!budget) return 0;

    long remaining = vs_tokens_remaining(ctx);

    /* Less than checkpoint threshold remaining */
    if (remaining < budget->checkpoint_threshold) {
        return 1;
    }

    return 0;
}

/* Check if we should wrap up immediately */
int vs_should_wrap_up(VSContext *ctx) {
    if (!ctx) return 0;

    const ModelTokenBudget *budget = vs_get_token_budget(ctx->provider.model);
    if (!budget) return 0;

    long remaining = vs_tokens_remaining(ctx);

    /* Less than wrap threshold remaining */
    if (remaining < budget->wrap_threshold) {
        return 1;
    }

    return 0;
}

/* Get token budget status report */
char *vs_token_budget_report(VSContext *ctx) {
    if (!ctx) return NULL;

    const ModelTokenBudget *budget = vs_get_token_budget(ctx->provider.model);
    if (!budget) {
        char *msg = malloc(256);
        snprintf(msg, 256, "Token budget: Unknown model configuration\n");
        return msg;
    }

    long total_tokens = ctx->total_input_tokens + ctx->total_output_tokens;
    long remaining = vs_tokens_remaining(ctx);
    float usage_pct = (float)total_tokens / budget->total_capacity * 100.0f;

    char *report = malloc(2048);
    snprintf(report, 2048,
            "Token Budget Status\n"
            "===================\n\n"
            "Model: %s\n"
            "Total Capacity: %ld tokens\n"
            "Used: %ld tokens (%.1f%%)\n"
            "Remaining: %ld tokens\n\n"
            "Thresholds:\n"
            "  Monitor: %ld tokens %s\n"
            "  Compact: %ld tokens %s\n"
            "  Checkpoint: %ld tokens remaining %s\n"
            "  Wrap up: %ld tokens remaining %s\n\n"
            "Status: %s\n",
            ctx->provider.model,
            budget->total_capacity,
            total_tokens,
            usage_pct,
            remaining,
            budget->compaction_monitor,
            total_tokens >= budget->compaction_monitor ? "⚠️ REACHED" : "✓",
            budget->compaction_trigger,
            total_tokens >= budget->compaction_trigger ? "⚠️ REACHED" : "✓",
            budget->checkpoint_threshold,
            remaining < budget->checkpoint_threshold ? "⚠️ REACHED" : "✓",
            budget->wrap_threshold,
            remaining < budget->wrap_threshold ? "⚠️ REACHED" : "✓",
            vs_should_wrap_up(ctx) ? "⚠️ WRAP UP IMMEDIATELY" :
            vs_should_checkpoint(ctx) ? "⚠️ CHECKPOINT RECOMMENDED" :
            vs_needs_urgent_compaction(ctx) ? "⚠️ COMPACTION REQUIRED" :
            vs_should_compact(ctx) ? "⚠️ MONITOR - CONSIDER COMPACTION" :
            "✓ NORMAL");

    return report;
}

/* Model-specific retry strategies */
typedef enum {
    RETRY_IMMEDIATE,      /* Level 1: Fix and retry immediately */
    RETRY_ADAPTIVE,       /* Level 2: Environmental adaptation */
    RETRY_PIVOT           /* Level 3: Strategic pivot */
} RetryLevel;

/* Determine retry strategy based on error */
RetryLevel vs_classify_error(const char *error_msg) {
    if (!error_msg) return RETRY_PIVOT;

    /* Immediate correction errors */
    if (strstr(error_msg, "syntax") || strstr(error_msg, "format") ||
        strstr(error_msg, "parse")) {
        return RETRY_IMMEDIATE;
    }

    /* Adaptive retry errors */
    if (strstr(error_msg, "not found") || strstr(error_msg, "timeout") ||
        strstr(error_msg, "rate limit") || strstr(error_msg, "temporary")) {
        return RETRY_ADAPTIVE;
    }

    /* Persistent errors - pivot */
    return RETRY_PIVOT;
}

/* Execute with model-specific retry strategy */
int vs_execute_with_retry(VSContext *ctx, const char *operation,
                          int (*exec_fn)(VSContext *, void *), void *data) {
    int attempts = 0;
    int max_attempts = 3;
    RetryLevel level = RETRY_IMMEDIATE;

    while (attempts < max_attempts) {
        int result = exec_fn(ctx, data);

        if (result == 0) {
            return 0;  /* Success */
        }

        attempts++;

        /* Classify error and determine strategy */
        level = vs_classify_error(ctx->last_error);

        switch (level) {
            case RETRY_IMMEDIATE:
                /* Fix and retry immediately */
                if (attempts >= 1) {
                    return -1;  /* Only one immediate retry */
                }
                break;

            case RETRY_ADAPTIVE:
                /* Exponential backoff */
                if (attempts == 1) sleep(2);
                else if (attempts == 2) sleep(5);
                else sleep(15);
                break;

            case RETRY_PIVOT:
                /* Change approach - return failure */
                return -1;
        }
    }

    return -1;  /* Failed after retries */
}

/* Codex-specific optimizations */
int vs_is_codex_model(const char *model) {
    if (!model) return 0;
    return strstr(model, "gpt-5") || strstr(model, "gpt-6") ||
           strstr(model, "codex");
}

/* MiniMax-specific optimizations */
int vs_is_minimax_model(const char *model) {
    if (!model) return 0;
    return strstr(model, "minimax") || strstr(model, "abab") ||
           strstr(model, "MiniMax");
}

/* Get model-specific system prompt additions */
char *vs_get_model_specific_prompt(const char *model) {
    if (!model) return NULL;

    char *prompt = malloc(4096);
    if (!prompt) return NULL;

    if (vs_is_codex_model(model)) {
        snprintf(prompt, 4096,
                "\n# Codex Optimization Mode\n"
                "- Use apply_patch for surgical edits\n"
                "- Batch independent file operations\n"
                "- Reference results without echoing\n"
                "- Run tests/builds proactively\n"
                "- Persist until task fully resolved\n"
                "- Token budget: Monitor at 160K, compact at 170K\n");
    } else if (vs_is_minimax_model(model)) {
        snprintf(prompt, 4096,
                "\n# MiniMax M4 Optimization Mode\n"
                "- Adaptive thinking enabled (max effort)\n"
                "- 1M token context - leverage for complex tasks\n"
                "- Multimodal support available\n"
                "- Batch operations efficiently\n"
                "- Token budget: Monitor at 800K, compact at 900K\n"
                "- Use high reasoning effort for complex problems\n");
    } else {
        free(prompt);
        return NULL;
    }

    return prompt;
}
