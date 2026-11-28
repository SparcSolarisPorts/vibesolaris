/* SPDX-License-Identifier: Unlicense */
/* Tests for the project-local persistent state module (src/project_state.c):
   .vibesolaris/memory.md loading and prompt fragment, plan.md mirroring and
   cross-session restore, and the per-day sessions log. */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <time.h>

static int fails=0;
static char root[512],vsdir[640];

#define CHECK(c,m) do{ if(!(c)){fprintf(stderr,"FAIL: %s\n",m);fails++;} else printf("ok: %s\n",m);}while(0)

void vs_trace(VSContext*c,const char*k,const char*d){(void)c;(void)k;(void)d;}

static char *read_all(const char *p){FILE*f=fopen(p,"rb");long n;char*b;if(!f)return NULL;fseek(f,0,SEEK_END);n=ftell(f);rewind(f);b=(char*)malloc((size_t)n+1);if(!b){fclose(f);return NULL;}if(n>0&&fread(b,1,(size_t)n,f)!=(size_t)n){fclose(f);free(b);return NULL;}b[n]=0;fclose(f);return b;}
static void write_text(const char *p,const char *t){FILE*f=fopen(p,"w");if(!f)return;fputs(t,f);fclose(f);}

static void ctx_in(VSContext *c){
    memset(c,0,sizeof(*c));
    snprintf(c->cwd,sizeof(c->cwd),"%s",root);
}

static void make_plan(VSWorkflow *w,const char *title){
    VSTaskRecord t[2];
    vs_workflow_init(w);
    memset(t,0,sizeof(t));
    t[0].id=1;t[0].status=VS_TASK_READY;snprintf(t[0].title,sizeof(t[0].title),"First task");
    t[1].id=2;t[1].parent_id=1;t[1].dependency_count=1;t[1].dependencies[0]=1;t[1].status=VS_TASK_PLANNED;
    snprintf(t[1].title,sizeof(t[1].title),"Second task");
    if(vs_workflow_set_plan(w,title,t,2)!=0){fprintf(stderr,"FAIL: could not set plan\n");fails++;}
    if(vs_workflow_accept(w)!=0){fprintf(stderr,"FAIL: could not accept plan\n");fails++;}
}

