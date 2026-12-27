/* Model capability registry implementation */
#include "vibesolaris.h"
#include "model_capabilities.h"
#include <string.h>
#include <ctype.h>
#include <stdlib.h>
#include <stdio.h>

/* Reasoning level arrays for different model tiers */
static const char *gpt6_astra_reasoning[] = {"low", "medium", "high", "xhigh", "max", NULL};
static const char *gpt6_luna_reasoning[] = {"none", "low", "medium", "high", "xhigh", "max", NULL};
static const char *minimax_reasoning[] = {"low", "medium", "high", "xhigh", "max", NULL};
static const char *no_reasoning[] = {NULL};

/* Model capability registry - ordered by specificity (most specific first) */
static const VSModelCapabilities MODEL_REGISTRY[] = {
    /* GPT-6 Astra family - premium tier */
    {
        .model_pattern = "gpt-6-astra",
        .context_window = 1000000,
        .max_output_tokens = 128000,
        .supports_responses_api = 1,
        .supports_async_tools = 1,
        .supports_reasoning_effort = 1,
        .reasoning_levels = gpt6_astra_reasoning,
        .reasoning_levels_count = 5,
        .default_reasoning = "medium",
        .default_protocol = VS_API_RESPONSES,
    },
    /* GPT-6.1 Terra - large context tier */
    {
        .model_pattern = "gpt-6.1-terra",
        .context_window = 1050000,
        .max_output_tokens = 128000,
        .supports_responses_api = 1,
        .supports_async_tools = 0,
        .supports_reasoning_effort = 1,
        .reasoning_levels = gpt6_astra_reasoning,
        .reasoning_levels_count = 5,
        .default_reasoning = "medium",
        .default_protocol = VS_API_RESPONSES,
    },
    /* GPT-6.1 Sol - balanced tier */
    {
        .model_pattern = "gpt-6.1-sol",
        .context_window = 512000,
        .max_output_tokens = 128000,
        .supports_responses_api = 1,
        .supports_async_tools = 0,
        .supports_reasoning_effort = 1,
        .reasoning_levels = gpt6_astra_reasoning,
        .reasoning_levels_count = 5,
        .default_reasoning = "medium",
        .default_protocol = VS_API_RESPONSES,
    },
    /* GPT-6 Luna - fast tier */
    {
        .model_pattern = "gpt-6-luna",
        .context_window = 128000,
        .max_output_tokens = 32000,
        .supports_responses_api = 1,
        .supports_async_tools = 0,
        .supports_reasoning_effort = 1,
        .reasoning_levels = gpt6_luna_reasoning,
        .reasoning_levels_count = 6,
        .default_reasoning = "none",
        .default_protocol = VS_API_RESPONSES,
    },
    /* GPT-5 family - no reasoning control */
    {
        .model_pattern = "gpt-5",
        .context_window = 128000,
        .max_output_tokens = 16384,
        .supports_responses_api = 0,
        .supports_async_tools = 0,
        .supports_reasoning_effort = 0,
        .reasoning_levels = no_reasoning,
        .reasoning_levels_count = 0,
        .default_reasoning = NULL,
        .default_protocol = VS_API_CHAT_COMPLETIONS,
    },
    /* MiniMax M4 - adaptive thinking always on */
    {
        .model_pattern = "minimax-m4",
        .context_window = 1000000,
        .max_output_tokens = 262144,
        .supports_responses_api = 0,
        .supports_async_tools = 0,
        .supports_reasoning_effort = 1,
        .reasoning_levels = minimax_reasoning,
        .reasoning_levels_count = 5,
        .default_reasoning = "max",
        .default_protocol = VS_API_CHAT_COMPLETIONS,
    },
    /* MiniMax M3.1 Flash - highest output */
    {
        .model_pattern = "minimax-m3.1",
        .context_window = 1000000,
        .max_output_tokens = 524288,
        .supports_responses_api = 0,
        .supports_async_tools = 0,
        .supports_reasoning_effort = 1,
        .reasoning_levels = minimax_reasoning,
        .reasoning_levels_count = 5,
        .default_reasoning = "max",
        .default_protocol = VS_API_CHAT_COMPLETIONS,
    },
    /* Generic GPT fallback - basic capabilities for unrecognized GPT models */
    {
        .model_pattern = "gpt",
        .context_window = 128000,
        .max_output_tokens = 16384,
        .supports_responses_api = 0,
        .supports_async_tools = 0,
        .supports_reasoning_effort = 0,
        .reasoning_levels = no_reasoning,
        .reasoning_levels_count = 0,
        .default_reasoning = NULL,
        .default_protocol = VS_API_CHAT_COMPLETIONS,
    },
    /* Terminator */
    {.model_pattern = NULL}
};

