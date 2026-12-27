/* Retry logic with exponential backoff for vibesolaris */

#ifndef VS_RETRY_H
#define VS_RETRY_H

#include "vibesolaris.h"

typedef struct {
    int max_attempts;
    int base_delay_ms;
    int max_delay_ms;
    float backoff_multiplier;
} VSRetryConfig;

/* Get retry configuration based on model family */
VSRetryConfig vs_get_retry_config(const VSContext *c);

/* Calculate backoff delay for a given attempt */
int vs_calculate_backoff_delay(const VSRetryConfig *config, int attempt);

/* Check if an HTTP status code is retryable */
int vs_is_retryable_error(int http_code);

#endif /* VS_RETRY_H */
