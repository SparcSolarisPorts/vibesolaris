/* SPDX-License-Identifier: Unlicense */
/* Malformed / truncated / error non-streaming provider bodies.
 *
 * A gateway that drops the connection mid-transfer (or a proxy that returns an
 * HTML error page with status 200) used to leave the text extractors without
 * any recognizable field, so extract_text() fell back to dupstr(body) and the
 * agent presented raw truncated JSON as its answer.  provider.c now
 * shape-checks every non-streaming body before extraction; OpenAI/Gemini
 * error bodies get a proper message instead of a raw-JSON echo as well.
 *
 * The transport is stubbed: streaming always fails (forcing the non-streaming
 * fallback, as after a stream-empty event) and the plain response is whatever
 * each case wants to feed the shape check.
 */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char plain_response[8192]="{\"content\":[{\"type\":\"text\",\"text\":\"plain\"}]}";
static int plain_calls=0,stream_calls=0;
static char last_trace_tag[64],last_trace_msg[512];

static char *dupstr_test(const char *x){char *p=malloc(strlen(x)+1);if(p)strcpy(p,x);return p;}

char *vs_http_post_ctx(VSContext *c,const char *u,const char *h[],int n,const char *b,long *s){
    (void)c;(void)u;(void)h;(void)n;(void)b;
    plain_calls++;*s=200;
    return dupstr_test(plain_response);
}
int vs_http_post_stream_ctx(VSContext *ctx,const char *url,const char *headers[],int nheaders,const char *body,long *status,VSHTTPChunkCallback callback,void *userdata){
    (void)ctx;(void)url;(void)headers;(void)nheaders;(void)body;(void)callback;(void)userdata;
    stream_calls++;*status=200;
    return -1;   /* transport failure: caller falls back to the plain call */
}
const char *vs_command_shell_name(void){return "sh";}
char *vs_mcp_prompt_fragment(const VSContext *c){(void)c;return NULL;}
void vs_refresh_cache_key(VSContext *c){(void)c;}
void vs_trace(VSContext *c,const char *k,const char *d){
    (void)c;
    snprintf(last_trace_tag,sizeof(last_trace_tag),"%s",k?k:"");
    snprintf(last_trace_msg,sizeof(last_trace_msg),"%s",d?d:"");
}
char *vs_cached_read_file(VSContext *c,const char *p){(void)c;(void)p;return NULL;}
char *vs_cached_base64_file(VSContext *c,const char *p,size_t *n){(void)c;(void)p;(void)n;return NULL;}
char *vs_compact_text_limit(const char *s,size_t l,const char *r){(void)l;(void)r;return s?dupstr_test(s):NULL;}
char *vs_json_escape(const char *s){size_t n=strlen(s),i,j=0;char *o=malloc(n*2+3);if(!o)return NULL;for(i=0;i<n;i++){if(s[i]=='"'||s[i]=='\\')o[j++]='\\';o[j++]=s[i];}o[j]=0;return o;}
int vs_cancel_requested(const VSContext *c){(void)c;return 0;}
int vs_persist_settings(VSContext *c){(void)c;return 0;}
int vs_open_url(const char *u){(void)u;return 1;}
const char *vs_protocol_name(VSProtocolKind p){return p==VS_PROTOCOL_ANTHROPIC?"anthropic":"openai";}

static VSContext ctx;
static int fails=0;

static void setup(VSProtocolKind protocol,const char *base,const char *body){
    memset(&ctx,0,sizeof(ctx));
    ctx.provider.kind=VS_PROVIDER_CUSTOM;ctx.provider.protocol=protocol;
    snprintf(ctx.provider.name,sizeof(ctx.provider.name),"custom");
    snprintf(ctx.provider.base_url,sizeof(ctx.provider.base_url),"%s",base);
    snprintf(ctx.provider.model,sizeof(ctx.provider.model),"claude-haiku-5-5");
    snprintf(ctx.provider.api_key,sizeof(ctx.provider.api_key),"sk-test-key");
    plain_calls=stream_calls=0;
    snprintf(plain_response,sizeof(plain_response),"%s",body);
    last_trace_tag[0]=0;last_trace_msg[0]=0;
}

