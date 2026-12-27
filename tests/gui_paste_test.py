#!/usr/bin/env python3
"""Headless clipboard negotiation, repaint, and attachment intake regressions.

Compile production GUI functions against a small X11/editor/attachment seam. PNG
files and URI-list filesystem checks use the real filesystem, not helper mocks.
"""
from pathlib import Path
import os
import struct
import subprocess
import tempfile
import zlib

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / "src/gui.c").read_text()


def function(signature):
    start = source.index(signature)
    return source[start:source.index("\n}", start) + 2] + "\n"


harness = r'''
#define _DEFAULT_SOURCE
#define _DARWIN_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#define UI_INPUT_MAX 128
#define VS_MAX_PATH 1024
#define None 0
#define Success 0
#define True 1
#define AnyPropertyType 0
#define XA_ATOM 4
#define XA_STRING 31
#define PropertyNewValue 0
#define SEL_INPUT 1
#define SEL_MODAL 2
#define CurrentTime 0
typedef unsigned long Atom;
typedef int SelectionKind;
typedef struct { Atom selection, property; } XSelectionEvent;
typedef struct { Atom atom; int state; } XPropertyEvent;
typedef struct {
    char *paste_data; size_t paste_len, paste_cap;
    int paste_incr, paste_failed, paste_target, cursor_visible, painted_valid, dirty;
    Atom paste_selection, paste_requested_target, utf8_atom, incr_atom, paste_atom;
    Atom clipboard_atom, targets_atom, png_atom, uri_list_atom;
    void *dpy; unsigned long win;
    int modal, worker_busy, ctx;
    char status[512], input[UI_INPUT_MAX], modal_text[UI_INPUT_MAX];
} App;
static Atom property_type, converted_target;
static const void *property_data;
static size_t property_len;
static int property_format = 8, property_result, convert_calls, delete_calls;
static unsigned long property_after;
static int attach_calls, attach_fail;
static char last_attachment[VS_MAX_PATH];
static int vs_attach(int *ctx, const char *path) {
    (void)ctx; attach_calls++;
    assert(strlen(path) < sizeof(last_attachment));
    strcpy(last_attachment, path);
    return attach_fail ? -1 : 0;
}
static int modal_accepts_text(const App *a) { return a->modal; }
static SelectionKind active_edit_target(const App *a) {
    return modal_accepts_text(a) ? SEL_MODAL : SEL_INPUT;
}
static int insert_edit_text(App *a, SelectionKind kind, const char *s, size_t n) {
    char *buf = kind == SEL_MODAL ? a->modal_text : a->input;
    size_t len = strlen(buf);
    if (n > UI_INPUT_MAX - len - 1) n = UI_INPUT_MAX - len - 1;
    memcpy(buf + len, s, n); buf[len + n] = 0;
    return n != 0;
}
static int XGetWindowProperty(void *dpy, unsigned long win, Atom property,
    long offset, long length, int del, Atom requested, Atom *type, int *format,
    unsigned long *nitems, unsigned long *after, unsigned char **data) {
    size_t bytes = property_len * (property_format == 32 ? sizeof(Atom) : 1);
    (void)dpy; (void)win; (void)property; (void)offset; (void)length;
    (void)del; (void)requested;
    if (property_result != Success) return property_result;
    *type = property_type; *format = property_format;
    *nitems = property_len; *after = property_after;
    *data = malloc(bytes + 1);
    assert(*data); if (bytes) memcpy(*data, property_data, bytes);
    return Success;
}
static void XFree(void *data) { free(data); }
static void XDeleteProperty(void *dpy, unsigned long win, Atom property) {
    (void)dpy; (void)win; (void)property; delete_calls++;
}
static void XConvertSelection(void *dpy, Atom selection, Atom target,
    Atom property, unsigned long win, unsigned long time) {
    (void)dpy; (void)selection; (void)property; (void)win; (void)time;
    converted_target = target; convert_calls++;
}
static void XFlush(void *dpy) { (void)dpy; }
'''
tests = r'''
static App fresh(void) {
    App a = {0};
    a.paste_target = SEL_INPUT; a.clipboard_atom = a.paste_selection = 10;
    a.utf8_atom = a.paste_requested_target = 11;
    a.incr_atom = 12; a.paste_atom = 13; a.targets_atom = 14;
    a.png_atom = 15; a.uri_list_atom = 16; a.painted_valid = 1;
    return a;
}
static void property(Atom type, const void *data, size_t len) {
    property_type = type; property_data = data; property_len = len;
    property_format = 8; property_after = 0; property_result = Success;
}
static void repainted(const App *a) { assert(a->dirty && !a->painted_valid); }
static void reset_done(const App *a) {
    assert(!a->paste_data && !a->paste_len && !a->paste_cap);
    assert(!a->paste_incr && !a->paste_failed);
}
static void test_text(void) {
    App a = fresh();
    XSelectionEvent se = {10, 13};
    XPropertyEvent pe = {13, PropertyNewValue};
    property(a.utf8_atom, "pasted text", 11);
    handle_paste_selection(&a, &se);
    assert(!strcmp(a.input, "pasted text"));
    repainted(&a); assert(a.cursor_visible); reset_done(&a);

    /* INCR begins without editing, then commits only after the final EOF. */
    a = fresh(); property(a.incr_atom, "size", 4);
    handle_paste_selection(&a, &se);
    assert(a.paste_incr && !a.input[0] && !a.dirty);
    property(a.utf8_atom, "first\r\n", 7); handle_paste_property(&a, &pe);
    property(a.utf8_atom, "second", 6); handle_paste_property(&a, &pe);
    assert(a.paste_incr && !a.input[0] && !a.dirty);
    property(a.utf8_atom, "", 0); handle_paste_property(&a, &pe);
    assert(!strcmp(a.input, "first\nsecond")); repainted(&a); reset_done(&a);

    a = fresh(); a.modal = 1; a.paste_target = SEL_MODAL;
    property(a.utf8_atom, "key", 3); handle_paste_selection(&a, &se);
    assert(!strcmp(a.modal_text, "key") && !a.input[0]); repainted(&a);
    a = fresh(); a.paste_target = SEL_MODAL;
    property(a.utf8_atom, "fallback", 8); handle_paste_selection(&a, &se);
    assert(!strcmp(a.input, "fallback")); repainted(&a);

    a = fresh(); property(a.utf8_atom, "a\0b\rc", 5);
    handle_paste_selection(&a, &se);
    assert(!strcmp(a.input, "ab\nc")); repainted(&a);
    a = fresh(); property(a.utf8_atom, "", 0);
    handle_paste_selection(&a, &se); assert(!a.input[0]); reset_done(&a);
}
static void test_negotiation(void) {
    App a = fresh();
    XSelectionEvent se = {10, 13};
    Atom offered[] = {a.utf8_atom, a.uri_list_atom, a.png_atom};
    convert_calls = delete_calls = 0;
    request_paste(&a, a.clipboard_atom);
    assert(convert_calls == 1 && delete_calls == 1 && converted_target == a.targets_atom);
    property(XA_ATOM, offered, 3); property_format = 32;
    handle_paste_selection(&a, &se);
    assert(converted_target == a.uri_list_atom && a.paste_requested_target == a.uri_list_atom);
    assert(!a.input[0] && !a.dirty);

    a = fresh(); a.paste_requested_target = a.targets_atom;
    property(XA_ATOM, offered + 2, 1); property_format = 32;
    handle_paste_selection(&a, &se); assert(converted_target == a.png_atom);
    a = fresh(); a.paste_requested_target = a.targets_atom;
    property(XA_ATOM, offered, 1); property_format = 32;
    handle_paste_selection(&a, &se); assert(converted_target == a.utf8_atom);
    a = fresh(); a.paste_requested_target = a.targets_atom;
    property(XA_ATOM, offered, 3); /* Invalid atom format must not select binary. */
    handle_paste_selection(&a, &se); assert(converted_target == a.utf8_atom);
    a = fresh(); a.paste_requested_target = a.targets_atom;
    property(XA_ATOM, offered, 3); property_format = 32; property_after = 1;
    handle_paste_selection(&a, &se); assert(converted_target == a.utf8_atom);

    a = fresh(); a.modal = 1; request_paste(&a, a.clipboard_atom);
    assert(a.paste_target == SEL_MODAL && converted_target == a.utf8_atom);
    a = fresh(); request_paste(&a, 99);
    assert(a.paste_selection == 99 && converted_target == a.utf8_atom);
    a = fresh(); a.paste_requested_target = a.targets_atom; se.property = None;
    handle_paste_selection(&a, &se); assert(converted_target == a.utf8_atom);
    handle_paste_selection(&a, &se); assert(converted_target == XA_STRING);
    se.property = a.paste_atom;
    property(XA_STRING, "legacy", 6); handle_paste_selection(&a, &se);
    assert(!strcmp(a.input, "legacy")); repainted(&a);
    a = fresh(); se.selection = 99; convert_calls = 0;
    handle_paste_selection(&a, &se); assert(!convert_calls && !a.dirty);
}
static void test_rejected_transfers(void) {
    App a;
    XSelectionEvent se = {10, 13}; XPropertyEvent pe = {13, PropertyNewValue};
    char big[UI_INPUT_MAX * 2 + 1]; memset(big, 'x', sizeof(big));
    for (int mode = 0; mode < 4; mode++) {
        a = fresh(); property(a.utf8_atom, "bad", 3);
        if (mode == 0) property_after = 1;
        if (mode == 1) property_format = 16;
        if (mode == 2) property_type = a.png_atom;
        if (mode == 3) property(a.utf8_atom, big, sizeof(big));
        handle_paste_selection(&a, &se);
        assert(!a.input[0] && strstr(a.status, "too large or invalid"));
        repainted(&a); reset_done(&a);
    }
    a = fresh(); property(a.incr_atom, "size", 4); handle_paste_selection(&a, &se);
    property(a.utf8_atom, "prefix", 6); handle_paste_property(&a, &pe);
    property(a.utf8_atom, big, sizeof(big)); handle_paste_property(&a, &pe);
    assert(a.paste_failed && !a.input[0]);
    property(a.utf8_atom, "suffix", 6); handle_paste_property(&a, &pe);
    property(a.utf8_atom, "", 0); handle_paste_property(&a, &pe);
    assert(!a.input[0]); repainted(&a); reset_done(&a);
    a = fresh(); a.paste_requested_target = a.png_atom;
    assert(paste_append(&a, (const unsigned char *)"x", GUI_PASTE_BINARY_MAX + 1u) == -1);
    paste_commit(&a); repainted(&a); reset_done(&a);
    a = fresh(); property(a.utf8_atom, "ignored", 7); property_result = 1;
    handle_paste_selection(&a, &se); assert(!a.input[0] && !a.dirty);
    property_result = Success;
}
static void test_uri(void) {
    App a = fresh(); char decoded[VS_MAX_PATH], path[VS_MAX_PATH], uri[4096];
    char dir[] = "/tmp/vs-gui-uri-XXXXXX"; int fd, before;
    const char *invalid[] = {"https://example.com/file", "file://remote/tmp/x", "relative",
        "file:///tmp/%00bad", "file:///tmp/%0", "file:///tmp/%xx", "//server/file"};
    assert(uri_to_path("file://localhost/tmp/a%20b", decoded, sizeof(decoded)) == 0);
    assert(!strcmp(decoded, "/tmp/a b"));
    assert(uri_to_path("file:/tmp/a", decoded, sizeof(decoded)) == 0);
    assert(uri_to_path("/tmp/a%20b", decoded, sizeof(decoded)) == 0);
    assert(!strcmp(decoded, "/tmp/a%20b"));
    assert(uri_to_path("/too-long", decoded, 3) == -1);
    for (size_t i = 0; i < sizeof(invalid)/sizeof(invalid[0]); i++)
        assert(uri_to_path(invalid[i], decoded, sizeof(decoded)) == -1);
    assert(mkdtemp(dir)); snprintf(path, sizeof(path), "%s/a b", dir);
    fd = open(path, O_CREAT | O_WRONLY | O_EXCL, 0600); assert(fd >= 0); assert(close(fd) == 0);
    snprintf(uri, sizeof(uri), "# comment\r\nfile://%s/a%%20b\r\nfile://remote/tmp/x\n%s\n", dir, dir);
    before = attach_calls;
    assert(attach_dropped_uri_list(&a, (const unsigned char *)uri, strlen(uri)) == 1);
    assert(attach_calls == before + 1 && !strcmp(last_attachment, path)); repainted(&a);
    assert(strstr(a.status, "some items skipped"));
    a = fresh(); a.paste_requested_target = a.uri_list_atom;
    property(a.uri_list_atom, uri, strlen(uri));
    XSelectionEvent se = {10, 13}; handle_paste_selection(&a, &se);
    assert(!a.input[0] && !strcmp(last_attachment, path)); repainted(&a); reset_done(&a);
    before = attach_calls; a = fresh(); a.worker_busy = 1;
    assert(!attach_dropped_uri_list(&a, (const unsigned char *)uri, strlen(uri)));
    assert(attach_calls == before && strstr(a.status, "locked")); repainted(&a);
    a = fresh();
    assert(!attach_dropped_uri_list(&a, (const unsigned char *)"a\0b", 3));
    assert(!attach_dropped_uri_list(&a, (const unsigned char *)"x", GUI_PASTE_BINARY_MAX + 1u));
    assert(attach_calls == before);
    attach_fail = 1;
    assert(!attach_dropped_uri_list(&a, (const unsigned char *)uri, strlen(uri)));
    attach_fail = 0;
    assert(unlink(path) == 0 && rmdir(dir) == 0);
}
static void test_png(void) {
    App a = fresh(); struct stat st; unsigned char corrupt[sizeof(png_fixture)];
    char saved[VS_MAX_PATH]; unsigned char readback[sizeof(png_fixture)];
    FILE *file; int before = attach_calls;
    assert(!attach_clipboard_png(&a, NULL, 0));
    assert(!attach_clipboard_png(&a, png_fixture, 32));
    assert(!attach_clipboard_png(&a, png_fixture, GUI_PASTE_BINARY_MAX + 1u));
    memcpy(corrupt, png_fixture, sizeof(corrupt)); corrupt[0] = 0;
    assert(!attach_clipboard_png(&a, corrupt, sizeof(corrupt)));
    memcpy(corrupt, png_fixture, sizeof(corrupt)); memset(corrupt + 16, 0, 4);
    assert(!attach_clipboard_png(&a, corrupt, sizeof(corrupt)));
    memcpy(corrupt, png_fixture, sizeof(corrupt)); corrupt[17] = 1;
    assert(!attach_clipboard_png(&a, corrupt, sizeof(corrupt)));
    memcpy(corrupt, png_fixture, sizeof(corrupt)); corrupt[17] = corrupt[21] = 0x20;
    assert(!attach_clipboard_png(&a, corrupt, sizeof(corrupt)));
    a.worker_busy = 1; assert(!attach_clipboard_png(&a, png_fixture, sizeof(png_fixture)));
    assert(attach_calls == before); repainted(&a);

    a = fresh(); a.paste_requested_target = a.png_atom;
    XSelectionEvent se = {10, 13}; XPropertyEvent pe = {13, PropertyNewValue};
    property(a.incr_atom, "size", 4); handle_paste_selection(&a, &se);
    property(a.png_atom, png_fixture, 17); handle_paste_property(&a, &pe);
    property(a.png_atom, png_fixture + 17, sizeof(png_fixture) - 17); handle_paste_property(&a, &pe);
    assert(attach_calls == before && !a.dirty);
    property(a.png_atom, "", 0); handle_paste_property(&a, &pe);
    assert(attach_calls == before + 1 && !a.input[0]); repainted(&a); reset_done(&a);
    assert(clipboard_temp_count == 1 && clipboard_temp_bytes == sizeof(png_fixture));
    strcpy(saved, last_attachment);
    assert(stat(saved, &st) == 0 && (st.st_mode & 0777) == 0600);
    assert(stat(clipboard_temp_dir, &st) == 0 && (st.st_mode & 0777) == 0700);
    file = fopen(saved, "rb"); assert(file);
    assert(fread(readback, 1, sizeof(readback), file) == sizeof(readback));
    assert(fclose(file) == 0 && !memcmp(readback, png_fixture, sizeof(readback)));
    attach_fail = 1;
    assert(!attach_clipboard_png(&a, png_fixture, sizeof(png_fixture)));
    assert(clipboard_temp_count == 1 && clipboard_temp_bytes == sizeof(png_fixture));
    assert(access(last_attachment, F_OK) == -1); attach_fail = 0;
    size_t count = clipboard_temp_count, bytes = clipboard_temp_bytes;
    before = attach_calls; clipboard_temp_count = GUI_CLIPBOARD_FILES_MAX;
    assert(!attach_clipboard_png(&a, png_fixture, sizeof(png_fixture)));
    clipboard_temp_count = count; clipboard_temp_bytes = GUI_CLIPBOARD_TOTAL_MAX;
    assert(!attach_clipboard_png(&a, png_fixture, sizeof(png_fixture)));
    clipboard_temp_bytes = bytes; assert(attach_calls == before);
    cleanup_clipboard_files(); assert(access(saved, F_OK) == -1);
    assert(access(clipboard_temp_dir, F_OK) == -1);
}
int main(void) {
    test_text(); test_negotiation(); test_rejected_transfers(); test_uri(); test_png();
    puts("GUI clipboard text/negotiation/URI/PNG and failure-bound regressions passed");
    return 0;
}
'''

