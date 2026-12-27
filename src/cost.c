/* Cost estimation implementation */
#include "vibesolaris.h"
#include "cost.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* Model pricing registry - prices as of December 2024 (per 1M tokens) */
static const VSModelPricing PRICING_REGISTRY[] = {
    /* OpenAI GPT-6 family */
    {"gpt-6-astra", 15.0f, 60.0f, 3.75f, 1.5f},
    {"gpt-6.1-terra", 12.0f, 48.0f, 3.0f, 1.2f},
    {"gpt-6.1-sol", 8.0f, 32.0f, 2.0f, 0.8f},
    {"gpt-6-luna", 2.0f, 8.0f, 0.5f, 0.2f},

    /* OpenAI GPT-5 family */
    {"gpt-5-turbo", 5.0f, 15.0f, 1.25f, 0.5f},
    {"gpt-5", 3.0f, 10.0f, 0.75f, 0.3f},

    /* OpenAI GPT-4 family */
    {"gpt-4-turbo", 10.0f, 30.0f, 2.5f, 1.0f},
    {"gpt-4o", 5.0f, 15.0f, 1.25f, 0.5f},
    {"gpt-4", 30.0f, 60.0f, 7.5f, 3.0f},

    /* OpenAI GPT-3.5 */
    {"gpt-3.5-turbo", 0.5f, 1.5f, 0.0f, 0.0f},

    /* Anthropic Claude */
    {"claude-3-opus", 15.0f, 75.0f, 18.75f, 1.5f},
    {"claude-3-sonnet", 3.0f, 15.0f, 3.75f, 0.3f},
    {"claude-3-haiku", 0.25f, 1.25f, 0.3f, 0.025f},
    {"claude-3.5-sonnet", 3.0f, 15.0f, 3.75f, 0.3f},

    /* Google Gemini */
    {"gemini-1.5-pro", 3.5f, 10.5f, 0.875f, 0.35f},
    {"gemini-1.5-flash", 0.075f, 0.3f, 0.01875f, 0.0075f},
    {"gemini-2.0-flash", 0.1f, 0.4f, 0.025f, 0.01f},

    /* DeepSeek */
    {"deepseek-chat", 0.14f, 0.28f, 0.0f, 0.0f},
    {"deepseek-reasoner", 0.55f, 2.19f, 0.0f, 0.0f},

    /* MiniMax */
    {"minimax-m4", 1.0f, 4.0f, 0.0f, 0.0f},
    {"minimax-m3", 0.5f, 2.0f, 0.0f, 0.0f},

    /* Terminator */
    {NULL, 0.0f, 0.0f, 0.0f, 0.0f}
};

/* Get pricing for a specific model */
const VSModelPricing *vs_get_model_pricing(const char *model_name) {
    char lower[256];
    int i, j;

    if (!model_name) return NULL;

    /* Convert to lowercase for matching */
    for (i = 0, j = 0; model_name[i] && j < (int)sizeof(lower) - 1; i++) {
        lower[j++] = tolower((unsigned char)model_name[i]);
    }
    lower[j] = 0;

    /* Search registry for matching pattern */
    for (i = 0; PRICING_REGISTRY[i].model_pattern; i++) {
        if (strstr(lower, PRICING_REGISTRY[i].model_pattern)) {
            return &PRICING_REGISTRY[i];
        }
    }

    return NULL;
}

/* Calculate cost for a request */
float vs_calculate_request_cost(const char *model_name, long input_tokens,
                                long output_tokens, long cache_write, long cache_read) {
    const VSModelPricing *pricing = vs_get_model_pricing(model_name);
    float cost = 0.0f;

    if (!pricing) return 0.0f;

    /* Calculate costs (pricing is per 1M tokens) */
    cost += (input_tokens / 1000000.0f) * pricing->input_per_1m;
    cost += (output_tokens / 1000000.0f) * pricing->output_per_1m;
    cost += (cache_write / 1000000.0f) * pricing->cache_write_per_1m;
    cost += (cache_read / 1000000.0f) * pricing->cache_read_per_1m;

    return cost;
}

