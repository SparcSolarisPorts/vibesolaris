/* SPDX-License-Identifier: Unlicense */
/* Stress the REAL serial tool-batch + command-runner path (util.c is linked,
   not stubbed) the way the TUI drives it: repeated batches of run directives,
   including long-running commands, while a helper thread writes to stdout like
   the live activity spinner does.  Run under ASan/UBSan/TSan to surface the
   intermittent bus error reported on macOS during long tool runs. */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>

static int chats=0,fails=0,turns_wanted=150;

#define CHECK(c,m) do{ if(!(c)){fprintf(stderr,"FAIL: %s\n",m);fails++;} }while(0)

static char *d(const char*s){size_t n=strlen(s);char*p=(char*)malloc(n+1);if(p)memcpy(p,s,n+1);return p;}

static int spinner_running=1;
static void *spinner(void *arg)
{
    (void)arg;
    while(spinner_running){
        printf("\r\033[2K%c stress... 1s  (Ctrl-C to stop)",'|');
        fflush(stdout);
        usleep(20000);
    }
    return NULL;
}

/* Provider stub: every round proposes a 3-directive serial batch of run
   commands, the way a real model does during autonomous work. */
char *vs_chat(VSContext *c,const char *prompt){
    char b[4096];(void)c;(void)prompt;
    chats++;
    if(chats>turns_wanted)return d("All stress turns complete. [[VS_FINAL]]");
    snprintf(b,sizeof(b),
        "Working. [[VS_TOOL run task_id=\"1\" cmd=\"sleep 0.03; printf 'out-%d-a\\n'\"]]"
        "[[VS_TOOL run task_id=\"1\" cmd=\"printf 'out-%d-b\\n'\"]]"
        "[[VS_TOOL run task_id=\"1\" cmd=\"sleep 0.02; printf 'out-%d-c\\n'\"]]",
        chats,chats,chats);
    return d(b);
}

/* Stubs for modules not linked into this test (mirrors agent_lifecycle_test). */
void vs_trace(VSContext *c,const char *k,const char *d){(void)c;(void)k;(void)d;}
void vs_trace_clear(VSContext *c){(void)c;}
int vs_mcp_refresh_all(VSContext *c,int f){(void)c;(void)f;return 0;}
char *vs_mcp_call(VSContext *c,const char *s,const char *t,const char *a){(void)c;(void)s;(void)t;(void)a;return d("mcp");}
void vs_mcp_shutdown(VSContext *c){(void)c;}
char *vs_web_search(VSContext*c,const char*q,int n){(void)c;(void)q;(void)n;return d("web");}
char *vs_web_fetch(VSContext*c,const char*u,size_t n){(void)c;(void)u;(void)n;return d("page");}
int vs_graph_build(VSContext*c,const char*r,VSGraphMode m,VSGraph*g){(void)c;(void)r;if(g){memset(g,0,sizeof(*g));g->mode=m;}return 0;}
char *vs_graph_summary(const VSGraph*g,int n){(void)g;(void)n;return d("graph");}
void vs_memory_init(VSMemoryStore*s,const char*p){(void)s;(void)p;}
void vs_memory_load(VSMemoryStore*s){(void)s;}
int vs_memory_load_rules_dir(VSMemoryStore*s,const char*d){(void)s;(void)d;return 0;}
int vs_memory_save(VSMemoryStore*s,const char*k,const char*v,const char*t,VSMemoryType ty){(void)s;(void)k;(void)v;(void)t;(void)ty;return 0;}
int vs_oauth_load_profile(VSContext*c){(void)c;return -1;}
void vs_oauth_defaults(VSContext*c){(void)c;}
int vs_set_provider(VSContext*c,const char*p){(void)c;(void)p;return 0;}
int vs_global_config_exists(void){return 0;}
int vs_global_config_load(VSContext*c,char*e,size_t n){(void)c;if(e&&n)e[0]=0;return -1;}
int vs_persist_settings(VSContext*c){(void)c;return 0;}

int main(void){
    VSContext c;
    pthread_t spin;
    char *ans;
    int i;

    memset(&c,0,sizeof(c));
    vs_workflow_init(&c.workflow);
    c.workflow.mode=VS_MODE_AUTO;

    if(pthread_create(&spin,NULL,spinner,NULL)!=0)fprintf(stderr,"note: spinner unavailable\n");

    for(i=0;i<turns_wanted;i++){
        char expect[64];
        ans=vs_agent_turn(&c,"stress the command runner");
        snprintf(expect,sizeof(expect),"out-%d-a",i+1);
        if(!ans||!strstr(ans?ans:"",expect)){
            fprintf(stderr,"FAIL: turn %d missing %s in answer (ans=%.80s)\n",i+1,expect,ans?ans:"(null)");
            fails++;
            free(ans);
            break;
        }
        free(ans);
        vs_history_clear(&c);
        vs_trace_clear(&c);
    }
    spinner_running=0;
    pthread_join(spin,NULL);
    printf("\n");
    if(fails){printf("%d FAILURES\n",fails);return 1;}
    printf("command stress test passed (%d turns)\n",turns_wanted);
    return 0;
}
