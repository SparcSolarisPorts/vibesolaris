/* SPDX-License-Identifier: Unlicense */
/* JSON Workflow System - Execute multi-step workflows from JSON definitions */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MAX_WORKFLOW_STEPS 32
#define MAX_STEP_DEPS 8

typedef struct {
    char id[64];
    char description[256];
    char type[32];  /* "prompt", "shell", "subagent" */
    char action[2048];
    char depends_on[256];  /* Comma-separated dependency IDs */
    int executed;
    int success;
    char result[4096];
    char error[512];
    long duration_ms;
} WorkflowStep;

typedef struct {
    char name[128];
    char description[256];
    WorkflowStep steps[MAX_WORKFLOW_STEPS];
    int step_count;
    int total_success;
    int total_failed;
    long total_duration_ms;
} WorkflowExecution;

/* Simple JSON parsing helpers */
static const char *find_string(const char *json, const char *key, char *out, size_t cap) {
    char pattern[128];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    const char *pos = strstr(json, pattern);
    if (!pos) return NULL;

    pos = strchr(pos + strlen(pattern), ':');
    if (!pos) return NULL;

    while (*pos && (*pos == ' ' || *pos == '\t' || *pos == ':')) pos++;
    if (*pos != '"') return NULL;

    pos++;
    const char *end = pos;
    while (*end && *end != '"') {
        if (*end == '\\' && *(end + 1)) end += 2;
        else end++;
    }

    size_t len = end - pos;
    if (len >= cap) len = cap - 1;
    strncpy(out, pos, len);
    out[len] = 0;
    return end + 1;
}

static int check_dependencies_met(WorkflowExecution *wf, int step_idx) {
    WorkflowStep *step = &wf->steps[step_idx];
    if (!step->depends_on[0]) return 1;  /* No dependencies */

    char deps[256];
    strncpy(deps, step->depends_on, sizeof(deps) - 1);
    deps[sizeof(deps) - 1] = 0;

    char *tok = strtok(deps, ",");
    while (tok) {
        while (*tok == ' ') tok++;
        char *end = tok + strlen(tok) - 1;
        while (end > tok && *end == ' ') *end-- = 0;

        int found = 0;
        for (int i = 0; i < wf->step_count; i++) {
            if (strcmp(wf->steps[i].id, tok) == 0) {
                found = 1;
                if (!wf->steps[i].executed || !wf->steps[i].success) {
                    return 0;  /* Dependency not completed successfully */
                }
                break;
            }
        }

        if (!found) return 0;
        tok = strtok(NULL, ",");
    }

    return 1;
}

static int execute_workflow_step(VSContext *ctx, WorkflowStep *step) {
    struct timespec start, end;
    clock_gettime(CLOCK_MONOTONIC, &start);

    if (strcmp(step->type, "prompt") == 0) {
        /* Route based on model/provider */
        const char *model = ctx->provider.model;
        int use_codex = 0;
        int use_minimax = 0;

        /* Check if using GPT models - route to Codex workflow */
        if (strstr(model, "gpt") || strstr(model, "GPT") ||
            strstr(model, "o1") || strstr(model, "o3")) {
            use_codex = 1;
        }
        /* Check if using MiniMax models - route to MiniMax workflow */
        else if (strstr(model, "minimax") || strstr(model, "MiniMax") ||
                 strstr(model, "abab")) {
            use_minimax = 1;
        }

        /* Execute with appropriate workflow engine */
        char *result = NULL;
        if (use_codex) {
            /* Use Codex workflow execution for GPT models */
            char codex_prompt[2560];
            snprintf(codex_prompt, sizeof(codex_prompt),
                    "Execute this workflow step using Codex methodology:\n%s",
                    step->action);
            result = vs_agent_turn(ctx, codex_prompt);
        } else if (use_minimax) {
            /* Use MiniMax-specific workflow execution */
            char minimax_prompt[2560];
            snprintf(minimax_prompt, sizeof(minimax_prompt),
                    "使用MiniMax工作流执行此步骤：\n%s",
                    step->action);
            result = vs_agent_turn(ctx, minimax_prompt);
        } else {
            /* Default execution for other models */
            result = vs_agent_turn(ctx, step->action);
        }

        if (result) {
            size_t len = strlen(result);
            if (len >= sizeof(step->result)) len = sizeof(step->result) - 1;
            strncpy(step->result, result, len);
            step->result[len] = 0;
            free(result);
            step->success = 1;
        } else {
            snprintf(step->error, sizeof(step->error), "Agent turn failed");
            step->success = 0;
        }
    } else if (strcmp(step->type, "shell") == 0) {
        /* Execute shell command */
        FILE *fp = popen(step->action, "r");
        if (fp) {
            size_t pos = 0;
            while (pos < sizeof(step->result) - 1) {
                size_t n = fread(step->result + pos, 1, sizeof(step->result) - pos - 1, fp);
                if (n == 0) break;
                pos += n;
            }
            step->result[pos] = 0;
            int status = pclose(fp);
            if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
                step->success = 1;
            } else {
                snprintf(step->error, sizeof(step->error),
                        "Command exited with status %d", WEXITSTATUS(status));
                step->success = 0;
            }
        } else {
            snprintf(step->error, sizeof(step->error), "Failed to execute command");
            step->success = 0;
        }
    } else if (strcmp(step->type, "subagent") == 0) {
        /* Execute as subagent */
        char *result = vs_subagent_run(ctx, step->action);
        if (result) {
            size_t len = strlen(result);
            if (len >= sizeof(step->result)) len = sizeof(step->result) - 1;
            strncpy(step->result, result, len);
            step->result[len] = 0;
            free(result);
            step->success = 1;
        } else {
            snprintf(step->error, sizeof(step->error), "Subagent failed");
            step->success = 0;
        }
    } else {
        snprintf(step->error, sizeof(step->error), "Unknown step type: %s", step->type);
        step->success = 0;
    }

    step->executed = 1;
    clock_gettime(CLOCK_MONOTONIC, &end);
    step->duration_ms = (end.tv_sec - start.tv_sec) * 1000 +
                       (end.tv_nsec - start.tv_nsec) / 1000000;

    return step->success ? 0 : -1;
}

