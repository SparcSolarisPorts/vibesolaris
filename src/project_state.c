/* SPDX-License-Identifier: Unlicense */
/* Project-local persistent state in <cwd>/.vibesolaris.
 *
 * The global ~/.vibesolaris holds user-level configuration and memory, but a
 * project remembers things across sessions only if the agent writes them
 * down per project.  This module maintains that directory:
 *
 *   .vibesolaris/memory.md   durable project memory, injected into the system
 *                            prompt and maintained by the agent via the
 *                            regular write/edit tools (teaching text in
 *                            vs_project_memory_prompt_fragment)
 *   .vibesolaris/plan.md     mirror of the currently accepted plan with live
 *                            task status; restored into the workflow on the
 *                            first turn of a new session so a multi-session
 *                            task survives a restart
 *   .vibesolaris/plans/     history of past plans (Claude Code-style): every
 *                            plan that completes or is replaced by a new one
 *                            is archived here as its own <timestamp>_<slug>.md
 *                            with a status header, so a project keeps the
 *                            full record of what was planned and what happened
 *   .vibesolaris/sessions/   per-day log of turn outcomes (request, rounds,
 *                            token counts, bounded answer excerpt)
 *
 * Everything degrades to a no-op when the directory cannot be created, so
 * read-only working copies are never polluted by force. */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dirent.h>
#include <unistd.h>
#include <sys/stat.h>
#include <time.h>

/* Resolve <cwd>/.vibesolaris; create it (and sessions/) only when create is
   set, so read-only projects are not polluted by a pure refresh. */
static int project_dir(const VSContext *c, char *out, size_t cap, int with_sessions, int create){
    struct stat st;
    if(!c||!out||!cap)return -1;
    if(!c->cwd[0])return -1;
    if(snprintf(out,cap,"%s/.vibesolaris",c->cwd)>=(int)cap)return -1;
    if(stat(out,&st)!=0){if(!create||mkdir(out,0700)!=0)return -1;}
    else if(!S_ISDIR(st.st_mode))return -1;
    if(with_sessions){
        char sub[VS_MAX_PATH+16];
        if(snprintf(sub,sizeof(sub),"%s/sessions",out)>=(int)sizeof(sub))return -1;
        if(stat(sub,&st)!=0){if(!create||mkdir(sub,0700)!=0)return -1;}
        else if(!S_ISDIR(st.st_mode))return -1;
    }
    return 0;
}

static char *read_file(const char *path, size_t cap){
    FILE *f=fopen(path,"rb");long n;char *b;
    if(!f)return NULL;
    fseek(f,0,SEEK_END);n=ftell(f);rewind(f);
    if(n<0){fclose(f);return NULL;}
    if((size_t)n>=cap)n=(long)cap-1;
    b=(char*)malloc((size_t)n+1);if(!b){fclose(f);return NULL;}
    if(n>0&&fread(b,1,(size_t)n,f)!=(size_t)n){free(b);fclose(f);return NULL;}
    b[n]=0;fclose(f);return b;
}

/* ---- memory.md ---- */

static void load_memory(VSContext *c){
    char dir[VS_MAX_PATH],path[VS_MAX_PATH+32];
    char *m;
    c->project_memory[0]=0;
    if(project_dir(c,dir,sizeof(dir),0,0)!=0)return;
    if(snprintf(path,sizeof(path),"%s/memory.md",dir)>=(int)sizeof(path))return;
    m=read_file(path,VS_PROJECT_MEMORY_MAX);
    if(!m)return;
    /* Trim leading blank lines; keep the cap honest. */
    {char *s=m;while(*s=='\n'||*s=='\r')s++;
     snprintf(c->project_memory,sizeof(c->project_memory),"%s",s);}
    free(m);
    if(c->project_memory[0]){
        char tb[96];snprintf(tb,sizeof(tb),"loaded %zu bytes of project memory from .vibesolaris/memory.md",strlen(c->project_memory));
        vs_trace(c,"project-memory",tb);
    }
}

