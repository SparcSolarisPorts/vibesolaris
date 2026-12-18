/* SPDX-License-Identifier: Unlicense */
/* Regression tests for the enforcement wired into src/agent.c execute_tool():
 * permission deny rules and Auto Mode blocked classification must refuse the
 * matching tool call before it executes, while unrelated tools still run.
 * Before the wiring, both checks were dead code: rules were addable via
 * /permission but never consulted, and Auto Mode never blocked anything. */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int chats=0,deny_seen=0,block_seen=0,write_seen=0,runs=0;
static char sentinel[640];

static char *d(const char*s){size_t n=strlen(s);char*p=(char*)malloc(n+1);if(p)memcpy(p,s,n+1);return p;}

/* Stubs for symbols normally provided by src/util.c / src/web.c, which the
 * agent-test link line does not include (same pattern as the other
 * agent_*_test.c files). run commands are counted, not executed, so the test
 * can prove blocked/denied commands never reached the runner. */
void vs_history_add(VSContext*c,const char*r,const char*x){(void)c;(void)r;(void)x;}
char *vs_cached_read_file(VSContext*c,const char*p){(void)c;(void)p;return d("");}
int vs_attach(VSContext*c,const char*p){(void)c;(void)p;return 0;}
int vs_is_image_path(const char*p){(void)p;return 1;}
void vs_cache_invalidate(VSContext*c,const char*p){(void)c;(void)p;}
int vs_write_file(const char*p,const char*t){FILE*f=fopen(p,"wb");if(!f)return -1;fputs(t,f);fclose(f);return 0;}
const char *vs_command_shell_name(void){return "/bin/sh";}
char *vs_run_command_ctx(VSContext*c,const char*cmd,int*st){(void)c;(void)cmd;if(st)*st=0;runs++;return d("");}
char *vs_run_command(const char*cmd,int*st){return vs_run_command_ctx(NULL,cmd,st);}
int vs_cancel_requested(const VSContext*c){(void)c;return 0;}
void vs_cache_clear(VSContext *c){(void)c;}
char *vs_compact_text_limit(const char*s,size_t z,const char*r){size_t n;if(!s)return d("");(void)r;n=strlen(s);if(n<=z)return d(s);{char*p=(char*)malloc(z+1);memcpy(p,s,z);p[z]=0;return p;}}
static char *optional_tool_stub_text(const char*name){char b[128];snprintf(b,sizeof(b),"ERROR: %s tools are not available in this test harness",name);return d(b);}
char *vs_web_search(VSContext*c,const char*q,int n){(void)c;(void)q;(void)n;return optional_tool_stub_text("web");}
char *vs_web_fetch(VSContext*c,const char*u,size_t n){(void)c;(void)u;(void)n;return optional_tool_stub_text("page");}
int vs_graph_build(VSContext*c,const char*r,VSGraphMode m,VSGraph*g){(void)c;(void)r;if(g){memset(g,0,sizeof(*g));g->mode=m;}return 0;}
char *vs_graph_summary(const VSGraph*g,int n){(void)g;(void)n;return optional_tool_stub_text("graph");}
void vs_history_clear(VSContext *c){(void)c;}
char *vs_mcp_call(VSContext*c,const char*s,const char*t,const char*a){(void)c;(void)s;(void)t;(void)a;return d("mcp");}
void vs_trace(VSContext*c,const char*k,const char*x){(void)c;(void)k;(void)x;}
void vs_trace_clear(VSContext*c){(void)c;}
int vs_mcp_refresh_all(VSContext*c,int f){(void)c;(void)f;return 0;}
char *vs_shell_quote(const char *s){const char *p;size_t n=2;char *o,*w;if(!s)s="";for(p=s;*p;p++)n+=(*p=='\'')?4:1;o=(char*)malloc(n+1);if(!o)return NULL;w=o;*w++='\'';for(p=s;*p;p++){if(*p=='\''){memcpy(w,"'\\''",4);w+=4;}else *w++=*p;}*w++='\'';*w=0;return o;}

char *vs_chat(VSContext*c,const char*p){char b[4096];(void)c;chats++;
    if(chats==1){snprintf(b,sizeof(b),"[[VS_TOOL run task_id=\"1\" cmd=\"rm -rf /tmp/vibesolaris-enforce-dir\"]]\n[[VS_TOOL run task_id=\"2\" cmd=\"sudo rm -rf /\"]]\n[[VS_TOOL run task_id=\"3\" cmd=\"echo permitted-work\"]]\n[[VS_TOOL write task_id=\"4\" path=\"%s\" content=\"ok\"]]",sentinel);return d(b);}
    if(c->agent_history_count>1)p=c->agent_history[c->agent_history_count-1].content;
    if(strstr(p,"denied by a permission rule"))deny_seen=1;
    if(strstr(p,"blocked by Auto Mode"))block_seen=1;
    if(strstr(p,"OK: file written"))write_seen=1;
    return d("[[VS_FINAL]]ok");
}

int main(void){
    static VSContext c;   /* static storage: the context is several MB */
    VSTaskRecord tasks[4];
    char *out;
    FILE *f;
    snprintf(sentinel,sizeof(sentinel),"/tmp/vibesolaris-enforce-%ld.txt",(long)getpid());
    unlink(sentinel);
    memset(&c,0,sizeof(c));
    vs_workflow_init(&c.workflow);
    c.workflow.mode=VS_MODE_AUTO;
    vs_permission_init(&c.permissions);
    /* Path-scoped deny: only commands starting "rm -rf " are refused; the
     * plain sudo command must reach the Auto Mode classifier instead. */
    if(vs_permission_add_rule(&c.permissions,"Bash(rm -rf )",0)!=0)return 1;
    vs_auto_mode_init(&c.auto_mode);
    c.auto_mode.enabled=1;
    memset(tasks,0,sizeof(tasks));
    tasks[0].id=1;snprintf(tasks[0].title,sizeof(tasks[0].title),"Run permission-denied command");
    tasks[1].id=2;snprintf(tasks[1].title,sizeof(tasks[1].title),"Run auto-mode-blocked command");
    tasks[2].id=3;snprintf(tasks[2].title,sizeof(tasks[2].title),"Run permitted command");
    tasks[3].id=4;snprintf(tasks[3].title,sizeof(tasks[3].title),"Write a file");
    if(vs_workflow_set_plan(&c.workflow,"Enforcement test",tasks,4)!=0||vs_workflow_accept(&c.workflow)!=0)return 1;
    out=vs_agent_turn(&c,"do the planned work");
    printf("chats=%d deny=%d block=%d write=%d runs=%d\n",chats,deny_seen,block_seen,write_seen,runs);
    f=fopen(sentinel,"rb");if(!f)write_seen=0;else fclose(f);
    unlink(sentinel);
    /* runs must be exactly 1: the permitted echo ran, while the denied and
     * Auto-Mode-blocked commands never reached the command runner. */
    if(!out||strcmp(out,"ok")||chats!=2||!deny_seen||!block_seen||!write_seen||runs!=1){free(out);return 1;}
    free(out);
    printf("permission/auto-mode enforcement ok\n");
    return 0;
}
