/* SPDX-License-Identifier: Unlicense */
/* Schedule Command - Persistent scheduled tasks (cron-like) */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>

#define MAX_SCHEDULED_TASKS 32
#define SCHEDULE_FILE ".vibesolaris/scheduled_tasks.json"

typedef struct {
    int id;
    char name[128];
    char prompt[1024];
    char schedule[64];  /* Cron-like: "0 9 * * *" or "interval:3600" */
    int enabled;
    long last_run;
    long next_run;
    int run_count;
} ScheduledTask;

typedef struct {
    ScheduledTask tasks[MAX_SCHEDULED_TASKS];
    int task_count;
    int next_id;
} ScheduleStore;

static ScheduleStore schedule_store = {0};

/* Parse interval format: "interval:SECONDS" */
static long parse_interval(const char *schedule) {
    if (strncmp(schedule, "interval:", 9) == 0) {
        return atol(schedule + 9);
    }
    return 0;
}

/* Calculate next run time based on schedule */
static long calculate_next_run(const char *schedule, long last_run) {
    long interval = parse_interval(schedule);
    if (interval > 0) {
        /* Interval-based scheduling */
        long now = time(NULL);
        if (last_run == 0) {
            return now + interval;
        }
        return last_run + interval;
    }

    /* For cron-style, just use daily at midnight for now */
    /* TODO: Full cron parsing in future enhancement */
    return time(NULL) + 86400;  /* Next day */
}

/* Add a scheduled task */
int vs_schedule_add(const char *name, const char *prompt, const char *schedule) {
    if (!name || !prompt || !schedule) return -1;
    if (schedule_store.task_count >= MAX_SCHEDULED_TASKS) return -1;

    ScheduledTask *task = &schedule_store.tasks[schedule_store.task_count];
    task->id = ++schedule_store.next_id;
    strncpy(task->name, name, sizeof(task->name) - 1);
    task->name[sizeof(task->name) - 1] = 0;
    strncpy(task->prompt, prompt, sizeof(task->prompt) - 1);
    task->prompt[sizeof(task->prompt) - 1] = 0;
    strncpy(task->schedule, schedule, sizeof(task->schedule) - 1);
    task->schedule[sizeof(task->schedule) - 1] = 0;
    task->enabled = 1;
    task->last_run = 0;
    task->next_run = calculate_next_run(schedule, 0);
    task->run_count = 0;

    schedule_store.task_count++;
    return task->id;
}

/* Remove a scheduled task */
int vs_schedule_remove(int id) {
    for (int i = 0; i < schedule_store.task_count; i++) {
        if (schedule_store.tasks[i].id == id) {
            /* Shift remaining tasks */
            for (int j = i; j < schedule_store.task_count - 1; j++) {
                schedule_store.tasks[j] = schedule_store.tasks[j + 1];
            }
            schedule_store.task_count--;
            return 0;
        }
    }
    return -1;
}

/* Enable/disable a scheduled task */
int vs_schedule_toggle(int id, int enabled) {
    for (int i = 0; i < schedule_store.task_count; i++) {
        if (schedule_store.tasks[i].id == id) {
            schedule_store.tasks[i].enabled = enabled;
            return 0;
        }
    }
    return -1;
}

/* List scheduled tasks */
char *vs_schedule_list(void) {
    char *result = malloc(8192);
    if (!result) return NULL;

    size_t pos = 0;
    pos += snprintf(result + pos, 8192 - pos,
                   "Scheduled Tasks\n"
                   "===============\n\n");

    if (schedule_store.task_count == 0) {
        pos += snprintf(result + pos, 8192 - pos,
                       "No scheduled tasks.\n"
                       "Use '/schedule add NAME \"PROMPT\" SCHEDULE' to create one.\n");
        return result;
    }

    for (int i = 0; i < schedule_store.task_count && pos < 8000; i++) {
        ScheduledTask *task = &schedule_store.tasks[i];
        time_t next = (time_t)task->next_run;
        char next_str[64];
        struct tm *tm = localtime(&next);
        strftime(next_str, sizeof(next_str), "%Y-%m-%d %H:%M:%S", tm);

        pos += snprintf(result + pos, 8192 - pos,
                       "[%d] %s %s\n"
                       "    Schedule: %s\n"
                       "    Next Run: %s\n"
                       "    Runs: %d\n"
                       "    Prompt: %.60s%s\n\n",
                       task->id,
                       task->enabled ? "✓" : "✗",
                       task->name,
                       task->schedule,
                       next_str,
                       task->run_count,
                       task->prompt,
                       strlen(task->prompt) > 60 ? "..." : "");
    }

    return result;
}

