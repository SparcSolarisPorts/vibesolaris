/* SPDX-License-Identifier: Unlicense */
/* Build with src/http.c and libcurl; run via http_bounded_fixture.py. */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <curl/curl.h>

static VSContext context;
static int failures, checks, cancelled, limit_traces, retry_traces;
static double cancel_at;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"http_bounded_test:%d: %s\n",__LINE__,#x); failures++; } } while (0)
static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1000000000.0;
}
int vs_cancel_requested(const VSContext *ctx)
{
    (void)ctx;
    return cancelled || (cancel_at > 0 && now() >= cancel_at);
}
void vs_trace(VSContext *ctx, const char *kind, const char *text)
{
    (void)ctx; (void)text;
    if (!strcmp(kind,"limit")) limit_traces++;
    if (!strcmp(kind,"http-retry")) retry_traces++;
}
void vs_proxy_redacted(const VSContext *ctx, char *out, size_t cap)
{
    (void)ctx;
    if (cap) out[0] = 0;
}
static char *post(const char *base, const char *path, size_t max, long timeout, long *status)
{
    char url[1024];
    const char *headers[] = {"Content-Type: application/json", "Authorization: Bearer fixture-secret"};
    snprintf(url,sizeof(url),"%s%s",base,path);
    return vs_http_post_bounded_ctx(&context,url,headers,2,
        "{\"api_key\":\"fixture-body-secret\"}",status,max,timeout);
}
int main(int argc, char **argv)
{
    char *result;
    long status;
    double start, elapsed;
    if (argc != 2) { fprintf(stderr,"usage: %s LOCAL_FIXTURE_URL\n",argv[0]); return 2; }
    if (curl_global_init(CURL_GLOBAL_DEFAULT)) return 2;

    result = post(argv[1],"/exact",4096,2,&status);
    CHECK(result != NULL); CHECK(status == 200);
    if (result) CHECK(strlen(result) == 4096);
    free(result);

    result = post(argv[1],"/over",4096,2,&status);
    CHECK(result == NULL); CHECK(status == 200); free(result);
    CHECK(limit_traces == 1);

    /* A long, paced body must be stopped during receipt, not truncated after download. */
    start = now();
    result = post(argv[1],"/stream",4096,5,&status);
    elapsed = now() - start;
    CHECK(result == NULL); CHECK(status == 200); CHECK(elapsed < 2.0);
    CHECK(limit_traces == 2); free(result);

    /* The fixture waits before sending any headers: total timeout must still apply. */
    start = now();
    result = post(argv[1],"/timeout",4096,1,&status);
    elapsed = now() - start;
    CHECK(result == NULL); CHECK(status == 0);
    CHECK(elapsed >= 0.7 && elapsed < 2.5); free(result);

    result = post(argv[1],"/status",4096,2,&status);
    CHECK(result != NULL); CHECK(status == 503);
    if (result) CHECK(!strcmp(result,"unavailable"));
    free(result);

    /* Neither same-origin nor cross-origin 307 may forward the POST or credentials. */
    result = post(argv[1],"/redirect",4096,2,&status);
    CHECK(result != NULL); CHECK(status == 307); free(result);
    result = post(argv[1],"/redirect-same",4096,2,&status);
    CHECK(result != NULL); CHECK(status == 307); free(result);

    /* No status or body is received: bounded requests still have only one attempt. */
    start = now();
    result = post(argv[1],"/drop",4096,2,&status);
    CHECK(result == NULL); CHECK(status == 0); CHECK(now() - start < 1.0);
    free(result);

    cancelled = 1;
    result = post(argv[1],"/never",4096,2,&status);
    CHECK(result == NULL); CHECK(status == 0); free(result);
    cancelled = 0;

    cancel_at = now() + 0.2;
    start = now();
    result = post(argv[1],"/cancel-stream",1024 * 1024,5,&status);
    elapsed = now() - start;
    CHECK(result == NULL); CHECK(status == 200); CHECK(elapsed < 2.0);
    free(result); cancel_at = 0;
    CHECK(retry_traces == 0);

    curl_global_cleanup();
    printf("http_bounded_test: %d checks, %d failures\n",checks,failures);
    return failures ? 1 : 0;
}
