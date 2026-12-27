#!/usr/bin/env python3
"""Headless Ctrl+V regression using the production TUI key handler."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / "src/tui.c").read_text()
start = source.index("        if(ch==22){")
end = source.index("        if(ch==15){", start)
handler = source[start:end]
assert "Ctrl+V or /paste-image for macOS images" in source
harness = r'''
#include <assert.h>
#include <stddef.h>
#include <string.h>
static int result, calls, clears, reserves, redraws, successes, errors;
static void *tui_active_ctx = (void *)1;
static int tui_paste_clipboard_image(void *ctx) {
    assert(ctx == tui_active_ctx); calls++; return result;
}
static void tui_clear_popup(int rows) { assert(rows == 3); }
static void tui_clear_composer_view(void) { clears++; }
static void tui_reserve_editor(void) { reserves++; }
static void successf(const char *s) { assert(strstr(s, "attached")); successes++; }
static void errorf(const char *s) { assert(strstr(s, "/attach PATH")); errors++; }
static void tui_redraw_editor(char *buf, size_t cursor, int selected, int dismissed, int *rows) {
    assert(!strcmp(buf, "draft text")); assert(cursor == 5);
    assert(selected == 1 && dismissed == 0 && *rows == 0); redraws++;
}
static void key(unsigned char ch) {
    char buf[32] = "draft text";
    size_t cursor = 5;
    int slash_selected = 1, slash_dismissed = 0, popup_rows = 3;
    do {
HANDLER
    } while (0);
    assert(!strcmp(buf, "draft text") && cursor == 5);
}
int main(void) {
    result = 0; key(22);
    assert(calls == 1 && successes == 1 && errors == 0);
    result = -1; key(22);
    assert(calls == 2 && successes == 1 && errors == 1);
    assert(clears == 2 && reserves == 2 && redraws == 2);
    key('x'); key('\n');
    assert(calls == 2); /* Ordinary text never requests clipboard attachments. */
    return 0;
}
'''.replace("HANDLER", handler)
with tempfile.TemporaryDirectory(prefix="vs-tui-paste-test-") as folder:
    path = Path(folder)
    (path / "test.c").write_text(harness)
    subprocess.run([os.environ.get("CC", "cc"), "-std=c99", "-Wall", "-Wextra", "-Werror", str(path / "test.c"), "-o", str(path / "test")], check=True)
    subprocess.run([str(path / "test")], check=True)
print("TUI attachment shortcut: success, failure, draft preservation and ordinary text passed")

# Compile the actual path/URI parser independently of the terminal renderer.
parser = source[source.index("static int tui_paste_files("):source.index("\n#ifdef __APPLE__", source.index("static int tui_paste_files("))]
files_harness = r'''
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#define VS_MAX_ATTACH 4
#define VS_MAX_PATH 4096
typedef struct { int attachment_count; } VSContext;
static int calls, fail_at;
static char attached[VS_MAX_ATTACH][VS_MAX_PATH];
static int vs_attach(VSContext *c,const char *path) {
    calls++;
    if(c->attachment_count>=VS_MAX_ATTACH || calls==fail_at)return -1;
    strcpy(attached[c->attachment_count++],path);return 0;
}
PARSER
static int paste(VSContext *c,const char *s) { return tui_paste_files(c,s,strlen(s)); }
int main(int argc,char **argv) {
    VSContext c={0};char input[16384],uri[16384];
    assert(argc==3);
    assert(paste(&c,"ordinary clipboard text")==0 && !c.attachment_count);
    assert(paste(&c,"https://example.org/file.txt")==0);
    assert(paste(&c,"file://remotehost/tmp/test")==0);
    assert(paste(&c,"file:///tmp/%00bad")==0);
    assert(paste(&c,"file:///tmp/%GG")==0);
    assert(paste(&c,"file:///tmp/x?query")==0);
    assert(paste(&c,"/does/not/exist")==0);
    assert(paste(&c,"/tmp")==0);
    assert(paste(&c,argv[1])==1 && c.attachment_count==1);
    assert(!strcmp(attached[0],argv[1]));
    c.attachment_count=0;calls=0;
    snprintf(input,sizeof(input),"%s\r\n%s\n",argv[1],argv[2]);
    assert(paste(&c,input)==1 && c.attachment_count==2);
    c.attachment_count=0;calls=0;
    snprintf(input,sizeof(input),"%s\nordinary prose",argv[1]);
    assert(paste(&c,input)==0 && !c.attachment_count && !calls);
    snprintf(input,sizeof(input),"%s\n%s",argv[1],argv[2]);
    fail_at=2;
    assert(paste(&c,input)==0 && !c.attachment_count); /* rollback */
    fail_at=0;calls=0;
    /* Failure must preserve attachments that predate this paste. */
    assert(paste(&c,argv[1])==1 && c.attachment_count==1);
    calls=0;fail_at=2;
    assert(paste(&c,input)==0 && c.attachment_count==1);
    assert(!strcmp(attached[0],argv[1]));
    fail_at=0;calls=0;c.attachment_count=0;
    snprintf(input,sizeof(input),"%s\nfile:///tmp/%%GG",argv[1]);
    assert(paste(&c,input)==0 && !c.attachment_count && !calls);
    snprintf(uri,sizeof(uri),"# URI list\nfile://localhost%s\n",argv[1]);
    assert(paste(&c,uri)==1 && c.attachment_count==1);
    c.attachment_count=0;calls=0;
    /* argv[2] ends in a space-bearing filename. Percent encoding is URI-only. */
    {
        size_t i,j=0;strcpy(uri,"file://");j=7;
        for(i=0;argv[2][i];i++)if(argv[2][i]==' '){memcpy(uri+j,"%20",3);j+=3;}else uri[j++]=argv[2][i];
        uri[j]=0;
    }
    assert(paste(&c,uri)==1 && !strcmp(attached[0],argv[2]));
    assert(tui_paste_files(&c,"/tmp\0hidden",11)==0);
    {
        char *large=malloc(65537);assert(large);memset(large,'x',65537);
        assert(tui_paste_files(&c,large,65537)==0);free(large);
    }
    c.attachment_count=VS_MAX_ATTACH;calls=0;
    assert(paste(&c,argv[1])==0 && c.attachment_count==VS_MAX_ATTACH);
    return 0;
}
'''.replace("PARSER", parser)
with tempfile.TemporaryDirectory(prefix="vs-tui-files-test-") as folder:
    path = Path(folder)
    files = [path / "file.txt", path / "file with spaces.txt"]
    for file in files:
        file.write_text("attachment")
    (path / "test.c").write_text(files_harness)
    subprocess.run([os.environ.get("CC", "cc"), "-std=c99", "-Wall", "-Wextra", "-Werror", str(path / "test.c"), "-o", str(path / "test")], check=True)
    subprocess.run([str(path / "test"), *map(str, files)], check=True)
print("TUI local path/URI attachment parser: valid lists, text fallback, rollback, malformed and oversized data passed")
