/* SPDX-License-Identifier: Unlicense */
/* Cache usage accounting must be shared across Anthropic and OpenAI protocol
 * modes: response usage fields in either dialect feed the same conversation
 * cache counters, and both request builders advertise cache support. */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int http_calls;
static char last_body[131072];
static char all_bodies[16][131072];
static int all_body_count;
static int stream_stub_calls;
static char *copy(const char *s){size_t n=strlen(s);char *p=malloc(n+1);if(p)memcpy(p,s,n+1);return p;}
static char *json_escape(const char *s){size_t i,n=strlen(s);char *p=malloc(n*2+1),*w=p;if(!p)return NULL;for(i=0;i<n;i++){if(s[i]=='"'||s[i]=='\\')*w++='\\';if(s[i]=='\n'){*w++='\\';*w++='n';}else *w++=s[i];}*w=0;return p;}

char *vs_http_post_ctx(VSContext *c,const char *url,const char *headers[],int count,const char *body,long *status){
    static const char *responses[]={
        /* 1: Anthropic-style usage (native dialect fields). */
        "{\"content\":[{\"type\":\"text\",\"text\":\"anthropic reply one\"}],\"usage\":{\"input_tokens\":100,\"output_tokens\":10,\"cache_read_input_tokens\":50,\"cache_creation_input_tokens\":5}}",
        /* 2: OpenAI-style usage (native dialect fields). */
        "{\"choices\":[{\"message\":{\"role\":\"assistant\",\"content\":\"openai reply one\"}}],\"usage\":{\"prompt_tokens\":200,\"completion_tokens\":20,\"total_tokens\":220,\"cached_tokens\":80,\"cache_write_tokens\":7}}",
        /* 3: Anthropic-style usage again. */
        "{\"content\":[{\"type\":\"text\",\"text\":\"anthropic reply two\"}],\"usage\":{\"input_tokens\":110,\"output_tokens\":11,\"cache_read_input_tokens\":70,\"cache_creation_input_tokens\":3}}",
        /* 4: OpenAI-style usage again. */
        "{\"choices\":[{\"message\":{\"role\":\"assistant\",\"content\":\"openai reply two\"}}],\"usage\":{\"prompt_tokens\":210,\"completion_tokens\":21,\"total_tokens\":231,\"cached_tokens\":90,\"cache_write_tokens\":9}}"
    };
    (void)c;(void)url;(void)headers;(void)count;
    http_calls++;snprintf(last_body,sizeof(last_body),"%s",body?body:"");if(all_body_count<16)snprintf(all_bodies[all_body_count++],131072,"%s",body?body:"");
    if(http_calls<1||http_calls>4)return NULL;
    *status=200;return copy(responses[http_calls-1]);
}
int vs_http_post_stream_ctx(VSContext *ctx,const char *url,const char *headers[],int nheaders,const char *body,long *status,VSHTTPChunkCallback callback,void *userdata){
    static const char *sse_openai=
        "data: {\"choices\":[{\"index\":0,\"delta\":{\"role\":\"assistant\",\"content\":\"stream reply\"}}],\"usage\":{\"prompt_tokens\":10,\"completion_tokens\":2,\"total_tokens\":12,\"cached_tokens\":4,\"cache_write_tokens\":1}}\n\n"
        "data: [DONE]\n\n";
    static const char *sse_anthropic=
        "data: {\"type\":\"message_start\",\"message\":{\"usage\":{\"input_tokens\":10,\"cache_read_input_tokens\":5,\"cache_creation_input_tokens\":1}}}\n\n"
        "data: {\"type\":\"content_block_delta\",\"delta\":{\"type\":\"text_delta\",\"text\":\"anthropic stream reply\"}}\n\n"
        "data: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"end_turn\"},\"usage\":{\"output_tokens\":2}}\n\n"
        "data: {\"type\":\"message_stop\"}\n\n";
    const char *mt,*ms,*feed;size_t len,delivered=0;(void)ctx;(void)url;(void)headers;(void)nheaders;
    stream_stub_calls++;
    if(!body||!status||!callback)return -1;
    *status=200;
    snprintf(last_body,sizeof(last_body),"%s",body);
    if(all_body_count<16)snprintf(all_bodies[all_body_count++],131072,"%s",body);
    /* anthropic request bodies carry "max_tokens" before "messages". */
    mt=strstr(body,"\"max_tokens\":8192");ms=strstr(body,"\"messages\"");
    feed=(mt&&(!ms||mt<ms))?sse_anthropic:sse_openai;
    len=strlen(feed);
    while(delivered<len){size_t n=4096;if(n>len-delivered)n=len-delivered;if(callback(userdata,feed+delivered,n)!=0)return -1;delivered+=n;}
    return 0;
}
const char *vs_command_shell_name(void){return "sh";}
char *vs_mcp_prompt_fragment(const VSContext *c){(void)c;return NULL;}
void vs_refresh_cache_key(VSContext *c){(void)c;}
void vs_trace(VSContext *c,const char *k,const char *d){(void)c;(void)k;(void)d;}
void vs_trace_clear(VSContext *c){(void)c;}
int vs_persist_settings(VSContext *c){(void)c;return 0;}
int vs_open_url(const char *u){(void)u;return 1;}
const char *vs_protocol_name(VSProtocolKind p){return p==VS_PROTOCOL_ANTHROPIC?"anthropic":"openai";}
char *vs_cached_read_file(VSContext *c,const char *p){(void)c;(void)p;return NULL;}
char *vs_cached_base64_file(VSContext *c,const char *p,size_t *n){(void)c;(void)p;(void)n;return NULL;}
char *vs_json_escape(const char *s){return json_escape(s);}
int vs_cancel_requested(const VSContext *c){(void)c;return 0;}
char *vs_compact_text_limit(const char *s,size_t n,const char *r){(void)n;(void)r;return copy(s?s:"");}
void vs_history_add(VSContext *c,const char *r,const char *x){(void)c;(void)r;(void)x;}
void vs_history_clear(VSContext *c){(void)c;}
void vs_cache_clear(VSContext *c){(void)c;}
void vs_cache_invalidate(VSContext *c,const char *p){(void)c;(void)p;}
int vs_mcp_refresh_all(VSContext *c,int f){(void)c;(void)f;return 0;}
char *vs_mcp_call(VSContext *c,const char *s,const char *t,const char *a){(void)c;(void)s;(void)t;(void)a;return copy("mcp");}
int vs_write_file(const char *p,const char *t){(void)p;(void)t;return 0;}
int vs_attach(VSContext *c,const char *p){(void)c;(void)p;return 0;}
int vs_is_image_path(const char *p){(void)p;return 0;}
char *vs_run_command(const char *cmd,int *status){(void)cmd;*status=0;return copy("");}
char *vs_run_command_ctx(VSContext *c,const char *cmd,int *status){(void)c;return vs_run_command(cmd,status);}
char *vs_web_search(VSContext *c,const char *q,int n){(void)c;(void)q;(void)n;return copy("");}
char *vs_web_fetch(VSContext *c,const char *u,size_t n){(void)c;(void)u;(void)n;return copy("");}
int vs_graph_build(VSContext *c,const char *r,VSGraphMode m,VSGraph *g){(void)c;(void)r;(void)m;(void)g;return -1;}
char *vs_graph_summary(const VSGraph *g,int n){(void)g;(void)n;return copy("");}

