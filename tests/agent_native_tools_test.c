/* SPDX-License-Identifier: Unlicense */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int chats=0,batch_seen=0,range_seen=0,persisted=0;
static char root[512],file1[640],file2[640];
static char *d(const char*s){size_t n=strlen(s);char*p=(char*)malloc(n+1);if(p)memcpy(p,s,n+1);return p;}
static char *read_all(const char *p){FILE*f=fopen(p,"rb");long n;char*b;if(!f)return NULL;fseek(f,0,SEEK_END);n=ftell(f);rewind(f);b=(char*)malloc((size_t)n+1);if(!b){fclose(f);return NULL;}if(n)fread(b,1,(size_t)n,f);b[n]=0;fclose(f);return b;}
char *vs_chat(VSContext*c,const char*p){char b[2048];if(c->agent_history_count>1)p=c->agent_history[c->agent_history_count-1].content;chats++;
    if(chats==1){snprintf(b,sizeof(b),"[[VS_TOOL list task_id=\"1\" path=\"%s\" depth=\"1\" limit=\"20\"]]\n[[VS_TOOL search task_id=\"1\" path=\"%s\" query=\"needle\" limit=\"20\"]]",root,root);return d(b);}
    if(chats==2){if(strstr(p,"BATCH_TOOL_RESULT")&&strstr(p,"needle")&&strstr(p,"a.txt")&&strstr(p,"b.txt"))batch_seen=1;snprintf(b,sizeof(b),"[[VS_TOOL read task_id=\"1\" path=\"%s\" start_line=\"2\" max_lines=\"1\"]]",file1);return d(b);}
    if(chats==3){if(strstr(p,"lines 2-2")&&strstr(p,"needle is here")&&!strstr(p,"first line\nthird line"))range_seen=1;return d("[[VS_TOOL todo task_id=\"1\" items=\"first|second\"]]");}
    if(chats==4){if(!strstr(p,"OK: todo list updated"))return d("[[VS_FINAL]]todo create failed");return d("[[VS_TOOL todo task_id=\"1\" index=\"1\" status=\"completed\"]]");}
    if(chats==5){if(!strstr(p,"OK: todo item updated")||c->todo.item_count!=2||c->todo.items[0].status!=VS_TODO_STATUS_COMPLETED)return d("[[VS_FINAL]]todo update failed");return d("[[VS_TOOL plan_task_complete task_id=\"1\"]]");}
    if(chats==6){return d("[[VS_FINAL]]native tools ok");}
    return d("[[VS_FINAL]]unexpected");}
void vs_trace(VSContext*c,const char*k,const char*x){(void)c;(void)k;(void)x;}void vs_trace_clear(VSContext*c){(void)c;}int vs_mcp_refresh_all(VSContext*c,int f){(void)c;(void)f;return 0;}char*vs_mcp_call(VSContext*c,const char*s,const char*t,const char*a){(void)c;(void)s;(void)t;(void)a;return d("mcp");}
char*vs_compact_text_limit(const char*s,size_t z,const char*r){size_t n;if(!s)return d("");(void)r;n=strlen(s);if(n<=z)return d(s);{char*p=(char*)malloc(z+1);memcpy(p,s,z);p[z]=0;return p;}}
void vs_history_add(VSContext*c,const char*r,const char*x){(void)c;(void)r;(void)x;persisted++;}char*vs_cached_read_file(VSContext*c,const char*p){(void)c;return read_all(p);}int vs_attach(VSContext*c,const char*p){(void)c;(void)p;return 0;}int vs_is_image_path(const char*p){(void)p;return 1;}void vs_cache_invalidate(VSContext*c,const char*p){(void)c;(void)p;}int vs_write_file(const char*p,const char*t){FILE*f=fopen(p,"wb");if(!f)return -1;fputs(t,f);fclose(f);return 0;}const char*vs_command_shell_name(void){return "/bin/sh";}char*vs_run_command_ctx(VSContext*c,const char*cmd,int*st){(void)c;(void)cmd;*st=0;return d("");}char*vs_run_command(const char*cmd,int*st){return vs_run_command_ctx(NULL,cmd,st);}int vs_cancel_requested(const VSContext*c){(void)c;return 0;}

/* Stubs for optional agent-integrated project/web tools; these lifecycle tests
   exercise the agent state machine, not the graph or network implementations. */
static char *optional_tool_stub_text(const char *s){size_t n=strlen(s);char *p=(char*)malloc(n+1);if(p)memcpy(p,s,n+1);return p;}
char *vs_web_search(VSContext*c,const char*q,int n){(void)c;(void)q;(void)n;return optional_tool_stub_text("web");}
char *vs_web_fetch(VSContext*c,const char*u,size_t n){(void)c;(void)u;(void)n;return optional_tool_stub_text("page");}
int vs_graph_build(VSContext*c,const char*r,VSGraphMode m,VSGraph*g){(void)c;(void)r;if(g){memset(g,0,sizeof(*g));g->mode=m;}return 0;}
char *vs_graph_summary(const VSGraph*g,int n){(void)g;(void)n;return optional_tool_stub_text("graph");}

/* Subagent isolation helpers used by agent.c; no state to release in this test. */
void vs_history_clear(VSContext *c){(void)c;}
void vs_cache_clear(VSContext *c){(void)c;}
int main(void){VSContext c;char*out;FILE*f;snprintf(root,sizeof(root),"/tmp/vibesolaris-native-%ld",(long)getpid());mkdir(root,0700);snprintf(file1,sizeof(file1),"%s/a.txt",root);snprintf(file2,sizeof(file2),"%s/b.txt",root);f=fopen(file1,"w");fputs("first line\nneedle is here\nthird line\n",f);fclose(f);f=fopen(file2,"w");fputs("other needle\n",f);fclose(f);memset(&c,0,sizeof(c));vs_workflow_init(&c.workflow);c.workflow.mode=VS_MODE_AUTO;{VSTaskRecord task;memset(&task,0,sizeof(task));task.id=1;strcpy(task.title,"Inspect test files");if(vs_workflow_set_plan(&c.workflow,"Native tools test",&task,1)!=0||vs_workflow_accept(&c.workflow)!=0)return 1;}out=vs_agent_turn(&c,"inspect these files and finish the task");printf("out=%s chats=%d batch=%d range=%d persisted=%d\n",out?out:"(null)",chats,batch_seen,range_seen,persisted);unlink(file1);unlink(file2);rmdir(root);if(!out||strcmp(out,"native tools ok")||chats!=6||!batch_seen||!range_seen||persisted!=2){free(out);return 1;}free(out);return 0;}

/* Stub for util.c (agent tests do not link it). */
char *vs_shell_quote(const char *s){const char *p;size_t n=2;char *o,*w;if(!s)s="";for(p=s;*p;p++)n+=(*p=='\'')?4:1;o=(char*)malloc(n+1);if(!o)return NULL;w=o;*w++='\'';for(p=s;*p;p++){if(*p=='\''){memcpy(w,"'\\''",4);w+=4;}else *w++=*p;}*w++='\'';*w=0;return o;}
