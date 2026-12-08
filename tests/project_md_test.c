/* SPDX-License-Identifier: Unlicense */
/* Cross-agent project instruction file loading.
 *
 * vs_load_agent_md / vs_load_claude_md must honour the neighbouring coding
 * agents' conventions (AGENTS.md, GEMINI.md, .cursorrules, .windsurfrules,
 * Copilot instructions) plus .txt forms and case variants, with
 * first-match-wins priority per slot, so a project authored for another
 * agent is picked up instead of re-onboarded from scratch. */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails=0;
static char root[512];

#define CHECK(c,m) do{ if(!(c)){fprintf(stderr,"FAIL: %s\n",m);fails++;} else printf("ok: %s\n",m);}while(0)

/* Real file reading, mirroring util.c's vs_read_file. */
char *vs_read_file(const char *path) {
    FILE *f=fopen(path,"rb"); long n; char *b;
    if(!f) return NULL;
    if(fseek(f,0,SEEK_END)!=0){fclose(f);return NULL;}
    n=ftell(f); if(n<0 || n>VS_MAX_TEXT*16){fclose(f);return NULL;}
    rewind(f); b=(char*)malloc((size_t)n+1); if(!b){fclose(f);return NULL;}
    if(n && fread(b,1,(size_t)n,f)!=(size_t)n){free(b);fclose(f);return NULL;}
    b[n]=0; fclose(f); return b;
}

void vs_refresh_cache_key(VSContext *ctx){(void)ctx;}

static void put(const char *name,const char *content){
    char p[VS_MAX_PATH];
    FILE *f;
    /* create nested parent directories segment by segment */
    snprintf(p,sizeof(p),"%s",name);
    {char *slash=p;
     while((slash=strchr(slash,'/'))!=NULL){
        *slash=0;
        if(mkdir(p,0700)!=0&&access(p,F_OK)!=0)return;
        *slash='/';
        slash++;}}
    f=fopen(p,"w");
    if(!f)return;
    fputs(content,f);
    fclose(f);
}

static void fresh_dir(VSContext *c,const char *tag){
    static int seq=0;
    snprintf(c->cwd,sizeof(c->cwd),"%s/%s-%d",root,tag,seq++);
    if(mkdir(c->cwd,0700)!=0&&access(c->cwd,F_OK)!=0){fprintf(stderr,"setup failed\n");exit(2);}
    if(chdir(c->cwd)!=0){fprintf(stderr,"chdir failed\n");exit(2);} /* put() writes here, never the repo */
}

