/* Configuration file implementation for model overrides */
#include "vibesolaris.h"
#include "config.h"
#include "model_capabilities.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Simple JSON parsing for config file - minimal implementation */
static char *read_config_file(void) {
    char path[1024];
    const char *home = getenv("HOME");
    FILE *f;
    struct stat st;
    char *content;
    size_t n;

    if (!home) return NULL;

    snprintf(path, sizeof(path), "%s/.vibesolaris/model-configs.json", home);

    if (stat(path, &st) != 0) return NULL;
    if (st.st_size == 0 || st.st_size > 1024*1024) return NULL;

    f = fopen(path, "r");
    if (!f) return NULL;

    content = malloc(st.st_size + 1);
    if (!content) {
        fclose(f);
        return NULL;
    }

    n = fread(content, 1, st.st_size, f);
    content[n] = 0;
    fclose(f);

    return content;
}

/* Find JSON object for a specific model in the config */
static const char *find_model_object(const char *json, const char *model_name) {
    char search[512];
    const char *p;

    if (!json || !model_name) return NULL;

    /* Look for "model_name": { in models section */
    snprintf(search, sizeof(search), "\"%s\"", model_name);
    p = strstr(json, "\"models\"");
    if (!p) return NULL;

    p = strstr(p, search);
    if (!p) return NULL;

    /* Find opening brace */
    p = strchr(p, '{');
    return p;
}

/* Extract integer value from JSON object */
static int extract_int(const char *json, const char *key, int default_val) {
    char search[256];
    const char *p;

    snprintf(search, sizeof(search), "\"%s\"", key);
    p = strstr(json, search);
    if (!p) return default_val;

    p = strchr(p, ':');
    if (!p) return default_val;

    return atoi(p + 1);
}

/* Extract float value from JSON object */
static float extract_float(const char *json, const char *key, float default_val) {
    char search[256];
    const char *p;

    snprintf(search, sizeof(search), "\"%s\"", key);
    p = strstr(json, search);
    if (!p) return default_val;

    p = strchr(p, ':');
    if (!p) return default_val;

    return atof(p + 1);
}

/* Extract string value from JSON object */
static char *extract_string(const char *json, const char *key) {
    char search[256];
    const char *p, *start, *end;
    size_t len;
    char *result;

    snprintf(search, sizeof(search), "\"%s\"", key);
    p = strstr(json, search);
    if (!p) return NULL;

    p = strchr(p, ':');
    if (!p) return NULL;

    start = strchr(p, '"');
    if (!start) return NULL;
    start++;

    end = strchr(start, '"');
    if (!end) return NULL;

    len = end - start;
    result = malloc(len + 1);
    if (!result) return NULL;

    memcpy(result, start, len);
    result[len] = 0;
    return result;
}

/* Load configuration for a specific model */
VSModelConfig *vs_load_model_config(const char *model_name) {
    char *json = NULL;
    const char *model_obj;
    VSModelConfig *config = NULL;

    if (!model_name) return NULL;

    json = read_config_file();
    if (!json) return NULL;

    model_obj = find_model_object(json, model_name);
    if (!model_obj) {
        free(json);
        return NULL;
    }

    config = calloc(1, sizeof(VSModelConfig));
    if (!config) {
        free(json);
        return NULL;
    }

    /* Parse configuration values */
    config->context_budget_percent = extract_int(model_obj, "context_budget_percent", 0);
    config->compaction_multiplier = extract_float(model_obj, "compaction_multiplier", 0.0f);
    config->max_retries = extract_int(model_obj, "max_retries", 0);
    config->retry_base_delay_ms = extract_int(model_obj, "retry_base_delay_ms", 0);
    config->reasoning_effort_default = extract_string(model_obj, "reasoning_effort_default");
    config->async_tools_enabled = extract_int(model_obj, "async_tools_enabled", -1);
    config->override_family = extract_string(model_obj, "family");

    free(json);
    return config;
}

/* Free configuration structure */
void vs_free_model_config(VSModelConfig *config) {
    if (!config) return;
    free(config->reasoning_effort_default);
    free(config->override_family);
    free(config);
}

/* Apply configuration overrides to context */
void vs_apply_model_config(VSContext *c, const VSModelConfig *config) {
    if (!c || !config) return;

    /* Configuration overrides can be applied to context fields as needed */
    /* For now, they're queried by other modules when making decisions */
    /* Example: vs_agent_history_budget() could check config->context_budget_percent */
}
