/* Loop command implementation */
#include "vibesolaris.h"
#include "loop.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* Initialize loop system */
void vs_loop_init(VSContext *c) {
    if (!c) return;
    c->loop_prompt = NULL;
    c->loop_interval_seconds = 0;
    c->loop_state = 0; /* stopped */
    c->loop_start_time = 0;
    c->loop_iteration_count = 0;
    c->loop_last_execution = 0;
    c->loop_max_iterations = 0;
}

/* Shutdown loop system (alias for cleanup) */
void vs_loop_shutdown(VSContext *c) {
    vs_loop_cleanup(c);
}

/* Start a loop */
int vs_loop_start(VSContext *c, const char *prompt, int interval_seconds, int max_iterations) {
    if (!c || !prompt || interval_seconds <= 0) return -1;

    /* Check if loop is already running */
    if (c->loop_state == 1) { /* 1 = running */
        fprintf(stderr, "Loop already running. Stop it first.\n");
        return -1;
    }

    /* Initialize loop configuration */
    free(c->loop_prompt);
    c->loop_prompt = strdup(prompt);
    c->loop_interval_seconds = interval_seconds;
    c->loop_state = 1; /* running */
    c->loop_start_time = time(NULL);
    c->loop_iteration_count = 0;
    c->loop_last_execution = 0;
    c->loop_max_iterations = max_iterations;

    fprintf(stderr, "Loop started: '%s' every %d seconds\n", prompt, interval_seconds);
    if (max_iterations > 0) {
        fprintf(stderr, "Will run for %d iterations\n", max_iterations);
    } else {
        fprintf(stderr, "Will run indefinitely (use /loop stop to end)\n");
    }

    return 0;
}

/* Stop the current loop */
int vs_loop_stop(VSContext *c) {
    if (!c) return -1;

    if (c->loop_state == 0) { /* 0 = stopped */
        fprintf(stderr, "No loop is running\n");
        return -1;
    }

    /* Stop the loop */
    fprintf(stderr, "Loop stopped after %d iterations\n", c->loop_iteration_count);
    c->loop_state = 0; /* stopped */
    free(c->loop_prompt);
    c->loop_prompt = NULL;

    return 0;
}

/* Pause the current loop */
int vs_loop_pause(VSContext *c) {
    if (!c) return -1;

    if (c->loop_state != 1) { /* 1 = running */
        fprintf(stderr, "No running loop to pause\n");
        return -1;
    }

    c->loop_state = 2; /* paused */
    fprintf(stderr, "Loop paused\n");
    return 0;
}

/* Resume a paused loop */
int vs_loop_resume(VSContext *c) {
    if (!c) return -1;

    if (c->loop_state != 2) { /* 2 = paused */
        fprintf(stderr, "No paused loop to resume\n");
        return -1;
    }

    c->loop_state = 1; /* running */
    fprintf(stderr, "Loop resumed\n");
    return 0;
}

/* Get loop status */
char *vs_loop_status(VSContext *c) {
    char *status;
    long elapsed;
    int hours, minutes, seconds;
    const char *state_str;
    char last_run_str[64];

    if (!c) return NULL;

    status = malloc(1024);
    if (!status) return NULL;

    if (c->loop_state == 0) { /* stopped */
        snprintf(status, 1024, "No loop is running");
        return status;
    }

    state_str = (c->loop_state == 1) ? "running" : "paused";
    elapsed = time(NULL) - c->loop_start_time;
    hours = elapsed / 3600;
    minutes = (elapsed % 3600) / 60;
    seconds = elapsed % 60;

    if (c->loop_last_execution > 0) {
        long ago = time(NULL) - c->loop_last_execution;
        snprintf(last_run_str, sizeof(last_run_str), "%ld seconds ago", ago);
    } else {
        snprintf(last_run_str, sizeof(last_run_str), "never");
    }

    snprintf(status, 1024,
        "Loop Status:\n"
        "  State: %s\n"
        "  Prompt: %s\n"
        "  Interval: %d seconds\n"
        "  Iterations: %d%s%s\n"
        "  Elapsed: %02d:%02d:%02d\n"
        "  Last run: %s",
        state_str,
        c->loop_prompt ? c->loop_prompt : "N/A",
        c->loop_interval_seconds,
        c->loop_iteration_count,
        (c->loop_max_iterations > 0) ? " / " : "",
        (c->loop_max_iterations > 0) ? "" : "",
        hours, minutes, seconds,
        last_run_str
    );

    if (c->loop_max_iterations > 0) {
        /* The maximum belongs on the Iterations line, not at the end of the report. */
        char fixed_status[1024];
        snprintf(fixed_status, sizeof(fixed_status),
            "Loop Status:\n"
            "  State: %s\n"
            "  Prompt: %s\n"
            "  Interval: %d seconds\n"
            "  Iterations: %d / %d\n"
            "  Elapsed: %02d:%02d:%02d\n"
            "  Last run: %s",
            state_str,
            c->loop_prompt ? c->loop_prompt : "N/A",
            c->loop_interval_seconds,
            c->loop_iteration_count,
            c->loop_max_iterations,
            hours, minutes, seconds,
            last_run_str);
        memcpy(status, fixed_status, sizeof(fixed_status));
        status[1023] = '\0';
    }

    return status;
}

/* Check if loop needs execution */
int vs_loop_needs_execution(VSContext *c) {
    long now;

    if (!c) return 0;

    if (c->loop_state != 1) return 0; /* 1 = running */

    now = time(NULL);

    /* Check if max iterations reached */
    if (c->loop_max_iterations > 0 &&
        c->loop_iteration_count >= c->loop_max_iterations) {
        vs_loop_stop(c);
        return 0;
    }

    /* Check if interval has elapsed */
    if (now - c->loop_last_execution >= c->loop_interval_seconds) {
        return 1;
    }

    return 0;
}

/* Execute one loop iteration */
int vs_loop_execute_iteration(VSContext *c) {
    char *result;

    if (!c) return -1;

    if (c->loop_state != 1) return -1; /* 1 = running */

    fprintf(stderr, "\n=== Loop iteration %d ===\n", c->loop_iteration_count + 1);
    fprintf(stderr, "Executing: %s\n", c->loop_prompt);

    /* Execute the prompt via agent */
    /* Note: vs_agent_turn is declared in vibesolaris.h */
    extern char *vs_agent_turn(VSContext *c, const char *user);
    result = vs_agent_turn(c, c->loop_prompt);

    if (result) {
        fprintf(stderr, "Result: %s\n", result);
        free(result);
    }

    /* Update state */
    c->loop_iteration_count++;
    c->loop_last_execution = time(NULL);

    fprintf(stderr, "=== Loop iteration complete ===\n\n");

    return 0;
}

/* Cleanup loop resources */
void vs_loop_cleanup(VSContext *c) {
    if (!c) return;

    free(c->loop_prompt);
    c->loop_prompt = NULL;
    c->loop_state = 0; /* stopped */
}
