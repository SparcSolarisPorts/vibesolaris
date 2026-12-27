/* SPDX-License-Identifier: Unlicense */
#include "tui_stream.h"
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define VS_TUI_STREAM_MAX (128U*1024U)

void vs_tui_stream_init(VSTUIStream *stream)
{
    if(!stream)return;
    memset(stream,0,sizeof(*stream));
}

void vs_tui_stream_reset(VSTUIStream *stream)
{
    if(!stream)return;
    stream->len=0;
    stream->seen=0;
    stream->overflow=0;
    if(stream->data)stream->data[0]=0;
}

void vs_tui_stream_free(VSTUIStream *stream)
{
    if(!stream)return;
    free(stream->data);
    memset(stream,0,sizeof(*stream));
}

int vs_tui_stream_append(VSTUIStream *stream,const char *data,size_t len)
{
    size_t need,cap;
    char *p;
    if(!stream||!data||!len)return 0;
    stream->seen=1;
    if(stream->overflow)return -1;
    if(len>VS_TUI_STREAM_MAX-stream->len-1){stream->overflow=1;return -1;}
    need=stream->len+len+1;
    if(need>stream->cap){
        cap=stream->cap?stream->cap:4096U;
        while(cap<need){
            if(cap>=VS_TUI_STREAM_MAX){cap=VS_TUI_STREAM_MAX;break;}
            cap*=2;
        }
        if(cap<need){stream->overflow=1;return -1;}
        p=(char*)realloc(stream->data,cap);
        if(!p){stream->overflow=1;return -1;}
        stream->data=p;stream->cap=cap;
    }
    memcpy(stream->data+stream->len,data,len);
    stream->len+=len;stream->data[stream->len]=0;
    return 0;
}

VSTUIRenderDecision vs_tui_stream_reconcile(const VSTUIStream *stream,
                                             const char *answer,
                                             size_t *suffix_offset)
{
    size_t n;
    if(suffix_offset)*suffix_offset=0;
    if(!answer||!*answer)return VS_TUI_RENDER_FINAL;
    if(!stream||!stream->seen||stream->overflow||!stream->data)return VS_TUI_RENDER_FINAL;
    n=strlen(answer);
    if(n==stream->len&&!memcmp(answer,stream->data,n))return VS_TUI_RENDER_EXACT;
    if(n>stream->len&&!memcmp(answer,stream->data,stream->len)){
        if(suffix_offset)*suffix_offset=stream->len;
        return VS_TUI_RENDER_SUFFIX;
    }
    return VS_TUI_RENDER_FINAL;
}

const char *vs_tui_stream_select_answer(const VSTUIStream *stream,
                                        const char *answer,
                                        int cancelled)
{
    if(cancelled)return answer&&*answer?answer:"Stopped by user.";
    if(answer&&*answer)return answer;
    if(stream&&stream->seen&&!stream->overflow&&stream->data&&stream->len)
        return stream->data;
    return "(no response)";
}

void vs_tui_midline_reset(VSTUIMidLine *ml)
{
    if(!ml)return;
    ml->buf[0]=0;ml->len=0;ml->esc_state=0;
}

/* Length of valid complete UTF-8 prefix up to n bytes (drops a truncated tail). */
static size_t midline_complete_utf8(const char *s,size_t n)
{
    size_t i=0;
    while(i<n){
        unsigned char c=(unsigned char)s[i];
        size_t need=1,j;
        if(c<0x80)need=1;
        else if((c&0xE0)==0xC0)need=2;
        else if((c&0xF0)==0xE0)need=3;
        else if((c&0xF8)==0xF0)need=4;
        if(i+need>n)break;
        for(j=1;j<need;j++)if(((unsigned char)s[i+j]&0xC0)!=0x80)return i;
        i+=need;
    }
    return i;
}

int vs_tui_midline_byte(VSTUIMidLine *ml, unsigned char ch)
{
    size_t i,n;
    if(!ml)return 0;
    if(ml->esc_state==1){
        ml->esc_state=(ch=='['||ch=='O')?2:0;
        return 0;
    }
    if(ml->esc_state==2){
        /* CSI/SS3 sequence ends at a final byte in 0x40..0x7E. */
        if(ch>=0x40&&ch<=0x7E)ml->esc_state=0;
        return 0;
    }
    if(ch==27){ml->esc_state=1;return 0;}
    if(ch=='\r'||ch=='\n'){
        n=midline_complete_utf8(ml->buf,ml->len);
        ml->len=n;ml->buf[n]=0;
        i=0;while(i<n&&(ml->buf[i]==' '||ml->buf[i]=='\t'))i++;
        if(i>=n)return 0;
        ml->esc_state=0;
        return 1;
    }
    if(ch==127||ch==8){
        if(ml->len>0){
            ml->len--;
            while(ml->len>0&&((unsigned char)ml->buf[ml->len]&0xC0)==0x80)ml->len--;
            ml->buf[ml->len]=0;
        }
        return 0;
    }
    if(ch=='\t')ch=' ';
    if(ch<32)return 0;
    if(ml->len>=VS_TUI_MIDLINE_MAX)return 0;
    ml->buf[ml->len++]=(char)ch;
    ml->buf[ml->len]=0;
    return 0;
}