static int parse_workflow(const char *json, WorkflowExecution *wf) {
    memset(wf, 0, sizeof(*wf));

    find_string(json, "name", wf->name, sizeof(wf->name));
    find_string(json, "description", wf->description, sizeof(wf->description));

    /* Find steps array */
    const char *steps_start = strstr(json, "\"steps\"");
    if (!steps_start) return -1;

    steps_start = strchr(steps_start, '[');
    if (!steps_start) return -1;
    steps_start++;

    /* Parse each step object */
    const char *p = steps_start;
    while (*p && wf->step_count < MAX_WORKFLOW_STEPS) {
        while (*p && *p != '{') p++;
        if (!*p || *p != '{') break;

        const char *obj_start = p;
        int depth = 1;
        p++;
        while (*p && depth > 0) {
            if (*p == '{') depth++;
            else if (*p == '}') depth--;
            p++;
        }

        char step_json[4096];
        size_t len = p - obj_start;
        if (len >= sizeof(step_json)) len = sizeof(step_json) - 1;
        strncpy(step_json, obj_start, len);
        step_json[len] = 0;

        WorkflowStep *step = &wf->steps[wf->step_count];
        find_string(step_json, "id", step->id, sizeof(step->id));
        find_string(step_json, "description", step->description, sizeof(step->description));
        find_string(step_json, "type", step->type, sizeof(step->type));
        find_string(step_json, "action", step->action, sizeof(step->action));
        find_string(step_json, "depends_on", step->depends_on, sizeof(step->depends_on));

        wf->step_count++;
    }

    return wf->step_count > 0 ? 0 : -1;
}