char *vs_project_memory_prompt_fragment(const VSContext *c){
    size_t n;
    const char *discipline=
        "MEMORY DISCIPLINE: the project keeps durable memory in .vibesolaris/memory.md (in the working directory); it is loaded into your system prompt every session and outlives this conversation. "
        "At the end of any task that produced durable knowledge — architecture or design decisions, non-obvious build/test/run steps, platform quirks, user preferences, unresolved issues, or concrete next steps — APPEND the new facts there with the write/edit tools so future sessions start with them. "
        "Do not log transient progress or duplicate what the code and tests already say; keep the file focused (under ~100 lines). Never delete existing entries; edit only to correct or supersede them.\n";
    if(!c){char *o=(char*)malloc(strlen(discipline)+1);if(o)strcpy(o,discipline);return o;}
    n=strlen(discipline)+strlen(c->cwd)+strlen(c->project_memory)+256;
    {char *o=(char*)malloc(n);if(!o)return NULL;
     if(c->project_memory[0])
         snprintf(o,n,"PROJECT MEMORY (%s/.vibesolaris/memory.md — durable across sessions, maintained by you):\n%s\n\n%s",
             c->cwd,c->project_memory,discipline);
     else
         snprintf(o,n,"PROJECT MEMORY (%s/.vibesolaris/memory.md): no memory file yet — create it when the task yields durable knowledge.\n\n%s",
             c->cwd,discipline);
     return o;}
}

/* ---- plan.md ---- */

static const char *task_status_name(VSTaskStatus s){
    switch(s){
        case VS_TASK_PLANNED:return "planned";
        case VS_TASK_BLOCKED:return "blocked";
        case VS_TASK_READY:return "ready";
        case VS_TASK_RUNNING:return "running";
        case VS_TASK_COMPLETED:return "completed";
        case VS_TASK_FAILED:return "failed";
        case VS_TASK_CANCELLED:return "cancelled";
        default:return "planned";
    }
}
static int task_status_from_name(const char *s){
    if(!strcmp(s,"blocked"))return VS_TASK_BLOCKED;
    if(!strcmp(s,"ready"))return VS_TASK_READY;
    if(!strcmp(s,"running"))return VS_TASK_RUNNING;
    if(!strcmp(s,"completed"))return VS_TASK_COMPLETED;
    if(!strcmp(s,"failed"))return VS_TASK_FAILED;
    if(!strcmp(s,"cancelled"))return VS_TASK_CANCELLED;
    return VS_TASK_PLANNED;
}

/* Render the accepted plan to an already-open file. */
static void write_plan_body(FILE *f,const VSWorkflow *w,int all_complete){
    int i;
    fprintf(f,"# VibeSolaris Plan\n");
    fprintf(f,"title: %s\n",w->title);
    fprintf(f,"revision: %lu\n",(unsigned long)w->accepted_revision);
    fprintf(f,"state: %s\n\n",all_complete?"completed":"accepted");
    fprintf(f,"tasks:\n");
    for(i=0;i<w->task_count;i++){
        const VSTaskRecord *t=&w->tasks[i];int k;
        fprintf(f,"%d|%d|",t->id,t->parent_id);
        if(t->dependency_count<=0)fprintf(f,"-");
        else for(k=0;k<t->dependency_count;k++)fprintf(f,"%s%d",k?",":"",t->dependencies[k]);
        fprintf(f,"|%s|%s\n",task_status_name(t->status),t->title);
    }
}

/* Summarize a stored plan.md: title, whether it has tasks, and whether any
   task is still incomplete.  Used to detect completion / replacement so the
   old plan can be archived before plan.md is overwritten. */