int vs_tui_trace_is_prose(const char *kind)
{
    return kind&&!strcmp(kind,"narration");
}

/* Copy one UTF-8 character or safe ASCII control (tab/LF handled by caller)
 * into out; replaces terminal escapes, C0/C1 controls and invalid bytes with
 * '?'.  Returns bytes written to out and advances *used. */
static size_t echo_char(const unsigned char *p,char *out,size_t *used)
{
    unsigned char c=p[0];size_t n,i;
    *used=1;
    if(c<0x80){out[0]=(char)((c>=32&&c!=127)||c=='\t')?(char)c:'?';return 1;}
    if(c<0xc2||c>0xf4){out[0]='?';return 1;}
    n=c<0xe0?2:c<0xf0?3:4;
    for(i=1;i<n;i++){if((p[i]&0xc0)!=0x80){out[0]='?';return 1;}}
    if((c==0xe0&&p[1]<0xa0)||(c==0xed&&p[1]>=0xa0)||(c==0xf0&&p[1]<0x90)||(c==0xf4&&p[1]>=0x90)){out[0]='?';return 1;}
    if(c==0xc2&&p[1]<0xa0){out[0]='?';return 1;}
    memcpy(out,p,n);*used=n;return n;
}

char *vs_tui_format_submitted_echo(const char *text)
{
    size_t len,cap,n=0,i;
    char *o;const unsigned char *p;
    if(!text)return NULL;
    len=strlen(text);
    cap=len*3+4;
    o=(char*)malloc(cap);if(!o)return NULL;
    p=(const unsigned char*)text;
    for(i=0;i<len;){
        char ch[4];size_t used=0,k,w;
        if(p[i]=='\r'){ /* swallow CR in CRLF or bare CR -> single newline */
            if(i+1<len&&p[i+1]=='\n')i++;
            o[n++]='\r';o[n++]='\n';i++;continue;
        }
        if(p[i]=='\n'){o[n++]='\r';o[n++]='\n';i++;continue;}
        w=echo_char(p+i,ch,&used);
        for(k=0;k<w;k++)o[n++]=ch[k];
        i+=used;
    }
    o[n]=0;
    return o;
}

/* ---- Retained submitted-message store ---------------------------------- */
static char *g_sub_items[VS_TUI_SUBMITTED_MAX];
static int g_sub_start=0,g_sub_count=0;

static char *sub_slot(int idx1)
{
    return g_sub_items[(g_sub_start+idx1-1)%VS_TUI_SUBMITTED_MAX];
}

static int sub_line_count(const char *s,size_t *bytes)
{
    size_t i,n=0;int lines=1;
    if(s){for(i=0;s[i];i++){if(s[i]=='\r'){lines++;if(s[i+1]=='\n')i++;}else if(s[i]=='\n'){lines++;}n=i+1;}}
    if(bytes)*bytes=n;
    return n?lines:0;
}

void vs_tui_submitted_clear(void)
{
    int i;for(i=0;i<VS_TUI_SUBMITTED_MAX;i++){free(g_sub_items[i]);g_sub_items[i]=NULL;}
    g_sub_start=0;g_sub_count=0;
}

int vs_tui_submitted_add(const char *text)
{
    size_t n;char *copy;const char *last;
    if(!text||!text[0]||!strncmp(text,"/expand",7))return g_sub_count;
    if(g_sub_count>0){last=sub_slot(g_sub_count);if(last&&!strcmp(last,text))return g_sub_count;}
    n=strlen(text);if(n>=VS_TUI_SUBMITTED_BYTES)n=VS_TUI_SUBMITTED_BYTES-1;
    copy=(char*)malloc(n+1);if(!copy)return g_sub_count;
    memcpy(copy,text,n);copy[n]=0;
    if(g_sub_count==VS_TUI_SUBMITTED_MAX){
        free(g_sub_items[g_sub_start]);g_sub_items[g_sub_start]=copy;
        g_sub_start=(g_sub_start+1)%VS_TUI_SUBMITTED_MAX;
    }else{
        g_sub_items[(g_sub_start+g_sub_count)%VS_TUI_SUBMITTED_MAX]=copy;g_sub_count++;
    }
    return g_sub_count;
}

