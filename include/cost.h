/* Cost Estimation - track token usage and calculate costs per provider
   Part of Stage 1 implementation */

#ifndef VS_COST_H
#define VS_COST_H

#include "vibesolaris.h"

/* Pricing information per model */
typedef struct {
    const char *model_pattern;      /* Model name pattern to match */
    float input_per_1m;             /* Cost per 1M input tokens */
    float output_per_1m;            /* Cost per 1M output tokens */
    float cache_write_per_1m;       /* Cost per 1M cache write tokens */
    float cache_read_per_1m;        /* Cost per 1M cache read tokens */
} VSModelPricing;

/* Cost tracking for a session */
typedef struct {
    long total_input_tokens;
    long total_output_tokens;
    long total_cache_write_tokens;
    long total_cache_read_tokens;
    float total_cost_usd;
    int request_count;
} VSCostTracker;

/* Initialize cost tracking */
void vs_cost_init(VSContext *c);

/* Update cost tracking after a request */
void vs_cost_update(VSContext *c, long input_tokens, long output_tokens,
                    long cache_write, long cache_read);

/* Get pricing for a specific model */
const VSModelPricing *vs_get_model_pricing(const char *model_name);

/* Calculate cost for a request */
float vs_calculate_request_cost(const char *model_name, long input_tokens,
                                long output_tokens, long cache_write, long cache_read);

/* Get total session cost */
float vs_get_session_cost(VSContext *c);

/* Generate cost report */
char *vs_generate_cost_report(VSContext *c);

/* Save cost data to file */
int vs_save_cost_data(VSContext *c, const char *path);

/* Load cost data from file */
int vs_load_cost_data(VSContext *c, const char *path);

#endif /* VS_COST_H */