/* Initialize cost tracking */
void vs_cost_init(VSContext *c) {
    if (!c) return;
    c->total_input_tokens = 0;
    c->total_output_tokens = 0;
    c->total_cache_write_tokens = 0;
    c->total_cache_read_tokens = 0;
    c->total_cost_usd = 0.0f;
    c->request_count = 0;
}

/* Update cost tracking after a request */
void vs_cost_update(VSContext *c, long input_tokens, long output_tokens,
                    long cache_write, long cache_read) {
    float request_cost;

    if (!c) return;

    /* Calculate cost for this request */
    request_cost = vs_calculate_request_cost(c->provider.model, input_tokens,
                                            output_tokens, cache_write, cache_read);

    /* Update tracker */
    c->total_input_tokens += input_tokens;
    c->total_output_tokens += output_tokens;
    c->total_cache_write_tokens += cache_write;
    c->total_cache_read_tokens += cache_read;
    c->total_cost_usd += request_cost;
    c->request_count++;

    /* Check budget alerts */
    vs_cost_check_budget(c);
}

/* Get total session cost */
float vs_get_session_cost(VSContext *c) {
    if (!c) return 0.0f;
    return c->total_cost_usd;
}

/* Generate cost report */
char *vs_generate_cost_report(VSContext *c) {
    char *report;
    size_t size = 2048;
    const VSModelPricing *pricing;
    float avg_cost_per_request;

    if (!c) return NULL;

    report = malloc(size);
    if (!report) return NULL;

    pricing = vs_get_model_pricing(c->provider.model);

    avg_cost_per_request = c->request_count > 0 ?
                            c->total_cost_usd / c->request_count : 0.0f;

    snprintf(report, size,
        "Cost Report for Session\n"
        "=======================\n"
        "\n"
        "Model: %s\n"
        "\n"
        "Token Usage:\n"
        "  Input tokens:       %ld\n"
        "  Output tokens:      %ld\n"
        "  Cache write tokens: %ld\n"
        "  Cache read tokens:  %ld\n"
        "  Total tokens:       %ld\n"
        "\n"
        "Pricing (per 1M tokens):\n"
        "  Input:       $%.2f\n"
        "  Output:      $%.2f\n"
        "  Cache write: $%.2f\n"
        "  Cache read:  $%.2f\n"
        "\n"
        "Costs:\n"
        "  Total cost:   $%.4f\n"
        "  Requests:     %d\n"
        "  Avg per req:  $%.4f\n",
        c->provider.model ? c->provider.model : "unknown",
        c->total_input_tokens,
        c->total_output_tokens,
        c->total_cache_write_tokens,
        c->total_cache_read_tokens,
        c->total_input_tokens + c->total_output_tokens + c->total_cache_write_tokens + c->total_cache_read_tokens,
        pricing ? pricing->input_per_1m : 0.0f,
        pricing ? pricing->output_per_1m : 0.0f,
        pricing ? pricing->cache_write_per_1m : 0.0f,
        pricing ? pricing->cache_read_per_1m : 0.0f,
        c->total_cost_usd,
        c->request_count,
        avg_cost_per_request
    );

    return report;
}

/* Save cost data to file */
int vs_save_cost_data(VSContext *c, const char *path) {
    FILE *f;

    if (!c || !path) return -1;

    f = fopen(path, "w");
    if (!f) return -1;

    fprintf(f, "# VibeSolaris Cost Data\n");
    fprintf(f, "model=%s\n", c->provider.model ? c->provider.model : "unknown");
    fprintf(f, "total_input_tokens=%ld\n", c->total_input_tokens);
    fprintf(f, "total_output_tokens=%ld\n", c->total_output_tokens);
    fprintf(f, "total_cache_write_tokens=%ld\n", c->total_cache_write_tokens);
    fprintf(f, "total_cache_read_tokens=%ld\n", c->total_cache_read_tokens);
    fprintf(f, "total_cost_usd=%.4f\n", c->total_cost_usd);
    fprintf(f, "request_count=%d\n", c->request_count);

    fclose(f);
    return 0;
}