int vs_tui_submitted_count(void){return g_sub_count;}

const char *vs_tui_submitted_get(int index_1based)
{
    if(index_1based<1||index_1based>g_sub_count)return NULL;
    return sub_slot(index_1based);
}

void vs_tui_submitted_label(int index_1based,char *out,size_t cap)
{
    const char *s=vs_tui_submitted_get(index_1based);size_t bytes=0,used=0;int lines;const unsigned char *p;
    if(!out||cap==0)return;out[0]=0;
    if(!s)return;
    lines=sub_line_count(s,&bytes);
    {int k=snprintf(out,cap,"#%d  %lu B / %d lines  ",index_1based,(unsigned long)bytes,lines);used=k>0?(size_t)k:0;if(used>=cap){out[cap-1]=0;return;}}
    p=(const unsigned char*)s;
    while(p[0]&&p[0]!='\r'&&p[0]!='\n'&&used+8<cap){
        char tmp[4];size_t u=0,w=0,k;
        if(p[0]=='\t'){tmp[0]=' ';w=1;u=1;}
        else w=echo_char(p,tmp,&u);
        if(used+w+5>=cap)break;
        for(k=0;k<w;k++)out[used++]=tmp[k];
        p+=u;
    }
    if(p[0]&&p[0]!='\r'&&p[0]!='\n'&&used+4<=cap){memcpy(out+used,"...",3);used+=3;}
    out[used]=0;
}

char *vs_tui_format_submitted_item(int index_1based)
{
    const char *s=vs_tui_submitted_get(index_1based);char *body,*res;size_t bytes=0,blen,hlen,flen,total;int lines;
    char head[128],foot[64];
    if(!s)return NULL;
    lines=sub_line_count(s,&bytes);
    snprintf(head,sizeof(head),"--- Message #%d of %d (%lu bytes, %d lines) ---\r\n",index_1based,g_sub_count,(unsigned long)bytes,lines);
    snprintf(foot,sizeof(foot),"--- End of message #%d ---\r\n",index_1based);
    body=vs_tui_format_submitted_echo(s);
    if(!body)return NULL;
    blen=strlen(body);hlen=strlen(head);flen=strlen(foot);
    total=hlen+blen+4+flen;
    res=(char*)malloc(total);if(!res){free(body);return NULL;}
    memcpy(res,head,hlen);
    memcpy(res+hlen,body,blen);
    if(blen<2||body[blen-2]!='\r'||body[blen-1]!='\n'){memcpy(res+hlen+blen,"\r\n",2);hlen+=2;}
    memcpy(res+hlen+blen,foot,flen);
    res[hlen+blen+flen]=0;
    free(body);
    return res;
}

char *vs_tui_format_submitted_list(void)
{
    size_t cap=512,used=0;int i;char *buf;char line[320];
    if(g_sub_count==0){const char *m="No submitted messages retained yet.\r\n";buf=(char*)malloc(strlen(m)+1);if(buf)memcpy(buf,m,strlen(m)+1);return buf;}
    for(i=0;i<g_sub_count;i++){
        vs_tui_submitted_label(i+1,line,sizeof(line));
        cap+=strlen(line)+16;
    }
    buf=(char*)malloc(cap);if(!buf)return NULL;
    used+=(size_t)snprintf(buf+used,cap-used,"Retained submitted messages (1-%d):\r\n",g_sub_count);
    for(i=0;i<g_sub_count;i++){
        int w;vs_tui_submitted_label(i+1,line,sizeof(line));
        w=snprintf(buf+used,cap-used,"  %s\r\n",line);if(w>0)used+=(size_t)w;
    }
    snprintf(buf+used,cap-used,"Expand one with /expand-paste N (or /expand-paste for latest, Ctrl+O in composer to pick).\r\n");
    return buf;
}


