/* SPDX-License-Identifier: Unlicense */
/* Conversation persistence: save/restore of the user-visible history so a
   session can be continued after the program exits (vibesolaris --resume,
   or the /resume and /conversations TUI commands).
 *
 * Files live in ~/.vibesolaris/conversations/<id>.jsonl where <id> is a
 * stable per-working-directory identifier, so each project remembers its own
 * conversation.  Records are real JSON with escaped strings — the previous
 * implementation wrote raw text into JSON strings, so any quote or newline
 * in a message corrupted the file and every restore silently lost data. */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

static void conversation_dir(char *out, size_t cap)
{
    const char *home = getenv("HOME");
    if (home) snprintf(out, cap, "%s/.vibesolaris/conversations", home);
    else snprintf(out, cap, "/tmp/vibesolaris_conversations");
}

/* mkdir -p for the two-level ~/.vibesolaris/conversations path (the parent may
   not exist on a fresh machine or in tests). */
static void conversation_mkdir(char *dir, size_t cap)
{
    char parent[VS_MAX_PATH];
    char *slash;
    conversation_dir(dir, cap);
    snprintf(parent, sizeof(parent), "%s", dir);
    slash = strrchr(parent, '/');
    if (slash) { *slash = 0; mkdir(parent, 0700); }
    mkdir(dir, 0700);
}

static char *dupstr(const char *s){size_t n=s?strlen(s):0;char *p=(char*)malloc(n+1);if(!p)return NULL;if(n)memcpy(p,s,n);p[n]=0;return p;}

/* Validate the UTF-8 sequence starting at s[i]; mirrors util.c. conversation.c
   must link without util.o in the agent tests, so this stays self-contained. */
static int conv_utf8_seq_valid(const unsigned char *s,size_t n,size_t i,size_t *adv){
    unsigned char c=s[i];size_t need,j;unsigned long cp;
    if(c<0x80){*adv=1;return 1;}
    if(c>=0xC2&&c<=0xDF){need=1;cp=c&0x1F;}
    else if(c>=0xE0&&c<=0xEF){need=2;cp=c&0x0F;}
    else if(c>=0xF0&&c<=0xF4){need=3;cp=c&0x07;}
    else return 0;
    if(i+need>=n)return 0;
    for(j=1;j<=need;j++){
        if((s[i+j]&0xC0)!=0x80)return 0;
        cp=(cp<<6)|(unsigned long)(s[i+j]&0x3F);
    }
    if(need==1){if(cp<0x80)return 0;}
    else if(need==2){if(cp<0x800||cp>0xFFFF||(cp>=0xD800&&cp<=0xDFFF))return 0;}
    else{if(cp<0x10000||cp>0x10FFFF)return 0;}
    *adv=need+1;return 1;
}
static char *conv_utf8_sanitize(const char *s){
    size_t i=0,n,adv,used=0;char *o;
    static const char rep[4]={(char)0xEF,(char)0xBF,(char)0xBD,0};
    if(!s)return dupstr("");
    n=strlen(s);
    o=(char*)malloc(3*n+1);if(!o)return NULL;
    while(i<n){
        if(((unsigned char)s[i])<0x80){o[used++]=s[i++];continue;}
        if(conv_utf8_seq_valid((const unsigned char*)s,n,i,&adv)){memcpy(o+used,s+i,adv);used+=adv;i+=adv;}
        else{memcpy(o+used,rep,3);used+=3;i++;}
    }
    o[used]=0;return o;
}

/* Self-contained JSON string escaper (same output as vs_json_escape in
   util.c, but conversation.c must link without util.o in the agent tests).
   Sanitizes invalid UTF-8 and escapes raw C0 control bytes as \u00XX: strict
   gateways reject either in a request body, and a persisted conversation
   carrying such bytes would break every resumed request. */
static char *conv_json_escape(const char *s){
    size_t i,n=2,cap; char *o,*p,*cl;
    if(!s)return dupstr("");
    cl=conv_utf8_sanitize(s);if(!cl)return NULL;s=cl;
    for(i=0;s[i];i++){unsigned char ch=(unsigned char)s[i];
        n += (ch=='"'||ch=='\\'||ch=='\n'||ch=='\r'||ch=='\t')?2:(ch<0x20?6:1);}
    cap=n+1;o=(char*)malloc(cap);if(!o){free(cl);return NULL;}p=o;
    for(i=0;s[i];i++){
        unsigned char ch=(unsigned char)s[i];
        switch(ch){
            case '"': *p++='\\';*p++='"';break;
            case '\\':*p++='\\';*p++='\\';break;
            case '\n':*p++='\\';*p++='n';break;
            case '\r':*p++='\\';*p++='r';break;
            case '\t':*p++='\\';*p++='t';break;
            default:
                if(ch<0x20){static const char hexd[]="0123456789abcdef";*p++='\\';*p++='u';*p++='0';*p++='0';*p++=hexd[ch>>4];*p++=hexd[ch&15];}
                else *p++=s[i];
        }
    }
    *p=0;free(cl);return o;
}

