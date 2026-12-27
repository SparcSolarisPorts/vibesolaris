/* Model capability registry for vibesolaris
   Tracks what each model supports to enable correct API usage and optimization */

#ifndef VS_MODEL_CAPABILITIES_H
#define VS_MODEL_CAPABILITIES_H

#include "vibesolaris.h"

typedef enum {
    VS_API_CHAT_COMPLETIONS,
    VS_API_RESPONSES,
} VSApiProtocol;

typedef struct {
    const char *model_pattern;        /* Pattern to match (e.g., "gpt-6-astra") */
    long context_window;              /* Token context window */
    long max_output_tokens;           /* Max output tokens */
    int supports_responses_api;       /* 1 if Responses API supported */
    int supports_async_tools;         /* 1 if async tool calling supported */
    int supports_reasoning_effort;    /* 1 if reasoning effort parameter supported */
    const char **reasoning_levels;    /* Array of supported levels, NULL-terminated */
    int reasoning_levels_count;       /* Number of reasoning levels */
    const char *default_reasoning;    /* Default reasoning effort */
    VSApiProtocol default_protocol;   /* Preferred API protocol */
} VSModelCapabilities;

/* Look up capabilities for a model; returns NULL if not found */
const VSModelCapabilities *vs_get_model_capabilities(const char *model_name);

/* Check if a specific reasoning level is supported */
int vs_supports_reasoning_level(const VSModelCapabilities *caps, const char *level);

/* Select appropriate API protocol based on model and usage */
VSApiProtocol vs_select_api_protocol(const VSModelCapabilities *caps, int has_tools, const char *reasoning_effort);

/* Determine reasoning effort based on task complexity and model capabilities */
const char *vs_determine_reasoning_effort(VSContext *c, const VSModelCapabilities *caps);

#endif /* VS_MODEL_CAPABILITIES_H */
