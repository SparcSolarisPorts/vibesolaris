/* API Protocol Selection implementation */
#include "vibesolaris.h"
#include "protocol.h"
#include "model_capabilities.h"
#include <string.h>
#include <stdio.h>

/* Determine which API protocol to use based on model, tools, and reasoning */
VSApiProtocol vs_select_protocol(VSContext *c, int has_native_tools, const char *reasoning_effort) {
    const VSModelCapabilities *caps;

    if (!c) return VS_API_CHAT_COMPLETIONS;

    caps = vs_get_model_capabilities(c->provider.model);
    if (!caps) return VS_API_CHAT_COMPLETIONS;

    /* If model doesn't support Responses API, use Chat Completions */
    if (!caps->supports_responses_api) {
        return VS_API_CHAT_COMPLETIONS;
    }

    /* GPT-6 with tools + reasoning requires Responses API */
    if (has_native_tools && reasoning_effort && strcmp(reasoning_effort, "none") != 0) {
        return VS_API_RESPONSES;
    }

    /* Chat Completions can handle tools with reasoning='none' */
    if (has_native_tools && reasoning_effort && strcmp(reasoning_effort, "none") == 0) {
        return VS_API_CHAT_COMPLETIONS;
    }

    /* Default to model's preferred protocol */
    return caps->default_protocol;
}

/* Get the appropriate endpoint URL for the selected protocol */
const char *vs_get_endpoint_url(VSContext *c, VSApiProtocol protocol) {
    const char *base_url;

    if (!c) return NULL;

    /* Get base URL from provider */
    if (c->provider.kind == VS_PROVIDER_OPENAI) {
        base_url = "https://api.openai.com/v1";
    } else if (c->provider.base_url && c->provider.base_url[0]) {
        base_url = c->provider.base_url;
    } else {
        return NULL;
    }

    /* Return appropriate endpoint based on protocol */
    if (protocol == VS_API_RESPONSES) {
        static char responses_url[512];
        snprintf(responses_url, sizeof(responses_url), "%s/responses", base_url);
        return responses_url;
    } else {
        static char chat_url[512];
        snprintf(chat_url, sizeof(chat_url), "%s/chat/completions", base_url);
        return chat_url;
    }
}

/* Build request body for Responses API (GPT-6 specific) */
char *vs_build_responses_api_body(VSContext *c, const char *sys, const char *user, int streaming) {
    /* For now, Responses API uses same structure as Chat Completions with minor differences */
    /* The main difference is in handling of reasoning_effort and tool_choice */
    /* This would be a full implementation similar to build_openai_body but with Responses API specifics */

    /* Placeholder: Would need full implementation similar to build_openai_body */
    /* For now, we'll use the existing build_openai_body and adjust endpoint */
    return NULL;
}