int main(void){
    /* static, not stack: VSContext is ~6.7 MB and the macOS main-thread stack
       is 8 MB — a stack copy overflows before the first check runs. */
    static VSContext c;char path[768];char *body,*frag;
    snprintf(root,sizeof(root),"/tmp/vibesolaris-ps-%ld",(long)getpid());
    if(mkdir(root,0700)!=0)return 2;
    snprintf(vsdir,sizeof(vsdir),"%s/.vibesolaris",root);
    if(mkdir(vsdir,0700)!=0)return 2;

    /* memory.md loads into the context, capped. */
    snprintf(path,sizeof(path),"%s/memory.md",vsdir);
    write_text(path,"- Build with: make test\n- Gateway strips thinking on haiku\n");
    ctx_in(&c);
    vs_project_state_refresh(&c);
    CHECK(strstr(c.project_memory,"Gateway strips thinking")!=NULL,"memory.md loads into project_memory");
    {int i;char big[9000];for(i=0;i<8999;i++)big[i]='a'+(char)(i%26);big[8999]=0;write_text(path,big);}
    ctx_in(&c);
    vs_project_state_refresh(&c);
    CHECK(strlen(c.project_memory)==VS_PROJECT_MEMORY_MAX-1,"oversized memory.md is loaded capped");
    write_text(path,"- Build with: make test\n");

    /* Prompt fragment carries the memory and the maintenance discipline. */
    vs_project_state_refresh(&c);
    frag=vs_project_memory_prompt_fragment(&c);
    CHECK(frag&&strstr(frag,"Build with: make test")&&strstr(frag,"MEMORY DISCIPLINE"),"fragment includes memory text and the maintenance discipline");
    free(frag);
    ctx_in(&c);
    frag=vs_project_memory_prompt_fragment(&c);
    CHECK(frag&&strstr(frag,"no memory file yet")&&strstr(frag,"MEMORY DISCIPLINE"),"empty memory still teaches the discipline");
    free(frag);

    /* sync mirrors an accepted plan to plan.md with live status. */
    ctx_in(&c);
    make_plan(&c.workflow,"Cross session plan");
    vs_project_state_sync(&c);
    snprintf(path,sizeof(path),"%s/plan.md",vsdir);
    body=read_all(path);
    CHECK(body&&strstr(body,"title: Cross session plan")&&strstr(body,"1|0|-|ready|First task")&&strstr(body,"2|1|1|planned|Second task"),"sync writes plan.md with task lines and status");
    free(body);
    vs_workflow_set_task_status(&c.workflow,1,VS_TASK_COMPLETED,"done");
    vs_project_state_sync(&c);
    body=read_all(path);
    CHECK(body&&strstr(body,"1|0|-|completed|First task"),"sync updates completed status");
    free(body);

    /* refresh restores a stored incomplete plan into a fresh workflow. */
    {VSContext c2;ctx_in(&c2);vs_workflow_init(&c2.workflow);
     vs_project_state_refresh(&c2);
     CHECK(vs_workflow_authorized(&c2.workflow),"refresh restores the stored plan (authorized)");
     CHECK(!strcmp(c2.workflow.title,"Cross session plan")&&c2.workflow.task_count==2,"restored plan title and task count match");
     CHECK(c2.workflow.tasks[0].status==VS_TASK_COMPLETED&&c2.workflow.tasks[1].status==VS_TASK_PLANNED,"restored task statuses carry over");
     CHECK(c2.project_plan_restored==1,"restore attempt is marked done");
     vs_project_state_refresh(&c2); /* second refresh must not clobber */
     CHECK(!strcmp(c2.workflow.title,"Cross session plan")&&c2.workflow.task_count==2,"second refresh leaves the restored plan alone");
    }

    /* Once every task is complete the mirror says so and is not restored. */
    vs_workflow_set_task_status(&c.workflow,2,VS_TASK_COMPLETED,"done");
    vs_project_state_sync(&c);
    body=read_all(path);
    CHECK(body&&strstr(body,"state: completed"),"sync marks the plan completed when all tasks finish");
    free(body);
    {VSContext c3;ctx_in(&c3);vs_workflow_init(&c3.workflow);
     vs_project_state_refresh(&c3);
     CHECK(!vs_workflow_authorized(&c3.workflow),"a fully completed stored plan is not restored");
    }

    /* An existing accepted plan is never overwritten by the file. */
    {VSContext c4;ctx_in(&c4);make_plan(&c4.workflow,"Live plan");
     vs_project_state_refresh(&c4);
     CHECK(!strcmp(c4.workflow.title,"Live plan"),"refresh never clobbers an existing accepted plan");
    }

    /* sessions log: bounded entries appended per turn; subagents skipped. */
    ctx_in(&c);
    c.conversation_input_tokens=1234;c.conversation_output_tokens=56;
    vs_project_state_log_turn(&c,"please fix the build\nand run tests","[[VS_FINAL]]build fixed, tests pass",7);
    vs_project_state_log_turn(&c,"second request","plain info answer",1);
    snprintf(path,sizeof(path),"%s/sessions",vsdir);
    {struct stat st;CHECK(stat(path,&st)==0&&S_ISDIR(st.st_mode),"sessions directory is created by the log");}
    {char day[32];time_t now=time(NULL);struct tm *tm_=localtime(&now);
     strftime(day,sizeof(day),"%Y-%m-%d",tm_);
     snprintf(path,sizeof(path),"%s/sessions/%s.md",vsdir,day);}
    body=read_all(path);
    CHECK(body&&strstr(body,"## ")&&strstr(body,"rounds=7")&&strstr(body,"in=1234")&&strstr(body,"REQUEST: please fix the build and run tests")&&strstr(body,"OUTCOME: [[VS_FINAL]]build fixed, tests pass"),"session log entry carries request, rounds, tokens, and outcome");
    free(body);
    {VSContext c5;ctx_in(&c5);c5.subagent_depth=1;
     vs_project_state_log_turn(&c5,"subagent task","subagent answer",3);
     body=read_all(path);
     CHECK(body&&strstr(body,"second request")&&!strstr(body,"subagent task"),"subagent turns are not written to the project session log");
     free(body);}

    /* ---- plan history (.vibesolaris/plans/) ----
       The plan completed two blocks above must have been archived with its
       final (completed) body when the last task finished. */
    snprintf(path,sizeof(path),"%s/plans",vsdir);
    {struct stat st;CHECK(stat(path,&st)==0&&S_ISDIR(st.st_mode),"completing a plan creates .vibesolaris/plans/");}
    {DIR *dp=opendir(path);struct dirent *de;int nfiles=0;char found[768];
     found[0]=0;
     CHECK(dp!=NULL,"plans directory is readable");
     if(dp){while((de=readdir(dp))){if(de->d_name[0]=='.')continue;
         if(strstr(de->d_name,".md")){nfiles++;if(!found[0])snprintf(found,sizeof(found),"%s/%s",path,de->d_name);}}
        closedir(dp);}
     CHECK(nfiles==1,"exactly one archive exists after one completion");
     body=found[0]?read_all(found):NULL;
     CHECK(body&&strstr(body,"status: completed")&&strstr(body,"title: Cross session plan"),"completed archive carries status and title header");
     CHECK(body&&strstr(body,"1|0|-|completed|First task")&&strstr(body,"2|1|1|completed|Second task"),"completed archive keeps the final task progress");
     free(body);}

    /* A completed plan replaced by a new titled plan is NOT double-archived;
       the new plan simply takes over plan.md. */
    ctx_in(&c);make_plan(&c.workflow,"Second plan");
    vs_project_state_sync(&c);
    {DIR *dp=opendir(path);struct dirent *de;int nfiles=0;
     if(dp){while((de=readdir(dp))){if(de->d_name[0]=='.')continue;if(strstr(de->d_name,".md"))nfiles++;}closedir(dp);}
     CHECK(nfiles==1,"adopting a new plan after completion adds no archive");}

    /* An incomplete plan replaced by another title IS archived superseded. */
    ctx_in(&c);make_plan(&c.workflow,"Third plan");
    vs_project_state_sync(&c);
    {DIR *dp=opendir(path);struct dirent *de;int nfiles=0;char sup[768];sup[0]=0;
     if(dp){while((de=readdir(dp))){if(de->d_name[0]=='.')continue;
         if(strstr(de->d_name,".md")){nfiles++;if(strstr(de->d_name,"Second-plan")||strstr(de->d_name,"second-plan"))snprintf(sup,sizeof(sup),"%s/%s",path,de->d_name);}}
        closedir(dp);}
     CHECK(nfiles==2,"replacing an incomplete plan archives it");
     body=sup[0]?read_all(sup):NULL;
     CHECK(body&&strstr(body,"status: superseded")&&strstr(body,"title: Second plan"),"superseded archive names the abandoned plan");
     CHECK(body&&strstr(body,"ready|First task"),"superseded archive keeps the progress reached");
     free(body);}

    /* The list view reflects history + current state. */
    {char *l=vs_project_plans_list(&c);
     CHECK(l&&strstr(l,"[completed]")&&strstr(l,"Cross session plan"),"plans list shows the completed archive");
     CHECK(l&&strstr(l,"[superseded]")&&strstr(l,"Second plan"),"plans list shows the superseded archive");
     CHECK(l&&strstr(l,"Third plan")&&strstr(l,"in progress"),"plans list shows the current plan and its progress");
     free(l);}

    /* ---- resume-time plan context note ----
       A live incomplete plan produces a note with progress and the pending
       task titles; a fully-complete plan produces a wrap-up note; with no
       plan.md at all the newest archive is used instead. */
    {char note[2048];
     CHECK(vs_project_plan_context_note(&c,note,sizeof(note))==0,"note is produced for the live in-progress plan");
     CHECK(strstr(note,"Third plan")!=NULL,"note names the live plan");
     CHECK(strstr(note,"0 of 2 tasks completed")!=NULL,"note reports task progress");
     CHECK(strstr(note,"First task")!=NULL,"note lists a pending task title");
     CHECK(strstr(note,"restored automatically")!=NULL,"note points at the automatic restore");}
    {VSContext *cc=(VSContext*)calloc(1,sizeof(VSContext));char note[2048]; /* complete plan.md */
     snprintf(path,sizeof(path),"%s/plan.md",vsdir);
     write_text(path,"# VibeSolaris Plan\ntitle: Done plan\nrevision: 1\nstate: completed\n\ntasks:\n1|0|-|completed|t1\n");
     ctx_in(cc);
     CHECK(vs_project_plan_context_note(cc,note,sizeof(note))==0,"note is produced for a completed live plan");
     CHECK(strstr(note,"Done plan")&&strstr(note,"1 of 1 tasks completed"),"completed-plan note reports completion");
     CHECK(strstr(note,"build on it or start something new")!=NULL,"completed-plan note suggests next steps");
     free(cc);}
    {VSContext *cc=(VSContext*)calloc(1,sizeof(VSContext));char note[2048]; /* no plan.md: fall back to newest archive */
     unlink(path);
     ctx_in(cc);
     CHECK(vs_project_plan_context_note(cc,note,sizeof(note))==0,"note falls back to the newest archive when plan.md is gone");
     CHECK(strstr(note,"Most recent plan")!=NULL,"archive fallback says where the plan came from");
     CHECK((strstr(note,"Second plan")!=NULL)||(strstr(note,"Third plan")!=NULL),"archive fallback names a real plan");
     free(cc);}

    /* cleanup */
    {DIR *dp=opendir(path);struct dirent *de;
     if(dp){while((de=readdir(dp))){if(de->d_name[0]=='.')continue;
         char f[768];snprintf(f,sizeof(f),"%s/%s",path,de->d_name);unlink(f);}
        closedir(dp);}}
    snprintf(path,sizeof(path),"%s/plans",vsdir);rmdir(path);
    snprintf(path,sizeof(path),"%s/plan.md",vsdir);unlink(path);
    snprintf(path,sizeof(path),"%s/memory.md",vsdir);unlink(path);
    {char day[32];time_t now=time(NULL);struct tm *tm_=localtime(&now);
     strftime(day,sizeof(day),"%Y-%m-%d",tm_);
     snprintf(path,sizeof(path),"%s/sessions/%s.md",vsdir,day);unlink(path);}
    snprintf(path,sizeof(path),"%s/sessions",vsdir);rmdir(path);
    rmdir(vsdir);rmdir(root);
    if(fails){fprintf(stderr,"%d failure(s)\n",fails);return 1;}
    printf("all project state tests passed\n");return 0;
}