static void summarize_plan_file(const char *buf,char *title,size_t title_cap,int *has_tasks,int *incomplete){
    const char *p=buf;int tasks_seen=0;
    if(title_cap)title[0]=0;
    *has_tasks=0;*incomplete=0;
    if(!buf)return;
    while(*p){
        char line[1024];size_t ll=0;
        while(p[0]&&p[0]!='\n'&&ll<sizeof(line)-1)line[ll++]=*p++;
        line[ll]=0;if(p[0]=='\n')p++;
        if(!strncmp(line,"title: ",7)){snprintf(title,title_cap,"%s",line+7);continue;}
        if(!strcmp(line,"tasks:")){tasks_seen=1;continue;}
        if(!tasks_seen||!isdigit((unsigned char)line[0]))continue;
        *has_tasks=1;
        {const char *s=strchr(line,'|');s=s?strchr(s+1,'|'):NULL;s=s?strchr(s+1,'|'):NULL;
         if(s&&strncmp(s+1,"completed|",10)!=0)*incomplete=1;}
    }
}

static void slug_from_title(const char *title,char *out,size_t cap){
    size_t n=0;int last_dash=0;
    if(cap)out[0]=0;
    if(!title||!cap)return;
    while(*title&&n<cap-1){
        unsigned char ch=(unsigned char)*title++;
        if(isalnum(ch)){out[n++]=(char)tolower(ch);last_dash=0;}
        else if(!last_dash&&n>0){out[n++]='-';last_dash=1;}
    }
    while(n>0&&(out[n-1]=='-'||out[n-1]=='.'))n--;
    out[n]=0;
    if(!out[0])snprintf(out,cap,"plan");
}

/* Archive a plan body into .vibesolaris/plans/<timestamp>_<slug>.md with a
   status header.  Returns 0 on success, -1 when archiving was not possible
   (read-only project, etc.) — plan.md handling continues regardless. */
static int archive_plan(VSContext *c,const char *dir,const char *status,const char *title,const char *body){
    char plans_dir[VS_MAX_PATH],slug[48],path[VS_MAX_PATH+64];
    FILE *f;time_t now;struct tm *tm_;char stamp[32];
    struct stat st;int suffix=2;
    if(!c||!dir||!status||!body)return -1;
    if(snprintf(plans_dir,sizeof(plans_dir),"%s/plans",dir)>=(int)sizeof(plans_dir))return -1;
    if(stat(plans_dir,&st)!=0){if(mkdir(plans_dir,0700)!=0)return -1;}
    else if(!S_ISDIR(st.st_mode))return -1;
    now=time(NULL);tm_=localtime(&now);if(!tm_)return -1;
    strftime(stamp,sizeof(stamp),"%Y%m%d-%H%M%S",tm_);
    slug_from_title(title,slug,sizeof(slug));
    if(snprintf(path,sizeof(path),"%s/%s_%s.md",plans_dir,stamp,slug)>=(int)sizeof(path))return -1;
    /* Second-resolution stamp can collide within one turn; disambiguate. */
    while(access(path,F_OK)==0&&suffix<100){
        if(snprintf(path,sizeof(path),"%s/%s_%s-%d.md",plans_dir,stamp,slug,suffix)>=(int)sizeof(path))return -1;
        suffix++;
    }
    f=fopen(path,"w");
    if(!f)return -1;
    fprintf(f,"---\nstatus: %s\narchived_at: %s",status,stamp);
    if(tm_)fprintf(f," (%04d-%02d-%02d %02d:%02d)",tm_->tm_year+1900,tm_->tm_mon+1,tm_->tm_mday,tm_->tm_hour,tm_->tm_min);
    fprintf(f,")\ntitle: %s\n---\n\n",title?title:"(untitled)");
    fputs(body,f);
    fclose(f);
    {char tb[192];snprintf(tb,sizeof(tb),"archived %s plan \"%s\" to .vibesolaris/plans/",status,title?title:"(untitled)");
     vs_trace(c,"project-plan-archived",tb);}
    return 0;
}

