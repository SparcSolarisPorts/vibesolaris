/* SPDX-License-Identifier: Unlicense */
/* Project instruction file loading with cross-agent fallbacks.
 *
 * Projects are authored for many different coding agents.  VibeSolaris
 * honours AGENT.md / CLAUDE.md natively, and picks up the neighbouring
 * conventions (AGENTS.md, GEMINI.md, .cursorrules, .windsurfrules,
 * Copilot instructions, ...) plus .txt forms and case variants so an
 * existing project can be continued instead of onboarded from scratch.
 * Case variants matter on case-sensitive filesystems (Solaris, Linux). */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int load_first_instruction_file(VSContext *ctx,const char *const *names,int count,char *dest,size_t cap) {
    int i;
    for(i=0;i<count;i++){
        char p[VS_MAX_PATH];
        char *s;
        if(strlen(ctx->cwd)+strlen(names[i])+2>=sizeof(p))continue;
        snprintf(p,sizeof(p),"%s/%s",ctx->cwd,names[i]);
        s=vs_read_file(p);
        if(s){
            strncpy(dest,s,cap-1);
            dest[cap-1]=0;
            free(s);
            vs_refresh_cache_key(ctx);
            return 0;
        }
    }
    dest[0]=0;
    vs_refresh_cache_key(ctx);
    return -1;
}

int vs_load_agent_md(VSContext *ctx) {
    static const char *const names[]={
        "AGENT.md","AGENT.MD","AGENTS.md","AGENTS.MD",
        "AGENT.txt","AGENT.TXT","AGENTS.txt","AGENTS.TXT"
    };
    return load_first_instruction_file(ctx,names,(int)(sizeof(names)/sizeof(names[0])),ctx->agent_md,sizeof(ctx->agent_md));
}

int vs_load_claude_md(VSContext *ctx) {
    static const char *const names[]={
        "CLAUDE.md","CLAUDE.MD","CLAUDE.txt","CLAUDE.TXT",
        /* Other coding agents' instruction files, as fallbacks. */
        "GEMINI.md","GEMINI.MD","GEMINI.txt","GEMINI.TXT",
        "KIMI.md","KIMI.MD","KIMI.txt","KIMI.TXT",
        ".cursorrules",".windsurfrules",
        ".github/copilot-instructions.md"
    };
    return load_first_instruction_file(ctx,names,(int)(sizeof(names)/sizeof(names[0])),ctx->claude_md,sizeof(ctx->claude_md));
}