int vs_tui_mouse_parse_sgr(const char *seq,size_t len,VSTUIMouseEvent *ev)
{
    size_t i=0;long vals[3]={0,0,0};int f;char term;
    if(!seq||!ev||len<5||seq[0]!='<')return 0;
    i=1;
    for(f=0;f<3;f++){
        if(i>=len||seq[i]<'0'||seq[i]>'9')return 0;
        vals[f]=0;
        while(i<len&&seq[i]>='0'&&seq[i]<='9'){
            if(vals[f]<1000000)vals[f]=vals[f]*10+(seq[i]-'0');
            i++;
        }
        if(f<2){if(i>=len||seq[i]!=';')return 0;i++;}
    }
    if(i!=len-1)return 0;
    term=seq[i];
    if(term!='M'&&term!='m')return 0;
    if(vals[1]<1||vals[2]<1||vals[0]<0||vals[0]>255)return 0;
    ev->press=(term=='M')?1:0;
    if(vals[0]&64)ev->button=(int)(vals[0]&1)?65:64; /* 64 wheel-up, 65 wheel-down */
    else ev->button=(int)(vals[0]&3);
    ev->x=(int)vals[1];ev->y=(int)vals[2];
    ev->shift=(vals[0]&4)?1:0;
    return 1;
}

int vs_tui_mouse_mode_parse(const char *text)
{
    const char *s=text,*e;size_t n;char buf[16];
    if(!s)return -2;
    while(*s&&isspace((unsigned char)*s))s++;
    e=s+strlen(s);while(e>s&&isspace((unsigned char)e[-1]))e--;
    n=(size_t)(e-s);if(n>=sizeof(buf))return -2;
    memcpy(buf,s,n);buf[n]=0;
    {size_t i;for(i=0;i<n;i++)buf[i]=(char)tolower((unsigned char)buf[i]);}
    if(!strcmp(buf,"auto"))return -1;
    if(!strcmp(buf,"on")||!strcmp(buf,"1")||!strcmp(buf,"yes"))return 1;
    if(!strcmp(buf,"off")||!strcmp(buf,"0")||!strcmp(buf,"no"))return 0;
    return -2;
}

const char *vs_tui_mouse_mode_name(int mode)
{
    return mode==1?"on":(mode==0?"off":"auto");
}

int vs_tui_mouse_config_path(char *out, size_t cap)
{
    const char *home=getenv("HOME");size_t hn;
    if(!out||cap==0)return -1;out[0]=0;
    if(!home||!home[0])return -1;
    hn=strlen(home);while(hn>1&&home[hn-1]=='/')hn--;
    if(hn+sizeof("/.vibesolaris/tui.conf")>cap)return -1;
    memcpy(out,home,hn);out[hn]=0;
    strcat(out,"/.vibesolaris/tui.conf");
    return 0;
}

static int pref_key_valid(const char *key)
{
    size_t i,n;if(!key)return 0;n=strlen(key);if(n<1||n>63)return 0;
    for(i=0;i<n;i++){
        unsigned char c=(unsigned char)key[i];
        if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'))return 0;
    }
    return 1;
}

static const char *pref_line_value(const char *line,const char *key)
{
    const char *s=line;size_t klen=strlen(key);
    while(*s==' '||*s=='\t')s++;
    if(strncmp(s,key,klen)!=0)return NULL;
    s+=klen;while(*s==' '||*s=='\t')s++;
    if(*s!='=')return NULL;
    s++;while(*s==' '||*s=='\t')s++;
    return s;
}

int vs_tui_pref_load(const char *path, const char *key, char *out, size_t cap)
{
    char default_path[1024],line[512],found_val[256];
    FILE *f;int found=0;
    if(!out||cap==0||!pref_key_valid(key))return -1;
    out[0]=0;found_val[0]=0;
    if(!path){if(vs_tui_mouse_config_path(default_path,sizeof(default_path))!=0)return -1;path=default_path;}
    f=fopen(path,"r");if(!f)return -1;
    while(fgets(line,sizeof(line),f)){
        const char *v=pref_line_value(line,key);
        if(v){size_t n=strcspn(v,"\r\n");while(n>0&&isspace((unsigned char)v[n-1]))n--;
            if(n>=sizeof(found_val))n=sizeof(found_val)-1;
            memcpy(found_val,v,n);found_val[n]=0;found=1;}
    }
    fclose(f);
    if(!found)return -1;
    {size_t n=strlen(found_val);if(n>=cap)n=cap-1;memcpy(out,found_val,n);out[n]=0;}
    return 0;
}