void vs_project_state_sync(VSContext *c){
    char dir[VS_MAX_PATH],path[VS_MAX_PATH+32];
    FILE *f;int i,all_complete=1;
    char *old=NULL;char old_title[VS_PLAN_TITLE_MAX];int old_has_tasks=0,old_incomplete=0;
    if(!c)return;
    if(c->subagent_depth>0)return; /* subagent workflows never touch the project plan file */
    if(!vs_workflow_authorized(&c->workflow)||c->workflow.task_count<=0)return;
    for(i=0;i<c->workflow.task_count;i++)if(c->workflow.tasks[i].status!=VS_TASK_COMPLETED)all_complete=0;
    if(project_dir(c,dir,sizeof(dir),0,1)!=0)return;
    if(snprintf(path,sizeof(path),"%s/plan.md",dir)>=(int)sizeof(path))return;
    /* Archive before overwrite: a plan that just completed is stored as the
       new (completed) body; a plan replaced by a differently-titled one while
       still incomplete is stored as the old (abandoned) body.  A completed
       plan under the same title was already archived at completion time. */
    old=read_file(path,128U*1024U);
    if(old){
        summarize_plan_file(old,old_title,sizeof(old_title),&old_has_tasks,&old_incomplete);
        if(old_has_tasks&&old_title[0]){
            if(old_incomplete&&strcmp(old_title,c->workflow.title)!=0)
                archive_plan(c,dir,"superseded",old_title,old);
            else if(old_incomplete&&all_complete&&strcmp(old_title,c->workflow.title)==0){
                char *new_body=NULL;size_t new_body_len=0;FILE *ms=open_memstream(&new_body,&new_body_len);
                if(ms){write_plan_body(ms,&c->workflow,1);fclose(ms);
                    if(new_body)archive_plan(c,dir,"completed",c->workflow.title,new_body);
                    free(new_body);}
            }
        }
    }
    free(old);
    f=fopen(path,"w");
    if(!f){vs_trace(c,"project-state","could not write .vibesolaris/plan.md");return;}
    write_plan_body(f,&c->workflow,all_complete);
    fclose(f);
}

/* List the plan history: archived plans (status + title parsed from each
   file's header) followed by the current plan.md state.  Caller frees. */
char *vs_project_plans_list(const VSContext *c){
    char dir[VS_MAX_PATH],plans_dir[VS_MAX_PATH],path[VS_MAX_PATH+64];
    char *out;size_t cap=8192,pos=0;
    DIR *dp;struct dirent *de;
    struct stat st;
    if(!c)return NULL;
    out=(char*)malloc(cap);if(!out)return NULL;
    pos+=snprintf(out+pos,cap-pos,"Plan history (.vibesolaris/plans/)\n");
    if(project_dir(c,dir,sizeof(dir),0,0)==0){
        if(snprintf(plans_dir,sizeof(plans_dir),"%s/plans",dir)>=(int)sizeof(plans_dir))plans_dir[0]=0;
        if(plans_dir[0]&&stat(plans_dir,&st)==0&&S_ISDIR(st.st_mode)&&(dp=opendir(plans_dir))){
            int count=0;
            while((de=readdir(dp))){
                FILE *pf;char line[256],status[32]="?",title[128]="";int in_fm=0,dashes=0;
                if(de->d_name[0]=='.')continue;
                if(!strstr(de->d_name,".md"))continue;
                if(snprintf(path,sizeof(path),"%s/%s",plans_dir,de->d_name)>=(int)sizeof(path))continue;
                pf=fopen(path,"r");
                if(!pf)continue;
                while(fgets(line,sizeof(line),pf)&&dashes<2){
                    if(line[0]=='-'&&line[1]=='-'&&line[2]=='-'){dashes++;in_fm=(dashes==1);continue;}
                    if(!in_fm)continue;
                    if(!strncmp(line,"status: ",8)){snprintf(status,sizeof(status),"%s",line+8);status[strcspn(status,"\r\n")]=0;}
                    else if(!strncmp(line,"title: ",7)){snprintf(title,sizeof(title),"%s",line+7);title[strcspn(title,"\r\n")]=0;}
                }
                fclose(pf);
                pos+=snprintf(out+pos,cap-pos,"  [%s] %s — %s\n",status,de->d_name,title[0]?title:"(untitled)");
                count++;
            }
            closedir(dp);
            if(!count)pos+=snprintf(out+pos,cap-pos,"  (no archived plans yet)\n");
        } else pos+=snprintf(out+pos,cap-pos,"  (no archived plans yet)\n");
        /* Current plan state. */
        if(snprintf(path,sizeof(path),"%s/plan.md",dir)<(int)sizeof(path)){
            char *body=read_file(path,64U*1024U);
            if(body){
                char title[VS_PLAN_TITLE_MAX];int has_tasks,incomplete;
                summarize_plan_file(body,title,sizeof(title),&has_tasks,&incomplete);
                if(has_tasks)
                    pos+=snprintf(out+pos,cap-pos,"\nCurrent plan (.vibesolaris/plan.md): \"%s\" — %s\n",
                        title,incomplete?"in progress":"completed");
                free(body);
            }
        }
    }
    return out;
}

