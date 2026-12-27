/* SPDX-License-Identifier: Unlicense */
/* Unit tests for the stateful recurring prompt loop (src/loop.c). */
#include "vibesolaris.h"
#include "loop.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int tests = 0;
static int passed = 0;
static int agent_calls = 0;
static char last_prompt[256];

static void check(int condition, const char *message)
{
    tests++;
    if (condition) {
        passed++;
        printf("  ok: %s\n", message);
    } else {
        printf("  FAIL: %s\n", message);
    }
}

/* Keep this test independent of the provider and agent implementations. */
char *vs_agent_turn(VSContext *ctx, const char *user)
{
    (void)ctx;
    agent_calls++;
    snprintf(last_prompt, sizeof(last_prompt), "%s", user ? user : "");
    return strdup("stub result");
}

int main(void)
{
    VSContext ctx;
    char *status;
    int rc;

    printf("Loop tests:\n");
    memset(&ctx, 0, sizeof(ctx));

    check(vs_loop_start(NULL, "prompt", 1, 0) == -1,
          "NULL context cannot start a loop");
    check(vs_loop_start(&ctx, NULL, 1, 0) == -1,
          "NULL prompt cannot start a loop");
    check(vs_loop_start(&ctx, "prompt", 0, 0) == -1,
          "non-positive interval cannot start a loop");
    check(vs_loop_status(NULL) == NULL, "NULL context has no status");
    check(vs_loop_needs_execution(NULL) == 0, "NULL context needs no execution");
    check(vs_loop_execute_iteration(NULL) == -1,
          "NULL context cannot execute an iteration");
    check(vs_loop_stop(NULL) == -1, "NULL context cannot stop a loop");

    vs_loop_init(&ctx);
    check(ctx.loop_state == 0 && ctx.loop_prompt == NULL,
          "initialization clears loop state and prompt");
    check(vs_loop_status(&ctx) != NULL, "stopped loop returns a status");
    status = vs_loop_status(&ctx);
    check(status && strstr(status, "No loop is running") != NULL,
          "stopped status identifies no running loop");
    free(status);

    check(vs_loop_start(&ctx, "check the build", 10, 2) == 0,
          "start accepts a valid loop");
    check(ctx.loop_state == 1 && ctx.loop_prompt != NULL &&
          strcmp(ctx.loop_prompt, "check the build") == 0,
          "start stores prompt and running state");
    check(ctx.loop_interval_seconds == 10 && ctx.loop_max_iterations == 2 &&
          ctx.loop_iteration_count == 0 && ctx.loop_last_execution == 0,
          "start initializes loop counters and configuration");
    check(vs_loop_start(&ctx, "another prompt", 10, 0) == -1,
          "a running loop cannot be started twice");

    status = vs_loop_status(&ctx);
    check(status && strstr(status, "State: running") != NULL &&
          strstr(status, "Prompt: check the build") != NULL &&
          strstr(status, "Interval: 10 seconds") != NULL &&
          strstr(status, "Iterations: 0 / 2") != NULL &&
          strstr(status, "Last run: never") != NULL,
          "running status reports loop configuration");
    free(status);

    check(vs_loop_needs_execution(&ctx) == 1,
          "a new loop is immediately ready to execute");
    agent_calls = 0;
    last_prompt[0] = 0;
    rc = vs_loop_execute_iteration(&ctx);
    check(rc == 0 && agent_calls == 1 && strcmp(last_prompt, "check the build") == 0,
          "iteration forwards the configured prompt to the agent");
    check(ctx.loop_iteration_count == 1 && ctx.loop_last_execution > 0,
          "iteration records count and execution time");
    check(vs_loop_needs_execution(&ctx) == 0,
          "loop waits for its interval after an execution");

    check(vs_loop_pause(&ctx) == 0 && ctx.loop_state == 2,
          "running loop can be paused");
    check(vs_loop_needs_execution(&ctx) == 0,
          "paused loop does not need execution");
    check(vs_loop_pause(&ctx) == -1, "paused loop cannot be paused twice");
    status = vs_loop_status(&ctx);
    check(status && strstr(status, "State: paused") != NULL,
          "paused status reports paused state");
    free(status);
    check(vs_loop_resume(&ctx) == 0 && ctx.loop_state == 1,
          "paused loop can be resumed");
    check(vs_loop_resume(&ctx) == -1, "running loop cannot be resumed twice");

    /* Exercise elapsed-interval logic without sleeping. */
    ctx.loop_last_execution = (long)time(NULL) - 11;
    check(vs_loop_needs_execution(&ctx) == 1,
          "loop becomes ready after its interval elapses");

    /* Reaching max_iterations stops and releases the active prompt. */
    ctx.loop_iteration_count = 2;
    check(vs_loop_needs_execution(&ctx) == 0 && ctx.loop_state == 0 &&
          ctx.loop_prompt == NULL,
          "max iterations automatically stop and clean up the loop");
    check(vs_loop_stop(&ctx) == -1, "stopped loop cannot be stopped again");
    check(vs_loop_resume(&ctx) == -1, "stopped loop cannot be resumed");

    check(vs_loop_start(&ctx, "cleanup me", 1, 0) == 0,
          "loop can be restarted after stopping");
    check(vs_loop_stop(&ctx) == 0 && ctx.loop_state == 0 &&
          ctx.loop_prompt == NULL,
          "stop releases the prompt and marks loop stopped");
    vs_loop_cleanup(&ctx);
    check(ctx.loop_state == 0 && ctx.loop_prompt == NULL,
          "cleanup is safe after an explicit stop");
    vs_loop_cleanup(NULL);
    check(1, "cleanup with NULL context is safe");

    printf("\nResult: %d/%d tests passed\n", passed, tests);
    return passed == tests ? 0 : 1;
}
