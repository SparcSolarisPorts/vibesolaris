/* SPDX-License-Identifier: Unlicense */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdarg.h>

#define VS_WEB_HTML_MAX (4U*1024U*1024U)

typedef struct { char *p; size_t n; size_t cap; } WBuf;
static char *wdup(const char *s){size_t n=s?strlen(s):0;char *p=(char*)malloc(n+1);if(!p)return NULL;if(s)memcpy(p,s,n);p[n]=0;return p;}

static int wb_init(WBuf *b,size_t cap){b->p=(char*)malloc(cap);if(!b->p)return -1;b->n=0;b->cap=cap;b->p[0]=0;return 0;}
static int wb_grow(WBuf *b,size_t add){char *q;size_t nc;if(b->n+add+1<=b->cap)return 0;nc=b->cap?b->cap:1024;while(nc<b->n+add+1)nc*=2;q=(char*)realloc(b->p,nc);if(!q)return -1;b->p=q;b->cap=nc;return 0;}
static int wb_add(WBuf *b,const char *s){size_t n=s?strlen(s):0;if(wb_grow(b,n)!=0)return -1;if(n)memcpy(b->p+b->n,s,n);b->n+=n;b->p[b->n]=0;return 0;}
static int wb_addf(WBuf *b,const char *fmt,...){va_list ap,copy;int n,rc;va_start(ap,fmt);va_copy(copy,ap);n=vsnprintf(NULL,0,fmt,copy);va_end(copy);if(n<0||wb_grow(b,(size_t)n)!=0){va_end(ap);return -1;}rc=vsnprintf(b->p+b->n,b->cap-b->n,fmt,ap);va_end(ap);if(rc<0)return -1;b->n+=(size_t)n;return 0;}

static int is_unreserved(unsigned char c){return isalnum(c)||c=='-'||c=='_'||c=='.'||c=='~';}
static char *url_encode(const char *s){static const char h[]="0123456789ABCDEF";size_t i,n=0;char *o,*p;if(!s)return NULL;for(i=0;s[i];i++)n+=is_unreserved((unsigned char)s[i])?1:3;o=(char*)malloc(n+1);if(!o)return NULL;p=o;for(i=0;s[i];i++){unsigned char c=(unsigned char)s[i];if(is_unreserved(c))*p++=(char)c;else{*p++='%';*p++=h[c>>4];*p++=h[c&15];}}*p=0;return o;}
static int hx(int c){if(c>='0'&&c<='9')return c-'0';if(c>='a'&&c<='f')return c-'a'+10;if(c>='A'&&c<='F')return c-'A'+10;return -1;}
static void url_decode_inplace(char *s){char *r=s,*w=s;while(r&&*r){if(*r=='%'&&hx((unsigned char)r[1])>=0&&hx((unsigned char)r[2])>=0){*w++=(char)((hx((unsigned char)r[1])<<4)|hx((unsigned char)r[2]));r+=3;}else if(*r=='+'){*w++=' ';r++;}else *w++=*r++;}if(s)*w=0;}
static void html_decode_inplace(char *s){char *r=s,*w=s;while(r&&*r){if(*r=='&'){if(!strncmp(r,"&amp;",5)){*w++='&';r+=5;continue;}if(!strncmp(r,"&quot;",6)){*w++='"';r+=6;continue;}if(!strncmp(r,"&#x27;",6)||!strncmp(r,"&#39;",5)){*w++='\'';r+=r[2]=='x'?6:5;continue;}if(!strncmp(r,"&lt;",4)){*w++='<';r+=4;continue;}if(!strncmp(r,"&gt;",4)){*w++='>';r+=4;continue;}if(!strncmp(r,"&nbsp;",6)){*w++=' ';r+=6;continue;}}*w++=*r++;}if(s)*w=0;}
static void strip_tags_inplace(char *s){char *r=s,*w=s;int tag=0,pending_space=0;while(r&&*r){if(*r=='<'){if(w>s)pending_space=1;tag=1;r++;continue;}if(*r=='>'&&tag){tag=0;r++;continue;}if(!tag){if(pending_space&&w>s&&!isspace((unsigned char)w[-1])&&!isspace((unsigned char)*r))*w++=' ';pending_space=0;*w++=*r;}r++;}if(s)*w=0;html_decode_inplace(s);}
static char *slice_dup(const char *a,const char *b){size_t n;char *o;if(!a||!b||b<a)return NULL;n=(size_t)(b-a);o=(char*)malloc(n+1);if(!o)return NULL;memcpy(o,a,n);o[n]=0;return o;}
static char *attr_value(const char *tag,const char *name){char pat[64];const char *p,*e;char q;snprintf(pat,sizeof(pat),"%s=",name);p=strstr(tag,pat);if(!p)return NULL;p+=strlen(pat);while(*p==' '||*p=='\t')p++;if(*p!='\''&&*p!='"')return NULL;q=*p++;e=strchr(p,q);if(!e)return NULL;return slice_dup(p,e);}
static char *duck_real_url(char *u){char *p;if(!u)return NULL;html_decode_inplace(u);if(!strncmp(u,"//",2)){char *q=(char*)malloc(strlen(u)+7);if(!q)return u;sprintf(q,"https:%s",u);free(u);u=q;}p=strstr(u,"uddg=");if(p){char *v,*amp;p+=5;amp=strchr(p,'&');v=amp?slice_dup(p,amp):wdup(p);if(v){url_decode_inplace(v);free(u);return v;}}return u;}
static void normalize_space(char *s){char *r=s,*w=s;int sp=0;while(r&&*r){unsigned char c=(unsigned char)*r++;if(isspace(c)){sp=1;continue;}if(sp&&w>s)*w++=' ';sp=0;*w++=(char)c;}if(s)*w=0;}

