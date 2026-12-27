/* SPDX-License-Identifier: Unlicense */
/* Context Compaction - Matching Codex implementation patterns */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Default summarization prompt (matching Codex style) */
static const char *SUMMARIZATION_PROMPT =
    "Condense the conversation history into a concise summary. "
    "Preserve: current task, recent edits, active plans, errors, key decisions. "
    "Compress: older turns, completed work, redundant tool outputs. "
    "Drop: superseded reads, failed attempts, duplicate information. "
    "Keep the summary focused and under 1000 tokens.";

/* Pre-compaction hook (can be extended) */
typedef int (*VSPreCompactHook)(VSContext *ctx, void *data);

/* Post-compaction hook (can be extended) */
typedef int (*VSPostCompactHook)(VSContext *ctx, VSCompactionResult *result, void *data);

/* Hook storage */
static VSPreCompactHook pre_compact_hooks[8] = {0};
static void *pre_compact_hook_data[8] = {0};
static int pre_compact_hook_count = 0;

static VSPostCompactHook post_compact_hooks[8] = {0};
static void *post_compact_hook_data[8] = {0};
static int post_compact_hook_count = 0;

/* Register pre-compaction hook */
int vs_compact_register_pre_hook(VSPreCompactHook hook, void *data) {
    if (pre_compact_hook_count >= 8) return -1;
    pre_compact_hooks[pre_compact_hook_count] = hook;
    pre_compact_hook_data[pre_compact_hook_count] = data;
    pre_compact_hook_count++;
    return 0;
}

/* Register post-compaction hook */
int vs_compact_register_post_hook(VSPostCompactHook hook, void *data) {
    if (post_compact_hook_count >= 8) return -1;
    post_compact_hooks[post_compact_hook_count] = hook;
    post_compact_hook_data[post_compact_hook_count] = data;
    post_compact_hook_count++;
    return 0;
}

/* Run pre-compaction hooks */
static int run_pre_compact_hooks(VSContext *ctx) {
    for (int i = 0; i < pre_compact_hook_count; i++) {
        if (pre_compact_hooks[i]) {
            int result = pre_compact_hooks[i](ctx, pre_compact_hook_data[i]);
            if (result != 0) return result;
        }
    }
    return 0;
}

/* Run post-compaction hooks */
static void run_post_compact_hooks(VSContext *ctx, VSCompactionResult *result) {
    for (int i = 0; i < post_compact_hook_count; i++) {
        if (post_compact_hooks[i]) {
            post_compact_hooks[i](ctx, result, post_compact_hook_data[i]);
        }
    }
}

/* Get summary from model (key Codex pattern) */
static char *get_model_summary(VSContext *ctx, const char *prompt) {
    if (!ctx || !prompt) return NULL;

    /* Build compaction request */
    char compact_prompt[4096];
    snprintf(compact_prompt, sizeof(compact_prompt),
            "%s\n\nHistory:\n%s",
            prompt ? prompt : SUMMARIZATION_PROMPT,
            ""); /* TODO: Include actual history */

    /* Call model to get summary */
    char *summary = vs_agent_turn(ctx, compact_prompt);
    return summary;
}

/* Compact history by replacing with summary */
static int compact_history_items(VSContext *ctx, const char *summary) {
    if (!ctx || !summary) return -1;

    /* Save recent items (last 5 turns) */
    int keep_recent = 5;
    int recent_start = ctx->history_count - keep_recent;
    if (recent_start < 0) recent_start = 0;

    VSHistoryMessage recent[VS_MAX_HISTORY];
    int recent_count = 0;
    for (int i = recent_start; i < ctx->history_count; i++) {
        recent[recent_count++] = ctx->history[i];
    }

    /* Clear old history */
    ctx->history_count = 0;
    ctx->history_bytes = 0;

    /* Add summary as first item */
    if (ctx->history_count < VS_MAX_HISTORY) {
        VSHistoryMessage *msg = &ctx->history[ctx->history_count++];
        strncpy(msg->role, "assistant", sizeof(msg->role) - 1);

        size_t summary_len = strlen(summary);
        if (summary_len >= sizeof(msg->content)) {
            summary_len = sizeof(msg->content) - 1;
        }
        strncpy(msg->content, summary, summary_len);
        msg->content[summary_len] = 0;

        ctx->history_bytes += summary_len;
    }

    /* Restore recent items */
    for (int i = 0; i < recent_count && ctx->history_count < VS_MAX_HISTORY; i++) {
        ctx->history[ctx->history_count++] = recent[i];
    }

    return 0;
}

