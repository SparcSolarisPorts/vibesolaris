/* SPDX-License-Identifier: Unlicense */
/* Provider transport/API failures must not read as model narration.
 *
 * Regression for a live-session failure on a strict Anthropic-compatible
 * gateway (DeepSeek): after the context got poisoned, EVERY provider
 * request failed with HTTP 400 and the gateway's raw error JSON was
 * misclassified as the model's narration:
 *
 *   [narration] {"error":{"msg":"请求参数有误...","code":"bad_request"...}}
 *
 * The turn then burned the no-marker recovery budget three rounds per turn,
 * appended the raw error JSON to the persisted conversation history (so
 * every later turn re-sent it), and stopped with the misleading
 * "The agent stopped after 3 consecutive responses that contained no
 * [[VS_TOOL]]..." message.  Every new user nudge ("ok", "continue") repeated
 * the same doomed loop.
 *
 * Expected behaviour now:
 *
 * 1. A provider-failure answer is traced as [provider-error] and retried
 *    with backoff (delay overridable via VIBESOLARIS_PROVIDER_RETRY_DELAY_MS
 *    for tests).  Gateways such as DeepSeek answer 400 transiently - live
 *    transcripts show an identical request succeeding one turn later - so
 *    the turn only stops after VS_MAX_PROVIDER_FAILURE_RETRIES consecutive
 *    failures, with an actionable report that does not cry corruption.
 *    It never enters the no-marker recovery path and the error text never
 *    reaches the working history.
 *
 * 2. A single transient failure followed by a normal response proceeds
 *    normally (the retry consumed exactly one extra model round).
 */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int chats=0,fails=0,runs=0;
static char overflow_prompt[8192];
static size_t overflow_bytes;
static int overflow_cursor;
static char root[512];

#define CHECK(c,m) do{ if(!(c)){fprintf(stderr,"FAIL: %s\n",m);fails++;} else printf("ok: %s\n",m);}while(0)

static char *d(const char*s){size_t n=strlen(s);char*p=(char*)malloc(n+1);if(p)memcpy(p,s,n+1);return p;}

char *vs_chat(VSContext*c,const char*prompt){
    char b[1024];(void)c;(void)prompt;chats++;
    if(chats==1)return d("Anthropic API error (bad_request): \xe8\xaf\xb7\xe6\xb1\x82\xe5\x8f\x82\xe6\x95\xb0\xe6\x9c\x89\xe8\xaf\xaf gateway rejected the request body");
    if(chats==2)return d("Anthropic API error (bad_request): \xe8\xaf\xb7\xe6\xb1\x82\xe5\x8f\x82\xe6\x95\xb0\xe6\x9c\x89\xe8\xaf\xaf still rejected after retry 1");
    if(chats==3)return d("Anthropic API error (bad_request): \xe8\xaf\xb7\xe6\xb1\x82\xe5\x8f\x82\xe6\x95\xb0\xe6\x9c\x89\xe8\xaf\xaf still rejected after retry 2");
    /* Turn 2: one transient transport failure, then a normal directive. */
    if(chats==4)return d("HTTP request failed");
    if(chats==5)return d("[[VS_FINAL]]recovered after the transient failure");
    if(chats==6){
        c->provider_stream_interrupted=1;
        return d("[[VS_TOOL run task_id=\"1\" cmd=\"printf interrupted\"]" "]");
    }
    if(chats>=7&&chats<=9){
        snprintf(b,sizeof(b),"[[VS_TOOL run task_id=\"1\" cmd=\"printf evidence-%d\"]" "]",chats-6);
        return d(b);
    }
    if(chats>=10&&chats<=12){
        const int count=c->agent_history_count;
        CHECK(count==7-2*(chats-10),"overflow keeps complete pairs (7, 5, 3 messages)");
        CHECK(count>=3&&strstr(c->agent_history[0].content,"retain the original task")&&
              strstr(c->agent_history[count-2].content,"evidence-3")&&
              strstr(c->agent_history[count-1].content,"evidence-3"),"overflow retains the root, latest action and latest evidence");
        if(chats==10){
            CHECK(strlen(prompt)<sizeof(overflow_prompt),"scripted prompt fits the comparison buffer");
            snprintf(overflow_prompt,sizeof(overflow_prompt),"%s",prompt);
            overflow_cursor=c->attachment_send_from;
            CHECK(overflow_cursor==1,"successful rounds advance the attachment cursor");
        }else{
            CHECK(c->agent_history_bytes<overflow_bytes,"context retry strictly reduces history bytes");
            CHECK(!strcmp(prompt,overflow_prompt)&&c->attachment_send_from==overflow_cursor,"context retry preserves prompt and attachment cursor");
        }
        overflow_bytes=c->agent_history_bytes;
        c->provider_context_overflow=1;
        return d("The provider rejected the request because it exceeds the model context limit.");
    }
    return d("[[VS_FINAL]]unexpected chat");}

