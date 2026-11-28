/* SPDX-License-Identifier: Unlicense */
/* Unit tests for src/conversation.c — per-project conversation persistence.
 *
 * The earlier implementation wrote raw (unescaped) text into JSON string
 * fields, so any quote or newline in a message corrupted the file and every
 * restore silently lost data.  These tests pin down the escaped round-trip.
 *
 * Links only src/conversation.c; vs_history_add and vs_trace are stubbed so
 * the test stays hermetic (no util.o / mcp.o dependency chain). */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int failures = 0;
static int checks = 0;

#define check(cond, msg) do { \
    checks++; \
    if (!(cond)) { failures++; printf("FAIL: %s (line %d)\n", msg, __LINE__); } \
} while (0)

/* ---- stubs ---- */
void vs_trace(VSContext *c, const char *kind, const char *detail)
{ (void)c; (void)kind; (void)detail; }

/* Minimal stand-in for the real util.c version: append, evicting nothing. */
void vs_history_add(VSContext *ctx, const char *role, const char *content)
{
    VSHistoryMessage *m;
    char *c;
    if (!ctx || !content || ctx->history_count >= VS_MAX_HISTORY) return;
    c = (char*)malloc(strlen(content) + 1);
    if (!c) return;
    strcpy(c, content);
    m = &ctx->history[ctx->history_count];
    memset(m, 0, sizeof(*m));
    strncpy(m->role, role ? role : "user", sizeof(m->role) - 1);
    m->content = c;
    m->bytes = strlen(c);
    ctx->history_count++;
}

static VSContext *new_ctx(void)
{
    return (VSContext*)calloc(1, sizeof(VSContext));
}

static void free_ctx(VSContext *ctx)
{
    int i;
    if (!ctx) return;
    for (i = 0; i < ctx->history_count; i++) free(ctx->history[i].content);
    for (i = 0; i < ctx->agent_history_count; i++) free(ctx->agent_history[i].content);
    free(ctx->agent_checkpoint);
    free(ctx);
}

static int file_exists(const char *path)
{
    return access(path, F_OK) == 0;
}

