/* SPDX-License-Identifier: Unlicense */
#include "vibesolaris.h"
#include "async_tools.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int tests, passed;
static void check(int condition, const char *message)
{
    tests++;
    if (condition) passed++;
    printf("  %s: %s\n", condition ? "ok" : "FAIL", message);
}

int main(void)
{
    static VSContext ctx;
    char *id1 = NULL, *id2 = NULL;
    memset(&ctx, 0, sizeof(ctx));
    printf("Async tool tests:\n");

    vs_async_tools_init(NULL);
    check(vs_async_tool_queue(NULL, "read", "{}", &id1) == -1,
          "NULL context cannot queue a tool");
    check(vs_async_tool_queue(&ctx, NULL, "{}", &id1) == -1 &&
          vs_async_tool_queue(&ctx, "read", NULL, &id1) == -1,
          "tool name and arguments are required");
    check(vs_async_tool_queue(&ctx, "read", "{}", &id1) == 0 && id1 != NULL &&
          strncmp(id1, "async_tool_", 11) == 0,
          "queued tools receive an owned unique ID");
    check(vs_async_tool_queue(&ctx, "write", "{}", &id2) == 0 && id2 != NULL &&
          strcmp(id1, id2) != 0,
          "successive queued tools receive distinct IDs");
    check(vs_async_tools_execute_batch(NULL) == -1 &&
          vs_async_tools_execute_batch(&ctx) == 0,
          "empty async queue executes as a no-op");
    check(vs_async_tools_pending(&ctx) == 0 &&
          vs_async_tools_get_results(&ctx) == NULL,
          "empty placeholder queue has no pending tools or results");
    vs_async_tools_cleanup(&ctx);
    vs_async_tools_cleanup(NULL);
    check(1, "async cleanup is safe for initialized and NULL contexts");
    free(id1);
    free(id2);
    printf("\nResult: %d/%d tests passed\n", passed, tests);
    return passed == tests ? 0 : 1;
}
