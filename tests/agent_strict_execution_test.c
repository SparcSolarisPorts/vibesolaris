/* SPDX-License-Identifier: Unlicense */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int chats=0,runs=0,scenario=0,resume_seen=0;
static char last_command[128];
static char *d(const char*s){size_t n=strlen(s);char*p=(char*)malloc(n+1);memcpy(p,s,n+1);return p;}
char *vs_chat(VSContext*c,const char*p){(void)c;(void)p;chats++;
 if(scenario==1)return d("[[VS_TOOL run task_id=\"1\" cmd=\"printf first\"]]");
 if(scenario==9){if(chats==2)return d("[[VS_TOOL run task_id=\"1\" cmd=\"printf second\"]]");if(chats<4)return d("[[VS_TOOL run task_id=\"1\" cmd=\"printf first\"]]");return d("[[VS_FINAL]]replay blocked");}
 if(scenario==4){if(chats==1)return d("Still investigating.");return d("[[VS_NEED_USER question=\"Ready?\"]]");}
 if(scenario==3){if(chats==1)return d("[[VS_TOOL run task_id=\"1\" cmd=\"printf first\"]]\n[[VS_TOOL run task_id=\"1\" cmd=\"printf broken\"");if(chats==2)return d("[[VS_TOOL run task_id=\"1\" cmd=\"printf repaired\"]]");return d("[[VS_NEED_USER question=\"Ready?\"]]");}
 if(scenario==2){if(chats==1)return d("[[VS_TOOL run task_id=\"1\" cmd=\"printf first\"]]");return d("Still thinking about the next step.");}
 if(scenario==5)return d("I'll inspect the repository now.");
 if(scenario==6){if(strstr(p,"RESUME DISCIPLINE"))resume_seen=1;if(chats==1)return d("[[VS_TOOL run task_id=\"1\" cmd=\"printf resumed\"]]");return d("[[VS_FINAL]]resumed ok");}
 if(scenario==7){if(strstr(p,"RESUME DISCIPLINE"))resume_seen=1;return d("[[VS_TOOL unknown value=\"x\" task_id=\"1\"]]");}
 if(scenario==8){if(strstr(p,"RESUME DISCIPLINE"))resume_seen=1;if(chats==1)return d("[[VS_TOOL run task_id=\"1\" cmd=\"printf fixed\"]]");return d("[[VS_FINAL]]fixed ok");}
 if(chats==1)return d("[[VS_TOOL run task_id=\"1\" cmd=\"printf first\"]]");
 if(chats==2)return d("I am still investigating this state and have not finished yet.");
 if(chats==3)return d("[[VS_TOOL run task_id=\"1\" cmd=\"printf second\"]]");
 if(chats==4)return d("[[VS_TOOL plan_task_complete task_id=\"1\" summary=\"Actions verified\"]]");
 return d("[[VS_FINAL]]complete");}