/* Stable per-project conversation id: basename of the working directory plus
   an FNV-1a hash of the full path (so /a/app and /b/app do not collide and
   no raw path separators end up in the file name). */
void vs_conversation_id_for_cwd(const char *cwd, char *out, size_t cap)
{
    unsigned long long h = 1469598103934665603ULL;
    const char *base;
    size_t i;
    if (!out || !cap) return;
    out[0] = 0;
    if (!cwd || !*cwd) cwd = ".";
    for (i = 0; cwd[i]; i++) { h ^= (unsigned char)cwd[i]; h *= 1099511628211ULL; }
    base = strrchr(cwd, '/');
    base = base ? base + 1 : cwd;
    if (!*base) base = "root";
    { char safe[48]; size_t n = 0;
      for (i = 0; base[i] && n < sizeof(safe) - 1; i++) {
          char ch = base[i];
          if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
              (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.') safe[n++] = ch;
          else safe[n++] = '_';
      }
      safe[n] = 0;
      snprintf(out, cap, "%s-%016llx", safe, (unsigned long long)h);
    }
}

int vs_conversation_save(VSContext *ctx, const char *id)
{
    char dir[VS_MAX_PATH], path[VS_MAX_PATH];
    FILE *f;
    int i;
    char *esc;
    if (!ctx || !id || !*id) return -1;
    conversation_mkdir(dir, sizeof(dir));
    snprintf(path, sizeof(path), "%s/%s.jsonl", dir, id);
    f = fopen(path, "w");
    if (!f) return -1;
    fprintf(f, "{\"type\":\"checkpoint\",\"data\":");
    esc = conv_json_escape(ctx->agent_checkpoint ? ctx->agent_checkpoint : "");
    fprintf(f, "\"%s\"}\n", esc ? esc : "");
    free(esc);
    for (i = 0; i < ctx->history_count; i++) {
        esc = conv_json_escape(ctx->history[i].content ? ctx->history[i].content : "");
        fprintf(f, "{\"type\":\"history\",\"role\":\"%s\",\"content\":\"%s\"}\n",
                ctx->history[i].role, esc ? esc : "");
        free(esc);
    }
    for (i = 0; i < ctx->agent_history_count; i++) {
        esc = conv_json_escape(ctx->agent_history[i].content ? ctx->agent_history[i].content : "");
        fprintf(f, "{\"type\":\"agent_history\",\"role\":\"%s\",\"content\":\"%s\"}\n",
                ctx->agent_history[i].role, esc ? esc : "");
        free(esc);
    }
    fclose(f);
    return 0;
}

/* Extract the value of a JSON string field (escape-aware: the value ends at
   the first UNESCAPED quote) and unescape it in place into a freshly
   allocated buffer. */
static char *extract_json_string(const char *line, const char *key)
{
    const char *p = strstr(line, key);
    const char *end;
    size_t n;
    char *raw, *o, *q;
    if (!p) return NULL;
    p += strlen(key);
    if (*p != '"') return NULL;
    p++;
    /* Find the UNESCAPED closing quote — values may contain \" sequences,
       so the last quote on the line is not necessarily ours (a non-final
       field such as "type" is followed by more quoted fields). */
    end = p;
    while (*end) {
        if (*end == '\\' && end[1]) { end += 2; continue; }
        if (*end == '"') break;
        end++;
    }
    if (*end != '"' || end <= p) return NULL;
    n = (size_t)(end - p);
    raw = (char*)malloc(n + 1);
    if (!raw) return NULL;
    memcpy(raw, p, n); raw[n] = 0;
    o = raw; q = raw;
    while (*q) {
        if (*q == '\\' && q[1]) {
            q++;
            switch (*q) {
                case 'n': *o++ = '\n'; break;
                case 'r': *o++ = '\r'; break;
                case 't': *o++ = '\t'; break;
                case 'b': *o++ = '\b'; break;
                case 'f': *o++ = '\f'; break;
                case '/': *o++ = '/'; break;
                case '\\': *o++ = '\\'; break;
                case '"': *o++ = '"'; break;
                case 'u':
                    /* Minimal \uXXXX: preserve ASCII BMP chars, else U+FFFD. */
                    if (q[1] && q[2] && q[3] && q[4]) {
                        unsigned v = 0; int k, ok = 1;
                        for (k = 1; k <= 4; k++) {
                            char c = q[k];
                            v <<= 4;
                            if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
                            else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
                            else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
                            else { ok = 0; break; }
                        }
                        if (ok && v < 0x80) { *o++ = (char)v; q += 4; }
                        else { *o++ = (char)0xef; *o++ = (char)0xbf; *o++ = (char)0xbd; q += 4; }
                    } else *o++ = 'u';
                    break;
                default: *o++ = *q; break;
            }
            q++;
        } else *o++ = *q++;
    }
    *o = 0;
    return raw;
}

int vs_conversation_load(VSContext *ctx, const char *id)
{
    char dir[VS_MAX_PATH], path[VS_MAX_PATH];
    FILE *f;
    char line[VS_MAX_TEXT];
    int restored = 0;
    if (!ctx || !id || !*id) return -1;
    conversation_dir(dir, sizeof(dir));
    snprintf(path, sizeof(path), "%s/%s.jsonl", dir, id);
    f = fopen(path, "r");
    if (!f) return -1;
    while (fgets(line, sizeof(line), f)) {
        char *type, *role, *content;
        if (!strstr(line, "\"type\":\"")) continue;
        type = extract_json_string(line, "\"type\":");
        if (!type) continue;
        if (!strcmp(type, "history")) {
            role = extract_json_string(line, "\"role\":");
            content = extract_json_string(line, "\"content\":");
            if (role && content && (strstr(role, "\n") == NULL)) {
                vs_history_add(ctx, role, content);
                restored++;
            }
            free(role); free(content);
        } else if (!strcmp(type, "agent_history")) {
            role = extract_json_string(line, "\"role\":");
            content = extract_json_string(line, "\"content\":");
            if (role && content && (strstr(role, "\n") == NULL) &&
                ctx->agent_history_count < VS_MAX_AGENT_HISTORY) {
                VSHistoryMessage *m = &ctx->agent_history[ctx->agent_history_count];
                strncpy(m->role, role, sizeof(m->role) - 1);
                m->role[sizeof(m->role) - 1] = 0;
                m->content = content;
                m->bytes = strlen(content);
                ctx->agent_history_bytes += m->bytes;
                ctx->agent_history_count++;
                content = NULL; /* ownership transferred */
                restored++;
            }
            free(role); free(content);
        } else if (!strcmp(type, "checkpoint")) {
            content = extract_json_string(line, "\"data\":");
            if (content) {
                free(ctx->agent_checkpoint);
                ctx->agent_checkpoint = content;
            }
        }
        free(type);
    }
    fclose(f);
    { char tb[96]; snprintf(tb, sizeof(tb), "restored %d message(s) from conversation %s", restored, id);
      vs_trace(ctx, "conversation-restored", tb); }
    return 0;
}

char *vs_conversation_list(int max_lines)
{
    char dir[VS_MAX_PATH];
    DIR *dp;
    struct dirent *de;
    char buf[VS_MAX_TEXT];
    int pos = 0, count = 0;
    conversation_dir(dir, sizeof(dir));
    dp = opendir(dir);
    if (!dp) return dupstr("(no saved conversations)");
    while ((de = readdir(dp)) != NULL && count < max_lines) {
        if (de->d_name[0] == '.') continue;
        if (strstr(de->d_name, ".jsonl")) {
            int id_len = (int)(strlen(de->d_name) - 6);
            if (id_len <= 0) continue;
            pos += snprintf(buf + pos, sizeof(buf) - (size_t)pos, "%.*s\n", id_len, de->d_name);
            if ((size_t)pos >= sizeof(buf) - 64) break;
            count++;
        }
    }
    if (count == 0) {
        closedir(dp);
        return dupstr("(no saved conversations)");
    }
    closedir(dp);
    buf[pos] = 0;
    return dupstr(buf);
}

int vs_conversation_delete(const char *id)
{
    char dir[VS_MAX_PATH], path[VS_MAX_PATH];
    if (!id || !*id) return -1;
    conversation_dir(dir, sizeof(dir));
    snprintf(path, sizeof(path), "%s/%s.jsonl", dir, id);
    return unlink(path);
}
