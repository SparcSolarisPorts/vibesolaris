/* SPDX-License-Identifier: Unlicense */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* This test deliberately supplies every HTTP response: it never uses a network. */
static const char tavily_json[] =
    "{\"metadata\":{\"results\":[{\"title\":\"DECOY\",\"url\":\"https://decoy.invalid\"}]},"
    "\"results\":[{\"nested\":{\"title\":\"DECOY\"},\"title\":\"Solaris \\u0026 \\u00e9 \\ud83d\\ude80\","
    "\"url\":\"https:\\/\\/example.com/solaris\",\"content\":\"Useful\\n documentation.\","
    "\"score\":0.95,\"extra\":[true,false,null,-2.5e+2]},"
    "{\"title\":\"Second result\",\"url\":\"https://example.com/second\",\"content\":null}]}";
static const char search_html[] =
    "<html><a class=\"result__a\" href=\"//duckduckgo.com/l/?uddg=https%3A%2F%2Fexample.com%2Fsolaris\">"
    "Solaris &amp; SPARC</a><div class=\"result__snippet\">Useful documentation.</div></html>";
static const char page_html[] =
    "<html><style>bad{}</style><script>bad()</script><noscript>bad fallback</noscript>"
    "<body><h1>Manual</h1><p>Solaris page text.</p></body></html>";
static VSContext ctx;
static const char *post_reply, *get_reply;
static long post_status, get_status;
static int post_calls, get_calls, cancelled, cancel_after_post, cancel_after_get;
static int failures, checks, compact_calls;
static size_t post_max, get_max, compact_max;
static long post_timeout;
static char post_url[1024], get_url[4096], post_body[8192], post_headers[2048], trace_text[8192];

