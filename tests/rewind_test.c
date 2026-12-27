/* Unit tests for checkpoint-based conversation rewind. */
#include "vibesolaris.h"
#include "rewind.h"

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int tests_run;
static int tests_passed;

#define CHECK(condition) do { \
    tests_run++; \
    if (!(condition)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        return 0; \
    } \
    tests_passed++; \
} while (0)

static int make_temp_dir(char *path, size_t size) {
    int result;
    snprintf(path, size, "/tmp/vibesolaris-rewind-XXXXXX");
    result = mkdtemp(path) != NULL;
    if (result) {
        char checkpoints[VS_MAX_PATH];
        snprintf(checkpoints, sizeof(checkpoints), "%s/.vibesolaris", path);
        if (mkdir(checkpoints, 0700) != 0) return 0;
        snprintf(checkpoints, sizeof(checkpoints), "%s/.vibesolaris/checkpoints", path);
        if (mkdir(checkpoints, 0700) != 0) return 0;
    }
    return result;
}

static void remove_temp_tree(const char *dir) {
    char path[VS_MAX_PATH];
    snprintf(path, sizeof(path), "%s/.vibesolaris/checkpoints", dir);
    rmdir(path);
    snprintf(path, sizeof(path), "%s/.vibesolaris", dir);
    rmdir(path);
    rmdir(dir);
}

static int write_text(const char *path, const char *text) {
    FILE *f = fopen(path, "w");
    if (!f) return 0;
    if (fputs(text, f) == EOF) {
        fclose(f);
        return 0;
    }
    return fclose(f) == 0;
}

static int read_text(const char *path, char *buffer, size_t size) {
    FILE *f = fopen(path, "r");
    size_t n;
    if (!f) return 0;
    n = fread(buffer, 1, size - 1, f);
    buffer[n] = '\0';
    fclose(f);
    return 1;
}

static void add_message(VSContext *ctx, int index) {
    char role[32];
    char content[64];
    snprintf(role, sizeof(role), "role-%d", index);
    snprintf(content, sizeof(content), "message-%d", index);
    snprintf(ctx->agent_history[index].role,
             sizeof(ctx->agent_history[index].role), "%s", role);
    ctx->agent_history[index].content = strdup(content);
    assert(ctx->agent_history[index].content != NULL);
    ctx->agent_history_count = index + 1;
}

static int test_null_and_invalid_arguments(void) {
    VSContext context;
    VSRewindStore store;
    memset(&context, 0, sizeof(context));
    memset(&store, 0, sizeof(store));

    CHECK(vs_get_checkpoint_path_for_turn(NULL, 0) == NULL);
    CHECK(vs_get_checkpoint_path_for_turn(&context, -1) == NULL);
    CHECK(vs_restore_from_checkpoint(NULL, "x") == -1);
    CHECK(vs_restore_from_checkpoint(&context, NULL) == -1);
    CHECK(vs_remove_last_messages(NULL, 1) == -1);
    CHECK(vs_remove_last_messages(&context, 0) == -1);
    CHECK(vs_remove_last_messages(&context, -1) == -1);
    CHECK(vs_rewind(NULL, 1) == -1);
    CHECK(vs_rewind(&context, 0) == -1);
    CHECK(vs_rewind(&context, -1) == -1);
    CHECK(vs_rewind_undo(&store, &context, 0) == -1);
    return 1;
}

static int test_checkpoint_path(void) {
    char dir[VS_MAX_PATH];
    char path[VS_MAX_PATH];
    char *found;
    VSContext context;
    memset(&context, 0, sizeof(context));

    CHECK(make_temp_dir(dir, sizeof(dir)));
    snprintf(context.cwd, sizeof(context.cwd), "%s", dir);
    CHECK(vs_get_checkpoint_path_for_turn(&context, 4) == NULL);
    snprintf(path, sizeof(path), "%s/.vibesolaris/checkpoints/turn_4.checkpoint", dir);
    CHECK(write_text(path, ""));
    found = vs_get_checkpoint_path_for_turn(&context, 4);
    CHECK(found != NULL);
    CHECK(found && strcmp(found, path) == 0);
    free(found);
    remove_temp_tree(dir);
    return 1;
}

