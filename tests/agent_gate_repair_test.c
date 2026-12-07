/* SPDX-License-Identifier: Unlicense */
/* Gate -6 auto-repair: stamp an unambiguous task_id instead of burning
 * recovery rounds.
 *
 * Regression for the transcript failure mode where the model emitted a valid
 * batch without task_id while a plan was authorized, got "Every action must
 * name an accepted task_id", and then re-emitted the IDENTICAL batch for
 * dozens of user "ok/continue" rounds.  repair_batch_task_ids() supplies the
 * task_id from the accepted plan when the intent is unambiguous:
 *
 * 1. One ready task + directives missing task_id  -> stamped, batch runs,
 *    turn completes in a single model round.
 * 2. Several ready tasks (ambiguous intent)       -> NOT stamped; the normal
 *    teaching recovery runs and the model re-emits with an explicit task_id.
 * 3. A read-only directive is stamped too (the gate applies to read-only
 *    actions under an authorized plan).
 */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int chats=0,fails=0;
static int writes=0,repaired_traces=0;
static char root[512];

#define CHECK(c,m) do{ if(!(c)){fprintf(stderr,"FAIL: %s\n",m);fails++;} else printf("ok: %s\n",m);}while(0)

static char *d(const char*s){size_t n=strlen(s);char*p=(char*)malloc(n+1);if(p)memcpy(p,s,n+1);return p;}

char *vs_chat(VSContext*c,const char*prompt){
    char b[1024];(void)c;(void)prompt;chats++;
    /* Scenario 1: batch missing task_id, one ready task -> host stamps it. */
    if(chats==1)return d("[[VS_TOOL write path=\"a.txt\" content=\"x\"]]");
    if(chats==2)return d("[[VS_FINAL]]scenario one done");
    /* Scenario 2: two ready tasks -> ambiguous, no stamping; the recovery
       prompt must teach the plan and the model re-emits with task_id. */
    if(chats==3)return d("[[VS_TOOL write path=\"b.txt\" content=\"y\"]]");
    if(chats==4)return d("[[VS_TOOL write path=\"b.txt\" content=\"y\" task_id=\"10\"]]");
    if(chats==5)return d("[[VS_FINAL]]scenario two done");
    /* Scenario 3: read-only directive without task_id is stamped as well. */
    if(chats==6)return d("[[VS_TOOL read path=\"a.txt\"]]");
    if(chats==7)return d("[[VS_FINAL]]scenario three done");
    return d("[[VS_FINAL]]unexpected chat");}

/* ---- stubs (same set as agent_auto_plan_rearm_test.c) ---- */
void vs_trace(VSContext*c,const char*k,const char*x){(void)c;(void)x;if(k&&!strcmp(k,"directive-repaired"))repaired_traces++;}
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
int vs_write_file(const char*p,const char*t){FILE*f;writes++;f=p?fopen(p,"w"):NULL;if(!f)return -1;fputs(t?t:"",f);fclose(f);return 0;}
const char *vs_command_shell_name(void){return "/bin/sh";}
char *vs_run_command_ctx(VSContext*c,const char*cmd,int*st){(void)c;(void)cmd;*st=0;return d("ok");}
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

static void setup_plan(VSContext *c,int ids,int count){
    VSTaskRecord t[4];char title[VS_PLAN_TITLE_MAX];int i;
    memset(c,0,sizeof(*c));
    vs_workflow_init(&c->workflow);
    c->workflow.mode=VS_MODE_AUTO;
    memset(t,0,sizeof(t));
    for(i=0;i<count&&i<4;i++){t[i].id=ids+i;snprintf(t[i].title,sizeof t[i].title,"Task %d",ids+i);}
    snprintf(title,sizeof(title),"Repair test plan");
    vs_workflow_set_plan(&c->workflow,title,t,count);
    vs_workflow_accept(&c->workflow);
}

int main(void){
    VSContext c;char*out;
    setenv("VIBESOLARIS_AGENT_COMPACT_ROUNDS","0",1); /* deterministic scripted sequence */
    snprintf(root,sizeof(root),"/tmp/vibesolaris-gate-repair-%ld",(long)getpid());
    if(mkdir(root,0700)!=0)return 2;
    if(chdir(root)!=0)return 2;

    /* Scenario 1: one ready task; the batch omits task_id.  Before the fix
       the turn dead-ended after VS_MAX_TASK_GATE_RECOVERIES rounds with
       "Every action must name an accepted task_id"; now the host stamps the
       only ready task and the batch runs immediately. */
    setup_plan(&c,1,1);
    out=vs_agent_turn(&c,"write a file");
    CHECK(out&&!strcmp(out,"scenario one done"),"scenario 1 completes via the stamped batch");
    CHECK(out&&!strstr(out,"Every action must name"),"scenario 1 does not surface the gate error");
    CHECK(out&&!strstr(out,"stopped after"),"scenario 1 does not burn the recovery budget");
    CHECK(chats==2,"scenario 1 costs exactly one model round (was 3+ before the fix)");
    CHECK(writes==1,"scenario 1 directive actually executed");
    CHECK(repaired_traces==1,"host traced exactly one task_id stamping");
    free(out);

    /* Scenario 2: two ready tasks; the model's intent is ambiguous so the
       host must NOT guess.  The teaching recovery enumerates the plan and
       the model re-emits with an explicit task_id. */
    setup_plan(&c,10,2);
    c.workflow.current_task_id=0; /* no staged task: two ready tasks make the intent ambiguous */
    out=vs_agent_turn(&c,"write another file");
    CHECK(out&&!strcmp(out,"scenario two done"),"scenario 2 completes via the teaching recovery");
    CHECK(out&&!strstr(out,"stopped after"),"scenario 2 does not exhaust the recovery budget");
    CHECK(out&&!strstr(out,"Every action must name"),"scenario 2 gate error is not leaked into the final answer");
    CHECK(chats==5,"scenario 2 consumed the two scripted rounds (original + repaired re-issue)");
    CHECK(writes==2,"scenario 2 directive executed exactly once");
    CHECK(repaired_traces==1,"ambiguous batch was NOT stamped");
    free(out);

    /* Scenario 3: read-only directive under an authorized plan also needs a
       task_id; the host stamps it so a pure read batch is not rejected. */
    setup_plan(&c,20,1);
    out=vs_agent_turn(&c,"read the file back");
    CHECK(out&&!strcmp(out,"scenario three done"),"scenario 3 completes via the stamped read");
    CHECK(out&&!strstr(out,"Every action must name"),"scenario 3 does not surface the gate error");
    CHECK(chats==7,"scenario 3 costs exactly one model round");
    CHECK(repaired_traces==2,"read-only directive was stamped too");
    free(out);

    if(fails){printf("Result: %d test(s) failed\n",fails);return 1;}
    printf("Result: all tests passed\n");
    return 0;
}
