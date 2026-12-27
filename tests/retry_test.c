/* SPDX-License-Identifier: Unlicense */
#include "vibesolaris.h"
#include <stdio.h>
#include <string.h>

/* These APIs are implemented by src/retry.c but are not yet declared in retry.h. */
VSErrorType vs_classify_error(const char *error_msg);
int vs_error_is_retryable(const char *error_msg);
int vs_retry_operation(VSContext *, int (*)(VSContext *, void *), void *, long);
int vs_retry_http_request(VSContext *, int (*)(VSContext *, void *), void *);
int vs_retry_with_defaults(VSContext *, int (*)(VSContext *, void *), void *);

static int tests, passed, calls;
static void check(int condition, const char *message)
{
    tests++;
    if (condition) passed++;
    printf("  %s: %s\n", condition ? "ok" : "FAIL", message);
}
static int succeed(VSContext *ctx, void *data)
{
    (void)ctx; (void)data; calls++; return 0;
}
static int fail(VSContext *ctx, void *data)
{
    (void)ctx; (void)data; calls++; return -1;
}

int main(void)
{
    static VSContext ctx;
    memset(&ctx, 0, sizeof(ctx));
    printf("Retry tests:\n");
    check(vs_classify_error("network timeout") == VS_ERROR_RETRYABLE &&
          vs_error_is_retryable("rate limit 429"),
          "transient timeout and rate-limit errors are retryable");
    check(vs_classify_error("HTTP 401 unauthorized") == VS_ERROR_PERMANENT &&
          !vs_error_is_retryable("malformed request"),
          "authentication and malformed errors are permanent");
    check(vs_classify_error(NULL) == VS_ERROR_PERMANENT &&
          !vs_error_is_retryable("unrecognized failure"),
          "NULL and unknown errors default to permanent");
    calls = 0;
    check(vs_retry_operation(&ctx, succeed, NULL, 0) == 0 && calls == 1,
          "successful operation is executed once");
    calls = 0;
    check(vs_retry_with_defaults(&ctx, NULL, NULL) == -1 &&
          vs_retry_http_request(&ctx, succeed, NULL) == 0,
          "retry wrappers validate callbacks and forward success");
    calls = 0;
    check(vs_retry_operation(&ctx, fail, NULL, 0) == -1 && calls == 1,
          "permanent operation failure is not retried");
    check(vs_retry_operation(NULL, succeed, NULL, 0) == -1,
          "NULL context is rejected");
    printf("\nResult: %d/%d tests passed\n", passed, tests);
    return passed == tests ? 0 : 1;
}