/* Load cost data from file */
int vs_load_cost_data(VSContext *c, const char *path) {
    FILE *f;
    char line[512];

    if (!c || !path) return -1;

    f = fopen(path, "r");
    if (!f) return -1;

    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#') continue;

        /* Parse key=value pairs */
        if (strncmp(line, "total_input_tokens=", 19) == 0) {
            c->total_input_tokens = atol(line + 19);
        } else if (strncmp(line, "total_output_tokens=", 20) == 0) {
            c->total_output_tokens = atol(line + 20);
        } else if (strncmp(line, "total_cache_write_tokens=", 25) == 0) {
            c->total_cache_write_tokens = atol(line + 25);
        } else if (strncmp(line, "total_cache_read_tokens=", 24) == 0) {
            c->total_cache_read_tokens = atol(line + 24);
        } else if (strncmp(line, "total_cost_usd=", 15) == 0) {
            c->total_cost_usd = atof(line + 15);
        } else if (strncmp(line, "request_count=", 14) == 0) {
            c->request_count = atoi(line + 14);
        }
    }

    fclose(f);
    return 0;
}

/* Set cost budget limits */
int vs_cost_set_budget(VSContext *c, float daily_limit, float session_limit) {
    if (!c) return -1;
    c->cost_budget_daily = daily_limit;
    c->cost_budget_session = session_limit;
    return 0;
}

/* Check if budget limits are exceeded */
void vs_cost_check_budget(VSContext *c) {
    if (!c) return;

    /* Check session budget */
    if (c->cost_budget_session > 0.0f && c->total_cost_usd >= c->cost_budget_session) {
        if (!c->cost_budget_exceeded) {
            fprintf(stderr, "\n⚠️  SESSION BUDGET ALERT: Cost $%.2f has reached session limit of $%.2f\n",
                   c->total_cost_usd, c->cost_budget_session);
            c->cost_budget_exceeded = 1;
        }
    }

    /* Warning at 80% of session budget */
    if (c->cost_budget_session > 0.0f &&
        c->total_cost_usd >= c->cost_budget_session * 0.8f &&
        c->total_cost_usd < c->cost_budget_session &&
        !c->cost_budget_warning_shown) {
        fprintf(stderr, "\n⚠️  Budget Warning: Cost $%.2f is approaching session limit of $%.2f (80%% used)\n",
               c->total_cost_usd, c->cost_budget_session);
        c->cost_budget_warning_shown = 1;
    }
}

/* Get budget status */
char *vs_cost_budget_status(VSContext *c) {
    char *status = malloc(1024);
    if (!status || !c) return NULL;

    float session_pct = c->cost_budget_session > 0.0f ?
                       (c->total_cost_usd / c->cost_budget_session) * 100.0f : 0.0f;

    snprintf(status, 1024,
            "Budget Status\n"
            "=============\n\n"
            "Session Budget: $%.2f\n"
            "Session Cost: $%.2f (%.1f%%)\n"
            "Remaining: $%.2f\n\n"
            "%s",
            c->cost_budget_session > 0.0f ? c->cost_budget_session : 0.0f,
            c->total_cost_usd,
            session_pct,
            c->cost_budget_session > 0.0f ? c->cost_budget_session - c->total_cost_usd : 0.0f,
            c->cost_budget_exceeded ? "⚠️  BUDGET EXCEEDED\n" :
            (session_pct >= 80.0f ? "⚠️  Budget warning (80%+ used)\n" : "✓ Within budget\n"));

    return status;
}