/* Restore a stored plan into the workflow once per session.  Skipped when a
   plan is already accepted, when the stored plan is fully complete (nothing
   to resume), or when parsing fails. */
static void restore_plan(VSContext *c){
    char dir[VS_MAX_PATH],path[VS_MAX_PATH+32];
    char *buf,*p;VSTaskRecord tasks[VS_MAX_PLAN_TASKS];int n=0,state_seen=0,tasks_seen=0,all_complete=1;
    char title[VS_PLAN_TITLE_MAX];title[0]=0;
    if(!c||c->subagent_depth>0)return;
    if(vs_workflow_authorized(&c->workflow))return;
    if(project_dir(c,dir,sizeof(dir),0,0)!=0)return;
    if(snprintf(path,sizeof(path),"%s/plan.md",dir)>=(int)sizeof(path))return;
    buf=read_file(path,128U*1024U);
    if(!buf)return;
    p=buf;
    while(*p){
        char line[1024];size_t ll=0;
        while(p[0]&&p[0]!='\n'&&ll<sizeof(line)-1)line[ll++]=*p++;
        line[ll]=0;if(p[0]=='\n')p++;
        if(!strncmp(line,"title: ",7)){snprintf(title,sizeof(title),"%s",line+7);continue;}
        if(!strncmp(line,"state: ",7)){state_seen=1;continue;}
        if(!strcmp(line,"tasks:")){tasks_seen=1;continue;}
        if(!tasks_seen||!isdigit((unsigned char)line[0]))continue;
        {char *f1=strchr(line,'|');if(!f1)continue;*f1=0;
         {char *f2=strchr(f1+1,'|');if(!f2)continue;*f2=0;
          {char *f3=strchr(f2+1,'|');if(!f3)continue;*f3=0;
           {char *f4=strchr(f3+1,'|');if(!f4)continue;*f4=0;
            if(n>=VS_MAX_PLAN_TASKS)break;
            {VSTaskRecord *t=&tasks[n];char *ep;
             memset(t,0,sizeof(*t));
             t->id=(int)strtol(line,&ep,10);if(ep==line||*ep)continue;
             t->parent_id=(int)strtol(f1+1,&ep,10);if(ep==f1+1||*ep)continue;
             if(!strcmp(f2+1,"-"))t->dependency_count=0;
             else{char *d=f2+1;while(*d&&t->dependency_count<VS_MAX_TASK_DEPS){long dep=strtol(d,&ep,10);if(ep==d||dep<=0)break;t->dependencies[t->dependency_count++]=(int)dep;if(*ep==',')d=ep+1;else break;}}
             t->status=(VSTaskStatus)task_status_from_name(f3+1);
             snprintf(t->title,sizeof(t->title),"%s",f4+1);
             if(t->title[0])n++;
             if(t->status!=VS_TASK_COMPLETED)all_complete=0;
            }}}}
    }
    }
    free(buf);
    if(!state_seen||!tasks_seen||n<=0||!title[0])return;
    if(all_complete)return; /* nothing to resume */
    if(vs_workflow_set_plan(&c->workflow,title,tasks,n)!=0)return;
    if(vs_workflow_accept(&c->workflow)!=0)return;
    {char tb[160];snprintf(tb,sizeof(tb),"restored accepted plan \"%s\" (%d tasks) from .vibesolaris/plan.md",title,n);
     vs_trace(c,"project-plan-restored",tb);}
}