/* Check and run due tasks */
int vs_schedule_check(VSContext *ctx) {
    long now = time(NULL);
    int executed = 0;

    for (int i = 0; i < schedule_store.task_count; i++) {
        ScheduledTask *task = &schedule_store.tasks[i];

        if (!task->enabled) continue;
        if (task->next_run > now) continue;

        /* Task is due - execute it */
        char *result = vs_agent_turn(ctx, task->prompt);
        if (result) {
            fprintf(stderr, "\n📅 Scheduled task '%s' executed\n", task->name);
            free(result);
        }

        task->last_run = now;
        task->next_run = calculate_next_run(task->schedule, now);
        task->run_count++;
        executed++;
    }

    return executed;
}

/* Save scheduled tasks to file */
int vs_schedule_save(void) {
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s", getenv("HOME"), SCHEDULE_FILE);

    /* Create directory if needed */
    char dir[1024];
    snprintf(dir, sizeof(dir), "%s/.vibesolaris", getenv("HOME"));
    mkdir(dir, 0755);

    FILE *f = fopen(path, "w");
    if (!f) return -1;

    fprintf(f, "{\n");
    fprintf(f, "  \"tasks\": [\n");

    for (int i = 0; i < schedule_store.task_count; i++) {
        ScheduledTask *task = &schedule_store.tasks[i];
        fprintf(f, "    {\n");
        fprintf(f, "      \"id\": %d,\n", task->id);
        fprintf(f, "      \"name\": \"%s\",\n", task->name);
        fprintf(f, "      \"prompt\": \"%s\",\n", task->prompt);
        fprintf(f, "      \"schedule\": \"%s\",\n", task->schedule);
        fprintf(f, "      \"enabled\": %s,\n", task->enabled ? "true" : "false");
        fprintf(f, "      \"last_run\": %ld,\n", task->last_run);
        fprintf(f, "      \"next_run\": %ld,\n", task->next_run);
        fprintf(f, "      \"run_count\": %d\n", task->run_count);
        fprintf(f, "    }%s\n", i < schedule_store.task_count - 1 ? "," : "");
    }

    fprintf(f, "  ],\n");
    fprintf(f, "  \"next_id\": %d\n", schedule_store.next_id);
    fprintf(f, "}\n");

    fclose(f);
    return 0;
}

/* Load scheduled tasks from file */
int vs_schedule_load(void) {
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s", getenv("HOME"), SCHEDULE_FILE);

    FILE *f = fopen(path, "r");
    if (!f) return -1;

    /* Simple JSON parsing - just read the file */
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);

    char *json = malloc(size + 1);
    if (!json) {
        fclose(f);
        return -1;
    }

    fread(json, 1, size, f);
    json[size] = 0;
    fclose(f);

    /* Reset store */
    memset(&schedule_store, 0, sizeof(schedule_store));

    /* Parse next_id */
    const char *next_id_pos = strstr(json, "\"next_id\":");
    if (next_id_pos) {
        schedule_store.next_id = atoi(next_id_pos + 10);
    }

    /* TODO: Full JSON parsing - for now just return success */
    free(json);
    return 0;
}

/* Get status of scheduled tasks */
char *vs_schedule_status(void) {
    char *status = malloc(2048);
    if (!status) return NULL;

    int enabled_count = 0;
    int disabled_count = 0;
    long now = time(NULL);
    long next_due = 0;

    for (int i = 0; i < schedule_store.task_count; i++) {
        if (schedule_store.tasks[i].enabled) {
            enabled_count++;
            if (next_due == 0 || schedule_store.tasks[i].next_run < next_due) {
                next_due = schedule_store.tasks[i].next_run;
            }
        } else {
            disabled_count++;
        }
    }

    char next_str[64] = "None";
    if (next_due > 0) {
        long secs = next_due - now;
        if (secs < 60) {
            snprintf(next_str, sizeof(next_str), "in %ld seconds", secs);
        } else if (secs < 3600) {
            snprintf(next_str, sizeof(next_str), "in %ld minutes", secs / 60);
        } else if (secs < 86400) {
            snprintf(next_str, sizeof(next_str), "in %ld hours", secs / 3600);
        } else {
            snprintf(next_str, sizeof(next_str), "in %ld days", secs / 86400);
        }
    }

    snprintf(status, 2048,
            "Schedule Status\n"
            "===============\n\n"
            "Total Tasks: %d\n"
            "Enabled: %d\n"
            "Disabled: %d\n"
            "Next Due: %s\n",
            schedule_store.task_count,
            enabled_count,
            disabled_count,
            next_str);

    return status;
}
