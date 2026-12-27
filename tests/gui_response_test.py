#!/usr/bin/env python3
"""Headless production GUI response and thinking-panel regressions; no X server required."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / "src/gui.c").read_text()

def function(signature):
    start = source.index(signature)
    return source[start:source.index("\n}", start) + 2] + "\n"

harness = r'''
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#define UI_ROLE_USER 0
#define UI_ROLE_ASSISTANT 1
#define UI_ROLE_TRACE 2
#define SEL_MESSAGE 1
#define VS_WORKFLOW_AWAITING_ACCEPT 7
#define pthread_join(t,r) ((void)(t),(void)(r),0)
#define pthread_mutex_lock(m) ((void)(m),0)
#define pthread_mutex_unlock(m) ((void)(m),0)
typedef struct {
    int role, collapsed, layout_valid, strip;
    char *text; size_t text_len, text_cap;
    char summary[256]; unsigned long trace_steps;
    int trace_models, trace_tools, trace_mcps, trace_errors;
} UIMessage;
typedef struct { int type, step; char *kind, *detail; } UIWorkerEvent;
typedef struct {
    UIMessage messages[64]; int message_count;
    int live_response_message, live_trace_message, content_gen;
    int worker_started, worker_thread, worker_lock, worker_busy;
    int worker_pipe[2], auto_scroll;
    char *worker_reply, *worker_user;
    struct { int kind, message_index; } selection;
    struct {
        struct { int phase; } workflow;
        int pending_question, question_option_count, pending_question_revision;
    } ctx;
    int pending_plan_choice, pending_question_choice, question_selected, question_revision;
    char status[512], busy_label[512];
} App;
static char *ui_dup(const char *s) { return strdup(s); }
static int chat_near_bottom(App *a) { (void)a; return 1; }
static void selection_clear(App *a) { a->selection.kind=0; }
static int add_message(App *a,int role,const char *s) {
    int i=a->message_count++; UIMessage *m=&a->messages[i];
    assert(i<64); memset(m,0,sizeof(*m)); m->role=role;
    m->text=ui_dup(s); assert(m->text); m->text_len=strlen(s); m->text_cap=m->text_len+1;
    return i;
}
static void vs_set_trace_callback(void *c,void *f,void *d) { (void)c;(void)f;(void)d; }
static void vs_set_stream_callback(void *c,void *f,void *d) { (void)c;(void)f;(void)d; }
static char *vs_protocol_strip(const char *s) { return ui_dup(s); }
static void vs_protocol_strip_init(int *s) { *s=0; }
static void vs_clear_attachments(void *c) { (void)c; }
static void vs_cancel_clear(void *c) { (void)c; }
static void vs_trace_phase(const char *k,const char *d,char *b,size_t n) {
    (void)k;(void)d;snprintf(b,n,"activity");
}
static void integration_finish_refresh(App *a,int step) { (void)a;(void)step; }
'''
functions = "".join(function(signature) for signature in [
    "static void trace_summary_message(",
    "static int begin_trace_message(",
    "static int append_trace_text(",
])
stream_stub = r'''
static void append_stream_sanitized(UIMessage *m,const char *s,size_t n) {
    (void)n; assert(append_trace_text(m,s)==0);
}
'''
functions += stream_stub
functions += "".join(function(signature) for signature in [
    "static int trace_kind_in_body(",
    "static void apply_worker_trace(",
    "static void finish_worker(",
    "static void append_narration_bubble(",
    "static void process_worker_pipe(",
])
tests = r'''
static void init(App *a) {
    memset(a,0,sizeof(*a)); a->live_response_message=a->live_trace_message=-1;
    a->worker_started=a->worker_busy=1;
    assert(pipe(a->worker_pipe)==0);
    assert(fcntl(a->worker_pipe[0],F_SETFL,O_NONBLOCK)==0);
    add_message(a,UI_ROLE_USER,"hello");
}
static void event(App *a,int type,const char *kind,const char *detail) {
    UIWorkerEvent ev={0};ev.type=type;ev.step=1;
    ev.kind=kind?ui_dup(kind):NULL;ev.detail=detail?ui_dup(detail):NULL;
    assert(write(a->worker_pipe[1],&ev,sizeof(ev))==(ssize_t)sizeof(ev));
    process_worker_pipe(a);
}
static void trace(App *a,const char *kind,const char *detail) { event(a,1,kind,detail); }
static void stream(App *a,const char *text) { event(a,3,NULL,text); }
static void finish(App *a,const char *text) { a->worker_reply=ui_dup(text);event(a,2,NULL,NULL); }
static int answers(App *a) {
    int i,n=0;for(i=0;i<a->message_count;i++)if(a->messages[i].role==UI_ROLE_ASSISTANT)n++;
    return n;
}
static void last_answer(App *a,const char *text) {
    int i;for(i=a->message_count-1;i>=0;i--)if(a->messages[i].role==UI_ROLE_ASSISTANT){
        assert(!strcmp(a->messages[i].text,text));return;
    }assert(0);
}
static void destroy(App *a) {
    int i;for(i=0;i<a->message_count;i++)free(a->messages[i].text);
    close(a->worker_pipe[0]);close(a->worker_pipe[1]);
}
static void test_trace_disclosure_state(void) {
    App a; int historical,current;
    init(&a);trace(&a,"tool-read","first turn activity");
    historical=a.live_trace_message;
    assert(historical>=0&&a.messages[historical].role==UI_ROLE_TRACE);
    assert(a.messages[historical].collapsed==1);
    /* Model the user's disclosure toggle, then complete the active turn. */
    a.messages[historical].collapsed=0;
    finish(&a,"First answer");
    assert(a.messages[historical].role==UI_ROLE_TRACE);
    assert(a.messages[historical].collapsed==0);
    /* A later worker must preserve both the earlier expanded panel and its
       own expanded panel when finish_worker refreshes every trace summary. */
    a.worker_started=a.worker_busy=1;
    add_message(&a,UI_ROLE_USER,"next turn");
    trace(&a,"tool-run","second turn activity");
    current=a.live_trace_message;
    assert(current>historical&&a.messages[current].role==UI_ROLE_TRACE);
    assert(a.messages[current].collapsed==1);
    a.messages[current].collapsed=0;
    finish(&a,"Second answer");
    assert(a.messages[historical].role==UI_ROLE_TRACE);
    assert(a.messages[current].role==UI_ROLE_TRACE);
    assert(a.messages[historical].collapsed==0);
    assert(a.messages[current].collapsed==0);
    destroy(&a);
}
static void test_header_only_trace_invalidation(void) {
    App a; int index,generation;
    init(&a);
    a.live_trace_message=begin_trace_message(&a);
    index=a.live_trace_message;
    assert(index>=0&&a.messages[index].collapsed==1);
    assert(a.messages[index].text_len==0);
    a.messages[index].layout_valid=1;
    generation=a.content_gen;
    /* model-request updates the summary, but deliberately adds no body text.
       The painted-frame generation still needs to change for its header. */
    trace(&a,"model-request","");
    assert(a.live_trace_message==index&&a.message_count==index+1);
    assert(a.messages[index].text_len==0&&a.messages[index].text[0]=='\0');
    assert(a.messages[index].layout_valid==1);
    assert(a.messages[index].trace_models==1);
    assert(strstr(a.messages[index].summary,"1 model")!=NULL);
    assert(a.content_gen>generation);
    destroy(&a);
}
int main(void) {
    App a;
    test_trace_disclosure_state();
    test_header_only_trace_invalidation();
    /* Stream, normalized narration, and canonical final are ONE answer even
       when tool activity separates them in the transcript. */
    init(&a); trace(&a,"model-request","");stream(&a,"Hello\n");stream(&a,"world");
    trace(&a,"tool-run","done");trace(&a,"narration","Hello world");
    assert(answers(&a)==1);finish(&a,"Hello\nworld");
    assert(answers(&a)==1);last_answer(&a,"Hello\nworld");destroy(&a);
    /* No-stream providers still reconcile their narration with the final. */
    init(&a);trace(&a,"model-request","");trace(&a,"narration","Hello world");
    trace(&a,"tool-output","done");finish(&a,"Hello\nworld");
    assert(answers(&a)==1);last_answer(&a,"Hello\nworld");destroy(&a);
    /* Distinct model requests retain distinct answers, without repeating
       the final response after trailing activity. */
    init(&a);trace(&a,"model-request","");stream(&a,"Checking");
    trace(&a,"narration","Checking");trace(&a,"tool-read","file");
    trace(&a,"model-request","");stream(&a,"Done");
    trace(&a,"tool-output","done");trace(&a,"narration","Done");finish(&a,"Done");
    assert(answers(&a)==2);last_answer(&a,"Done");destroy(&a);
    /* Empty stream placeholder takes narration instead of creating a row. */
    init(&a);stream(&a,"");trace(&a,"narration","Visible");finish(&a,"Visible");
    assert(answers(&a)==1);last_answer(&a,"Visible");destroy(&a);
    /* Empty final does not erase useful streamed output. */
    init(&a);stream(&a,"Visible");finish(&a,"");
    assert(answers(&a)==1);last_answer(&a,"Visible");destroy(&a);
    /* Stale ownership must never stream into a user or activity row. */
    init(&a);a.live_response_message=0;stream(&a,"Answer");finish(&a,"Answer");
    assert(!strcmp(a.messages[0].text,"hello"));assert(answers(&a)==1);destroy(&a);
    puts("GUI response ownership and thinking-panel regressions passed");return 0;
}
'''
with tempfile.TemporaryDirectory(prefix="vs-gui-response-") as directory:
    cfile = Path(directory) / "response.c"
    binary = Path(directory) / "response"
    cfile.write_text(harness + functions + tests)
    subprocess.run([os.environ.get("CC", "cc"), "-std=c99", "-Wall", "-Wextra", "-Werror", str(cfile), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