static int test_restore_checkpoint(void) {
    char dir[VS_MAX_PATH];
    char checkpoint[VS_MAX_PATH];
    char target[VS_MAX_PATH];
    char contents[128];
    VSContext context;
    char checkpoint_text[1024];

    memset(&context, 0, sizeof(context));
    CHECK(make_temp_dir(dir, sizeof(dir)));
    snprintf(context.cwd, sizeof(context.cwd), "%s", dir);
    snprintf(target, sizeof(target), "%s/restored.txt", dir);
    CHECK(write_text(target, "before\n"));
    snprintf(checkpoint, sizeof(checkpoint), "%s/checkpoint", dir);
    snprintf(checkpoint_text, sizeof(checkpoint_text),
             "FILE: %s\nSIZE: 8\n---\nrestored\n===\n", target);
    CHECK(write_text(checkpoint, checkpoint_text));
    CHECK(vs_restore_from_checkpoint(&context, checkpoint) == 0);
    CHECK(read_text(target, contents, sizeof(contents)));
    CHECK(strcmp(contents, "restored\n") == 0);
    CHECK(vs_restore_from_checkpoint(&context, "/does/not/exist") == -1);
    remove_temp_tree(dir);
    return 1;
}

static int test_remove_last_messages(void) {
    VSContext context;
    memset(&context, 0, sizeof(context));
    add_message(&context, 0);
    add_message(&context, 1);
    add_message(&context, 2);
    add_message(&context, 3);
    CHECK(context.agent_history_count == 4);
    CHECK(vs_remove_last_messages(&context, 2) == 0);
    CHECK(context.agent_history_count == 2);
    CHECK(strcmp(context.agent_history[0].content, "message-0") == 0);
    CHECK(vs_remove_last_messages(&context, 99) == 0);
    CHECK(context.agent_history_count == 0);
    return 1;
}

static int test_rewind_no_checkpoint(void) {
    char dir[VS_MAX_PATH];
    VSContext context;
    memset(&context, 0, sizeof(context));
    CHECK(make_temp_dir(dir, sizeof(dir)));
    snprintf(context.cwd, sizeof(context.cwd), "%s", dir);
    add_message(&context, 0);
    add_message(&context, 1);
    CHECK(vs_rewind(&context, 1) == -1);
    CHECK(context.agent_history_count == 2);
    vs_remove_last_messages(&context, 99);
    remove_temp_tree(dir);
    return 1;
}

static int test_successful_rewind(void) {
    char dir[VS_MAX_PATH];
    char checkpoint[VS_MAX_PATH];
    char target[VS_MAX_PATH];
    char contents[128];
    char checkpoint_text[1024];
    VSContext context;

    memset(&context, 0, sizeof(context));
    CHECK(make_temp_dir(dir, sizeof(dir)));
    snprintf(context.cwd, sizeof(context.cwd), "%s", dir);
    snprintf(target, sizeof(target), "%s/state.txt", dir);
    CHECK(write_text(target, "new\n"));
    snprintf(checkpoint, sizeof(checkpoint),
             "%s/.vibesolaris/checkpoints/turn_1.checkpoint", dir);
    snprintf(checkpoint_text, sizeof(checkpoint_text),
             "FILE: %s\nSIZE: 8\n---\nold\n===\n", target);
    CHECK(write_text(checkpoint, checkpoint_text));

    /* Four messages represent two turns; rewinding one uses turn_1. */
    add_message(&context, 0);
    add_message(&context, 1);
    add_message(&context, 2);
    add_message(&context, 3);
    CHECK(vs_rewind(&context, 1) == 0);
    CHECK(context.agent_history_count == 2);
    CHECK(read_text(target, contents, sizeof(contents)));
    CHECK(strcmp(contents, "old\n") == 0);
    vs_remove_last_messages(&context, 99);
    remove_temp_tree(dir);
    return 1;
}

int main(void) {
    int ok = 1;
    ok = test_null_and_invalid_arguments() && ok;
    ok = test_checkpoint_path() && ok;
    ok = test_restore_checkpoint() && ok;
    ok = test_remove_last_messages() && ok;
    ok = test_rewind_no_checkpoint() && ok;
    ok = test_successful_rewind() && ok;
    printf("rewind tests: %d/%d passed\n", tests_passed, tests_run);
    return ok ? 0 : 1;
}