/* ---- stubs (same set as agent_auto_plan_rearm_test.c) ---- */
void vs_trace(VSContext*c,const char*k,const char*x){(void)c;(void)k;(void)x;}
void vs_trace_clear(VSContext*c){(void)c;}
void vs_trace_lock(void){}
void vs_trace_unlock(void){}
int vs_mcp_refresh_all(VSContext*c,int f){(void)c;(void)f;return 0;}
char *vs_mcp_call(VSContext*c,const char*s,const char*t,const char*a){(void)c;(void)s;(void)t;(void)a;return d("mcp");}
char *vs_mcp_list_resources(VSContext *ctx,const char *s){(void)ctx;(void)s;return d("{\"resources\":[]}");}
char *vs_mcp_read_resource(VSContext *ctx,const char *s,const char *u){(void)ctx;(void)s;(void)u;return d("resource");}
char *vs_compact_text_limit(const char*s,size_t z,const char*r){size_t n;if(!s)return d("");(void)r;n=strlen(s);if(n<=z)return d(s);{char*p=(char*)malloc(z+1);memcpy(p,s,z);p[z]=0;return p;}}
void vs_history_add(VSContext*c,const char*r,const char*x){(void)c;(void)r;(void)x;}
char *vs_cached_read_file(VSContext*c,const char*p){(void)c;(void)p;return NULL;}
int vs_attach(VSContext*c,const char*p){(void)c;(void)p;return 0;}
int vs_is_image_path(const char*p){(void)p;return 1;}
void vs_cache_invalidate(VSContext*c,const char*p){(void)c;(void)p;}
int vs_write_file(const char*p,const char*t){(void)p;(void)t;return 0;}
const char *vs_command_shell_name(void){return "/bin/sh";}
char *vs_run_command_ctx(VSContext*c,const char*cmd,int*st){(void)c;runs++;*st=0;return d(cmd);}
char *vs_run_command(const char*cmd,int*st){return vs_run_command_ctx(NULL,cmd,st);}
int vs_cancel_requested(const VSContext*c){(void)c;return 0;}
static char *stub_text(const char *s){return d(s);}
char *vs_web_search(VSContext*c,const char*q,int n){(void)c;(void)q;(void)n;return stub_text("web");}
char *vs_web_fetch(VSContext*c,const char*u,size_t n){(void)c;(void)u;(void)n;return stub_text("page");}
int vs_graph_build(VSContext*c,const char*r,VSGraphMode m,VSGraph*g){(void)c;(void)r;if(g){memset(g,0,sizeof(*g));g->mode=m;}return 0;}
char *vs_graph_summary(const VSGraph*g,int n){(void)g;(void)n;return stub_text("graph");}
void vs_history_clear(VSContext *c){(void)c;}
void vs_cache_clear(VSContext *c){(void)c;}
char *vs_shell_quote(const char *s){const char *p;size_t n=2;char *o,*w;if(!s)s="";for(p=s;*p;p++)n+=(*p=='\'')?4:1;o=(char*)malloc(n+1);if(!o)return NULL;w=o;*w++='\'';for(p=s;*p;p++){if(*p=='\''){memcpy(w,"'\\''",4);w+=4;}else *w++=*p;}*w++='\'';*w=0;return o;}

