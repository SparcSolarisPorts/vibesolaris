/* SPDX-License-Identifier: Unlicense */
/* UTF-8 safety of the text-truncation and JSON-escape choke points.
 *
 * Regression for a live-session failure on a strict Anthropic-compatible
 * gateway (DeepSeek): after a long binary-inspection session every provider
 * request started failing with HTTP 400 "bad_request", permanently.
 * Two independent leaks made one poison byte fatal for the whole session:
 *
 * 1. vs_compact_text_limit() cut excerpts at arbitrary BYTE offsets, so a
 *    multi-byte UTF-8 sequence could be split, leaving a truncated
 *    continuation byte inside checkpoint/history text that is resent on
 *    every round.
 *
 * 2. vs_json_escape() passed raw C0 control bytes and invalid UTF-8 through
 *    into the request body. Strict gateways reject either with 400, and
 *    because history text is resent every round, a single bad byte broke
 *    every subsequent request.
 *
 * vs_compact_text_limit() must now snap its cut points to character
 * boundaries, and vs_json_escape()/vs_utf8_sanitize() must guarantee the
 * emitted JSON string is valid UTF-8 with no raw control bytes.
 */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails=0;
#define CHECK(c,m) do{ if(!(c)){fprintf(stderr,"FAIL: %s\n",m);fails++;} else printf("ok: %s\n",m);}while(0)

/* Independent UTF-8 validator (mirrors nothing in src/; it IS the test). */
static int utf8_valid_at(const unsigned char *s,size_t n,size_t i,size_t *adv){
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
static int is_valid_utf8(const char *s){
    size_t i=0,n=strlen(s),adv;
    while(i<n){if(!utf8_valid_at((const unsigned char*)s,n,i,&adv))return 0;i+=adv;}
    return 1;
}
static int has_raw_control(const char *s){
    const unsigned char *p=(const unsigned char*)s;
    for(;*p;p++)if(*p<0x20&&*p!='\n'&&*p!='\r'&&*p!='\t')return 1;
    return 0;
}

static char *repeat(const char *unit,int count){
    size_t un=strlen(unit),n=un*(size_t)count+1;char *o=(char*)malloc(n),*p=o;
    int i;if(!o)return NULL;
    for(i=0;i<count;i++){memcpy(p,unit,un);p+=un;}
    *p=0;return o;
}

int main(void){
    char *s,*e;

    /* --- vs_compact_text_limit never splits a sequence --- */
    /* "请求参数有误" is 18 bytes of pure 3-byte sequences; force cuts at many
       limits so head- and tail-boundary logic both get exercised. */
    {int ok=1;int lim;
     for(lim=257;lim<600&&ok;lim++){
         s=repeat("请求参数有误",40);
         e=vs_compact_text_limit(s,(size_t)lim,"test cut");
         if(!e||!is_valid_utf8(e)){ok=0;fprintf(stderr,"  invalid UTF-8 at limit %d\n",lim);}
         free(e);free(s);
     }
     CHECK(ok,"vs_compact_text_limit output is valid UTF-8 across cut offsets");}
    /* Mixed-width content: ASCII + 2-byte + 3-byte + 4-byte sequences. */
    {s=repeat("a\xC3\xA9\xE4\xB8\xAD\xF0\x9F\x98\x80z",60); /* a é 中 😀 z */
     e=vs_compact_text_limit(s,300,"mixed cut");
     CHECK(e&&is_valid_utf8(e),"mixed-width compaction stays valid UTF-8");
     free(e);free(s);}
    /* Short content passes through untouched. */
    {s=repeat("中",10);e=vs_compact_text_limit(s,100000,"noop");
     CHECK(e&&strlen(e)==30,"short input is returned unchanged");
     free(e);free(s);}

    /* --- vs_utf8_sanitize --- */
    {e=vs_utf8_sanitize("hello \xE4\xB8\xAD world");
     CHECK(e&&!strcmp(e,"hello \xE4\xB8\xAD world"),"valid UTF-8 passes through unchanged");
     free(e);}
    {e=vs_utf8_sanitize("a\x80" "\xBF" "b\xC3"); /* stray continuation bytes + truncated 2-byte lead */
     CHECK(e&&is_valid_utf8(e)&&strstr(e,"\xEF\xBF\xBD"),"invalid bytes become U+FFFD");
     free(e);}
    {e=vs_utf8_sanitize("x\xED\xA0\x80y"); /* surrogate half must not survive */
     CHECK(e&&is_valid_utf8(e),"surrogate halves are replaced");
     free(e);}
    {e=vs_utf8_sanitize("");
     CHECK(e&&!*e,"empty string sanitizes to empty string");
     free(e);}

    /* --- vs_json_escape --- */
    {const char raw[]={'q','\x01','u','\x0B','i','\x07','t','\x1F',0};
     e=vs_json_escape(raw);
     CHECK(e&&!has_raw_control(e)&&strstr(e,"\\u0001")&&strstr(e,"\\u000b")&&strstr(e,"\\u001f"),
           "C0 control bytes are emitted as \\u00XX escapes");
     free(e);}
    {e=vs_json_escape("ok \"quoted\" \\ path");
     CHECK(e&&strstr(e,"\\\"quoted\\\""),"quotes and backslashes still escape");
     free(e);}
    {const char raw[]={'A',(char)0xE4,(char)0x8F,'B',0}; /* truncated 3-byte seq */
     const char bad[3]={(char)0xE4,(char)0x8F,0};
     e=vs_json_escape(raw);
     CHECK(e&&is_valid_utf8(e)&&!strstr(e,bad),"invalid UTF-8 never reaches the request body");
     free(e);}
    {e=vs_json_escape("ASCII only");
     CHECK(e&&!strcmp(e,"ASCII only"),"plain ASCII escapes to itself");
     free(e);}

    if(fails){fprintf(stderr,"%d failure(s)\n",fails);return 1;}
    printf("all utf8 sanitize checks passed\n");
    return 0;
}