/* Build a one-shot context note summarizing the most recent plan, for
   injection into the conversation when a saved session is resumed.  Reads
   the live .vibesolaris/plan.md first; when it is absent or fully complete
   (nothing pending), falls back to the newest archive in plans/ so the
   resumed session still knows what was last worked on.  Returns 0 and fills
   `out` when a note was produced, -1 when there is no plan context at all. */
int vs_project_plan_context_note(const VSContext *c,char *out,size_t cap){
    char dir[VS_MAX_PATH],path[VS_MAX_PATH+64];
    char title[VS_PLAN_TITLE_MAX];
    int has_tasks=0,incomplete=0;
    char *body;
    size_t pos;
    if(!c||!out||!cap)return -1;
    out[0]=0;
    if(project_dir(c,dir,sizeof(dir),0,0)!=0)return -1;
    if(snprintf(path,sizeof(path),"%s/plan.md",dir)>=(int)sizeof(path))return -1;
    body=read_file(path,64U*1024U);
    if(body){
        const char *q=body;int tasks_seen=0,total=0,done=0;
        char pending[1024];size_t pl=0;
        summarize_plan_file(body,title,sizeof(title),&has_tasks,&incomplete);
        pending[0]=0;
        /* Count tasks and collect pending titles in one pass. */
        while(*q){
            char line[1024];size_t ll=0;
            while(q[0]&&q[0]!='\n'&&ll<sizeof(line)-1)line[ll++]=*q++;
            line[ll]=0;if(q[0]=='\n')q++;
            if(!strcmp(line,"tasks:")){tasks_seen=1;continue;}
            if(!tasks_seen||!isdigit((unsigned char)line[0]))continue;
            total++;
            {const char *s=strchr(line,'|');
             s=s?strchr(s+1,'|'):NULL;
             s=s?strchr(s+1,'|'):NULL;
             if(s&&strncmp(s+1,"completed|",10)==0)done++;
             else if(s){
                 /* pending task: append its title */
                 const char *t=strchr(s+1,'|');
                 size_t tl;
                 if(t&&t[1]){
                     if(pl&&pl<sizeof(pending)-3){pending[pl++]=';';pending[pl++]=' ';pending[pl]=0;}
                     if(pl>=sizeof(pending)-1)break;
                     tl=strcspn(t+1,"\r\n");
                     if(tl>sizeof(pending)-pl-1)tl=sizeof(pending)-pl-1;
                     memcpy(pending+pl,t+1,tl);pl+=tl;pending[pl]=0;
                 }
             }}
        }
        free(body);
        if(has_tasks&&title[0]){
            pos=snprintf(out,cap,"[Session resumed - plan context] Stored plan \"%s\" (%d of %d tasks completed",title,done,total);
            if(incomplete&&pending[0]&&pos<cap)
                pos+=snprintf(out+pos,cap-pos,"; still pending: %s",pending);
            if(pos<cap)
                pos+=snprintf(out+pos,cap-pos,"). %s",incomplete?
                    "The stored plan is restored automatically when you send the next request.":
                    "The plan is fully complete; ask the user whether to build on it or start something new.");
            (void)pos;
            return 0;
        }
    }
    /* Fall back to the newest archive in plans/. */
    if(snprintf(path,sizeof(path),"%s/plans",dir)>=(int)sizeof(path))return -1;
    {DIR *dp;struct dirent *de;const char *best=NULL;
     struct stat st;
     char newest[VS_MAX_PATH+64];newest[0]=0;
     if(stat(path,&st)==0&&S_ISDIR(st.st_mode)&&(dp=opendir(path))){
         while((de=readdir(dp))){
             if(de->d_name[0]=='.')continue;
             if(!strstr(de->d_name,".md"))continue;
             if(!best||strcmp(de->d_name,best)>0)best=de->d_name;
         }
         closedir(dp);
         if(best)snprintf(newest,sizeof(newest),"%s/%s",path,best);
     }
     if(!newest[0])return -1;
     {FILE *pf=fopen(newest,"r");char line[256],status[32]="archived",ftitle[128]="";
      int in_hdr=0,dashes=0;
      if(!pf)return -1;
      while(fgets(line,sizeof(line),pf)&&dashes<2){
          if(line[0]=='-'&&line[1]=='-'&&line[2]=='-'){dashes++;in_hdr=(dashes==1);continue;}
          if(!in_hdr)continue;
          if(!strncmp(line,"status: ",8)){snprintf(status,sizeof(status),"%s",line+8);status[strcspn(status,"\r\n")]=0;}
          else if(!strncmp(line,"title: ",7)){snprintf(ftitle,sizeof(ftitle),"%s",line+7);ftitle[strcspn(ftitle,"\r\n")]=0;}
      }
      fclose(pf);
      snprintf(out,cap,"[Session resumed - plan context] Most recent plan \"%s\" (%s, archived in .vibesolaris/plans/). No plan is pending; ask the user if they want to continue it or start something new.",ftitle[0]?ftitle:"(untitled)",status);
      return 0;}}
}