int main(void){
    VSContext c;char*out;
    setenv("VIBESOLARIS_AGENT_COMPACT_ROUNDS","0",1); /* deterministic scripted sequence */
    setenv("VIBESOLARIS_PROVIDER_RETRY_DELAY_MS","0",1); /* no real backoff sleep in tests */
    snprintf(root,sizeof(root),"/tmp/vibesolaris-proverr-%ld",(long)getpid());
    if(mkdir(root,0700)!=0)return 2;
    if(chdir(root)!=0)return 2;

    memset(&c,0,sizeof(c));
    vs_workflow_init(&c.workflow);
    c.workflow.mode=VS_MODE_AUTO;

    /* Turn 1: the provider rejects the request repeatedly.  Before the fix
       the turn ran the no-marker recovery (3+ model rounds), quoted the raw
       error JSON back, and ended with the misleading no-marker message;
       the error text also landed in the persisted history. */
    out=vs_agent_turn(&c,"continue the binary format debugging");
    CHECK(chats==3,"persistent provider failure costs exactly the retry budget (3 model rounds)");
    CHECK(out&&strstr(out,"rejected"),"turn report says the provider rejected the request");
    CHECK(out&&(strstr(out,"/compact")||strstr(out,"/rewind")||strstr(out,"/new")),"turn report names concrete recovery commands");
    CHECK(out&&strstr(out,"re-issue"),"turn report advises a plain re-issue first (rejections are often transient)");
    CHECK(out&&!strstr(out,"no [[VS_TOOL]]"),"turn does not end with the misleading no-marker-limit message");
    CHECK(out&&strstr(out,"bad_request"),"turn report carries the provider's error code for diagnosis");
    CHECK(out&&!strstr(out,"\"error\""),"raw gateway error JSON never reaches the user-facing transcript");
    free(out);

    /* Turn 2: a single transient transport failure must retry silently and
       then proceed normally with the next scripted response. */
    out=vs_agent_turn(&c,"ok");
    CHECK(chats==5,"transient failure retried once, then the turn proceeds");
    CHECK(out&&strstr(out,"recovered after the transient failure"),"turn 2 completes via the post-retry response");
    free(out);

    /* A partially delivered directive is never executed or retried. */
    {
        VSTaskRecord task={0};
        task.id=1;
        strcpy(task.title,"Provider failure recovery");
        CHECK(vs_workflow_set_plan(&c.workflow,"Provider recovery test",&task,1)==0&&
              vs_workflow_accept(&c.workflow)==0,"test plan is accepted");
    }
    c.attachment_count=1;
    strcpy(c.attachments[0].path,"fixture.png");
    out=vs_agent_turn(&c,"run the authorized check");
    CHECK(chats==6&&runs==0&&c.provider_stream_interrupted,"interrupted output never dispatches or retries");
    CHECK(c.attachment_send_from==0,"interrupted output never advances the attachment cursor");
    free(out);

    /* The provider keeps rejecting the continuation: shrink only on the
       typed retry path and stop after two complete-pair reductions. */
    out=vs_agent_turn(&c,"retain the original task while running checks");
    CHECK(chats==12&&runs==3,"overflow performs exactly two retries and never replays commands");
    CHECK(out&&strstr(out,"model context limit"),"exhausted overflow retains its specific diagnostic");
    free(out);

    /* ---- vs_provider_error_class: backoff tier classification ----
     * English + Chinese gateway messages must land in the right tier so the
     * retry backoff waits seconds instead of milliseconds on congestion,
     * and balance/quota rejections get their own (longest) tier. */
    CHECK(vs_provider_error_class(NULL)==VS_PROVIDER_ERR_GENERIC,"NULL classifies as generic");
    CHECK(vs_provider_error_class("HTTP request failed")==VS_PROVIDER_ERR_GENERIC,"plain transport failure is generic");
    CHECK(vs_provider_error_class("OpenAI-compatible API error: 当前模型访问量较大，请稍后重试")==VS_PROVIDER_ERR_OVERLOAD,"Chinese upstream-busy message is overload");
    CHECK(vs_provider_error_class("OpenAI-compatible API error: rate limit exceeded")==VS_PROVIDER_ERR_OVERLOAD,"rate limit is overload");
    CHECK(vs_provider_error_class("OpenAI-compatible API error: Rate Limit Exceeded")==VS_PROVIDER_ERR_OVERLOAD,"rate limit matches case-insensitively");
    CHECK(vs_provider_error_class("Anthropic API error: upstream overloaded, retry later")==VS_PROVIDER_ERR_OVERLOAD,"upstream/overload wording is overload");
    CHECK(vs_provider_error_class("OpenAI-compatible API error: 账户余额不足，请充值后重试")==VS_PROVIDER_ERR_BALANCE,"Chinese insufficient-balance message is balance");
    CHECK(vs_provider_error_class("OpenAI-compatible API error: insufficient balance")==VS_PROVIDER_ERR_BALANCE,"insufficient balance is balance");
    CHECK(vs_provider_error_class("OpenAI-compatible API error: Not Enough Balance on the account")==VS_PROVIDER_ERR_BALANCE,"not enough balance matches case-insensitively");
    CHECK(vs_provider_error_class("Anthropic API error: quota exceeded for this billing period")==VS_PROVIDER_ERR_BALANCE,"quota exceeded is balance");
    /* Balance wins over overload keywords when both appear. */
    CHECK(vs_provider_error_class("error: insufficient balance, upstream busy")==VS_PROVIDER_ERR_BALANCE,"balance outranks overload keywords");

    if(fails){printf("Result: %d test(s) failed\n",fails);return 1;}
    printf("Result: all tests passed\n");
    return 0;
}
