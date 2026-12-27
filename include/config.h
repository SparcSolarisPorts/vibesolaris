/* Configuration file support for model overrides
   Loads user preferences from ~/.vibesolaris/model-configs.json */

#ifndef VS_CONFIG_H
#define VS_CONFIG_H

#include "vibesolaris.h"
#include "model_capabilities.h"

typedef struct {
    int context_budget_percent;        /* Override budget percentage (0 = use default) */
    float compaction_multiplier;       /* Override compaction limit multiplier (0 = use default) */
    int max_retries;                   /* Override retry attempts (0 = use default) */
    int retry_base_delay_ms;          /* Override base retry delay (0 = use default) */
    char *reasoning_effort_default;    /* Override default reasoning effort (NULL = use default) */
    int async_tools_enabled;          /* Override async tools support (-1 = use default) */
    char *override_family;            /* Force specific family detection (NULL = auto-detect) */
} VSModelConfig;

/* Load configuration for a specific model; returns NULL if no config or file not found */
VSModelConfig *vs_load_model_config(const char *model_name);

/* Free configuration structure */
void vs_free_model_config(VSModelConfig *config);

/* Apply configuration overrides to context */
void vs_apply_model_config(VSContext *c, const VSModelConfig *config);

#endif /* VS_CONFIG_H */
