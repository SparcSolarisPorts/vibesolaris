/* SPDX-License-Identifier: Unlicense */
/* Retry System - Matching Codex implementation (simple, fixed delays) */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>

/* Fixed retry delays matching Codex: 250ms, then 1000ms */
#define VS_RETRY_DELAY_MS_1 250
#define VS_RETRY_DELAY_MS_2 1000
#define VS_MAX_RETRY_ATTEMPTS 2

/* Retry context */
typedef struct {
    int attempt;
    long retry_after_ms;    /* Retry-After header support */
    char last_error[512];
    struct timespec start_time;
} VSRetryContext;

/* Classify error as retryable or permanent */
VSErrorType vs_classify_error(const char *error_msg) {
    if (!error_msg) return VS_ERROR_PERMANENT;

    /* Retryable: transient network/server errors */
    if (strstr(error_msg, "timeout") ||
        strstr(error_msg, "connection reset") ||
        strstr(error_msg, "connection refused") ||
        strstr(error_msg, "temporarily unavailable") ||
        strstr(error_msg, "503") ||
        strstr(error_msg, "504") ||
        strstr(error_msg, "502") ||
        strstr(error_msg, "429") ||  /* Rate limit */
        strstr(error_msg, "rate limit")) {
        return VS_ERROR_RETRYABLE;
    }

    /* Retryable: temporary resource issues */
    if (strstr(error_msg, "busy") ||
        strstr(error_msg, "overloaded") ||
        strstr(error_msg, "try again")) {
        return VS_ERROR_RETRYABLE;
    }

    /* Permanent: client errors, auth issues, bad requests */
    if (strstr(error_msg, "401") ||
        strstr(error_msg, "403") ||
        strstr(error_msg, "404") ||
        strstr(error_msg, "400") ||
        strstr(error_msg, "unauthorized") ||
        strstr(error_msg, "forbidden") ||
        strstr(error_msg, "not found") ||
        strstr(error_msg, "invalid") ||
        strstr(error_msg, "malformed")) {
        return VS_ERROR_PERMANENT;
    }

    /* Default: treat as permanent (don't retry unknown errors) */
    return VS_ERROR_PERMANENT;
}

/* Get retry delay for attempt (matching Codex fixed delays) */
static long get_retry_delay_ms(int attempt, long retry_after_ms) {
    long base_delay;

    if (attempt == 1) {
        base_delay = VS_RETRY_DELAY_MS_1;  /* 250ms */
    } else if (attempt == 2) {
        base_delay = VS_RETRY_DELAY_MS_2;  /* 1000ms */
    } else {
        return 0;  /* No more retries */
    }

    /* Respect Retry-After header if provided (Codex pattern) */
    if (retry_after_ms > 0) {
        return retry_after_ms > base_delay ? retry_after_ms : base_delay;
    }

    return base_delay;
}

/* Sleep for specified milliseconds */
static void sleep_ms(long milliseconds) {
    if (milliseconds <= 0) return;
    struct timespec ts;
    ts.tv_sec = milliseconds / 1000;
    ts.tv_nsec = (milliseconds % 1000) * 1000000;
    nanosleep(&ts, NULL);
}

/* Execute operation with retry logic */
int vs_retry_operation(VSContext *ctx,
                       int (*operation)(VSContext*, void*),
                       void *data,
                       long retry_after_ms) {
    if (!ctx || !operation) return -1;

    VSRetryContext retry_ctx = {0};
    retry_ctx.retry_after_ms = retry_after_ms;
    clock_gettime(CLOCK_MONOTONIC, &retry_ctx.start_time);

    for (int attempt = 0; attempt <= VS_MAX_RETRY_ATTEMPTS; attempt++) {
        retry_ctx.attempt = attempt;

        /* Execute operation */
        int result = operation(ctx, data);

        if (result == 0) {
            /* Success */
            if (attempt > 0) {
                fprintf(stderr, "✓ Operation succeeded after %d retries\n", attempt);
            }
            return 0;
        }

        /* Operation failed */
        const char *error_msg = "operation failed";
        strncpy(retry_ctx.last_error, error_msg, sizeof(retry_ctx.last_error) - 1);

        /* Check if error is retryable */
        VSErrorType error_type = vs_classify_error(error_msg);

        if (error_type == VS_ERROR_PERMANENT) {
            fprintf(stderr, "✗ Operation failed with permanent error: %s\n", error_msg);
            return -1;
        }

        /* Don't retry if we've exhausted attempts */
        if (attempt >= VS_MAX_RETRY_ATTEMPTS) {
            fprintf(stderr, "✗ Operation failed after %d attempts: %s\n",
                   VS_MAX_RETRY_ATTEMPTS, error_msg);
            return -1;
        }

        /* Calculate retry delay */
        long delay_ms = get_retry_delay_ms(attempt + 1, retry_ctx.retry_after_ms);
        if (delay_ms == 0) {
            fprintf(stderr, "✗ No more retries available\n");
            return -1;
        }

        /* Log retry attempt */
        fprintf(stderr, "⟳ Retrying operation (attempt %d/%d) after %ld ms...\n",
               attempt + 1, VS_MAX_RETRY_ATTEMPTS, delay_ms);
        fprintf(stderr, "  Error: %s\n", error_msg);

        /* Wait before retry */
        sleep_ms(delay_ms);
    }

    return -1;
}

/* Wrapper for HTTP requests with Retry-After support */
int vs_retry_http_request(VSContext *ctx,
                          int (*request_fn)(VSContext*, void*),
                          void *data) {
    /* Extract Retry-After from last response if available */
    long retry_after_ms = 0;

    /* TODO: Parse Retry-After header from ctx->last_http_response */
    /* For now, pass 0 and use default delays */

    return vs_retry_operation(ctx, request_fn, data, retry_after_ms);
}

/* Check if error is retryable (public API) */
int vs_error_is_retryable(const char *error_msg) {
    return vs_classify_error(error_msg) == VS_ERROR_RETRYABLE;
}

/* Get retry statistics */
char *vs_retry_stats_report(VSRetryContext *ctx) {
    if (!ctx) return NULL;

    char *report = malloc(1024);
    if (!report) return NULL;

    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    long elapsed_ms = (now.tv_sec - ctx->start_time.tv_sec) * 1000 +
                      (now.tv_nsec - ctx->start_time.tv_nsec) / 1000000;

    snprintf(report, 1024,
            "Retry Statistics\n"
            "================\n\n"
            "Attempts: %d\n"
            "Elapsed time: %ld ms\n"
            "Last error: %s\n"
            "Retry-After hint: %ld ms\n",
            ctx->attempt,
            elapsed_ms,
            ctx->last_error,
            ctx->retry_after_ms);

    return report;
}

/* Simple retry wrapper for common operations */
int vs_retry_with_defaults(VSContext *ctx,
                           int (*operation)(VSContext*, void*),
                           void *data) {
    return vs_retry_operation(ctx, operation, data, 0);
}