/* vs_chat must return an error message, never the raw body. */
static void expect_rejected(VSProtocolKind protocol,const char *base,const char *body,const char *must_contain,const char *label){
    char *out;
    setup(protocol,base,body);
    out=vs_chat(&ctx,"hi");
    if(!out){fprintf(stderr,"FAIL: %s: vs_chat returned NULL\n",label);fails++;return;}
    if(*body&&strstr(out,body)!=NULL){
        fprintf(stderr,"FAIL: %s: raw malformed body leaked into the answer: %.160s\n",label,out);fails++;
    }
    if(strstr(out,must_contain)==NULL){
        fprintf(stderr,"FAIL: %s: expected the answer to contain [%s], got: %.160s\n",label,must_contain,out);fails++;
    }
    if(strstr(out,"\"id\"")!=NULL){
        fprintf(stderr,"FAIL: %s: raw JSON in the answer: %.160s\n",label,out);fails++;
    }
    free(out);
}

/* Well-shaped bodies must still pass through with content intact. */
static void expect_accepted(VSProtocolKind protocol,const char *base,const char *body,const char *want,const char *label){
    char *out;
    setup(protocol,base,body);
    out=vs_chat(&ctx,"hi");
    if(!out){fprintf(stderr,"FAIL: %s: vs_chat returned NULL\n",label);fails++;return;}
    if(strstr(out,want)==NULL){
        fprintf(stderr,"FAIL: %s\n  expected to contain: [%s]\n  actual:              [%.200s]\n",label,want,out);fails++;
    }
    if(strcmp(last_trace_tag,"malformed-response")==0){
        fprintf(stderr,"FAIL: %s: well-formed body was rejected: %.160s\n",label,last_trace_msg);fails++;
    }
    free(out);
}

