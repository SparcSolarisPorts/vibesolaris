/* SPDX-License-Identifier: Unlicense */
/* Concurrency regression for the shared activity trace store.
 *
 * vs_trace() is appended from the agent thread AND from parallel batch
 * worker threads (web_search/web_fetch trace from workers, permission and
 * Auto-Mode denials trace from the execute_tool pre-check, and subagent
 * traces forward into the parent from subagent threads), while the TUI/GUI
 * render loops iterate the same c->trace[] array.  Before the trace_lock
 * fix the store was mutated and trimmed (freeing entries) with no
 * synchronization: two concurrent appends could interleave, and
 * trace_drop_oldest() could free an entry while another thread read it.
 * Run this under ASan/TSan to turn the races into hard failures.
 *
 * Invariant checked here: with no vs_trace_clear() in flight, every append
 * either lands in the store or is accounted for by trace_dropped, so
 * trace_count + trace_dropped == total appends exactly.
 */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>

/* ---- Stubs for the parts of mcp.c the test does not exercise ---- */
char *vs_compact_text_limit(const char *s,size_t l,const char *r){size_t n;(void)r;if(!s)return NULL;n=strlen(s);if(n>l)n=l;{char *o=malloc(n+1);if(!o)return NULL;memcpy(o,s,n);o[n]=0;return o;}}
char *vs_http_post_ctx(VSContext *c,const char *u,const char *h[],int n,const char *b,long *s){(void)c;(void)u;(void)h;(void)n;(void)b;(void)s;return NULL;}
int vs_http_post_stream_ctx(VSContext *ctx,const char *url,const char *headers[],int nheaders,const char *body,long *status,VSHTTPChunkCallback callback,void *userdata){(void)ctx;(void)url;(void)headers;(void)nheaders;(void)body;(void)status;(void)callback;(void)userdata;return -1;}
const char *vs_command_shell_name(void){return "sh";}
void vs_refresh_cache_key(VSContext *c){(void)c;}
char *vs_read_file(const char *p){(void)p;return NULL;}
char *vs_cached_read_file(VSContext *c,const char *p){(void)c;(void)p;return NULL;}
char *vs_cached_base64_file(VSContext *c,const char *p,size_t *n){(void)c;(void)p;if(n)*n=0;return NULL;}
int vs_cancel_requested(const VSContext *c){(void)c;return 0;}
int vs_persist_settings(VSContext *c){(void)c;return 0;}
int vs_open_url(const char *u){(void)u;return 1;}
const char *vs_protocol_name(VSProtocolKind p){return p==VS_PROTOCOL_ANTHROPIC?"anthropic":"openai";}
char *vs_json_escape(const char *s){size_t n=strlen(s),i,j=0;char *o=malloc(n*2+3);if(!o)return NULL;for(i=0;i<n;i++){if(s[i]=='"'||s[i]=='\\')o[j++]='\\';o[j++]=s[i];}o[j]=0;return o;}

#define WRITERS 8
#define APPENDS_PER_WRITER 600
#define BIG_DETAIL 4096   /* large enough to push the store past its byte cap */

static VSContext ctx;
static int fails=0;

static void *writer(void *arg){
    long id=(long)arg;long i;char small[64];char *big=malloc(BIG_DETAIL+1);
    if(!big)return NULL;
    memset(big,'a',BIG_DETAIL);big[BIG_DETAIL]=0;
    for(i=0;i<APPENDS_PER_WRITER;i++){
        /* Mix small and large details so trace_drop_oldest() runs hard. */
        if((i&3)==0)vs_trace(&ctx,"tool-output",big);
        else{snprintf(small,sizeof(small),"w%ld round %ld",id,i);vs_trace(&ctx,"model",small);}
    }
    free(big);
    return NULL;
}

static void *reader(void *arg){
    long i;(void)arg;
    for(i=0;i<4000;i++){
        int n,j;unsigned long seen;
        vs_trace_lock();
        n=ctx.trace_count;
        seen=ctx.trace_dropped+(unsigned long)n;
        for(j=0;j<n;j++){
            /* Entries inside trace_count must always be fully valid. */
            if(ctx.trace[j].detail==NULL||ctx.trace[j].kind[0]==0){
                printf("FAIL: trace[%d] invalid while count=%d\n",j,n);
                fails++;
                break;
            }
        }
        vs_trace_unlock();
        if(seen==0){printf("FAIL: trace store empty mid-run\n");fails++;}
    }
    return NULL;
}

int main(void){
    pthread_t wt[WRITERS],rt[2];
    long expected=(long)WRITERS*APPENDS_PER_WRITER,i;
    long total;
    memset(&ctx,0,sizeof(ctx));
    for(i=0;i<WRITERS;i++)if(pthread_create(&wt[i],NULL,writer,(void*)i)!=0){printf("FAIL: pthread_create writer\n");return 1;}
    for(i=0;i<2;i++)if(pthread_create(&rt[i],NULL,reader,NULL)!=0){printf("FAIL: pthread_create reader\n");return 1;}
    for(i=0;i<WRITERS;i++)pthread_join(wt[i],NULL);
    for(i=0;i<2;i++)pthread_join(rt[i],NULL);
    total=(long)ctx.trace_count+(long)ctx.trace_dropped;
    if(total!=expected){printf("FAIL: trace_count(%d)+trace_dropped(%lu)=%ld, expected %ld appends\n",ctx.trace_count,ctx.trace_dropped,total,expected);fails++;}
    if(ctx.trace_count<0||ctx.trace_count>VS_MAX_TRACE){printf("FAIL: trace_count out of range\n");fails++;}
    if(fails){printf("Result: %d test(s) failed\n",fails);return 1;}
    printf("Result: all tests passed (%ld appends, %d retained, %lu dropped, readers saw consistent state)\n",expected,ctx.trace_count,ctx.trace_dropped);
    vs_trace_clear(&ctx);
    return 0;
}
/* extra stub referenced by legacy HTTP init in mcp.c */
char *vs_http_post_capture_ctx(VSContext *c,const char *u,const char *h[],int n,const char *b,long *s,char *sid,size_t sid_cap){(void)c;(void)u;(void)h;(void)n;(void)b;(void)s;if(sid_cap&&sid)sid[0]=0;return NULL;}
