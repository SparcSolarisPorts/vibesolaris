/* SPDX-License-Identifier: Unlicense */
/* Text truncation, UTF-8 sanitizing and JSON string escaping.
 *
 * Kept in a translation unit of its own (no util.o dependencies) so tests
 * can link these choke-point functions directly: every provider request
 * body is built from JSON-escaped strings, and any corruption there is
 * fatal for the whole session, so this layer deserves standalone testing.
 *
 * Invariants enforced here:
 *
 * - vs_compact_text_limit() never cuts through a multi-byte UTF-8 sequence;
 *   a truncated continuation byte inside checkpoint/history text gets
 *   resent on every round and strict gateways reject the request.
 *
 * - vs_json_escape() emits strings that are valid UTF-8 and free of raw C0
 *   control bytes (escaped as \u00XX). Gateways with strict JSON parsers
 *   (DeepSeek's included) answer either defect with HTTP 400 bad_request,
 *   and because history text is resent every round, one bad byte breaks
 *   every subsequent request.
 */
#include "vibesolaris.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static char *dupstr(const char *s){size_t n=s?strlen(s):0;char *p=(char*)malloc(n+1);if(!p)return NULL;if(n)memcpy(p,s,n);p[n]=0;return p;}

/* Validate the UTF-8 sequence starting at s[i]. Returns 1 and advances *adv
   past it when the encoding is well-formed; overlongs, surrogate halves and
   code points beyond U+10FFFF count as invalid, as do stray continuation
   bytes and truncated tail sequences. */
static int utf8_seq_valid(const unsigned char *s,size_t n,size_t i,size_t *adv){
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

static size_t utf8_rewind(const char *s,size_t pos){
    while(pos>0&&(((unsigned char)s[pos])&0xC0)==0x80)pos--;
    return pos;
}
static size_t utf8_advance(const char *s,size_t n,size_t pos){
    while(pos<n&&(((unsigned char)s[pos])&0xC0)==0x80)pos++;
    return pos;
}

char *vs_utf8_sanitize(const char *s){
    size_t i=0,n,adv,used=0;char *o;
    static const char rep[4]={(char)0xEF,(char)0xBF,(char)0xBD,0};
    if(!s)return dupstr("");
    n=strlen(s);
    o=(char*)malloc(3*n+1);if(!o)return NULL;
    while(i<n){
        if(((unsigned char)s[i])<0x80){o[used++]=s[i++];continue;}
        if(utf8_seq_valid((const unsigned char*)s,n,i,&adv)){memcpy(o+used,s+i,adv);used+=adv;i+=adv;}
        else{memcpy(o+used,rep,3);used+=3;i++;}
    }
    o[used]=0;return o;
}

char *vs_compact_text_limit(const char *s,size_t limit,const char *reason){
    size_t n,markn,head,tail,ts,cap;char *o,*mark;
    char mbuf[256];
    if(!s)return dupstr("");
    n=strlen(s);if(limit<256)limit=256;if(n<=limit)return dupstr(s);
    snprintf(mbuf,sizeof(mbuf),"\n...[%.120s: %lu bytes omitted]...\n",reason?reason:"content truncated",(unsigned long)(n-limit));
    mark=mbuf;markn=strlen(mark);if(markn>=limit)markn=limit/4;
    head=(limit-markn)*2/3;tail=limit-markn-head;
    /* Never cut through a multi-byte UTF-8 sequence. A truncated continuation
       byte leaves invalid UTF-8 inside whatever message embeds the excerpt,
       and strict gateways then reject EVERY request carrying that message. */
    head=utf8_rewind(s,head);
    ts=utf8_advance(s,n,n-tail);tail=n-ts;
    cap=head+markn+tail+1;
    o=(char*)malloc(cap);if(!o)return NULL;
    memcpy(o,s,head);memcpy(o+head,mark,markn);memcpy(o+head+markn,s+n-tail,tail);o[cap-1]=0;return o;
}

char *vs_json_escape(const char *s){
    size_t i,n=2,cap; char *o,*p,*cl;
    if(!s)return dupstr("");
    /* Requests are only accepted when the body is valid JSON with valid
       UTF-8 strings: gateways with strict parsers (DeepSeek's included) reject
       raw control bytes and broken multi-byte sequences with HTTP 400, and
       because history/checkpoint text is resent every round, one bad byte
       poisons every subsequent request.  Sanitize first, then escape; also
       escape the remaining C0 control characters as \u00XX, which JSON
       requires and most escapers here predate. */
    cl=vs_utf8_sanitize(s);if(!cl)return NULL;s=cl;
    for(i=0;s[i];i++){
        unsigned char ch=(unsigned char)s[i];
        n += (ch=='"'||ch=='\\'||ch=='\n'||ch=='\r'||ch=='\t')?2:(ch<0x20?6:1);
    }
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