/* Main compaction implementation */
VSCompactionResult *vs_compact_history(VSContext *ctx, VSCompactTrigger trigger,
                                       VSCompactReason reason, VSCompactPhase phase) {
    if (!ctx) return NULL;

    struct timespec start, end;
    clock_gettime(CLOCK_MONOTONIC, &start);

    VSCompactionResult *result = calloc(1, sizeof(VSCompactionResult));
    if (!result) return NULL;

    result->trigger = trigger;
    result->reason = reason;
    result->phase = phase;
    result->tokens_before = vs_token_budget_usage(ctx);
    result->history_items_before = ctx->history_count;

    /* Run pre-compaction hooks */
    int hook_result = run_pre_compact_hooks(ctx);
    if (hook_result != 0) {
        snprintf(result->error, sizeof(result->error),
                "Pre-compaction hook failed: %d", hook_result);
        result->success = 0;
        return result;
    }

    /* Get summary from model */
    const char *prompt = SUMMARIZATION_PROMPT;
    char *summary = get_model_summary(ctx, prompt);

    if (!summary) {
        snprintf(result->error, sizeof(result->error),
                "Failed to get model summary");
        result->success = 0;
        return result;
    }

    /* Copy summary to result */
    strncpy(result->summary, summary, sizeof(result->summary) - 1);
    result->summary[sizeof(result->summary) - 1] = 0;

    /* Compact history with summary */
    if (compact_history_items(ctx, summary) != 0) {
        snprintf(result->error, sizeof(result->error),
                "Failed to compact history");
        free(summary);
        result->success = 0;
        return result;
    }

    free(summary);

    /* Record final state */
    result->tokens_after = vs_token_budget_usage(ctx);
    result->history_items_after = ctx->history_count;
    result->success = 1;

    clock_gettime(CLOCK_MONOTONIC, &end);
    result->duration_ms = (end.tv_sec - start.tv_sec) * 1000 +
                         (end.tv_nsec - start.tv_nsec) / 1000000;

    /* Run post-compaction hooks */
    run_post_compact_hooks(ctx, result);

    /* Log compaction event */
    fprintf(stderr, "\n📦 Compaction completed: %s, %s\n",
           trigger == VS_COMPACT_TRIGGER_AUTO ? "auto" : "manual",
           reason == VS_COMPACT_REASON_TOKEN_LIMIT ? "token limit" :
           reason == VS_COMPACT_REASON_USER_REQUESTED ? "user requested" :
           reason == VS_COMPACT_REASON_MEMORY_PRESSURE ? "memory pressure" :
           "turn limit");
    fprintf(stderr, "   Tokens: %ld → %ld (saved %ld)\n",
           result->tokens_before, result->tokens_after,
           result->tokens_before - result->tokens_after);
    fprintf(stderr, "   History: %d → %d items\n",
           result->history_items_before, result->history_items_after);
    fprintf(stderr, "   Duration: %ld ms\n", result->duration_ms);

    return result;
}

/* Automatic inline compaction (called during agent turn) */
int vs_compact_auto_inline(VSContext *ctx) {
    if (!ctx) return -1;

    VSCompactionResult *result = vs_compact_history(
        ctx,
        VS_COMPACT_TRIGGER_AUTO,
        VS_COMPACT_REASON_TOKEN_LIMIT,
        VS_COMPACT_PHASE_INLINE
    );

    if (!result) return -1;

    int success = result->success;
    free(result);
    return success ? 0 : -1;
}

/* Manual standalone compaction (user calls /compact) */
int vs_compact_manual(VSContext *ctx) {
    if (!ctx) return -1;

    VSCompactionResult *result = vs_compact_history(
        ctx,
        VS_COMPACT_TRIGGER_MANUAL,
        VS_COMPACT_REASON_USER_REQUESTED,
        VS_COMPACT_PHASE_STANDALONE
    );

    if (!result) return -1;

    int success = result->success;

    if (success) {
        printf("Compaction completed successfully.\n");
        printf("Tokens: %ld → %ld (saved %ld)\n",
               result->tokens_before, result->tokens_after,
               result->tokens_before - result->tokens_after);
        printf("History: %d → %d items\n",
               result->history_items_before, result->history_items_after);
    } else {
        printf("Compaction failed: %s\n", result->error);
    }

    free(result);
    return success ? 0 : -1;
}

/* Get compaction status report */
char *vs_compact_status_report(VSCompactionResult *result) {
    if (!result) return NULL;

    char *report = malloc(2048);
    if (!report) return NULL;

    snprintf(report, 2048,
            "Compaction Report\n"
            "=================\n\n"
            "Trigger: %s\n"
            "Reason: %s\n"
            "Phase: %s\n"
            "Status: %s\n\n"
            "Metrics:\n"
            "  Tokens before: %ld\n"
            "  Tokens after: %ld\n"
            "  Tokens saved: %ld\n"
            "  History items before: %d\n"
            "  History items after: %d\n"
            "  Duration: %ld ms\n\n"
            "Summary:\n%s\n%s%s%s",
            result->trigger == VS_COMPACT_TRIGGER_AUTO ? "Automatic" : "Manual",
            result->reason == VS_COMPACT_REASON_TOKEN_LIMIT ? "Token limit reached" :
            result->reason == VS_COMPACT_REASON_USER_REQUESTED ? "User requested" :
            result->reason == VS_COMPACT_REASON_MEMORY_PRESSURE ? "Memory pressure" :
            "Turn limit reached",
            result->phase == VS_COMPACT_PHASE_STANDALONE ? "Standalone turn" : "Inline",
            result->success ? "✓ Success" : "✗ Failed",
            result->tokens_before,
            result->tokens_after,
            result->tokens_before - result->tokens_after,
            result->history_items_before,
            result->history_items_after,
            result->duration_ms,
            result->summary,
            result->success ? "" : "\nError: ",
            result->success ? "" : result->error,
            result->success ? "" : "\n");

    return report;
}
