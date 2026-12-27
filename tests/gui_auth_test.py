#!/usr/bin/env python3
"""Headless regressions for production GUI authentication navigation and locks."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / 'src/gui_auth.inc').read_text()

def function(signature):
    start = source.index(signature)
    return source[start:source.index('\n}', start) + 2] + '\n'

harness = r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
typedef unsigned long KeySym;
enum { AUTH_KEY, AUTH_ENDPOINT, AUTH_PROTOCOL, AUTH_PROXY, AUTH_ACCOUNT,
       AUTH_CONSOLE, AUTH_BACK, AUTH_CLOSE, AUTH_ACTION_COUNT };
enum { MODAL_NONE, MODAL_PROVIDER, MODAL_AUTH_DETAIL, MODAL_KEY, MODAL_BASE,
       MODAL_PROTOCOL, MODAL_PROXY, MODAL_ACCOUNT };
enum { VS_OAUTH_OPENAI, VS_OAUTH_CLAUDE };
enum { XK_Escape=100, XK_Return, XK_KP_Enter, XK_Left, XK_Right, XK_Up,
       XK_Down, XK_Tab, XK_ISO_Left_Tab, XK_space, ShiftMask=1 };
#define PROVIDER_COUNT 3
static const char *provider_names[]={"openai","claude","custom"};
static const char *provider_labels[]={"OpenAI","Anthropic","Custom"};
typedef struct { struct { char name[64], api_key[64], base_url[128]; } provider; } Context;
typedef struct {
    int modal,worker_busy,provider_sel,auth_focus,oauth_provider;
    struct { int active,provider; } oauth_flow;
    Context ctx; char status[512];
} App;
static int saved, changed, allow_protocol=1, has_account=1;
static int auth_can_switch_protocol(const App *a) {(void)a; return allow_protocol;}
static int auth_has_account(const App *a) {(void)a; return has_account;}
static const char *auth_console_url(const App *a) {(void)a; return "https://example.test";}
static int vs_set_provider(Context *c,const char *name) {
    changed++; snprintf(c->provider.name,sizeof(c->provider.name),"%s",name); return 0;
}
static int vs_persist_settings(Context *c) {(void)c; saved++; return 0;}
static void open_modal(App *a,int modal,const char *initial) {(void)initial; a->modal=modal;}
'''
tests = r'''
int main(void) {
    App a={0}; strcpy(a.ctx.provider.name,"openai");
    a.modal=MODAL_PROVIDER;
    auth_select_provider(&a,-1); auth_select_provider(&a,PROVIDER_COUNT);
    assert(!changed && !saved);
    /* Reopening is read-only navigation in every busy/flow combination. */
    for (int busy=0; busy<=1; busy++) {
        for (int active=0; active<=1; active++) {
            a.worker_busy=busy; a.oauth_flow.active=active;
            a.oauth_flow.provider=VS_OAUTH_OPENAI; a.oauth_provider=VS_OAUTH_CLAUDE;
            a.modal=MODAL_PROVIDER;
            auth_select_provider(&a,0);
            assert(a.modal==MODAL_AUTH_DETAIL && a.provider_sel==0);
            assert(!changed && !saved && !strcmp(a.ctx.provider.name,"openai"));
            assert(a.oauth_flow.active==active && a.oauth_flow.provider==VS_OAUTH_OPENAI);
            assert(a.oauth_provider==VS_OAUTH_CLAUDE);
        }
    }
    a.modal=MODAL_PROVIDER;
    a.worker_busy=1; auth_select_provider(&a,1);
    assert(!changed && !saved && !strcmp(a.ctx.provider.name,"openai"));
    assert(a.modal==MODAL_PROVIDER);
    a.worker_busy=0; a.oauth_flow.active=1; auth_select_provider(&a,1);
    assert(!changed && !saved && a.modal==MODAL_PROVIDER);
    assert(!strcmp(a.ctx.provider.name,"openai"));
    assert(a.oauth_flow.active && a.oauth_flow.provider==VS_OAUTH_OPENAI);
    assert(a.oauth_provider==VS_OAUTH_CLAUDE);
    /* Back / Enter must leave Account reachable without redirecting the login. */
    a.provider_sel=0;
    assert(auth_key(&a,XK_Return,0)==1 && a.modal==MODAL_AUTH_DETAIL);
    auth_activate(&a,AUTH_ACCOUNT);
    assert(a.modal==MODAL_ACCOUNT && a.oauth_provider==VS_OAUTH_OPENAI);
    assert(a.oauth_flow.active && a.oauth_flow.provider==VS_OAUTH_OPENAI);
    assert(!changed && !saved);
    /* Canonical aliases also reopen without mutating a live flow. */
    strcpy(a.ctx.provider.name,"anthropic"); a.modal=MODAL_PROVIDER;
    auth_select_provider(&a,1);
    assert(a.modal==MODAL_AUTH_DETAIL && a.provider_sel==1);
    assert(!changed && !saved && !strcmp(a.ctx.provider.name,"anthropic"));
    assert(a.oauth_flow.active && a.oauth_flow.provider==VS_OAUTH_OPENAI);
    strcpy(a.ctx.provider.name,"openai");
    a.oauth_flow.active=0; auth_select_provider(&a,1);
    assert(changed==1 && saved==1 && a.modal==MODAL_AUTH_DETAIL);
    assert(a.provider_sel==1 && a.auth_focus==AUTH_KEY);
    a.worker_busy=1; auth_activate(&a,AUTH_KEY); assert(a.modal==MODAL_AUTH_DETAIL);
    auth_activate(&a,AUTH_BACK); assert(a.modal==MODAL_PROVIDER);
    a.modal=MODAL_AUTH_DETAIL; a.worker_busy=0; a.oauth_flow.active=1;
    auth_activate(&a,AUTH_ENDPOINT); assert(a.modal==MODAL_AUTH_DETAIL);
    /* Account reopening follows the active flow, not the displayed provider. */
    strcpy(a.ctx.provider.name,"openai"); a.oauth_flow.provider=VS_OAUTH_CLAUDE;
    auth_activate(&a,AUTH_ACCOUNT);
    assert(a.modal==MODAL_ACCOUNT && a.oauth_provider==VS_OAUTH_CLAUDE);
    a.oauth_flow.active=0; auth_activate(&a,AUTH_ACCOUNT);
    assert(a.oauth_provider==VS_OAUTH_OPENAI);
    a.modal=MODAL_AUTH_DETAIL; a.auth_focus=AUTH_ENDPOINT; allow_protocol=0;
    assert(auth_key(&a,XK_Tab,0)==1 && a.auth_focus==AUTH_PROXY);
    auth_key(&a,XK_Escape,0); assert(a.modal==MODAL_PROVIDER);
    a.provider_sel=0; auth_key(&a,XK_ISO_Left_Tab,0); assert(a.provider_sel==PROVIDER_COUNT-1);
    auth_key(&a,XK_Escape,0); assert(a.modal==MODAL_NONE);
    a.modal=MODAL_AUTH_DETAIL; has_account=0; auth_activate(&a,AUTH_ACCOUNT);
    assert(a.modal==MODAL_AUTH_DETAIL);
    a.worker_busy=1; auth_activate(&a,AUTH_CLOSE); assert(a.modal==MODAL_NONE);
    puts("GUI authentication navigation and lock regressions passed");
    return 0;
}
'''
functions = '\n'.join(function(s) for s in (
    'static int auth_provider_index(',
    'static int auth_action_enabled(', 'static void auth_select_provider(',
    'static int auth_activate(', 'static int auth_key(',
))
with tempfile.TemporaryDirectory(prefix='vs-gui-auth-') as directory:
    cfile=Path(directory)/'gui_auth.c'
    binary=Path(directory)/'gui_auth'
    cfile.write_text(harness+functions+tests)
    subprocess.run([os.environ.get('CC','cc'),'-std=c99','-Wall','-Wextra','-Werror',str(cfile),'-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