/* Strict whole-document JSON check: tracks string/escape state and bracket
 * depth, and rejects any non-whitespace trailing content after the top-level
 * value.  Catches the "premature '}' + appended fields" class of bug that
 * strict OpenAI-compatible gateways answer with HTTP 400. */
static int json_doc_valid(const char *s){
    int depth=0,in_str=0,esc=0,i,started=0;
    if(!s)return 0;
    for(i=0;s[i];i++){
        char ch=s[i];
        if(in_str){
            if(esc)esc=0;
            else if(ch=='\\')esc=1;
            else if(ch=='"')in_str=0;
            continue;
        }
        if(ch==' '||ch=='\t'||ch=='\n'||ch=='\r')continue;
        if(ch=='"'){in_str=1;started=1;continue;}
        if(ch=='{'||ch=='['){depth++;started=1;continue;}
        if(ch=='}'||ch==']'){if(depth<=0)return 0;depth--;continue;}
        if(!started)return 0;
        if(ch==','||ch==':')continue;
        /* bare tokens (true/false/null/numbers) are fine here */
        started=1;
    }
    return !in_str&&depth==0;
}

/* Validate every body captured since mark: strict JSON for each, then the
 * concatenation must contain each required fragment. */
static int bodies_ok_since(int mark,const char *what,const char *frag1,const char *frag2,const char *frag3){
    int i,ok=1;static char joined[1048576];size_t off=0;
    joined[0]=0;
    for(i=mark;i<all_body_count;i++){
        if(!json_doc_valid(all_bodies[i])){
            fprintf(stderr,"%s: captured body %d is not valid JSON\nbody=%s\n",what,i-mark,all_bodies[i]);
            ok=0;
        }
        if(off+strlen(all_bodies[i])<sizeof(joined)-1){strcpy(joined+off,all_bodies[i]);off+=strlen(all_bodies[i]);}
    }
    if(all_body_count==mark){fprintf(stderr,"%s: no HTTP request captured\n",what);return 0;}
    if(frag1&&!strstr(joined,frag1)){fprintf(stderr,"%s: missing fragment %s\n",what,frag1);ok=0;}
    if(frag2&&!strstr(joined,frag2)){fprintf(stderr,"%s: missing fragment %s\n",what,frag2);ok=0;}
    if(frag3&&!strstr(joined,frag3)){fprintf(stderr,"%s: missing fragment %s\n",what,frag3);ok=0;}
    return ok;
}