void vs_project_state_refresh(VSContext *c){
    if(!c)return;
    load_memory(c);
    if(!c->project_plan_restored){
        c->project_plan_restored=1;
        restore_plan(c);
    }
}

/* ---- sessions log ---- */

static void one_line(char *dst,size_t cap,const char *src,size_t max){
    size_t i,n=0;
    if(!dst||!cap){return;}
    dst[0]=0;
    if(!src)return;
    n=strlen(src);if(n>max)n=max;
    if(n>cap-1)n=cap-1;
    for(i=0;i<n;i++){char ch=src[i];if(ch=='\n'||ch=='\r'||ch=='\t')ch=' ';dst[i]=ch;}
    dst[n]=0;
}

void vs_project_state_log_turn(VSContext *c,const char *user,const char *answer,int rounds){
    char dir[VS_MAX_PATH],path[VS_MAX_PATH+40];
    FILE *f;time_t now;struct tm *tm_;char day[32],clock_[16];
    char req[192],out[288];const char *outcome;
    if(!c||c->subagent_depth>0)return;
    if(!user||!answer)return;
    if(project_dir(c,dir,sizeof(dir),1,1)!=0)return;
    now=time(NULL);tm_=localtime(&now);
    if(!tm_)return;
    strftime(day,sizeof(day),"%Y-%m-%d",tm_);
    strftime(clock_,sizeof(clock_),"%H:%M",tm_);
    if(snprintf(path,sizeof(path),"%s/sessions/%s.md",dir,day)>=(int)sizeof(path))return;
    one_line(req,sizeof(req),user,160);
    one_line(out,sizeof(out),answer,240);
    outcome=strstr(answer,"[[VS_FINAL]]")?"final":
            (!strncmp(answer,"The agent stopped",17)||!strncmp(answer,"The provider",12)||!strncmp(answer,"Stopped by user",15)?"error":"info");
    f=fopen(path,"a");
    if(!f)return;
    fprintf(f,"## %s | rounds=%d | in=%lu out=%lu | %s\n",clock_,rounds,
        (unsigned long)c->conversation_input_tokens,(unsigned long)c->conversation_output_tokens,outcome);
    fprintf(f,"REQUEST: %s\n",req);
    fprintf(f,"OUTCOME: %s\n\n",out);
    fclose(f);
}
