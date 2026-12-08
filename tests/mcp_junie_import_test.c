/* SPDX-License-Identifier: Unlicense */
/* JetBrains Junie MCP config import (.junie/mcp/mcp.json).
 *
 * Junie declares MCP servers in .junie/mcp/mcp.json (project) and
 * ~/.junie/mcp/mcp.json (user) with the standard mcpServers shape.
 * VibeSolaris must pick them up on the first MCP refresh so a project
 * configured for Junie works without re-entering servers into the
 * encrypted config:
 *
 *  - stdio servers: command + args + env are folded into the shell target
 *  - http servers: url becomes an HTTP transport entry
 *  - servers already present in the encrypted config win (no duplicates)
 *  - the import is idempotent (once per context) and never persisted back
 *  - malformed JSON must not crash or add partial entries */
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

/* ---- stubs (same set as trace_concurrency_test.c) ---- */
char *vs_compact_text_limit(const char *s,size_t l,const char *r){size_t n;(void)r;if(!s)return NULL;n=strlen(s);if(n>l)n=l;{char *o=malloc(n+1);if(!o)return NULL;memcpy(o,s,n);o[n]=0;return o;}}
char *vs_http_post_ctx(VSContext *c,const char *u,const char *h[],int n,const char *b,long *s){(void)c;(void)u;(void)h;(void)n;(void)b;(void)s;return NULL;}
int vs_http_post_stream_ctx(VSContext *ctx,const char *url,const char *headers[],int nheaders,const char *body,long *status,VSHTTPChunkCallback callback,void *userdata){(void)ctx;(void)url;(void)headers;(void)nheaders;(void)body;(void)status;(void)callback;(void)userdata;return -1;}
char *vs_http_post_capture_ctx(VSContext *c,const char *u,const char *h[],int n,const char *b,long *s,char *sid,size_t sid_cap){(void)c;(void)u;(void)h;(void)n;(void)b;(void)s;if(sid_cap&&sid)sid[0]=0;return NULL;}
const char *vs_command_shell_name(void){return "sh";}
void vs_refresh_cache_key(VSContext *c){(void)c;}
char *vs_cached_read_file(VSContext *c,const char *p){(void)c;(void)p;return NULL;}
char *vs_cached_base64_file(VSContext *c,const char *p,size_t *n){(void)c;(void)p;if(n)*n=0;return NULL;}
int vs_cancel_requested(const VSContext *c){(void)c;return 0;}
int vs_persist_settings(VSContext *c){(void)c;return 0;}
int vs_open_url(const char *u){(void)u;return 1;}
const char *vs_protocol_name(VSProtocolKind p){return p==VS_PROTOCOL_ANTHROPIC?"anthropic":"openai";}
char *vs_json_escape(const char *s){size_t n=strlen(s),i,j=0;char *o=malloc(n*2+3);if(!o)return NULL;for(i=0;i<n;i++){if(s[i]=='"'||s[i]=='\\')o[j++]='\\';o[j++]=s[i];}o[j]=0;return o;}

static void put(const char *name,const char *content){
    char p[1024];
    FILE *f;
    /* create nested parent directories segment by segment; skip the empty
     * leading segment so absolute paths work too */
    snprintf(p,sizeof(p),"%s",name);
    {char *slash=p;
     while((slash=strchr(slash,'/'))!=NULL){
        *slash=0;
        if(*p&&mkdir(p,0700)!=0&&access(p,F_OK)!=0)return;
        *slash='/';
        slash++;}}
    f=fopen(p,"w");
    if(!f)return;
    fputs(content,f);
    fclose(f);
}

static int find_server(VSContext *c,const char *name){
    int i;
    for(i=0;i<c->mcp_server_count;i++)if(!strcmp(c->mcp_servers[i].name,name))return i;
    return -1;
}