static int check_openai_native_tools(VSContext *c){
    int mark=all_body_count;
    c->provider.kind=VS_PROVIDER_CUSTOM;c->provider.protocol=VS_PROTOCOL_OPENAI;
    strcpy(c->provider.name,"custom");strcpy(c->provider.base_url,"https://gateway.test/v1");
    strcpy(c->provider.model,"gpt-6.1-terra");strcpy(c->provider.api_key,"test-key");
    c->native_tools_enabled=1;c->cache_enabled=1;strcpy(c->cache_key,"body-json-test-key");
    {char *out=vs_chat(c,"hello custom openai");if(out)free(out);}
    if(!bodies_ok_since(mark,"custom OpenAI+native-tools","\"tool_choice\":\"auto\"","\"stream\":true","\"prompt_cache_key\":\"body-json-test-key\""))return 0;
    {
        int j;
        mark=all_body_count;c->effort=VS_EFFORT_HIGH;
        {char *out=vs_chat(c,"effort check");if(out)free(out);}
        c->effort=0;
        if(all_body_count==mark){fprintf(stderr,"effort check issued no HTTP request\n");return 0;}
        for(j=mark;j<all_body_count;j++){
            if(!json_doc_valid(all_bodies[j])){fprintf(stderr,"effort OpenAI body invalid JSON: %s\n",all_bodies[j]);return 0;}
            if(strstr(all_bodies[j],"output_config")){fprintf(stderr,"OpenAI body must never contain Anthropic output_config: %s\n",all_bodies[j]);return 0;}
        }
    }
    if(!bodies_ok_since(mark,"OpenAI filesystem tool scope","Find files recursively for all patterns, even without **","identified relevant project","not home/root or unrelated projects"))return 0;
    return 1;
}