int main(void)
{
    static char tmpl[] = "/tmp/vibesolaris-conv-home-XXXXXX";
    char *home = mkdtemp(tmpl);
    char path[VS_MAX_PATH];
    char id_a[96], id_b[96], id_c[96];
    char id2_a[96];
    VSContext *ctx;
    const char *nasty = "quote: \" backslash: \\ newline:\nsecond line\ttab é中"
                        "文 and trailing backslash:\\";
    int rc;

    if (!home) { printf("FAIL: mkdtemp\n"); return 1; }
    setenv("HOME", home, 1);

    /* ---- conversation id ---- */
    vs_conversation_id_for_cwd("/export/home/solaris/git/crashdetector", id_a, sizeof(id_a));
    vs_conversation_id_for_cwd("/export/home/solaris/git/crashdetector", id2_a, sizeof(id2_a));
    vs_conversation_id_for_cwd("/Users/Apple/git/vibesolaris", id_b, sizeof(id_b));
    vs_conversation_id_for_cwd("/tmp/my app (v2)", id_c, sizeof(id_c));
    check(strcmp(id_a, id2_a) == 0, "id is stable for same path");
    check(strcmp(id_a, id_b) != 0, "id differs across paths");
    check(strchr(id_c, '/') == NULL && strchr(id_c, ' ') == NULL,
          "id sanitizes basename (no separators/spaces)");
    check(strncmp(id_c, "my_app__v2_", 10) == 0, "id basename sanitized to safe chars");
    check(strlen(id_a) > 17, "id includes the 16-hex hash suffix");

    /* ---- missing file ---- */
    ctx = new_ctx();
    rc = vs_conversation_load(ctx, "does-not-exist-yet");
    check(rc == -1, "load of missing conversation returns -1");
    check(ctx->history_count == 0, "missing load adds no history");
    free_ctx(ctx);

    /* ---- round trip with hostile content ---- */
    ctx = new_ctx();
    vs_history_add(ctx, "user", nasty);
    vs_history_add(ctx, "assistant", "reply with \"quotes\"\nand\nnewlines");
    ctx->agent_history_count = 0;
    {   /* one ephemeral agent_history entry */
        VSHistoryMessage *m = &ctx->agent_history[0];
        memset(m, 0, sizeof(*m));
        strncpy(m->role, "user", sizeof(m->role) - 1);
        m->content = (char*)malloc(strlen("ephemeral \"note\"\nline2") + 1);
        strcpy(m->content, "ephemeral \"note\"\nline2");
        m->bytes = strlen(m->content);
        ctx->agent_history_count = 1;
        ctx->agent_history_bytes = m->bytes;
    }
    ctx->agent_checkpoint = (char*)malloc(strlen("ckpt \"data\"\nline2") + 1);
    strcpy(ctx->agent_checkpoint, "ckpt \"data\"\nline2");
    ctx->agent_checkpoint_bytes = strlen(ctx->agent_checkpoint);

    rc = vs_conversation_save(ctx, id_a);
    check(rc == 0, "save returns 0");
    snprintf(path, sizeof(path), "%s/.vibesolaris/conversations/%s.jsonl", home, id_a);
    check(file_exists(path), "save writes the JSONL file");

    /* the saved file must quote string values (the old bug wrote raw text) */
    {
        FILE *f = fopen(path, "r");
        char line[4096];
        int saw_quoted_content = 0;
        check(f != NULL, "saved file is readable");
        if (f) {
            while (fgets(line, sizeof(line), f)) {
                if (strstr(line, "\"content\":\"")) saw_quoted_content = 1;
                if (strstr(line, "\"data\":\"")) saw_quoted_content = 1;
            }
            fclose(f);
        }
        check(saw_quoted_content, "saved JSONL quotes its string values");
    }
    free_ctx(ctx);

    /* fresh context, load back */
    ctx = new_ctx();
    rc = vs_conversation_load(ctx, id_a);
    check(rc == 0, "load returns 0");
    check(ctx->history_count == 2, "both history messages restored");
    if (ctx->history_count == 2) {
        check(strcmp(ctx->history[0].content, nasty) == 0,
              "hostile user message round-trips byte-for-byte");
        check(strcmp(ctx->history[0].role, "user") == 0, "role restored");
        check(strcmp(ctx->history[1].content, "reply with \"quotes\"\nand\nnewlines") == 0,
              "assistant message round-trips");
    }
    check(ctx->agent_history_count == 1, "agent_history restored");
    if (ctx->agent_history_count == 1)
        check(strcmp(ctx->agent_history[0].content, "ephemeral \"note\"\nline2") == 0,
              "agent_history content round-trips");
    check(ctx->agent_checkpoint && strcmp(ctx->agent_checkpoint, "ckpt \"data\"\nline2") == 0,
          "checkpoint round-trips");

    /* loading again onto a loaded context appends (mirrors resume-then-save) */
    rc = vs_conversation_load(ctx, id_a);
    check(rc == 0 && ctx->history_count == 4, "double load appends history");

    /* ---- list and delete ---- */
    {
        char *list = vs_conversation_list(20);
        check(list && strstr(list, id_a) != NULL, "list contains saved id");
        free(list);
    }
    rc = vs_conversation_delete(id_a);
    check(rc == 0, "delete returns 0");
    check(!file_exists(path), "delete removes the file");
    {
        char *list = vs_conversation_list(20);
        check(list && strstr(list, id_a) == NULL, "list no longer contains deleted id");
        free(list);
    }
    free_ctx(ctx);

    /* ---- empty context saves and restores cleanly ---- */
    ctx = new_ctx();
    rc = vs_conversation_save(ctx, id_b);
    check(rc == 0, "empty context saves");
    free_ctx(ctx);
    ctx = new_ctx();
    rc = vs_conversation_load(ctx, id_b);
    check(rc == 0 && ctx->history_count == 0, "empty round-trip loads zero messages");
    free_ctx(ctx);

    printf("Result: %d/%d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