void vs_trace(VSContext*c,const char*k,const char*x){(void)c;fprintf(stderr,"[%s] %s\n",k,x);}void vs_trace_clear(VSContext*c){(void)c;}
int vs_mcp_refresh_all(VSContext*c,int f){(void)c;(void)f;return 0;}char*vs_mcp_call(VSContext*c,const char*s,const char*t,const char*a){(void)c;(void)s;(void)t;(void)a;return d("mcp");}
char*vs_compact_text_limit(const char*s,size_t z,const char*r){(void)z;(void)r;return d(s?s:"");}void vs_history_add(VSContext*c,const char*r,const char*x){(void)c;(void)r;(void)x;}
char*vs_cached_read_file(VSContext*c,const char*p){(void)c;(void)p;return d("file");}int vs_attach(VSContext*c,const char*p){(void)c;(void)p;return 0;}int vs_is_image_path(const char*p){(void)p;return 1;}void vs_cache_invalidate(VSContext*c,const char*p){(void)c;(void)p;}int vs_write_file(const char*p,const char*t){(void)p;(void)t;return 0;}
const char *vs_command_shell_name(void){return "/bin/sh";}char*vs_run_command(const char*cmd,int*st){runs++;snprintf(last_command,sizeof(last_command),"%s",cmd);*st=0;return d(strstr(cmd,"second")?"second":"first");}
char*vs_run_command_ctx(VSContext*c,const char*cmd,int*st){(void)c;return vs_run_command(cmd,st);}int vs_cancel_requested(const VSContext*c){(void)c;return 0;}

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
int main(void){VSContext c;char*out;VSTaskRecord task;memset(&c,0,sizeof(c));vs_workflow_init(&c.workflow);memset(&task,0,sizeof(task));task.id=1;strcpy(task.title,"Authorized test actions");if(vs_workflow_set_plan(&c.workflow,"Strict execution test",&task,1)!=0||vs_workflow_accept(&c.workflow)!=0)return 1;out=vs_agent_turn(&c,"ok sounds good, do all that");printf("%s chats=%d runs=%d\n",out,chats,runs);if(strcmp(out,"complete")||chats!=5||runs!=2)return 1;free(out);memset(&c,0,sizeof(c));vs_workflow_init(&c.workflow);if(vs_workflow_set_plan(&c.workflow,"Repeated action test",&task,1)!=0||vs_workflow_accept(&c.workflow)!=0)return 1;chats=runs=0;scenario=1;out=vs_agent_turn(&c,"fix the repeated action");if(!out||!strstr(out,"That exact mutation batch already ran this turn; it was not repeated.")||chats!=1+VS_MAX_NO_MARKER_RECOVERIES||runs!=1){free(out);return 2;}free(out);memset(&c,0,sizeof(c));vs_workflow_init(&c.workflow);if(vs_workflow_set_plan(&c.workflow,"No progress test",&task,1)!=0||vs_workflow_accept(&c.workflow)!=0)return 1;chats=runs=0;scenario=2;out=vs_agent_turn(&c,"implement the requested change");if(!out||!strstr(out,"no [[VS_TOOL]]/[[VS_MCP]]/[[VS_FINAL]] marker")||chats!=1+VS_MAX_NO_MARKER_RECOVERIES||runs!=1){free(out);return 3;}free(out);
 memset(&c,0,sizeof(c));vs_workflow_init(&c.workflow);if(vs_workflow_set_plan(&c.workflow,"Malformed recovery",&task,1)!=0||vs_workflow_accept(&c.workflow)!=0)return 1;chats=runs=0;scenario=3;out=vs_agent_turn(&c,"continue");if(!out||strcmp(out,"Ready?")||chats!=3||runs!=1||strcmp(last_command,"printf repaired")){free(out);return 4;}free(out);
 memset(&c,0,sizeof(c));vs_workflow_init(&c.workflow);if(vs_workflow_set_plan(&c.workflow,"Short continuation",&task,1)!=0||vs_workflow_accept(&c.workflow)!=0)return 1;chats=runs=0;scenario=4;out=vs_agent_turn(&c,"continue");if(!out||strcmp(out,"Ready?")||chats!=2||runs!=0){free(out);return 5;}free(out);memset(&c,0,sizeof(c));vs_workflow_init(&c.workflow);c.workflow.mode=VS_MODE_AUTO;chats=runs=0;scenario=5;out=vs_agent_turn(&c,"tell me about P1");if(!out||!strstr(out,"no [[VS_TOOL]]/[[VS_MCP]]/[[VS_FINAL]] marker")||chats!=VS_MAX_NO_MARKER_RECOVERIES||runs!=0){free(out);return 6;}free(out);if(!c.agent_stalled_on_narration)return 7;memset(&task,0,sizeof(task));task.id=1;strcpy(task.title,"Resume actions");if(vs_workflow_set_plan(&c.workflow,"Resume test",&task,1)!=0||vs_workflow_accept(&c.workflow)!=0)return 8;chats=runs=0;scenario=6;out=vs_agent_turn(&c,"ok");if(!out||strcmp(out,"resumed ok")||!resume_seen||runs!=1){free(out);return 9;}free(out);memset(&c,0,sizeof(c));vs_workflow_init(&c.workflow);memset(&task,0,sizeof(task));task.id=1;strcpy(task.title,"Retry actions");if(vs_workflow_set_plan(&c.workflow,"Malformed stall test",&task,1)!=0||vs_workflow_accept(&c.workflow)!=0)return 10;chats=runs=0;scenario=7;out=vs_agent_turn(&c,"do the work");if(!out||!strstr(out,"recovery attempt")||chats!=1+VS_MAX_MALFORMED_RECOVERIES||runs!=0||!c.agent_stalled_on_malformed){free(out);return 11;}free(out);chats=runs=0;resume_seen=0;scenario=8;out=vs_agent_turn(&c,"try again");if(!out||strcmp(out,"fixed ok")||!resume_seen||runs!=1){free(out);return 12;}free(out);chats=runs=0;scenario=9;out=vs_agent_turn(&c,"continue");if(!out||strcmp(out,"replay blocked")||chats!=4||runs!=2){free(out);return 13;}free(out);return 0;}

/* Stub for util.c (agent tests do not link it). */
char *vs_shell_quote(const char *s){const char *p;size_t n=2;char *o,*w;if(!s)s="";for(p=s;*p;p++)n+=(*p=='\'')?4:1;o=(char*)malloc(n+1);if(!o)return NULL;w=o;*w++='\'';for(p=s;*p;p++){if(*p=='\''){memcpy(w,"'\\''",4);w+=4;}else *w++=*p;}*w++='\'';*w=0;return o;}