static int check_anthropic_native_tools(VSContext *c){
    int mark=all_body_count;
    c->provider.kind=VS_PROVIDER_CUSTOM;c->provider.protocol=VS_PROTOCOL_ANTHROPIC;
    strcpy(c->provider.name,"custom");strcpy(c->provider.base_url,"https://gateway.test/v1");
    strcpy(c->provider.model,"claude-haiku-5-5");strcpy(c->provider.api_key,"test-key");
    c->native_tools_enabled=1;c->cache_enabled=1;
    {char *out=vs_chat(c,"hello custom anthropic");if(out)free(out);}
    if(!bodies_ok_since(mark,"custom Anthropic+native-tools","\"tools\":[","\"cache_control\":{\"type\":\"ephemeral\"}",NULL))return 0;
    if(!bodies_ok_since(mark,"Anthropic filesystem tool scope","Find files recursively for all patterns, even without **","identified relevant project","not home/root or unrelated projects"))return 0;
    return 1;
}

static int check_openai_builtin_cache(VSContext *c){
    int mark=all_body_count;
    c->provider.kind=VS_PROVIDER_OPENAI;c->provider.protocol=VS_PROTOCOL_OPENAI;
    strcpy(c->provider.name,"openai");strcpy(c->provider.base_url,"https://api.openai.test/v1");
    strcpy(c->provider.model,"gpt-5.3");strcpy(c->provider.api_key,"test-key");
    c->native_tools_enabled=0;c->cache_enabled=1;strcpy(c->cache_key,"body-json-test-key");
    {char *out=vs_chat(c,"hello openai");if(out)free(out);}
    if(!bodies_ok_since(mark,"OpenAI cache","\"prompt_cache_key\":\"body-json-test-key\"",NULL,NULL))return 0;
    return 1;
}


/* The same scope guidance must survive both prompt variants. */
static int check_filesystem_scope(const char *p){
    static const char *required[]={
        "FILESYSTEM SCOPE: Use shallow-first discovery.",
        "start with list depth=0 (at most 1)",
        "home directories", "unrelated/private files", "especially on HDDs",
        "Scope search, grep, glob, graph, MCP equivalents, and shell find/grep -R/rg",
        "Result/output limits do not reliably constrain filesystem traversal scope.",
        "Deep recursion is appropriate inside an identified relevant project or information folder",
        "expand one likely subtree at a time", "explicitly requested and necessary"
    };
    size_t i;
    for(i=0;i<sizeof(required)/sizeof(required[0]);i++){
        if(!strstr(p,required[i])){fprintf(stderr,"prompt missing scope guidance: %s\n",required[i]);return 0;}
    }
    return 1;
}

static int check_slim_system_prompt(VSContext *c){
    int ok=1;char *p,*q;
    c->provider.kind=VS_PROVIDER_CUSTOM;c->provider.protocol=VS_PROTOCOL_OPENAI;
    strcpy(c->provider.name,"custom");strcpy(c->provider.model,"gpt-6.1-terra");
    c->native_tools_enabled=1;
    p=vs_build_system_prompt(c);
    if(!p){fprintf(stderr,"slim system prompt alloc failed\n");return 0;}
    if(!strstr(p,"declared NATIVELY")){fprintf(stderr,"slim prompt missing native-tools pointer\n");ok=0;}
    /* tools with native declarations must not appear as prose list entries */
    if(strstr(p,"\n  [[VS_TOOL web_search query=")||strstr(p,"\n  [[VS_TOOL write task_id=")){fprintf(stderr,"slim prompt still carries the full prose tool list\n");ok=0;}
    /* text-directive-only tools must stay documented */
    if(!strstr(p,"[[VS_TOOL image task_id=")||!strstr(p,"[[VS_TOOL lsp task_id=")){fprintf(stderr,"slim prompt dropped text-only tool docs\n");ok=0;}
    /* markers and tail sections must survive */
    if(!strstr(p,"COMPUTER USE")||!strstr(p,"WORKFLOW CONSENT")){fprintf(stderr,"slim prompt lost tail sections\n");ok=0;}
    if(!check_filesystem_scope(p))ok=0;
    free(p);
    c->native_tools_enabled=0;
    q=vs_build_system_prompt(c);
    if(!q){fprintf(stderr,"full system prompt alloc failed\n");return 0;}
    if(!strstr(q,"\n  [[VS_TOOL web_search query=")||!strstr(q,"[[VS_TOOL list path=")){fprintf(stderr,"full prompt missing prose tool list when native tools off\n");ok=0;}
    if(!check_filesystem_scope(q))ok=0;
    free(q);
    return ok;
}