int main(void){
    VSContext c;
    snprintf(root,sizeof(root),"/tmp/vibesolaris-project-md-%ld",(long)getpid());
    if(mkdir(root,0700)!=0)return 2;

    /* 1. AGENTS.md (plural, the most common cross-agent form) is picked up. */
    memset(&c,0,sizeof(c));fresh_dir(&c,"agents");
    put("AGENTS.md","agents-md-content");
    CHECK(vs_load_agent_md(&c)==0,"AGENTS.md loads");
    CHECK(!strcmp(c.agent_md,"agents-md-content"),"AGENTS.md content lands in agent_md");

    /* 2. AGENT.md beats AGENTS.md when both exist (native form wins). */
    memset(&c,0,sizeof(c));fresh_dir(&c,"both");
    put("AGENTS.md","plural");put("AGENT.md","singular");
    vs_load_agent_md(&c);
    CHECK(!strcmp(c.agent_md,"singular"),"AGENT.md has priority over AGENTS.md");

    /* 3. .txt form is a fallback when no .md exists. */
    memset(&c,0,sizeof(c));fresh_dir(&c,"txt");
    put("AGENTS.txt","agents-txt-content");
    CHECK(vs_load_agent_md(&c)==0,"AGENTS.txt loads as fallback");
    CHECK(!strcmp(c.agent_md,"agents-txt-content"),"AGENTS.txt content lands in agent_md");

    /* 4. Uppercase variant works (case-sensitive filesystems). */
    memset(&c,0,sizeof(c));fresh_dir(&c,"case");
    put("AGENT.MD","uppercase-content");
    CHECK(vs_load_agent_md(&c)==0,"AGENT.MD (uppercase) loads");
    CHECK(!strcmp(c.agent_md,"uppercase-content"),"uppercase variant content lands in agent_md");

    /* 5. claude slot: native CLAUDE.md wins over other agents' files. */
    memset(&c,0,sizeof(c));fresh_dir(&c,"claude-pri");
    put("CLAUDE.md","claude-wins");put("GEMINI.md","gemini-loses");
    vs_load_claude_md(&c);
    CHECK(!strcmp(c.claude_md,"claude-wins"),"CLAUDE.md has priority over GEMINI.md");

    /* 6. GEMINI.md fallback. */
    memset(&c,0,sizeof(c));fresh_dir(&c,"gemini");
    put("GEMINI.md","gemini-content");
    CHECK(vs_load_claude_md(&c)==0,"GEMINI.md loads as fallback");
    CHECK(!strcmp(c.claude_md,"gemini-content"),"GEMINI.md content lands in claude_md");

    /* 7. .cursorrules fallback. */
    memset(&c,0,sizeof(c));fresh_dir(&c,"cursor");
    put(".cursorrules","cursor-content");
    CHECK(vs_load_claude_md(&c)==0,".cursorrules loads as fallback");
    CHECK(!strcmp(c.claude_md,"cursor-content"),".cursorrules content lands in claude_md");

    /* 8. Copilot instructions fallback (nested path). */
    memset(&c,0,sizeof(c));fresh_dir(&c,"copilot");
    put(".github/copilot-instructions.md","copilot-content");
    CHECK(vs_load_claude_md(&c)==0,".github/copilot-instructions.md loads as fallback");
    CHECK(!strcmp(c.claude_md,"copilot-content"),"copilot instructions land in claude_md");

    /* 9. Missing files: -1 and empty slots.  HOME is pointed at an empty
       directory so a global instruction file on the test machine cannot
       satisfy the fallback and mask the empty case. */
    memset(&c,0,sizeof(c));fresh_dir(&c,"home-empty");
    if(mkdir("home-empty",0700)!=0)return 2;
    setenv("HOME",c.cwd,1);
    {char hcwd[512];snprintf(hcwd,sizeof(hcwd),"%s/home-empty",c.cwd);
     setenv("HOME",hcwd,1);}
    memset(&c,0,sizeof(c));fresh_dir(&c,"none");
    CHECK(vs_load_agent_md(&c)==-1,"no agent file returns -1");
    CHECK(vs_load_claude_md(&c)==-1,"no instruction file returns -1");
    CHECK(c.agent_md[0]==0&&c.claude_md[0]==0,"slots are empty when nothing is found");

    /* 10. AtomCode fallback (.atomcode.md / ATOMCODE.md). */
    memset(&c,0,sizeof(c));fresh_dir(&c,"atomcode");
    put("ATOMCODE.md","atomcode-content");
    CHECK(vs_load_claude_md(&c)==0,"ATOMCODE.md loads as fallback");
    CHECK(!strcmp(c.claude_md,"atomcode-content"),"AtomCode content lands in claude_md");

    /* 11. DSH-style local overlay (CLAUDE.local.md). */
    memset(&c,0,sizeof(c));fresh_dir(&c,"local");
    put("CLAUDE.local.md","local-overlay-content");
    CHECK(vs_load_claude_md(&c)==0,"CLAUDE.local.md loads as fallback");
    CHECK(!strcmp(c.claude_md,"local-overlay-content"),"local overlay content lands in claude_md");

    /* 12. Cursor rule directory: .md and .mdc files concatenated. */
    memset(&c,0,sizeof(c));fresh_dir(&c,"cursorrules");
    put(".cursor/rules/style.md","# Style\n\nuse british english");
    put(".cursor/rules/tests.mdc","# Tests\n\nalways run tests");
    CHECK(vs_load_claude_md(&c)==0,".cursor/rules loads as a concatenated fallback");
    CHECK(strstr(c.claude_md,"style.md")!=NULL,"first rule file named in the concatenation");
    CHECK(strstr(c.claude_md,"british english")!=NULL,".md rule content present");
    CHECK(strstr(c.claude_md,"tests.mdc")!=NULL,".mdc rule file included");
    CHECK(strstr(c.claude_md,"always run tests")!=NULL,".mdc rule content present");

    /* 13. Project file beats per-agent global file under $HOME. */
    memset(&c,0,sizeof(c));fresh_dir(&c,"home-pri");
    setenv("HOME",c.cwd,1);
    {char hcwd[512];
     snprintf(hcwd,sizeof(hcwd),"%s/.claude",c.cwd);
     if(mkdir(hcwd,0700)!=0)return 2;
     chdir(hcwd);
     put("CLAUDE.md","global-claude");
     chdir(c.cwd);
     put("CLAUDE.md","project-claude");
     vs_load_claude_md(&c);
     CHECK(!strcmp(c.claude_md,"project-claude"),"project CLAUDE.md beats ~/.claude/CLAUDE.md");}

    /* 14. Per-agent global files under $HOME are the last-resort fallback. */
    memset(&c,0,sizeof(c));fresh_dir(&c,"home-fallback");
    setenv("HOME",c.cwd,1);
    {char hcwd[512];
     snprintf(hcwd,sizeof(hcwd),"%s/.kimi-code",c.cwd);
     if(mkdir(hcwd,0700)!=0)return 2;
     chdir(hcwd);
     put("AGENTS.md","kimi-global-agents");
     chdir(c.cwd);
     CHECK(vs_load_claude_md(&c)==0,"~/.kimi-code/AGENTS.md loads as last-resort fallback");
     CHECK(!strcmp(c.claude_md,"kimi-global-agents"),"Kimi Code global content lands in claude_md");}

    /* 15. JetBrains Junie: .junie/AGENTS.md picked up by the agent slot. */
    memset(&c,0,sizeof(c));fresh_dir(&c,"junie");
    put(".junie/AGENTS.md","junie-agents-content");
    CHECK(vs_load_agent_md(&c)==0,".junie/AGENTS.md loads in the agent slot");
    CHECK(!strcmp(c.agent_md,"junie-agents-content"),".junie/AGENTS.md content lands in agent_md");

    /* 16. Native AGENTS.md still beats Junie's file when both exist. */
    memset(&c,0,sizeof(c));fresh_dir(&c,"junie-pri");
    put("AGENTS.md","native-wins");put(".junie/AGENTS.md","junie-loses");
    vs_load_agent_md(&c);
    CHECK(!strcmp(c.agent_md,"native-wins"),"AGENTS.md has priority over .junie/AGENTS.md");

    /* 17. Junie playbook/guidelines fallbacks in both instruction slots. */
    memset(&c,0,sizeof(c));fresh_dir(&c,"junie-playbook");
    put(".junie/playbook.md","playbook-content");
    CHECK(vs_load_agent_md(&c)==0,".junie/playbook.md loads as fallback");
    CHECK(!strcmp(c.agent_md,"playbook-content"),".junie/playbook.md content lands in agent_md");
    memset(&c,0,sizeof(c));fresh_dir(&c,"junie-guidelines");
    put(".junie/guidelines.md","guidelines-content");
    CHECK(vs_load_claude_md(&c)==0,".junie/guidelines.md loads in the claude slot");
    CHECK(!strcmp(c.claude_md,"guidelines-content"),".junie/guidelines.md content lands in claude_md");

    /* 18. Junie rule directory: .junie/rules/*.md concatenated. */
    memset(&c,0,sizeof(c));fresh_dir(&c,"junie-rules");
    put(".junie/rules/style.md","# Junie style\n\nuse junie rules");
    CHECK(vs_load_agent_md(&c)==0,".junie/rules loads as a concatenated fallback");
    CHECK(strstr(c.agent_md,"style.md")!=NULL,"junie rule file named in the concatenation");
    CHECK(strstr(c.agent_md,"use junie rules")!=NULL,"junie rule content present");

    /* 19. Per-agent global fallback: ~/.junie/AGENTS.md is last resort. */
    memset(&c,0,sizeof(c));fresh_dir(&c,"junie-home");
    setenv("HOME",c.cwd,1);
    {char hcwd[512];
     snprintf(hcwd,sizeof(hcwd),"%s/.junie",c.cwd);
     if(mkdir(hcwd,0700)!=0)return 2;
     chdir(hcwd);
     put("AGENTS.md","junie-global-agents");
     chdir(c.cwd);
     CHECK(vs_load_agent_md(&c)==0,"~/.junie/AGENTS.md loads as last-resort fallback");
     CHECK(!strcmp(c.agent_md,"junie-global-agents"),"Junie global content lands in agent_md");}

    /* Restore HOME so nothing else in the process observes the sandbox. */
    unsetenv("HOME");

    if(fails){printf("Result: %d test(s) failed\n",fails);return 1;}
    printf("Result: all tests passed\n");
    return 0;
}
