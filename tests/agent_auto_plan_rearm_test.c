/* SPDX-License-Identifier: Unlicense */
/* Auto-mode implicit plan re-arm and stuck-turn recovery.
 *
 * Regression for two failure modes seen in the live TUI:
 *
 * 1. A side-effecting batch with no plan in Auto mode gets an implicit
 *    one-task plan synthesised and auto-accepted.  Once that task completes
 *    and the model emits [[VS_FINAL]], the workflow phase flips to
 *    COMPLETED; the stored plan is still the accepted implicit one.
 *    The NEXT side-effecting batch used to synthesise again, hit
 *    set_plan's "identical re-proposal" guard (returns 1), fail, and
 *    dead-end Auto mode with "Plan approval is required ... but no plan is
 *    pending" — forcing the user to re-prompt repeatedly.
 *    synthesize_implicit_plan() must re-arm the stored plan instead.
 *
 * 2. A user nudge ("ok", "approve", ...) whose turn produced narration
 *    only used to end as an "informational turn" with nothing executed,
 *    over and over.  Bare confirmations now count as execution intent: the
 *    no-marker recovery runs and the next turn opens directive-first.
 */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int chats=0,fails=0;
static int writes=0,second_write_ran=0;
static char root[512];

#define CHECK(c,m) do{ if(!(c)){fprintf(stderr,"FAIL: %s\n",m);fails++;} else printf("ok: %s\n",m);}while(0)

static char *d(const char*s){size_t n=strlen(s);char*p=(char*)malloc(n+1);if(p)memcpy(p,s,n+1);return p;}

char *vs_chat(VSContext*c,const char*prompt){
    char b[1024];(void)c;(void)prompt;chats++;
    if(chats==1)return d("[[VS_TOOL write path=\"a.txt\" content=\"one\"]]");
    if(chats==2)return d("[[VS_TOOL plan_task_complete task_id=\"1\" summary=\"first done\"]]");
    if(chats==3)return d("[[VS_FINAL]]first turn done");
    if(chats==4)return d("[[VS_TOOL write path=\"b.txt\" content=\"two\"]]");
    if(chats==5)return d("[[VS_FINAL]]second turn done");
    /* Turn 3: narration-only answer to a bare "ok" nudge. */
    if(chats==6)return d("Investigating the repository state before proceeding with the next step of the work.");
    if(chats==7)return d("[[VS_FINAL]]nothing further to do");
    /* Turn 4 (plan mode): model jumps straight to a side-effecting tool
       while a proposal awaits acceptance. */
    if(chats==8)return d("[[VS_TOOL write path=\"c.txt\" content=\"three\"]]");
    return d("[[VS_FINAL]]unexpected chat");}

/* ---- stubs (same set as agent_plan_deferral_test.c) ---- */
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
int vs_write_file(const char*p,const char*t){(void)t;writes++;if(p&&!strcmp(p,"b.txt"))second_write_ran=1;return 0;}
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

int main(void){
    VSContext c;char*out;
    setenv("VIBESOLARIS_AGENT_COMPACT_ROUNDS","0",1); /* deterministic scripted sequence */
    snprintf(root,sizeof(root),"/tmp/vibesolaris-rearm-%ld",(long)getpid());
    if(mkdir(root,0700)!=0)return 2;
    if(chdir(root)!=0)return 2;

    memset(&c,0,sizeof(c));
    vs_workflow_init(&c.workflow);
    c.workflow.mode=VS_MODE_AUTO;

    /* Turn 1: side-effecting batch without a plan in Auto mode -> implicit
       plan synthesised and accepted, task completed, VS_FINAL -> phase
       COMPLETED with the accepted implicit plan still stored. */
    out=vs_agent_turn(&c,"make the first change");
    CHECK(out&&!strcmp(out,"first turn done"),"turn 1 completes via implicit auto plan");
    CHECK(c.workflow.phase==VS_WORKFLOW_COMPLETED,"phase is COMPLETED after VS_FINAL with all tasks complete");
    CHECK(vs_workflow_authorized(&c.workflow)==0,"completed plan is no longer authorized");
    free(out);

    /* Turn 2: another side-effecting batch with no plan.  Before the fix the
       identical-reproposal guard made synthesis fail and the turn dead-ended
       with the approval-required message; the write must now run. */
    out=vs_agent_turn(&c,"make the second change");
    CHECK(out&&!strcmp(out,"second turn done"),"turn 2 completes instead of dead-ending on the plan gate");
    CHECK(out&&!strstr(out,"Plan approval is required"),"turn 2 does not report the approval-required dead end");
    CHECK(second_write_ran,"the second side-effecting directive actually executed");
    CHECK(vs_workflow_authorized(&c.workflow),"implicit plan was re-armed and is authorized again");
    free(out);

    /* Turn 3: bare "ok" nudge answered with narration only must trigger the
       no-marker recovery instead of ending as a do-nothing informational
       turn (previously the user had to re-prompt until the model finally
       continued). */
    out=vs_agent_turn(&c,"ok");
    CHECK(out&&!strcmp(out,"nothing further to do"),"narration-only answer to a confirmation is recovered, not final");
    CHECK(chats==7,"the recovery consumed exactly the scripted follow-up response");
    free(out);

    /* Turn 4: in Plan mode with a proposal awaiting acceptance, a
       side-effecting batch is withheld and the message must name the plan
       and the exact acceptance steps. */
    c.workflow.mode=VS_MODE_PLAN;
    {VSTaskRecord t2;char title2[VS_PLAN_TITLE_MAX];
     memset(&t2,0,sizeof t2);t2.id=7;snprintf(t2.title,sizeof t2.title,"Pending human review");
     snprintf(title2,sizeof title2,"Human review plan");
     vs_workflow_set_plan(&c.workflow,title2,&t2,1); /* not accepted: AWAITING_ACCEPT */}
    out=vs_agent_turn(&c,"make the third change");
    CHECK(out&&strstr(out,"Human review plan"),"blocked message names the pending plan");
    CHECK(out&&strstr(out,"/plan accept"),"blocked message gives the exact acceptance step");
    free(out);

    if(fails){printf("Result: %d test(s) failed\n",fails);return 1;}
    printf("Result: all tests passed\n");
    return 0;
}