char *vs_workflow_run(VSContext *ctx, const char *json_path) {
    FILE *f = fopen(json_path, "r");
    if (!f) {
        char *err = malloc(256);
        snprintf(err, 256, "Error: Could not open workflow file: %s", json_path);
        return err;
    }

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);

    char *json = malloc(size + 1);
    if (!json) {
        fclose(f);
        return strdup("Error: Memory allocation failed");
    }

    fread(json, 1, size, f);
    json[size] = 0;
    fclose(f);

    WorkflowExecution wf;
    if (parse_workflow(json, &wf) != 0) {
        free(json);
        return strdup("Error: Failed to parse workflow JSON");
    }
    free(json);

    struct timespec start, end;
    clock_gettime(CLOCK_MONOTONIC, &start);

    /* Execute steps in order, respecting dependencies */
    int max_iterations = wf.step_count * 2;  /* Prevent infinite loops */
    int iteration = 0;
    int executed_count = 0;

    while (executed_count < wf.step_count && iteration < max_iterations) {
        iteration++;
        int progress = 0;

        for (int i = 0; i < wf.step_count; i++) {
            if (wf.steps[i].executed) continue;

            if (check_dependencies_met(&wf, i)) {
                execute_workflow_step(ctx, &wf.steps[i]);
                executed_count++;
                progress = 1;

                if (wf.steps[i].success) {
                    wf.total_success++;
                } else {
                    wf.total_failed++;
                }
            }
        }

        if (!progress) break;  /* No progress made, dependencies not met */
    }

    clock_gettime(CLOCK_MONOTONIC, &end);
    wf.total_duration_ms = (end.tv_sec - start.tv_sec) * 1000 +
                          (end.tv_nsec - start.tv_nsec) / 1000000;

    /* Generate report */
    size_t cap = 64 * 1024;
    char *report = malloc(cap);
    size_t pos = 0;

    pos += snprintf(report + pos, cap - pos,
                   "Workflow Execution Report\n"
                   "=========================\n\n"
                   "Workflow: %s\n"
                   "%s\n\n",
                   wf.name, wf.description);

    pos += snprintf(report + pos, cap - pos,
                   "Summary:\n"
                   "  Total Steps: %d\n"
                   "  Executed: %d\n"
                   "  Success: %d\n"
                   "  Failed: %d\n"
                   "  Skipped: %d\n"
                   "  Total Duration: %ld ms\n\n",
                   wf.step_count, executed_count, wf.total_success, wf.total_failed,
                   wf.step_count - executed_count, wf.total_duration_ms);

    pos += snprintf(report + pos, cap - pos, "Steps:\n\n");

    for (int i = 0; i < wf.step_count && pos < cap - 2048; i++) {
        WorkflowStep *step = &wf.steps[i];
        const char *status = step->executed ? (step->success ? "SUCCESS" : "FAILED") : "SKIPPED";

        pos += snprintf(report + pos, cap - pos,
                       "[%s] %s\n"
                       "  Description: %s\n"
                       "  Type: %s\n",
                       status, step->id, step->description, step->type);

        if (step->depends_on[0]) {
            pos += snprintf(report + pos, cap - pos,
                           "  Depends on: %s\n", step->depends_on);
        }

        if (step->executed) {
            pos += snprintf(report + pos, cap - pos,
                           "  Duration: %ld ms\n", step->duration_ms);

            if (step->success && step->result[0]) {
                char preview[256];
                strncpy(preview, step->result, sizeof(preview) - 1);
                preview[sizeof(preview) - 1] = 0;
                /* Truncate at first newline for preview */
                char *nl = strchr(preview, '\n');
                if (nl) *nl = 0;
                pos += snprintf(report + pos, cap - pos,
                               "  Result: %s%s\n",
                               preview, strlen(step->result) > 200 ? "..." : "");
            }

            if (!step->success && step->error[0]) {
                pos += snprintf(report + pos, cap - pos,
                               "  Error: %s\n", step->error);
            }
        }

        pos += snprintf(report + pos, cap - pos, "\n");
    }

    if (wf.total_failed > 0) {
        pos += snprintf(report + pos, cap - pos,
                       "⚠️  Workflow completed with errors\n");
    } else if (executed_count < wf.step_count) {
        pos += snprintf(report + pos, cap - pos,
                       "⚠️  Some steps were skipped due to unmet dependencies\n");
    } else {
        pos += snprintf(report + pos, cap - pos,
                       "✓ Workflow completed successfully\n");
    }

    return report;
}

char *vs_workflow_validate(const char *json_path) {
    FILE *f = fopen(json_path, "r");
    if (!f) {
        char *err = malloc(256);
        snprintf(err, 256, "Error: Could not open workflow file: %s", json_path);
        return err;
    }

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);

    char *json = malloc(size + 1);
    if (!json) {
        fclose(f);
        return strdup("Error: Memory allocation failed");
    }

    fread(json, 1, size, f);
    json[size] = 0;
    fclose(f);

    WorkflowExecution wf;
    int parse_result = parse_workflow(json, &wf);
    free(json);

    char *result = malloc(4096);
    if (parse_result == 0) {
        size_t pos = 0;
        pos += snprintf(result + pos, 4096 - pos,
                "Workflow Validation: PASSED\n"
                "============================\n\n"
                "File: %s\n"
                "Size: %ld bytes\n\n"
                "Workflow: %s\n"
                "Description: %s\n"
                "Steps: %d\n\n",
                json_path, size, wf.name, wf.description, wf.step_count);

        pos += snprintf(result + pos, 4096 - pos, "Step Summary:\n");
        for (int i = 0; i < wf.step_count && pos < 3800; i++) {
            pos += snprintf(result + pos, 4096 - pos,
                           "  %d. [%s] %s (%s)\n",
                           i + 1, wf.steps[i].type, wf.steps[i].id, wf.steps[i].description);
            if (wf.steps[i].depends_on[0]) {
                pos += snprintf(result + pos, 4096 - pos,
                               "     Depends on: %s\n", wf.steps[i].depends_on);
            }
        }

        pos += snprintf(result + pos, 4096 - pos,
                       "\n✓ Workflow is valid. Use '/workflow run %s' to execute.\n",
                       json_path);
    } else {
        snprintf(result, 4096,
                "Workflow Validation: FAILED\n"
                "============================\n\n"
                "File: %s\n"
                "Size: %ld bytes\n\n"
                "Error: Failed to parse workflow JSON.\n"
                "Please check that the file contains valid JSON with 'name' and 'steps' fields.\n",
                json_path, size);
    }

    return result;
}
