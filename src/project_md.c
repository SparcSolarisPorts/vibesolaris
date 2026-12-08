/* SPDX-License-Identifier: Unlicense */
/* Project instruction file loading with cross-agent fallbacks.
 *
 * Projects are authored for many different coding agents.  VibeSolaris
 * honours AGENT.md / CLAUDE.md natively, and picks up the neighbouring
 * conventions (AGENTS.md, GEMINI.md, QWEN.md, .cursorrules, .cursor/rules,
 * JetBrains Junie's .junie/AGENTS.md + playbook.md + guidelines.md +
 * rules/, Copilot instructions, ...) plus .txt forms and case variants so
 * an existing project can be continued instead of onboarded from scratch.
 * Case variants matter on case-sensitive filesystems (Solaris, Linux).
 *
 * Lookup order per slot: project files (first match wins) -> Cursor-style
 * and Junie-style rule directories (concatenated) -> per-agent global
 * files under $HOME (first match wins). */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>

/* Read the first existing file among names[], each relative to base.
   Returns 0 and fills dest on success, -1 otherwise. */
static int load_first_relative(VSContext *ctx,const char *base,const char *const *names,int count,char *dest,size_t cap) {
    int i;
    for(i=0;i<count;i++){
        char p[VS_MAX_PATH];
        char *s;
        if(!base||strlen(base)+strlen(names[i])+2>=sizeof(p))continue;
        snprintf(p,sizeof(p),"%s/%s",base,names[i]);
        s=vs_read_file(p);
        if(s){
            strncpy(dest,s,cap-1);
            dest[cap-1]=0;
            free(s);
            vs_refresh_cache_key(ctx);
            return 0;
        }
    }
    return -1;
}

/* Cursor-style rule directories: many small rule files that together form
   the project's instructions.  Concatenate up to max_files files (each
   truncated to per_file_cap) with a header naming the source file. */
static int load_rule_dir_concat(VSContext *ctx,const char *base,const char *subdir,char *dest,size_t cap,int max_files,size_t per_file_cap) {
    char dir[VS_MAX_PATH];
    DIR *d;
    struct dirent *de;
    int files=0;
    size_t used=0;
    if(!base||strlen(base)+strlen(subdir)+2>=sizeof(dir))return -1;
    snprintf(dir,sizeof(dir),"%s/%s",base,subdir);
    d=opendir(dir);
    if(!d)return -1;
    dest[0]=0;
    while((de=readdir(d))!=NULL&&files<max_files){
        size_t nl=strlen(de->d_name);
        const char *ext;
        char p[VS_MAX_PATH];
        char *s;
        size_t sl;
        if(nl<4||de->d_name[0]=='.')continue;
        ext=de->d_name+nl-3;
        if((strcmp(ext,".md")!=0&&strcmp(ext,"mdc")!=0))continue;
        if(strlen(dir)+nl+2>=sizeof(p))continue;
        snprintf(p,sizeof(p),"%s/%s",dir,de->d_name);
        s=vs_read_file(p);
        if(!s)continue;
        sl=strlen(s);
        if(sl>per_file_cap)sl=per_file_cap;
        if(used+sl+nl+64>=cap){free(s);break;}
        used+=(size_t)snprintf(dest+used,cap-used,"\n--- Rule file: %s/%s ---\n",subdir,de->d_name);
        memcpy(dest+used,s,sl);used+=sl;
        if(dest[used-1]!='\n')dest[used++]='\n';
        dest[used]=0;
        free(s);
        files++;
    }
    closedir(d);
    if(files==0){dest[0]=0;return -1;}
    vs_refresh_cache_key(ctx);
    return 0;
}

static int scan_instruction_files(VSContext *ctx,
                                  const char *const *proj_names,int proj_count,
                                  const char *rule_subdir,const char *rule_subdir2,
                                  const char *const *home_names,int home_count,
                                  char *dest,size_t cap) {
    const char *home=getenv("HOME");
    if(load_first_relative(ctx,ctx->cwd,proj_names,proj_count,dest,cap)==0)return 0;
    if(rule_subdir&&load_rule_dir_concat(ctx,ctx->cwd,rule_subdir,dest,cap,8,8*1024)==0)return 0;
    if(rule_subdir2&&load_rule_dir_concat(ctx,ctx->cwd,rule_subdir2,dest,cap,8,8*1024)==0)return 0;
    if(load_first_relative(ctx,home,home_names,home_count,dest,cap)==0)return 0;
    dest[0]=0;
    vs_refresh_cache_key(ctx);
    return -1;
}

int vs_load_agent_md(VSContext *ctx) {
    static const char *const proj[]={
        "AGENT.md","AGENT.MD","AGENTS.md","AGENTS.MD",
        "AGENT.txt","AGENT.TXT","AGENTS.txt","AGENTS.TXT",
        /* DSH-style local overlays */
        "AGENTS.local.md","AGENT.local.md",
        /* JetBrains Junie conventions (.junie/ directory layout). */
        ".junie/AGENTS.md",".junie/playbook.md",".junie/guidelines.md"
    };
    static const char *const home[]={
        ".agents/AGENTS.md",
        ".junie/AGENTS.md"
    };
    return scan_instruction_files(ctx,proj,(int)(sizeof(proj)/sizeof(proj[0])),NULL,".junie/rules",home,(int)(sizeof(home)/sizeof(home[0])),ctx->agent_md,sizeof(ctx->agent_md));
}

int vs_load_claude_md(VSContext *ctx) {
    static const char *const proj[]={
        "CLAUDE.md","CLAUDE.MD","CLAUDE.txt","CLAUDE.TXT",
        /* Other coding agents' instruction files, as fallbacks. */
        "GEMINI.md","GEMINI.MD","GEMINI.txt","GEMINI.TXT",
        "QWEN.md","QWEN.MD","QWEN.txt","QWEN.TXT",
        "KIMI.md","KIMI.MD","KIMI.txt","KIMI.TXT",
        ".atomcode.md","ATOMCODE.md","ATOMCODE.MD",
        "CONTEXT.md",
        ".cursorrules",".windsurfrules",
        ".github/copilot-instructions.md",
        /* DSH/Claude-style local overlays */
        "CLAUDE.local.md",
        /* JetBrains Junie conventions (.junie/ directory layout). */
        ".junie/AGENTS.md",".junie/playbook.md",".junie/guidelines.md"
    };
    static const char *const home[]={
        /* Per-agent global instruction files, lowest priority. */
        ".claude/CLAUDE.md",
        ".codex/AGENTS.md",
        ".config/opencode/AGENTS.md",
        ".kimi-code/AGENTS.md",
        ".gemini/GEMINI.md",
        ".junie/AGENTS.md"
    };
    return scan_instruction_files(ctx,proj,(int)(sizeof(proj)/sizeof(proj[0])),".cursor/rules",".junie/rules",home,(int)(sizeof(home)/sizeof(home[0])),ctx->claude_md,sizeof(ctx->claude_md));
}