# Generate a real one-pixel RGBA PNG with valid checksums, using only stdlib.
def png_chunk(kind, data):
    return (struct.pack(">I", len(data)) + kind + data
            + struct.pack(">I", zlib.crc32(kind + data)))


png = (b"\x89PNG\r\n\x1a\n"
       + png_chunk(b"IHDR", struct.pack(">IIBBBBB", 1, 1, 8, 6, 0, 0, 0))
       + png_chunk(b"IDAT", zlib.compress(b"\0\xff\0\0\xff"))
       + png_chunk(b"IEND", b""))
fixture = "static const unsigned char png_fixture[] = {" + ",".join(map(str, png)) + "};\n"
helpers_start = source.index("/* Clipboard data is bounded independently from editor text. */")
helpers = source[helpers_start:source.index("static void paste_reset(", helpers_start)]
functions = "\n".join(function(signature) for signature in (
    "static void paste_reset(",
    "static int paste_append(",
    "static void paste_commit(",
    "static void request_paste(",
    "static void handle_paste_selection(",
    "static void handle_paste_property(",
    "static int hexval(",
    "static int uri_to_path(",
    "static int attach_dropped_uri_list(App *a,",
))
with tempfile.TemporaryDirectory(prefix="vs-gui-paste-") as directory:
    cfile = Path(directory) / "gui_paste.c"
    binary = Path(directory) / "gui_paste"
    cfile.write_text(harness + helpers + functions + fixture + tests)
    subprocess.run([os.environ.get("CC", "cc"), "-std=c99", "-Wall", "-Wextra", "-Werror", str(cfile), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