static char *html_search(VSContext *ctx,const char *query,int max_results,const char *endpoint){
    char *enc,*url,*html,*p,*a,*tag_end,*close,*title,*href,*snip=0,*real;long status=0;int count=0;WBuf out;
    if(!query||!*query)return wdup("ERROR: web search requires a query");
    if(max_results<1)max_results=5;
    if(max_results>12)max_results=12;
    enc=url_encode(query);if(!enc)return NULL;
    if(!endpoint||!*endpoint)endpoint="https://html.duckduckgo.com/html/?q=%s";
    url=(char*)malloc(strlen(endpoint)+strlen(enc)+64);if(!url){free(enc);return NULL;}
    {const char *slot=strstr(endpoint,"%s");if(slot){size_t prefix=(size_t)(slot-endpoint);memcpy(url,endpoint,prefix);strcpy(url+prefix,enc);strcpy(url+prefix+strlen(enc),slot+2);}else sprintf(url,"%s%s",endpoint,enc);}free(enc);
    if(ctx)vs_trace(ctx,"web-search",query);
    html=vs_http_get_ctx(ctx,url,&status,VS_WEB_HTML_MAX);free(url);
    if(vs_cancel_requested(ctx)){free(html);return wdup("ERROR: web search cancelled");}
    if(!html){return wdup("ERROR: web search request failed");}
    if(status<200||status>=400){char b[128];snprintf(b,sizeof(b),"ERROR: web search HTTP status %ld",status);free(html);return wdup(b);}
    if(wb_init(&out,4096)!=0){free(html);return NULL;}
    wb_addf(&out,"WEB_SEARCH query=\"%s\"\n",query);
    p=html;
    while(count<max_results && (a=strstr(p,"result__a"))!=NULL){
        const char *tag_start=a;while(tag_start>html&&*tag_start!='<')tag_start--;if(*tag_start!='<'){p=a+9;continue;}
        tag_end=strchr(a,'>');if(!tag_end)break;
        {char *tag=slice_dup(tag_start,tag_end+1);href=tag?attr_value(tag,"href"):NULL;free(tag);}
        close=strstr(tag_end,"</a>");if(!close){free(href);p=tag_end+1;continue;}
        title=slice_dup(tag_end+1,close);if(title){strip_tags_inplace(title);normalize_space(title);}real=duck_real_url(href);
        {char *ss=strstr(close,"result__snippet");if(ss){char *se=strchr(ss,'>');char *sc=se?strstr(se,"</"):NULL;if(se&&sc&&sc-se<4096){snip=slice_dup(se+1,sc);if(snip){strip_tags_inplace(snip);normalize_space(snip);}}}}
        if(title&&*title&&real&&*real){count++;wb_addf(&out,"%d. %s\n   %s\n",count,title,real);if(snip&&*snip)wb_addf(&out,"   %s\n",snip);}
        free(title);free(real);free(snip);snip=NULL;p=close+4;
    }
    if(count==0)wb_add(&out,"No parseable results were returned. The search endpoint may have changed or blocked automated HTML access. Set VIBESOLARIS_SEARCH_URL to another compatible HTML search endpoint if needed.\n");
    free(html);return out.p;
}