/* Convert string to lowercase for matching */
static void to_lowercase(char *dest, const char *src, size_t max_len) {
    size_t i;
    for (i = 0; i < max_len - 1 && src[i]; i++) {
        dest[i] = tolower((unsigned char)src[i]);
    }
    dest[i] = 0;
}

/* Look up capabilities for a model */
const VSModelCapabilities *vs_get_model_capabilities(const char *model_name) {
    char lower[256];
    int i;

    if (!model_name) return NULL;

    to_lowercase(lower, model_name, sizeof(lower));

    /* Search registry for matching pattern */
    for (i = 0; MODEL_REGISTRY[i].model_pattern; i++) {
        if (strstr(lower, MODEL_REGISTRY[i].model_pattern)) {
            return &MODEL_REGISTRY[i];
        }
    }

    /* No match found */
    return NULL;
}

/* Check if a specific reasoning level is supported */
int vs_supports_reasoning_level(const VSModelCapabilities *caps, const char *level) {
    int i;
    if (!caps || !level || !caps->supports_reasoning_effort) return 0;

    for (i = 0; i < caps->reasoning_levels_count; i++) {
        if (strcmp(caps->reasoning_levels[i], level) == 0) {
            return 1;
        }
    }
    return 0;
}

/* Select appropriate API protocol based on model and usage */
VSApiProtocol vs_select_api_protocol(const VSModelCapabilities *caps, int has_tools, const char *reasoning_effort) {
    if (!caps) return VS_API_CHAT_COMPLETIONS;

    /* If model supports Responses API and we're using tools with reasoning */
    if (caps->supports_responses_api && has_tools) {
        /* Chat Completions can only do tools + reasoning='none' */
        if (reasoning_effort && strcmp(reasoning_effort, "none") != 0) {
            return VS_API_RESPONSES;
        }
    }

    /* Use model's default protocol */
    return caps->default_protocol;
}

/* Determine if current task is simple inspection (read, list, search) */
static int is_simple_inspection(const char *last_action) {
    if (!last_action) return 0;
    return strstr(last_action, "VS_TOOL read") != NULL ||
           strstr(last_action, "VS_TOOL list") != NULL ||
           strstr(last_action, "VS_TOOL search") != NULL;
}

/* Determine if current task is debugging/fixing */
static int is_debugging_task(const char *last_action, const char *user_request) {
    if (last_action && (strstr(last_action, "error") || strstr(last_action, "fix") ||
                        strstr(last_action, "debug"))) return 1;
    if (user_request && (strstr(user_request, "error") || strstr(user_request, "fix") ||
                         strstr(user_request, "debug") || strstr(user_request, "bug"))) return 1;
    return 0;
}

/* Determine reasoning effort based on task complexity and model capabilities */
const char *vs_determine_reasoning_effort(VSContext *c, const VSModelCapabilities *caps) {
    const char *last_action;
    const char *user_request;

    if (!c || !caps || !caps->supports_reasoning_effort) return NULL;

    /* Explicit user setting (/effort or persisted effort=) overrides heuristics. */
    if (c->effort > 0) {
        const char *want = NULL;
        switch (c->effort) {
            case 1: want = "low"; break;
            case 2: want = "medium"; break;
            case 3: want = "high"; break;
            case 4: want = "xhigh"; break;
            case 5: want = "max"; break;
            case 6: want = "ultracode"; break; /* harness-only level: map below */
            default: break;
        }
        if (want && vs_supports_reasoning_level(caps, want)) return want;
        if (vs_supports_reasoning_level(caps, "xhigh")) return "xhigh";
        if (vs_supports_reasoning_level(caps, "high")) return "high";
        if (vs_supports_reasoning_level(caps, "medium")) return "medium";
        if (vs_supports_reasoning_level(caps, "low")) return "low";
        return NULL;
    }

    /* Get context about current task */
    last_action = c->agent_history_count > 0 ? c->agent_history[c->agent_history_count - 1].content : NULL;
    user_request = c->agent_history_count > 0 ? c->agent_history[0].content : NULL;

    /* For planning phase: use high reasoning (check if we have active plan tasks) */
    if (c->workflow.task_count > 0) {
        return "high";
    }

    /* For simple inspection: use minimal reasoning */
    if (is_simple_inspection(last_action)) {
        /* Use 'none' if supported (Luna), otherwise 'low' */
        return vs_supports_reasoning_level(caps, "none") ? "none" : "low";
    }

    /* For debugging/fixing: use maximum reasoning */
    if (is_debugging_task(last_action, user_request)) {
        return "max";
    }

    /* Default to model's default reasoning level */
    return caps->default_reasoning;
}
