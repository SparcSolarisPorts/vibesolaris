/* SPDX-License-Identifier: Unlicense */
#include "../src/stream_sanitize.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static int failures=0;
static void check(int ok,const char *name)
{
    if(ok)printf("ok: %s\n",name);
    else {printf("FAIL: %s\n",name);failures++;}
}

static char collected[8192];
static size_t collected_len;
static void collect(void *ud,const char *data,size_t len)
{
    (void)ud;
    if(collected_len+len<sizeof(collected)){memcpy(collected+collected_len,data,len);collected_len+=len;collected[collected_len]=0;}
}

static void feed(VSProtocolStrip *ps,const char *s)
{
    vs_protocol_strip_feed(ps,s,strlen(s),collect,NULL);
}

static int streamed_equals(const char *chunks[],const char *expect)
{
    VSProtocolStrip ps;int i;
    vs_protocol_strip_init(&ps);
    collected_len=0;collected[0]=0;
    for(i=0;chunks[i];i++)feed(&ps,chunks[i]);
    return !strcmp(collected,expect);
}

int main(void)
{
    char *one;

    /* One-shot stripping. */
    one=vs_protocol_strip("hello [[VS_FINAL]] world");
    check(one&&!strcmp(one,"hello  world"),"one-shot strips a marker block");
    free(one);
    one=vs_protocol_strip("no markers here");
    check(one&&!strcmp(one,"no markers here"),"one-shot leaves clean text alone");
    free(one);
    one=vs_protocol_strip("a [[VS_TOOL run command=\"ls\"]] b [[VS_MCP x y]] c");
    check(one&&!strcmp(one,"a  b  c"),"one-shot strips multiple blocks");
    free(one);
    one=vs_protocol_strip("dropped [[UNTERMINATED block");
    check(one&&!strcmp(one,"dropped "),"one-shot drops unterminated trailing block");
    free(one);
    one=vs_protocol_strip("");
    check(one&&!strcmp(one,""),"one-shot handles empty string");
    free(one);

    /* Whole-chunk streaming matches one-shot. */
    {
        const char *whole[]={"hello [[VS_FINAL]] world",NULL};
        check(streamed_equals(whole,"hello  world"),"streamed single chunk strips marker");
    }
    /* Block split across every byte boundary. */
    {
        const char *src="pre [[VS_TOOL read path=\"a\"]] post";
        size_t n=strlen(src),i;
        int all_ok=1;
        for(i=1;i<n;i++){
            VSProtocolStrip ps;char *a=malloc(i+1),*b=malloc(n-i+1);
            memcpy(a,src,i);a[i]=0;memcpy(b,src+i,n-i);b[n-i]=0;
            vs_protocol_strip_init(&ps);collected_len=0;collected[0]=0;
            feed(&ps,a);feed(&ps,b);
            if(strcmp(collected,"pre  post"))all_ok=0;
            free(a);free(b);
        }
        check(all_ok,"marker split at every byte boundary still stripped");
    }
    /* Long block streaming through many small chunks. */
    {
        VSProtocolStrip ps;int i;
        const char *chunk="0123456789";
        vs_protocol_strip_init(&ps);collected_len=0;collected[0]=0;
        feed(&ps,"before [[");
        for(i=0;i<50;i++)feed(&ps,chunk);
        feed(&ps,"]]after");
        check(!strcmp(collected,"before after"),"long marker over many chunks streams without buffering");
    }
    /* A trailing '[' is held as a possible split opener until more data
       arrives (the final clean pass restores it for display). */
    {
        const char *chunks[]={"text ends with bracket [",NULL};
        check(streamed_equals(chunks,"text ends with bracket "),"trailing single bracket held pending");
        {
            VSProtocolStrip ps;char *one;
            vs_protocol_strip_init(&ps);collected_len=0;collected[0]=0;
            feed(&ps,"bracket [");feed(&ps,"not a marker");
            check(!strcmp(collected,"bracket [not a marker"),"pending bracket flushes when no opener follows");
            one=vs_protocol_strip("text ends with bracket [");
            check(one&&!strcmp(one,"text ends with bracket ["),"one-shot preserves trailing single bracket");
            free(one);
        }
    }
    /* ']' characters in plain text are preserved. */
    {
        const char *chunks[]={"a ] b ]] c ]",NULL};
        check(streamed_equals(chunks,"a ] b ]] c ]"),"plain closer-like text preserved");
    }
    /* Adjacent markers with no space between. */
    {
        const char *chunks[]={"x[[A]][[B]]y",NULL};
        check(streamed_equals(chunks,"xy"),"adjacent markers both stripped");
    }
    /* Multiple feeds of plain text accumulate verbatim. */
    {
        const char *chunks[]={"one ","two ","three",NULL};
        check(streamed_equals(chunks,"one two three"),"plain chunks accumulate verbatim");
    }

    if(failures){printf("%d FAILURES\n",failures);return 1;}
    printf("all stream sanitize tests passed\n");
    return 0;
}