/* Small, bounded JSON reader. Only direct result fields are selected; unknown
 * values are still validated, including nested objects and escaped strings. */
typedef struct { const char *p; int depth; } WJson;
static void jspace(WJson *j){while(*j->p==' '||*j->p=='\t'||*j->p=='\r'||*j->p=='\n')j->p++;}
static int jhex4(WJson *j,unsigned *v){int i,h;*v=0;for(i=0;i<4;i++){h=hx((unsigned char)*j->p);if(h<0)return -1;*v=(*v<<4)|(unsigned)h;j->p++;}return 0;}
static int jutf8(WBuf *b,unsigned u){char s[5];int n;if(u<128){s[0]=(char)u;n=1;}else if(u<2048){s[0]=(char)(192|(u>>6));s[1]=(char)(128|(u&63));n=2;}else if(u<65536){s[0]=(char)(224|(u>>12));s[1]=(char)(128|((u>>6)&63));s[2]=(char)(128|(u&63));n=3;}else{s[0]=(char)(240|(u>>18));s[1]=(char)(128|((u>>12)&63));s[2]=(char)(128|((u>>6)&63));s[3]=(char)(128|(u&63));n=4;}s[n]=0;return wb_add(b,s);}
static char *jstring(WJson *j){
    WBuf b;unsigned u,lo;char c,s[2];jspace(j);if(*j->p!='"')return NULL;j->p++;
    if(wb_init(&b,64))return NULL;
    while(*j->p&&*j->p!='"'){
        c=*j->p++;if((unsigned char)c<32)goto bad;
        if(c=='\\'){
            c=*j->p++;if(!c)goto bad;
            switch(c){case '"':case '\\':case '/':break;case 'b':c='\b';break;case 'f':c='\f';break;case 'n':c='\n';break;case 'r':c='\r';break;case 't':c='\t';break;
            case 'u':
                if(jhex4(j,&u)||!u)goto bad;
                if(u>=0xd800&&u<=0xdbff){if(j->p[0]!='\\'||j->p[1]!='u')goto bad;j->p+=2;if(jhex4(j,&lo)||lo<0xdc00||lo>0xdfff)goto bad;u=0x10000+((u-0xd800)<<10)+(lo-0xdc00);}
                else if(u>=0xdc00&&u<=0xdfff)goto bad;
                if(jutf8(&b,u))goto bad;
                continue;
            default:goto bad;}
        }
        s[0]=c;s[1]=0;if(wb_add(&b,s))goto bad;
    }
    if(*j->p!='"')goto bad;
    j->p++;return b.p;
bad:free(b.p);return NULL;
}
static int jskip(WJson *j){
    char *s;char close;const char *p;jspace(j);
    if(*j->p=='"'){s=jstring(j);if(!s)return -1;free(s);return 0;}
    if(*j->p=='{'||*j->p=='['){
        if(j->depth>=32)return -1;
        close=*j->p++=='{'?'}':']';j->depth++;jspace(j);
        if(*j->p==close){j->p++;j->depth--;return 0;}
        for(;;){if(close=='}'){s=jstring(j);if(!s)return -1;free(s);jspace(j);if(*j->p++!=':')return -1;}if(jskip(j))return -1;jspace(j);if(*j->p==close){j->p++;j->depth--;return 0;}if(*j->p++!=',')return -1;}
    }
    if(!strncmp(j->p,"true",4)){j->p+=4;return 0;}
    if(!strncmp(j->p,"false",5)){j->p+=5;return 0;}
    if(!strncmp(j->p,"null",4)){j->p+=4;return 0;}
    p=j->p;if(*j->p=='-')j->p++;
    if(*j->p=='0')j->p++;else{if(*j->p<'1'||*j->p>'9')return -1;while(isdigit((unsigned char)*j->p))j->p++;}
    if(*j->p=='.'){j->p++;if(!isdigit((unsigned char)*j->p))return -1;while(isdigit((unsigned char)*j->p))j->p++;}
    if(*j->p=='e'||*j->p=='E'){j->p++;if(*j->p=='+'||*j->p=='-')j->p++;if(!isdigit((unsigned char)*j->p))return -1;while(isdigit((unsigned char)*j->p))j->p++;}
    return j->p==p?-1:0;
}
static int tavily_result(WJson *j,WBuf *out,int *count,int limit){
    char *key=NULL,*v=NULL,*title=NULL,*url=NULL,*content=NULL;char **field;int rc=-1;
    jspace(j);if(*j->p!='{')return jskip(j);j->p++;jspace(j);
    if(*j->p!='}')for(;;){
        key=jstring(j);if(!key)goto done;jspace(j);if(*j->p++!=':')goto done;jspace(j);
        field=!strcmp(key,"title")?&title:!strcmp(key,"url")?&url:!strcmp(key,"content")?&content:NULL;
        free(key);key=NULL;
        if(field&&*j->p=='"'){v=jstring(j);if(!v)goto done;free(*field);*field=v;v=NULL;}else if(jskip(j))goto done;
        jspace(j);if(*j->p=='}')break;if(*j->p++!=',')goto done;
    }
    j->p++;
    if(title)normalize_space(title);
    if(url)normalize_space(url);
    if(content)normalize_space(content);
    if(title&&url&&*title&&(!strncmp(url,"https://",8)||!strncmp(url,"http://",7))&&*count<limit){
        (*count)++;if(wb_addf(out,"%d. %s\n   %s\n",*count,title,url))goto done;
        if(content&&*content&&wb_addf(out,"   %s\n",content))goto done;
    }
    rc=0;
done:free(key);free(v);free(title);free(url);free(content);return rc;
}
static char *tavily_parse(const char *json,const char *query,int limit){
    WJson j;WBuf out;char *key=NULL;int found=0,count=0,entries=0;
    if(!json||strlen(json)>VS_WEB_HTML_MAX)return NULL;
    j.p=json;j.depth=0;if(wb_init(&out,4096))return NULL;
    if(wb_addf(&out,"WEB_SEARCH query=\"%s\"\n",query))goto bad;
    jspace(&j);if(*j.p++!='{')goto bad;jspace(&j);
    if(*j.p!='}')for(;;){
        key=jstring(&j);if(!key)goto bad;jspace(&j);if(*j.p++!=':')goto bad;jspace(&j);
        if(!strcmp(key,"results")){
            if(found++||*j.p++!='[')goto bad;
            jspace(&j);if(*j.p!=']')for(;;){entries++;if(tavily_result(&j,&out,&count,limit))goto bad;jspace(&j);if(*j.p==']')break;if(*j.p++!=',')goto bad;}
            j.p++;
        }else if(jskip(&j))goto bad;
        free(key);key=NULL;jspace(&j);if(*j.p=='}')break;if(*j.p++!=',')goto bad;
    }
    j.p++;jspace(&j);if(*j.p||!found||(entries&&!count))goto bad;
    if(!count&&wb_add(&out,"No results were returned.\n"))goto bad;
    return out.p;
bad:free(key);free(out.p);return NULL;
}
static char *search_body(const char *query,int limit){
    WBuf b;const unsigned char *p=(const unsigned char*)query;
    if(wb_init(&b,256))return NULL;
    if(wb_add(&b,"{\"query\":\""))goto bad;
    for(;*p;p++){
        if(*p=='"'||*p=='\\'){if(wb_addf(&b,"\\%c",*p))goto bad;}
        else if(*p<32){if(wb_addf(&b,"\\u%04x",*p))goto bad;}
        else {char s[2];s[0]=(char)*p;s[1]=0;if(wb_add(&b,s))goto bad;}
    }
    if(wb_addf(&b,"\",\"max_results\":%d,\"search_depth\":\"basic\",\"include_answer\":false,\"include_raw_content\":false}",limit))goto bad;
    return b.p;
bad:free(b.p);return NULL;
}
char *vs_web_search(VSContext *ctx,const char *query,int max_results){
    const char *override=getenv("VIBESOLARIS_SEARCH_URL"),*key=getenv("TAVILY_API_KEY");
    const char *headers[2];char *auth=NULL,*body,*json,*result=NULL;long status=0;
    if(!query||!*query)return wdup("ERROR: web search requires a query");
    if(max_results<1)max_results=5;
    if(max_results>12)max_results=12;
    if(vs_cancel_requested(ctx))return wdup("ERROR: web search cancelled");
    if(override&&*override)return html_search(ctx,query,max_results,override);
    headers[0]="Content-Type: application/json";
    if(key&&*key){
        /* Never allow an environment credential to inject additional headers. */
        if(strchr(key,'\r')||strchr(key,'\n'))return wdup("ERROR: invalid Tavily credential");
        auth=(char*)malloc(strlen(key)+23);if(!auth)return NULL;
        sprintf(auth,"Authorization: Bearer %s",key);headers[1]=auth;
    }else headers[1]="X-Tavily-Access-Mode: keyless";
    body=search_body(query,max_results);if(!body){free(auth);return NULL;}
    if(ctx)vs_trace(ctx,"web-search","Tavily");
    json=vs_http_post_bounded_ctx(ctx,"https://api.tavily.com/search",headers,2,body,&status,VS_WEB_HTML_MAX,20L);
    free(body);free(auth);
    if(json&&status>=200&&status<300)result=tavily_parse(json,query,max_results);
    free(json);
    if(vs_cancel_requested(ctx)){free(result);return wdup("ERROR: web search cancelled");}
    if(result)return result;
    if(ctx)vs_trace(ctx,"web-search","Tavily unavailable; falling back to DuckDuckGo");
    return html_search(ctx,query,max_results,NULL);
}