#define CHECK(test) do { checks++; if (!(test)) { \
    fprintf(stderr,"web_test:%d: %s\n",__LINE__,#test); failures++; } } while (0)

static char *dup_text(const char *s)
{
    size_t n; char *p;
    if (!s) return NULL;
    n = strlen(s); p = (char *)malloc(n + 1);
    if (!p) { fprintf(stderr,"out of memory\n"); exit(2); }
    memcpy(p,s,n + 1); return p;
}
static void append(char *out, size_t cap, const char *s)
{
    size_t n = strlen(out);
    if (n < cap) snprintf(out + n,cap - n,"%s\n",s ? s : "");
}
void vs_trace(VSContext *c, const char *kind, const char *text)
{
    (void)c; append(trace_text,sizeof(trace_text),kind); append(trace_text,sizeof(trace_text),text);
}
int vs_cancel_requested(const VSContext *c) { (void)c; return cancelled; }
char *vs_compact_text_limit(const char *s, size_t max, const char *reason)
{
    size_t n = strlen(s); char *p;
    (void)reason; compact_calls++; compact_max = max;
    if (n > max) n = max;
    p = (char *)malloc(n + 1); if (!p) exit(2);
    memcpy(p,s,n); p[n] = 0; return p;
}
char *vs_http_post_bounded_ctx(VSContext *c, const char *url, const char *headers[],
                               int nheaders, const char *body, long *status,
                               size_t max_bytes, long timeout)
{
    int i; (void)c; post_calls++; post_max = max_bytes; post_timeout = timeout;
    snprintf(post_url,sizeof(post_url),"%s",url);
    snprintf(post_body,sizeof(post_body),"%s",body);
    post_headers[0] = 0;
    for (i = 0; i < nheaders; i++) append(post_headers,sizeof(post_headers),headers[i]);
    *status = post_status;
    if (cancel_after_post) cancelled = 1;
    return dup_text(post_reply);
}
char *vs_http_get_ctx(VSContext *c, const char *url, long *status, size_t max_bytes)
{
    (void)c; get_calls++; get_max = max_bytes;
    snprintf(get_url,sizeof(get_url),"%s",url); *status = get_status;
    if (cancel_after_get) cancelled = 1;
    return dup_text(get_reply);
}
static void reset(void)
{
    unsetenv("VIBESOLARIS_SEARCH_URL"); unsetenv("TAVILY_API_KEY");
    memset(&ctx,0,sizeof(ctx));
    post_reply = tavily_json; get_reply = search_html; post_status = get_status = 200;
    post_calls = get_calls = cancelled = cancel_after_post = cancel_after_get = 0;
    compact_calls = 0; post_max = get_max = compact_max = 0; post_timeout = 0;
    post_url[0] = get_url[0] = post_body[0] = post_headers[0] = trace_text[0] = 0;
}
static void check_fallback(const char *reply, long status)
{
    char *s; reset(); post_reply = reply; post_status = status;
    s = vs_web_search(&ctx,"solaris sparc",5);
    CHECK(s && strstr(s,"Solaris & SPARC") && strstr(s,"https://example.com/solaris"));
    CHECK(s && strstr(s,"Useful documentation."));
    CHECK(post_calls == 1 && get_calls == 1);
    CHECK(strstr(get_url,"https://html.duckduckgo.com/html/?q=solaris%20sparc") != NULL);
    CHECK(strstr(trace_text,"falling back to DuckDuckGo") != NULL);
    free(s);
}
static void test_primary(void)
{
    char *s; reset();
    s = vs_web_search(&ctx,"solaris sparc",0);
    CHECK(s && strstr(s,"WEB_SEARCH query=\"solaris sparc\""));
    CHECK(s && strstr(s,"Solaris & \xc3\xa9 \xf0\x9f\x9a\x80"));
    CHECK(s && strstr(s,"https://example.com/solaris") && strstr(s,"Useful documentation."));
    CHECK(s && strstr(s,"Second result") && !strstr(s,"DECOY"));
    CHECK(post_calls == 1 && get_calls == 0);
    CHECK(!strcmp(post_url,"https://api.tavily.com/search"));
    CHECK(strstr(post_headers,"Content-Type: application/json"));
    CHECK(strstr(post_headers,"X-Tavily-Access-Mode: keyless") && !strstr(post_headers,"Authorization"));
    CHECK(strstr(post_body,"\"max_results\":5"));
    CHECK(strstr(post_body,"\"search_depth\":\"basic\"") && strstr(post_body,"\"include_answer\":false"));
    CHECK(strstr(post_body,"\"include_raw_content\":false"));
    CHECK(post_max == 4U*1024U*1024U && post_timeout > 0 && post_timeout <= 30);
    free(s);

    reset(); setenv("TAVILY_API_KEY","tvly-test-secret-never-print",1);
    s = vs_web_search(&ctx,"quote \" backslash \\ newline\n",99);
    CHECK(post_calls == 1 && get_calls == 0);
    CHECK(strstr(post_headers,"Authorization: Bearer tvly-test-secret-never-print"));
    CHECK(!strstr(post_headers,"X-Tavily-Access-Mode"));
    CHECK(!strcmp(post_body,"{\"query\":\"quote \\\" backslash \\\\ newline\\u000a\",\"max_results\":12,\"search_depth\":\"basic\",\"include_answer\":false,\"include_raw_content\":false}"));
    CHECK(!strstr(post_body,"tvly-test-secret") && !strstr(trace_text,"tvly-test-secret"));
    CHECK(s && !strstr(s,"tvly-test-secret")); free(s);

    reset(); s = vs_web_search(&ctx,"one",1);
    CHECK(s && strstr(s,"Solaris") && !strstr(s,"Second result")); free(s);
    reset(); s = vs_web_search(&ctx,"negative",-20);
    CHECK(strstr(post_body,"\"max_results\":5")); free(s);
    reset(); setenv("TAVILY_API_KEY","",1); post_reply = "{\"results\":[]}";
    s = vs_web_search(&ctx,"empty",5);
    CHECK(s && strstr(s,"No results were returned."));
    CHECK(get_calls == 0 && strstr(post_headers,"X-Tavily-Access-Mode: keyless")); free(s);
}
static void test_failures(void)
{
    static const char *bad[] = {
        "", "not json", "null", "{}", "{\"results\":null}", "{\"results\":{}}",
        "{\"results\":[{}]}", "{\"results\":[null,true,12,\"text\"]}",
        "{\"results\":[{\"title\":\"   \\n\\t\",\"url\":\"https://example.com\"}]}",
        "{\"results\":[{\"title\":\"Bad\",\"url\":\"javascript:alert(1)\"}]}",
        "{\"results\":[],\"results\":[]}", "{\"results\":[]}trailing",
        "{\"results\":[{\"title\":\"\\ud800\",\"url\":\"https://example.com\"}]}",
        "{\"results\":[{\"title\":\"\\udc00\",\"url\":\"https://example.com\"}]}",
        "{\"results\":[{\"title\":\"\\u0000\",\"url\":\"https://example.com\"}]}",
        "{\"results\":[],\"extra\":[01]}", "{\"results\":[],\"extra\":[1.]}"
    };
    size_t i; char *s;
    for (i = 0; i < sizeof(bad)/sizeof(bad[0]); i++) check_fallback(bad[i],200);
    check_fallback(NULL,0); check_fallback(tavily_json,401);
    check_fallback(tavily_json,429); check_fallback(tavily_json,500);
    check_fallback(tavily_json,302);
    reset(); post_status = 401; post_reply = "tvly-test-secret-never-print";
    setenv("TAVILY_API_KEY","tvly-test-secret-never-print",1);
    s = vs_web_search(&ctx,"safe query",5);
    CHECK(s && !strstr(s,"tvly-test-secret") && !strstr(trace_text,"tvly-test-secret"));
    CHECK(!strstr(post_body,"tvly-test-secret")); free(s);
    for (i = 0; i < 2; i++) {
        reset(); setenv("TAVILY_API_KEY",i ? "bad\nInjected: yes" : "bad\rInjected: yes",1);
        s = vs_web_search(&ctx,"query",5);
        CHECK(s && strstr(s,"ERROR: invalid Tavily credential"));
        CHECK(post_calls == 0 && get_calls == 0 && !strstr(trace_text,"Injected")); free(s);
    }
}
static void test_overrides_and_cancellation(void)
{
    char *s; reset();
    setenv("VIBESOLARIS_SEARCH_URL","https://search.invalid/?literal=%25&query=%s&format=%n",1);
    setenv("TAVILY_API_KEY","invalid\rcredential",1);
    s = vs_web_search(&ctx,"solaris & sparc",5);
    CHECK(s && strstr(s,"Solaris & SPARC")); CHECK(post_calls == 0 && get_calls == 1);
    CHECK(!strcmp(get_url,"https://search.invalid/?literal=%25&query=solaris%20%26%20sparc&format=%n")); free(s);
    reset(); setenv("VIBESOLARIS_SEARCH_URL","https://search.invalid/?q=",1);
    s = vs_web_search(&ctx,"two words",5);
    CHECK(!strcmp(get_url,"https://search.invalid/?q=two%20words") && post_calls == 0); free(s);
    reset(); setenv("VIBESOLARIS_SEARCH_URL","",1); s = vs_web_search(&ctx,"default",5);
    CHECK(post_calls == 1 && get_calls == 0); free(s);
    reset(); cancelled = 1; s = vs_web_search(&ctx,"cancel",5);
    CHECK(s && strstr(s,"cancelled") && post_calls == 0 && get_calls == 0); free(s);
    reset(); cancel_after_post = 1; s = vs_web_search(&ctx,"cancel",5);
    CHECK(s && strstr(s,"cancelled") && post_calls == 1 && get_calls == 0); free(s);
    reset(); cancel_after_post = 1; post_reply = NULL; s = vs_web_search(&ctx,"cancel",5);
    CHECK(s && strstr(s,"cancelled") && get_calls == 0); free(s);
    reset(); cancel_after_get = 1; post_reply = NULL; s = vs_web_search(&ctx,"cancel",5);
    CHECK(s && strstr(s,"cancelled") && post_calls == 1 && get_calls == 1); free(s);
    reset(); setenv("VIBESOLARIS_SEARCH_URL","https://search.invalid/?q=%s",1);
    cancelled = 1; s = vs_web_search(&ctx,"cancel",5);
    CHECK(s && strstr(s,"cancelled") && post_calls == 0 && get_calls == 0); free(s);
    reset(); setenv("VIBESOLARIS_SEARCH_URL","https://search.invalid/?q=%s",1);
    cancel_after_get = 1; s = vs_web_search(&ctx,"cancel",5);
    CHECK(s && strstr(s,"cancelled") && post_calls == 0 && get_calls == 1); free(s);
    reset(); s = vs_web_search(&ctx,"",5);
    CHECK(s && strstr(s,"requires a query") && post_calls == 0 && get_calls == 0); free(s);
    s = vs_web_search(&ctx,NULL,5);
    CHECK(s && strstr(s,"requires a query") && post_calls == 0 && get_calls == 0); free(s);
    reset(); post_reply = NULL; get_reply = NULL; s = vs_web_search(&ctx,"failed",5);
    CHECK(s && strstr(s,"request failed")); free(s);
    reset(); post_reply = NULL; get_status = 503; s = vs_web_search(&ctx,"failed",5);
    CHECK(s && strstr(s,"HTTP status 503")); free(s);
}
static void test_truncated_json(void)
{
    size_t i, n = strlen(tavily_json); char *prefix, *s;
    /* Separate exact-sized allocations let ASan detect reads beyond each NUL. */
    for (i = 0; i < n; i++) {
        prefix = (char *)malloc(i + 1); if (!prefix) exit(2);
        memcpy(prefix,tavily_json,i); prefix[i] = 0;
        reset(); post_reply = prefix; s = vs_web_search(&ctx,"truncated",5);
        CHECK(s && strstr(s,"Solaris & SPARC") && post_calls == 1 && get_calls == 1);
        free(s); free(prefix);
    }
}
static void test_fetch(void)
{
    char *s, *large; size_t n = 600000;
    reset(); get_reply = page_html; s = vs_web_fetch(&ctx,"https://example.com/solaris",65536);
    CHECK(s && !strcmp(s,"Manual Solaris page text."));
    CHECK(s && !strstr(s,"bad") && post_calls == 0 && get_calls == 1);
    CHECK(get_max == 2U*1024U*1024U); free(s);
    reset(); s = vs_web_fetch(&ctx,"file:///etc/passwd",65536);
    CHECK(s && strstr(s,"absolute http(s) URL") && get_calls == 0); free(s);
    s = vs_web_fetch(&ctx,NULL,65536);
    CHECK(s && strstr(s,"absolute http(s) URL") && get_calls == 0); free(s);
    reset(); get_reply = NULL; s = vs_web_fetch(&ctx,"http://example.com",65536);
    CHECK(s && strstr(s,"request failed")); free(s);
    reset(); get_status = 404; s = vs_web_fetch(&ctx,"https://example.com",65536);
    CHECK(s && strstr(s,"HTTP status 404")); free(s);
    large = (char *)malloc(n + 1); if (!large) exit(2); memset(large,'a',n); large[n] = 0;
    reset(); get_reply = large; s = vs_web_fetch(&ctx,"https://example.com",1);
    CHECK(s && strlen(s) == 4096 && compact_calls == 1 && compact_max == 4096); free(s);
    reset(); get_reply = large; s = vs_web_fetch(&ctx,"https://example.com",n);
    CHECK(s && strlen(s) == 512U*1024U && compact_max == 512U*1024U); free(s); free(large);
}
int main(void)
{
    test_primary(); test_failures(); test_overrides_and_cancellation();
    test_truncated_json(); test_fetch(); reset();
    if (failures) { fprintf(stderr,"web tests: %d/%d checks failed\n",failures,checks); return 1; }
    printf("web tests: %d checks passed (mocked HTTP only)\n",checks); return 0;
}
