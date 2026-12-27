/* Loop Command - periodic automated checks
   Part of Stage 1 implementation */

#ifndef VS_LOOP_H
#define VS_LOOP_H

#include "vibesolaris.h"

/* Loop execution state */
typedef enum {
    VS_LOOP_STOPPED,
    VS_LOOP_RUNNING,
    VS_LOOP_PAUSED
} VSLoopState;

typedef struct {
    char *prompt;               /* Prompt to execute */
    int interval_seconds;       /* Interval between executions */
    VSLoopState state;          /* Current state */
    long start_time;            /* When loop started */
    int iteration_count;        /* Number of iterations executed */
    long last_execution;        /* Last execution timestamp */
    int max_iterations;         /* Max iterations (0 = infinite) */
} VSLoopConfig;

/* Start a loop */
int vs_loop_start(VSContext *c, const char *prompt, int interval_seconds, int max_iterations);

/* Stop the current loop */
int vs_loop_stop(VSContext *c);

/* Pause the current loop */
int vs_loop_pause(VSContext *c);

/* Resume a paused loop */
int vs_loop_resume(VSContext *c);

/* Get loop status */
char *vs_loop_status(VSContext *c);

/* Check if loop needs execution (called by main loop) */
int vs_loop_needs_execution(VSContext *c);

/* Execute one loop iteration */
int vs_loop_execute_iteration(VSContext *c);

/* Cleanup loop resources */
void vs_loop_cleanup(VSContext *c);

#endif /* VS_LOOP_H */