static void remove_html_block(char *s,const char *tag)
{
    char open[48],close[48];char *a,*b;
    if(!s||!tag)return;
    snprintf(open,sizeof(open),"<%s",tag);snprintf(close,sizeof(close),"</%s>",tag);
    for(;;){
        a=strstr(s,open);if(!a)break;b=strstr(a,close);
        if(!b){*a=0;break;}b+=strlen(close);memmove(a,b,strlen(b)+1);
    }
}

char *vs_web_fetch(VSContext *ctx,const char *url,size_t max_text)
{
    char *html,*out;long status=0;size_t n;
    if(!url||(strncmp(url,"http://",7)&&strncmp(url,"https://",8)))return wdup("ERROR: web_fetch requires an absolute http(s) URL");
    if(max_text<4096)max_text=4096;
    if(max_text>512U*1024U)max_text=512U*1024U;
    if(ctx)vs_trace(ctx,"web-fetch",url);
    html=vs_http_get_ctx(ctx,url,&status,2U*1024U*1024U);
    if(!html)return wdup("ERROR: web page request failed");
    if(status<200||status>=400){char b[160];snprintf(b,sizeof(b),"ERROR: web page HTTP status %ld",status);free(html);return wdup(b);}
    remove_html_block(html,"script");remove_html_block(html,"style");remove_html_block(html,"noscript");
    strip_tags_inplace(html);normalize_space(html);n=strlen(html);
    if(n>max_text)out=vs_compact_text_limit(html,max_text,"web page text compacted");else out=wdup(html);
    free(html);return out;
}