int vs_tui_pref_save(const char *path, const char *key, const char *value)
{
    char default_path[1024],tmp_path[1200],dir[1024],line[1024],clean[256];
    const char *slash;size_t dn,n=0,i;
    FILE *in=NULL,*out=NULL;int wrote=0,rc=-1;

    if(!pref_key_valid(key)||!value)return -1;
    while(isspace((unsigned char)value[0]))value++;
    for(i=0;value[i]&&value[i]!='\r'&&value[i]!='\n';i++){}
    {size_t end=i;while(end>0&&isspace((unsigned char)value[end-1]))end--;n=end;}
    if(n==0||n>=sizeof(clean))return -1;
    memcpy(clean,value,n);clean[n]=0;

    if(!path){if(vs_tui_mouse_config_path(default_path,sizeof(default_path))!=0)return -1;path=default_path;}
    slash=strrchr(path,'/');
    if(slash){dn=(size_t)(slash-path);if(dn==0)dn=1;if(dn>=sizeof(dir))return -1;
        memcpy(dir,path,dn);dir[dn]=0;
        if(mkdir(dir,0700)!=0&&errno!=EEXIST)return -1;}

    snprintf(tmp_path,sizeof(tmp_path),"%s.tmp.%ld",path,(long)getpid());
    in=fopen(path,"r");
    out=fopen(tmp_path,"w");
    if(!out){if(in)fclose(in);return -1;}
    if(chmod(tmp_path,0600)!=0)goto done;
    if(in){
        while(fgets(line,sizeof(line),in)){
            if(pref_line_value(line,key)){
                if(!wrote){if(fprintf(out,"%s=%s\n",key,clean)<0)goto done;wrote=1;}
                continue; /* drop duplicate key lines */
            }
            line[strcspn(line,"\r\n")]=0;
            if(fprintf(out,"%s\n",line)<0)goto done;
        }
    }
    if(!wrote){if(fprintf(out,"%s=%s\n",key,clean)<0)goto done;}
    if(fflush(out)!=0)goto done;
    if(fclose(out)!=0){out=NULL;goto done;}
    out=NULL;
    if(rename(tmp_path,path)!=0)goto done;
    rc=0;
done:
    if(in)fclose(in);
    if(out)fclose(out);
    if(rc!=0)unlink(tmp_path);
    return rc;
}

int vs_tui_mouse_mode_load_file(const char *path)
{
    char val[64];int m;
    if(vs_tui_pref_load(path,"mouse",val,sizeof(val))!=0)return -1;
    m=vs_tui_mouse_mode_parse(val);
    return m==-2?-1:m;
}

int vs_tui_mouse_mode_save_file(const char *path, int mode)
{
    if(mode!=-1&&mode!=0&&mode!=1)return -1;
    return vs_tui_pref_save(path,"mouse",vs_tui_mouse_mode_name(mode));
}

static void lower_copy(char *dst,size_t cap,const char *src)
{
    size_t n=0;while(src&&src[n]&&isspace((unsigned char)src[n]))src++;
    {const char *e=src+strlen(src);while(e>src&&isspace((unsigned char)e[-1]))e--;
     while(src<e&&n+1<cap){dst[n]=(char)tolower((unsigned char)*src);n++;src++;}}
    dst[n]=0;
}

int vs_tui_colour_mode_parse(const char *text)
{
    char b[32];if(!text)return -2;lower_copy(b,sizeof(b),text);
    if(!strcmp(b,"auto"))return -1;
    if(!strcmp(b,"on")||!strcmp(b,"always")||!strcmp(b,"1"))return 1;
    if(!strcmp(b,"off")||!strcmp(b,"never")||!strcmp(b,"0"))return 0;
    return -2;
}

const char *vs_tui_colour_mode_name(int mode)
{
    return mode==1?"on":(mode==0?"off":"auto");
}

int vs_tui_exec_mode_parse(const char *text)
{
    char b[32];if(!text)return -1;lower_copy(b,sizeof(b),text);
    if(!strcmp(b,"auto"))return 0;
    if(!strcmp(b,"plan"))return 1;
    if(!strcmp(b,"manual"))return 2;
    return -1;
}

const char *vs_tui_exec_mode_name(int mode)
{
    return mode==1?"plan":(mode==2?"manual":"auto");
}

int vs_tui_effort_parse(const char *text)
{
    char b[32];if(!text)return -1;lower_copy(b,sizeof(b),text);
    if(!strcmp(b,"default")||!strcmp(b,"auto")||!strcmp(b,"0"))return 0;
    if(!strcmp(b,"low"))return 1;
    if(!strcmp(b,"medium"))return 2;
    if(!strcmp(b,"high"))return 3;
    if(!strcmp(b,"xhigh"))return 4;
    if(!strcmp(b,"max"))return 5;
    if(!strcmp(b,"ultracode"))return 6;
    return -1;
}

const char *vs_tui_effort_name(int effort)
{
    switch(effort){
        case 1:return "low";
        case 2:return "medium";
        case 3:return "high";
        case 4:return "xhigh";
        case 5:return "max";
        case 6:return "ultracode";
        default:return "default";
    }
}