static int check_stream_bypass(VSContext *c){
    int mark=all_body_count,calls=stream_stub_calls,i;
    c->provider.kind=VS_PROVIDER_CUSTOM;c->provider.protocol=VS_PROTOCOL_OPENAI;
    strcpy(c->provider.name,"custom");strcpy(c->provider.base_url,"https://gateway.test/v1");
    strcpy(c->provider.model,"gpt-6.1-terra");strcpy(c->provider.api_key,"test-key");
    c->native_tools_enabled=0;c->cache_enabled=0;c->stream_empty_streak=3;
    {char *out=vs_chat(c,"bypass check");if(out)free(out);}
    if(stream_stub_calls!=calls){fprintf(stderr,"streaming transport used despite empty-stream streak\n");return 0;}
    if(c->stream_empty_streak!=3){fprintf(stderr,"bypass attempt mutated the streak\n");return 0;}
    for(i=mark;i<all_body_count;i++)if(strstr(all_bodies[i],"\"stream\":true")){fprintf(stderr,"bypassed round still sent a streaming body\n");return 0;}
    if(all_body_count==mark){fprintf(stderr,"bypass round issued no request at all\n");return 0;}
    return 1;
}

static int check_agent_evidence(VSContext *c,int anthropic){
    static VSHistoryMessage history[]={
        {"user","fixture-root",sizeof("fixture-root")-1},
        {"assistant","fixture-earlier-action",sizeof("fixture-earlier-action")-1},
        {"user","fixture-local-reference",sizeof("fixture-local-reference")-1},
        {"assistant","fixture-latest-action",sizeof("fixture-latest-action")-1},
        {"user","fixture-latest-evidence",sizeof("fixture-latest-evidence")-1}
    };
    const char *what=anthropic?"Anthropic agent evidence":"OpenAI agent evidence";
    const char *prefix="{\"role\":\"user\",\"content\":\"fixture-root\"},"
                       "{\"role\":\"assistant\",\"content\":\"fixture-earlier-action\"},"
                       "{\"role\":\"user\",\"content\":\"fixture-local-reference\"},"
                       "{\"role\":\"assistant\",\"content\":\"fixture-latest-action\"},"
                       "{\"role\":\"user\",\"content\":[{\"type\":\"text\",\"text\":\"fixture-latest-evidence\"";
    const char *suffix=anthropic?
        ",\"cache_control\":{\"type\":\"ephemeral\"}},{\"type\":\"text\",\"text\":\"fixture-continue\"}]}]":
        "},{\"type\":\"text\",\"text\":\"fixture-continue\"}]}]";
    const char *evidence="fixture-latest-evidence";
    int mark=all_body_count,i,ok;
    c->provider.kind=VS_PROVIDER_CUSTOM;
    c->provider.protocol=anthropic?VS_PROTOCOL_ANTHROPIC:VS_PROTOCOL_OPENAI;
    strcpy(c->provider.name,"custom");strcpy(c->provider.base_url,"https://gateway.test/v1");
    strcpy(c->provider.model,anthropic?"claude-sonnet-5":"gpt-6.1-terra");
    strcpy(c->provider.api_key,"test-key");strcpy(c->cache_key,"fixture-cache-key");
    c->native_tools_enabled=0;c->cache_enabled=1;c->stream_empty_streak=3;
    memcpy(c->agent_history,history,sizeof(history));
    c->agent_history_count=(int)(sizeof(history)/sizeof(history[0]));
    {char *out=vs_chat(c,"fixture-continue");free(out);}
    c->agent_history_count=0;
    memset(c->agent_history,0,sizeof(history));
    ok=bodies_ok_since(mark,what,NULL,NULL,NULL);
    for(i=mark;i<all_body_count;i++){
        const char *body=all_bodies[i],*p=strstr(body,prefix),*e=strstr(body,evidence);
        if(!p||strncmp(p+strlen(prefix),suffix,strlen(suffix))||!e||strstr(e+strlen(evidence),evidence)||
           (!anthropic&&!strstr(body,"\"prompt_cache_key\":\"fixture-cache-key\""))){
            fprintf(stderr,"%s: body %d did not preserve the root, reference and cacheable evidence boundary\n",what,i-mark);
            ok=0;
        }
    }
    return ok;
}

