/* Async Tool Support for GPT-6 Astra
   Handles asynchronous tool execution with parallel dispatch */

#ifndef VS_ASYNC_TOOLS_H
#define VS_ASYNC_TOOLS_H

#include "vibesolaris.h"

/* Async tool execution state */
typedef enum {
    VS_ASYNC_PENDING,
    VS_ASYNC_RUNNING,
    VS_ASYNC_COMPLETED,
    VS_ASYNC_FAILED
} VSAsyncToolState;

typedef struct {
    char *tool_id;              /* Unique tool execution ID */
    char *tool_name;            /* Tool name (read, write, etc.) */
    char *arguments;            /* Tool arguments */
    char *result;               /* Tool result (when completed) */
    VSAsyncToolState state;     /* Current state */
    long start_time;            /* Execution start time */
} VSAsyncToolExecution;

typedef struct {
    VSAsyncToolExecution *tools;
    int count;
    int capacity;
} VSAsyncToolQueue;

/* Initialize async tool queue */
void vs_async_tools_init(VSContext *c);

/* Queue a tool for async execution */
int vs_async_tool_queue(VSContext *c, const char *tool_name, const char *arguments, char **tool_id_out);

/* Execute all queued async tools in parallel */
int vs_async_tools_execute_batch(VSContext *c);

/* Check if async tools are still running */
int vs_async_tools_pending(VSContext *c);

/* Get results from completed async tools */
char *vs_async_tools_get_results(VSContext *c);

/* Cleanup async tool queue */
void vs_async_tools_cleanup(VSContext *c);

#endif /* VS_ASYNC_TOOLS_H */
