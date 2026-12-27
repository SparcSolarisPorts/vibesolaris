/* API Protocol Selection for vibesolaris
   Automatically selects between Chat Completions and Responses API based on model capabilities */

#ifndef VS_PROTOCOL_H
#define VS_PROTOCOL_H

#include "vibesolaris.h"
#include "model_capabilities.h"

/* API endpoints for different protocols */
typedef struct {
    const char *chat_completions_endpoint;
    const char *responses_endpoint;
} VSApiEndpoints;

/* Determine which API protocol to use based on model, tools, and reasoning */
VSApiProtocol vs_select_protocol(VSContext *c, int has_native_tools, const char *reasoning_effort);

/* Get the appropriate endpoint URL for the selected protocol */
const char *vs_get_endpoint_url(VSContext *c, VSApiProtocol protocol);

/* Build request body for Responses API (GPT-6 specific) */
char *vs_build_responses_api_body(VSContext *c, const char *sys, const char *user, int streaming);

#endif /* VS_PROTOCOL_H */