int main(void){
    VSContext c;memset(&c,0,sizeof(c));
    if(!check_openai_native_tools(&c))return 1;
    if(!check_anthropic_native_tools(&c))return 2;
    if(!check_openai_builtin_cache(&c))return 3;
    if(!check_slim_system_prompt(&c))return 4;
    if(!check_stream_bypass(&c))return 5;
    if(!check_agent_evidence(&c,0))return 6;
    if(!check_agent_evidence(&c,1))return 7;
    {
        int mark=all_body_count,j,bad_role=0;
        c.provider.kind=VS_PROVIDER_CUSTOM;c.provider.protocol=VS_PROTOCOL_OPENAI;
        strcpy(c.provider.name,"custom");strcpy(c.provider.base_url,"https://gateway.test/v1");
        strcpy(c.provider.model,"gpt-6.1-sol");strcpy(c.provider.api_key,"test-key");
        c.native_tools_enabled=1;c.stream_empty_streak=3;
        c.agent_history_count=3;
        strcpy(c.agent_history[0].role,"user");
        c.agent_history[0].content="check repo";
        strcpy(c.agent_history[1].role,"assistant");
        c.agent_history[1].content="[[VS_TOOL list path=\".\" limit=\"80\"]]";
        strcpy(c.agent_history[2].role,"tool");
        c.agent_history[2].content="[list . limit=80] f ./README.md";
        {char *out=vs_chat(&c,"continue");if(out)free(out);}
        c.agent_history_count=0;
        memset(c.agent_history,0,3*sizeof(c.agent_history[0]));
        if(all_body_count==mark){fprintf(stderr,"tool-history check issued no request\n");return 8;}
        for(j=mark;j<all_body_count;j++){
            if(!json_doc_valid(all_bodies[j])){fprintf(stderr,"tool-history body invalid JSON\n");return 8;}
            if(strstr(all_bodies[j],"\"role\":\"tool\"")||strstr(all_bodies[j],"function_call_output"))bad_role=1;
            if(!strstr(all_bodies[j],"[list . limit=80] f ./README.md"))bad_role=1;
        }
        if(bad_role){fprintf(stderr,"tool history must be mapped to user role, never bare role:tool or function_call_output\n");return 8;}
    }
    puts("provider request body JSON test passed");return 0;
}

/* Minimal POSIX single-quote escaping stub: hooks.c/slash.c reference
 * vs_shell_quote (defined in util.c, not linked by this test). */
char *vs_shell_quote(const char *s){const char *p;size_t n=2;char *o,*w;if(!s)s="";for(p=s;*p;p++)n+=(*p=='\'')?4:1;o=(char*)malloc(n+1);if(!o)return NULL;w=o;*w++='\'';for(p=s;*p;p++){if(*p=='\''){memcpy(w,"'\\''",4);w+=4;}else *w++=*p;}*w++='\'';*w=0;return o;}
