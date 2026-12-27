/* SPDX-License-Identifier: Unlicense */
#include "../src/tui_stream.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int failures=0;
static void check(int ok,const char *name)
{
    if(ok)printf("ok: %s\n",name);
    else {printf("FAIL: %s\n",name);failures++;}
}

int main(void)
{
    VSTUIStream s;
    size_t off;
    vs_tui_stream_init(&s);

    check(vs_tui_stream_reconcile(&s,"answer",&off)==VS_TUI_RENDER_FINAL,
          "empty capture requires authoritative answer");
    check(!strcmp(vs_tui_stream_select_answer(&s,"answer",0),"answer") &&
          !strcmp(vs_tui_stream_select_answer(&s,"",0),"(no response)"),
          "authoritative and empty answers resolve consistently");
    check(vs_tui_stream_append(&s,"answer",6)==0 &&
          vs_tui_stream_reconcile(&s,"answer",&off)==VS_TUI_RENDER_EXACT,
          "exact streamed answer is not duplicated");
    vs_tui_stream_reset(&s);
    check(vs_tui_stream_append(&s,"ans",3)==0 &&
          vs_tui_stream_append(&s,"wer",3)==0 &&
          !strcmp(vs_tui_stream_select_answer(&s,"",0),"answer"),
          "empty authoritative answer falls back to bounded capture");
    vs_tui_stream_reset(&s);
    check(vs_tui_stream_append(&s,"part",4)==0 &&
          vs_tui_stream_reconcile(&s,"partial",&off)==VS_TUI_RENDER_SUFFIX && off==4,
          "authoritative suffix follows streamed prefix");
    vs_tui_stream_reset(&s);
    check(vs_tui_stream_append(&s,"directive",9)==0 &&
          vs_tui_stream_reconcile(&s,"clean final",&off)==VS_TUI_RENDER_FINAL,
          "divergent intermediate round does not suppress final");
    vs_tui_stream_reset(&s);
    check(vs_tui_stream_reconcile(&s,"",&off)==VS_TUI_RENDER_FINAL,
          "empty authoritative answer is rendered by caller");
    vs_tui_stream_reset(&s);
    {
        char large[128U*1024U+2];
        memset(large,'x',sizeof(large));
        check(vs_tui_stream_append(&s,large,sizeof(large))<0 && s.overflow,
              "oversized capture becomes non-authoritative");
        check(vs_tui_stream_reconcile(&s,"complete",&off)==VS_TUI_RENDER_FINAL,
              "overflow requires complete authoritative answer");
        check(!strcmp(vs_tui_stream_select_answer(&s,"",0),"(no response)"),
              "overflow never becomes an answer fallback");
        check(!strcmp(vs_tui_stream_select_answer(&s,"Stopped by user.",1),"Stopped by user."),
              "cancellation takes precedence over captured text");
    }
    {
        VSTUIMidLine ml;
        const char *u8="\xc3\xa9";
        memset(&ml,0xAA,sizeof(ml));
        vs_tui_midline_reset(&ml);
        check(ml.len==0&&ml.buf[0]==0&&ml.esc_state==0,"midline reset clears buffer and escape state");
        check(vs_tui_midline_byte(&ml,'\r')==0,"empty Enter does not submit");
        check(vs_tui_midline_byte(&ml,' ')==0&&vs_tui_midline_byte(&ml,' ')==0&&vs_tui_midline_byte(&ml,'\n')==0,"whitespace-only Enter does not submit");
        check(ml.len==2,"spaces remain in buffer before reset");
        vs_tui_midline_reset(&ml);
        check(vs_tui_midline_byte(&ml,'h')==0&&vs_tui_midline_byte(&ml,'i')==0,"typing letters edits buffer");
        /* Arrow keys / CSI sequences must never enter the prompt text. */
        {const unsigned char esc[]={27,'[','A',27,'[','D',27,'[','1','5','~'};size_t k;
         for(k=0;k<sizeof(esc);k++)vs_tui_midline_byte(&ml,esc[k]);}
        check(!strcmp(ml.buf,"hi"),"escape sequences swallowed without polluting prompt");
        for(;*u8;u8++)vs_tui_midline_byte(&ml,(unsigned char)*u8);
        check(ml.len==4&&memcmp(ml.buf,"hi\xc3\xa9",4)==0,"UTF-8 multibyte bytes accepted");
        check(vs_tui_midline_byte(&ml,127)==0&&ml.len==2&&!strcmp(ml.buf,"hi"),"backspace deletes whole UTF-8 code point");
        vs_tui_midline_byte(&ml,'\t');
        check(ml.buf[ml.len-1]==' ',"tab converted to space");
        vs_tui_midline_byte(&ml,1); /* Ctrl-A control byte ignored */
        check(ml.len==3,"control characters ignored");
        check(vs_tui_midline_byte(&ml,'\n')==1,"Enter with non-blank text submits");
        check(!strcmp(ml.buf,"hi "),"submitted buffer retains text for caller");
        vs_tui_midline_reset(&ml);
        /* Incomplete UTF-8 tail dropped on submit rather than sending broken bytes. */
        vs_tui_midline_byte(&ml,'a');
        vs_tui_midline_byte(&ml,0xE4);vs_tui_midline_byte(&ml,0xB8); /* partial 3-byte char */
        check(vs_tui_midline_byte(&ml,'\r')==1&&ml.len==1&&ml.buf[0]=='a',"incomplete UTF-8 tail trimmed on submit");
        vs_tui_midline_reset(&ml);
        /* Capacity bound never overflows. */
        for(size_t k=0;k<(size_t)VS_TUI_MIDLINE_MAX+50;k++)vs_tui_midline_byte(&ml,'x');
        check(ml.len==VS_TUI_MIDLINE_MAX&&ml.buf[ml.len]==0,"midline buffer bounded at maximum size");
        check(vs_tui_trace_is_prose("narration")==1&&vs_tui_trace_is_prose("tool-output")==0&&vs_tui_trace_is_prose(NULL)==0,"narration classified as prose, tool output as activity");
    }
    {
        char *echo;size_t k;
        const char *longmsg="first line of prompt\nline 2\nline 3\nline 4\nline 5\nline 6\nline 7\nlast line of prompt";
        echo=vs_tui_format_submitted_echo(longmsg);
        check(echo&&strstr(echo,"first line of prompt\r\n")!=NULL,"echo preserves beginning of long message");
        check(echo&&strstr(echo,"last line of prompt")!=NULL,"echo preserves end of long message");
        check(echo&&strstr(echo,"line 4\r\n")!=NULL,"echo preserves middle lines of long message");
        free(echo);
        echo=vs_tui_format_submitted_echo("code:\n\tif (a < b) {\n\t\treturn 1;\n\t}\n");
        check(echo&&strstr(echo,"\tif (a < b) {\r\n")!=NULL,"echo preserves tabs and code indentation");
        free(echo);
        echo=vs_tui_format_submitted_echo("ok\x1b[2J" "evil\x07\r\nnext");
        check(echo&&strstr(echo,"\x1b")==NULL&&strchr(echo,'\a')==NULL,"echo strips terminal escape and control bytes");
        check(echo&&strstr(echo,"ok?")!=NULL&&strstr(echo,"evil?")!=NULL,"echo replaces control bytes without dropping surrounding text");
        check(echo&&strstr(echo,"evil?\r\nnext")!=NULL,"echo normalises CRLF cleanly");
        free(echo);
        echo=vs_tui_format_submitted_echo("");
        check(echo&&echo[0]==0,"empty prompt echoes as empty string");
        free(echo);
        (void)k;
    }
    {
        char label[256],*item,*list;int i;
        vs_tui_submitted_clear();
        check(vs_tui_submitted_count()==0,"submitted store starts empty after clear");
        check(vs_tui_submitted_get(1)==NULL,"empty store get returns NULL");
        vs_tui_submitted_add("");vs_tui_submitted_add(NULL);
        check(vs_tui_submitted_count()==0,"empty and NULL inputs are not stored");
        vs_tui_submitted_add("message one\nline two of one\nEND_ONE");
        vs_tui_submitted_add("message one\nline two of one\nEND_ONE");
        check(vs_tui_submitted_count()==1,"consecutive duplicate submission deduplicated");
        vs_tui_submitted_add("second message with tab\n\tindent\nEND_TWO");
        check(vs_tui_submitted_count()==2,"second distinct message appended");
        vs_tui_submitted_add("/expand-paste 1");
        check(vs_tui_submitted_count()==2,"expand command itself is not added to ring");
        vs_tui_submitted_label(1,label,sizeof(label));
        check(strstr(label,"#1")!=NULL&&strstr(label,"END_ONE")==NULL,"label has index and stays on first line");
        check(strchr(label,'\n')==NULL&&strchr(label,'\r')==NULL,"label is single line");
        item=vs_tui_format_submitted_item(1);
        check(item&&strstr(item,"--- Message #1 of 2")!=NULL,"item carries header with index and total");
        check(item&&strstr(item,"message one\r\nline two of one\r\nEND_ONE")!=NULL,"item contains full multi-line body");
        check(item&&strstr(item,"--- End of message #1 ---")!=NULL,"item has closing footer");
        free(item);
        item=vs_tui_format_submitted_item(2);
        check(item&&strstr(item,"\tindent\r\nEND_TWO")!=NULL,"item 2 preserves tab indentation and end");
        free(item);
        check(vs_tui_format_submitted_item(0)==NULL&&vs_tui_submitted_get(3)==NULL,"out-of-range item returns NULL");
        list=vs_tui_format_submitted_list();
        check(list&&strstr(list,"#1")!=NULL&&strstr(list,"#2")!=NULL&&strstr(list,"/expand-paste N")!=NULL,"list shows all retained indices and hint");
        free(list);
        for(i=0;i<VS_TUI_SUBMITTED_MAX+5;i++){char m[64];snprintf(m,sizeof(m),"ring msg %d",i);vs_tui_submitted_add(m);}
        check(vs_tui_submitted_count()==VS_TUI_SUBMITTED_MAX,"ring never exceeds max capacity");
        check(vs_tui_submitted_get(VS_TUI_SUBMITTED_MAX)&&strstr(vs_tui_submitted_get(VS_TUI_SUBMITTED_MAX),"ring msg")!=NULL,"newest retained slot holds latest message");
        check(strcmp(vs_tui_submitted_get(VS_TUI_SUBMITTED_MAX),"ring msg 36")==0,"latest retained item is exact newest text");
        check(vs_tui_submitted_get(1)&&strcmp(vs_tui_submitted_get(1),"ring msg 5")==0,"oldest retained slot evicted cleanly");
        item=vs_tui_format_submitted_item(VS_TUI_SUBMITTED_MAX);
        check(item&&strstr(item,"ring msg 36")!=NULL,"ring item format works after wrap");
        free(item);
        vs_tui_submitted_clear();
        list=vs_tui_format_submitted_list();
        check(list&&strstr(list,"No submitted messages")!=NULL,"empty list explains nothing is retained");
        free(list);
    }
    {
        VSTUIMouseEvent ev;
        check(vs_tui_mouse_parse_sgr("<0;12;7M", strlen("<0;12;7M"),&ev)&&ev.press&&ev.button==0&&ev.x==12&&ev.y==7,"SGR left press parsed with coords");
        check(vs_tui_mouse_parse_sgr("<0;12;7m", strlen("<0;12;7m"),&ev)&&!ev.press&&ev.button==0,"SGR release distinguished from press");
        check(vs_tui_mouse_parse_sgr("<64;5;9M", strlen("<64;5;9M"),&ev)&&ev.press&&ev.button==64,"SGR wheel-up parsed as 64");
        check(vs_tui_mouse_parse_sgr("<65;5;9M", strlen("<65;5;9M"),&ev)&&ev.button==65,"SGR wheel-down parsed as 65");
        check(vs_tui_mouse_parse_sgr("<4;3;2M", strlen("<4;3;2M"),&ev)&&ev.shift&&ev.button==0,"SGR Shift modifier detected");
        check(!vs_tui_mouse_parse_sgr("<0;12;7", strlen("<0;12;7"),&ev),"truncated mouse sequence rejected");
        check(!vs_tui_mouse_parse_sgr("0;12;7M", strlen("0;12;7M"),&ev),"missing '<' rejected");
        check(!vs_tui_mouse_parse_sgr("<0;0;5M", strlen("<0;0;5M"),&ev),"zero column rejected");
        check(vs_tui_mouse_parse_sgr("<0;2000;1000M", strlen("<0;2000;1000M"),&ev)&&ev.x==2000&&ev.y==1000,"wide SGR coordinates parsed");
    }

    {
        char dir[]="/tmp/vs-mouse-conf-XXXXXX",cfg[512],nested[512],oldhome[1024],content[1024];
        const char *old=getenv("HOME");struct stat st;
        FILE *f;size_t nread,mouse_lines;char line[256];
        if(old)snprintf(oldhome,sizeof(oldhome),"%s",old);
        if(mkdtemp(dir)){
            setenv("HOME",dir,1);
            check(vs_tui_mouse_mode_parse("auto")==-1&&vs_tui_mouse_mode_parse(" ON ")==1&&vs_tui_mouse_mode_parse("off")==0&&vs_tui_mouse_mode_parse("0")==0&&vs_tui_mouse_mode_parse("yes")==1&&vs_tui_mouse_mode_parse("bogus")==-2&&vs_tui_mouse_mode_parse(NULL)==-2,"mouse mode string parser handles valid and invalid inputs");
            check(strcmp(vs_tui_mouse_mode_name(1),"on")==0&&strcmp(vs_tui_mouse_mode_name(0),"off")==0&&strcmp(vs_tui_mouse_mode_name(-1),"auto")==0,"mouse mode names map back to canonical strings");
            check(vs_tui_mouse_config_path(cfg,sizeof(cfg))==0&&strstr(cfg,"/.vibesolaris/tui.conf")!=NULL,"mouse config path resolves under $HOME/.vibesolaris");
            check(vs_tui_mouse_mode_load_file(NULL)==-1,"missing saved config defaults to auto (-1)");
            check(vs_tui_mouse_mode_save_file(NULL,1)==0&&vs_tui_mouse_mode_load_file(NULL)==1,"saving on creates directory and loads back on (1)");
            snprintf(nested,sizeof(nested),"%s/.vibesolaris",dir);
            check(stat(nested,&st)==0&&S_ISDIR(st.st_mode),"parent .vibesolaris directory created by save");
            snprintf(nested,sizeof(nested),"%s/.vibesolaris/tui.conf",dir);
            check(stat(nested,&st)==0&&(st.st_mode&077)==0,"saved tui.conf is private (0600)");
            check(vs_tui_mouse_mode_save_file(NULL,0)==0&&vs_tui_mouse_mode_load_file(NULL)==0,"saving off overwrites and loads back off (0)");
            /* Pre-seed unrelated setting and confirm save preserves it without duplicate mouse keys. */
            f=fopen(nested,"w");if(f){fputs("editor=vim\nmouse=off\n",f);fclose(f);}
            check(vs_tui_mouse_mode_save_file(NULL,-1)==0,"saving auto succeeds");
            f=fopen(nested,"r");content[0]=0;nread=0;mouse_lines=0;
            if(f){while(fgets(line,sizeof(line),f)){size_t l=strlen(line);if(nread+l<sizeof(content)-1){memcpy(content+nread,line,l);nread+=l;content[nread]=0;}if(strncmp(line,"mouse=",6)==0)mouse_lines++;}fclose(f);}
            check(strstr(content,"editor=vim\n")!=NULL&&mouse_lines==1&&strstr(content,"mouse=auto\n")!=NULL,"save preserves unrelated keys and replaces mouse key without duplicates");
            check(vs_tui_mouse_mode_load_file(nested)==-1,"explicitly saved auto loads back as -1");
            check(vs_tui_mouse_mode_save_file(nested,7)==-1&&vs_tui_mouse_mode_load_file(nested)==-1,"invalid mode rejected by save and leaves file intact");
            unlink(nested);
            check(vs_tui_mouse_mode_load_file(nested)==-1,"deleted config falls back to auto");
            rmdir("/tmp/vs-mouse-conf-XXXXXX"); /* fails harmlessly while .vibesolaris exists */
            {char sub[512];snprintf(sub,sizeof(sub),"%s/.vibesolaris",dir);rmdir(sub);rmdir(dir);}
        } else check(0,"mkdtemp for mouse config test");
        if(old)setenv("HOME",oldhome,1);else unsetenv("HOME");
    }
    {
        char dir[]="/tmp/vs-tui-prefs-XXXXXX",cfg[512],v[128],sub[512];
        if(mkdtemp(dir)){
            snprintf(cfg,sizeof(cfg),"%s/.vibesolaris/tui.conf",dir);
            check(vs_tui_pref_save(cfg,"mouse","on")==0&&vs_tui_pref_save(cfg,"colour","off")==0&&vs_tui_pref_save(cfg,"mode","plan")==0&&vs_tui_pref_save(cfg,"effort","high")==0,"multiple TUI prefs saved into one tui.conf");
            check(vs_tui_pref_load(cfg,"mouse",v,sizeof(v))==0&&strcmp(v,"on")==0,"mouse pref survives later saves");
            check(vs_tui_pref_load(cfg,"colour",v,sizeof(v))==0&&strcmp(v,"off")==0,"colour pref survives later saves");
            check(vs_tui_pref_load(cfg,"mode",v,sizeof(v))==0&&strcmp(v,"plan")==0,"mode pref survives later saves");
            check(vs_tui_pref_load(cfg,"effort",v,sizeof(v))==0&&strcmp(v,"high")==0,"effort pref survives later saves");
            check(vs_tui_mouse_mode_load_file(cfg)==1,"mouse loader still reads shared tui.conf");
            check(vs_tui_mouse_mode_save_file(cfg,0)==0,"mouse save uses shared pref writer");
            check(vs_tui_pref_load(cfg,"mode",v,sizeof(v))==0&&strcmp(v,"plan")==0,"mouse mode change does not clobber saved workflow mode");
            check(vs_tui_pref_save(cfg,"mouse","auto")==0,"re-saving existing key succeeds");
            check(vs_tui_pref_load(cfg,"missing",v,sizeof(v))==-1,"missing key load returns -1");
            check(vs_tui_pref_save(cfg,"bad\nkey","x")==-1&&vs_tui_pref_save(cfg,"goodkey","a\nb")==0&&vs_tui_pref_load(cfg,"goodkey",v,sizeof(v))==0&&strcmp(v,"a")==0,"injection in keys rejected and newline values stripped to single line");
            snprintf(sub,sizeof(sub),"%s/.vibesolaris",dir);unlink(cfg);rmdir(sub);rmdir(dir);
        } else check(0,"mkdtemp for shared tui prefs");
        check(vs_tui_colour_mode_parse("auto")==-1&&vs_tui_colour_mode_parse("always")==1&&vs_tui_colour_mode_parse("never")==0&&vs_tui_colour_mode_parse("x")==-2,"colour mode parser accepts aliases and rejects garbage");
        check(vs_tui_exec_mode_parse("plan")==1&&vs_tui_exec_mode_parse("Manual")==2&&vs_tui_exec_mode_parse("auto")==0&&vs_tui_exec_mode_parse("bad")==-1,"workflow mode parser maps plan/manual/auto and rejects unknown");
        check(vs_tui_effort_parse("default")==0&&vs_tui_effort_parse("low")==1&&vs_tui_effort_parse("medium")==2&&vs_tui_effort_parse("high")==3&&vs_tui_effort_parse("xhigh")==4&&vs_tui_effort_parse("max")==5&&vs_tui_effort_parse("ultracode")==6&&vs_tui_effort_parse("bad")==-1,"effort parser covers 0..6 and rejects unknown");
        check(strcmp(vs_tui_effort_name(6),"ultracode")==0&&strcmp(vs_tui_effort_name(0),"default")==0&&strcmp(vs_tui_colour_mode_name(-1),"auto")==0&&strcmp(vs_tui_exec_mode_name(2),"manual")==0,"preference names map back to canonical strings");
    }
    vs_tui_stream_free(&s);
    if(failures){printf("%d failure(s)\n",failures);return 1;}
    puts("all TUI stream tests passed");
    return 0;
}