int main(void){
    const char *ab="http://127.0.0.1:8199",*ob="http://127.0.0.1:8199/v1";

    /* Truncated mid-transfer (real-world gateway drop). */
    expect_rejected(VS_PROTOCOL_ANTHROPIC,ab,"{\"id\": \"msg_fake\", \"type\": \"messag","malformed or truncated","anthropic truncated body");
    expect_rejected(VS_PROTOCOL_OPENAI,ob,"{\"id\":\"chatcmpl-x\",\"objec","malformed or truncated","openai truncated body");
    /* Cut INSIDE the first text block: still holds "content", so a substring
       shape check passes and the extractor used to serve the half of a
       directive marker that survived — exactly the truncated-[[VS_TOOL loop
       seen against flaky gateways. */
    expect_rejected(VS_PROTOCOL_ANTHROPIC,ab,
        "{\"id\": \"msg_fake\", \"type\": \"message\", \"role\": \"assistant\", \"content\": [{\"type\": \"text\", \"text\": \"Investigating. [[VS_TOOL run task_id=\\\"1\\\" cmd=",
        "malformed or truncated","anthropic body cut inside the text block");
    /* Proxy HTML error page with a 200 status. */
    expect_rejected(VS_PROTOCOL_ANTHROPIC,ab,"<html><body>Bad Gateway</body></html>","malformed or truncated","anthropic HTML error page");
    expect_rejected(VS_PROTOCOL_OPENAI,ob,"<html><body>Service Unavailable</body></html>","malformed or truncated","openai HTML error page");
    /* Empty body. */
    expect_rejected(VS_PROTOCOL_ANTHROPIC,ab,"","malformed or truncated","anthropic empty body");

    /* Error bodies: recognized as provider errors, never echoed as raw JSON. */
    expect_rejected(VS_PROTOCOL_OPENAI,ob,
        "{\"error\":{\"message\":\"overloaded\",\"type\":\"server_error\"}}",
        "API error","openai error body");
    expect_rejected(VS_PROTOCOL_ANTHROPIC,ab,
        "{\"type\":\"error\",\"error\":{\"type\":\"overloaded_error\",\"message\":\"Overloaded\"}}",
        "API error","anthropic error body");
    /* DeepSeek-style anthropic-compat envelope: an "error" object with
       code/type/msg and NO "content" key.  extract_anthropic_text() used to
       miss this shape, so extract_text() fell back to returning the raw JSON
       and the agent presented the gateway's error as its own narration. */
    expect_rejected(VS_PROTOCOL_ANTHROPIC,ab,
        "{\"error\":{\"msg\":\"request params invalid\",\"type\":\"invalid_request_error\",\"code\":\"bad_request\",\"request_id\":\"dc80694ac0034471b5a964d6750abb66\"}}",
        "bad_request","anthropic deepseek-style error envelope");

    /* Controls: well-formed bodies still extract normally. */
    expect_accepted(VS_PROTOCOL_ANTHROPIC,ab,
        "{\"id\":\"msg_fake\",\"type\":\"message\",\"role\":\"assistant\",\"content\":[{\"type\":\"text\",\"text\":\"hello from claude\"}],\"stop_reason\":\"end_turn\"}",
        "hello from claude","anthropic well-formed body");
    expect_accepted(VS_PROTOCOL_OPENAI,ob,
        "{\"id\":\"chatcmpl-x\",\"object\":\"chat.completion\",\"choices\":[{\"message\":{\"role\":\"assistant\",\"content\":\"hello from gpt\"}}]}",
        "hello from gpt","openai well-formed body");

    expect_rejected(VS_PROTOCOL_OPENAI,ob,
        "{\"error\":{\"message\":\"limit reached\",\"code\":\"context_length_exceeded\"}}",
        "exceeds the model context limit","openai structured context rejection");
    if(!ctx.provider_context_overflow||strcmp(last_trace_tag,"context-overflow")||stream_calls!=1||plain_calls!=1){
        fprintf(stderr,"FAIL: OpenAI context rejection must set the flag and stop after the plain response\n");fails++;
    }
    /* A new request on the same context clears the previous classification. */
    snprintf(plain_response,sizeof(plain_response),"%s",
        "{\"choices\":[{\"message\":{\"content\":\"The prompt is too long is an example of an error string.\"}}]}");
    {char *out=vs_chat(&ctx,"hi again");
     if(!out||strcmp(out,"The prompt is too long is an example of an error string.")||ctx.provider_context_overflow){
        fprintf(stderr,"FAIL: model prose must not preserve or trigger context overflow\n");fails++;
     }
     free(out);}
    expect_rejected(VS_PROTOCOL_ANTHROPIC,ab,
        "{\"type\":\"error\",\"error\":{\"type\":\"invalid_request_error\",\"message\":\"Prompt is too long for this model\"}}",
        "exceeds the model context limit","anthropic direct context error message");
    if(!ctx.provider_context_overflow||strcmp(last_trace_tag,"context-overflow")||plain_calls!=1){
        fprintf(stderr,"FAIL: Anthropic direct context error must be classified without retry\n");fails++;
    }
    expect_rejected(VS_PROTOCOL_OPENAI,ob,
        "{\"error\":{\"message\":\"overloaded\",\"metadata\":{\"code\":\"context_length_exceeded\",\"message\":\"prompt is too long\"}}}",
        "API error","openai nested error metadata is not authoritative");
    if(ctx.provider_context_overflow){fprintf(stderr,"FAIL: nested metadata triggered context overflow\n");fails++;}
    expect_rejected(VS_PROTOCOL_OPENAI,ob,
        "{\"metadata\":{\"error\":{\"code\":\"context_length_exceeded\"}}}",
        "API error","nested error envelope is not authoritative");
    if(ctx.provider_context_overflow){fprintf(stderr,"FAIL: nested error envelope triggered context overflow\n");fails++;}
    expect_rejected(VS_PROTOCOL_OPENAI,ob,
        "{\"error\":{\"code\":\"context_length_exceeded\"}",
        "API error","truncated context error envelope");
    if(ctx.provider_context_overflow){fprintf(stderr,"FAIL: truncated error envelope triggered context overflow\n");fails++;}

    if(fails){fprintf(stderr,"%d check(s) failed\n",fails);return 1;}
    printf("provider_malformed_response: all checks passed\n");
    return 0;
}