int main(void){
    VSContext c;
    char dir[512],homedir[512],p[1024];
    int idx,rc;

    snprintf(root,sizeof(root),"/tmp/vibesolaris-mcp-junie-%ld",(long)getpid());
    if(mkdir(root,0700)!=0)return 2;
    snprintf(dir,sizeof(dir),"%s/proj",root);
    if(mkdir(dir,0700)!=0)return 2;
    snprintf(homedir,sizeof(homedir),"%s/home",root);
    if(mkdir(homedir,0700)!=0)return 2;

    /* Project-level .junie/mcp/mcp.json: one stdio server (command + args +
     * env) and one remote HTTP server, in the standard mcpServers shape. */
    snprintf(p,sizeof(p),"%s/.junie/mcp/mcp.json",dir);
    put(p,
        "{\n"
        "  \"mcpServers\": {\n"
        "    \"fs\": {\n"
        "      \"command\": \"npx\",\n"
        "      \"args\": [\"-y\", \"@modelcontextprotocol/server-filesystem\", \"/tmp\"],\n"
        "      \"env\": { \"API_KEY\": \"abc\", \"REGION\": \"us\" }\n"
        "    },\n"
        "    \"remote\": {\n"
        "      \"url\": \"https://mcp.example.com/sse\"\n"
        "    }\n"
        "  }\n"
        "}\n");

    /* User-level ~/.junie/mcp/mcp.json: another server, lower priority. */
    snprintf(p,sizeof(p),"%s/.junie/mcp/mcp.json",homedir);
    put(p,
        "{\n"
        "  \"mcpServers\": {\n"
        "    \"home-tool\": { \"command\": \"python3\", \"args\": [\"-m\", \"tool\"] }\n"
        "  }\n"
        "}\n");

    setenv("HOME",homedir,1);

    memset(&c,0,sizeof(c));
    snprintf(c.cwd,sizeof(c.cwd),"%s",dir);

    rc=vs_mcp_import_junie(&c);
    CHECK(rc==3,"import adds 3 servers (2 project + 1 home)");
    CHECK(c.mcp_server_count==3,"server count is 3 after import");

    idx=find_server(&c,"fs");
    CHECK(idx>=0,"stdio server imported");
    if(idx>=0){
        CHECK(c.mcp_servers[idx].transport==VS_MCP_STDIO,"fs is a stdio transport");
        CHECK(strstr(c.mcp_servers[idx].target,"API_KEY='abc'")!=NULL,"env pair folded into the target");
        CHECK(strstr(c.mcp_servers[idx].target,"npx")!=NULL,"command present in the target");
        CHECK(strstr(c.mcp_servers[idx].target,"'-y'")!=NULL,"args quoted into the target");
        CHECK(c.mcp_servers[idx].enabled==1,"imported server is enabled");
    }

    idx=find_server(&c,"remote");
    CHECK(idx>=0,"http server imported");
    if(idx>=0){
        CHECK(c.mcp_servers[idx].transport==VS_MCP_HTTP,"remote is an HTTP transport");
        CHECK(!strcmp(c.mcp_servers[idx].target,"https://mcp.example.com/sse"),"remote URL lands in the target");
    }

    idx=find_server(&c,"home-tool");
    CHECK(idx>=0,"home-level server imported");
    if(idx>=0)CHECK(strstr(c.mcp_servers[idx].target,"python3")!=NULL,"home server command present");

    /* Idempotent: a second import adds nothing. */
    rc=vs_mcp_import_junie(&c);
    CHECK(rc==0,"second import is a no-op");
    CHECK(c.mcp_server_count==3,"no duplicates after repeated import");

    /* Servers already configured in the encrypted config win: importing a
     * file with the same name must not overwrite or duplicate. */
    memset(&c,0,sizeof(c));
    snprintf(c.cwd,sizeof(c.cwd),"%s",dir);
    c.mcp_server_count=1;
    memset(&c.mcp_servers[0],0,sizeof(c.mcp_servers[0]));
    snprintf(c.mcp_servers[0].name,sizeof(c.mcp_servers[0].name),"fs");
    c.mcp_servers[0].transport=VS_MCP_STDIO;
    snprintf(c.mcp_servers[0].target,sizeof(c.mcp_servers[0].target),"preconfigured");
    c.mcp_servers[0].enabled=1;
    rc=vs_mcp_import_junie(&c);
    CHECK(rc==2,"import skips the preconfigured name");
    CHECK(c.mcp_server_count==3,"preconfigured entry kept plus the two new ones");
    idx=find_server(&c,"fs");
    CHECK(idx>=0&&!strcmp(c.mcp_servers[idx].target,"preconfigured"),"preconfigured target not overwritten");

    /* Malformed JSON: no crash, nothing imported.  Both the project and the
     * home file are malformed so neither source can satisfy the case. */
    snprintf(p,sizeof(p),"%s/.junie/mcp/mcp.json",dir);
    put(p,"{ this is not json ");
    snprintf(p,sizeof(p),"%s/.junie/mcp/mcp.json",homedir);
    put(p,"{ neither is this ");
    memset(&c,0,sizeof(c));
    snprintf(c.cwd,sizeof(c.cwd),"%s",dir);
    rc=vs_mcp_import_junie(&c);
    CHECK(rc==0,"malformed mcp.json imports nothing");
    CHECK(c.mcp_server_count==0,"malformed mcp.json adds no servers");

    unsetenv("HOME");
    {char cmd[1200];snprintf(cmd,sizeof(cmd),"rm -rf %s",root);if(system(cmd)!=0)return 2;}

    if(fails){printf("Result: %d test(s) failed\n",fails);return 1;}
    printf("Result: all tests passed\n");
    return 0;
}
