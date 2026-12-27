/* SPDX-License-Identifier: Unlicense */
#include "vibesolaris.h"
#include "diff.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <dirent.h>
#include <time.h>

/* Show file changes since last checkpoint */
char *vs_diff_since_checkpoint(VSContext *c, const char *checkpoint_id) {
    char cmd[2048];
    FILE *fp;
    char *result;
    size_t size = 0;
    size_t capacity = 8192;
    char line[1024];

    if (!c) return NULL;

    result = malloc(capacity);
    if (!result) return NULL;
    result[0] = 0;

    /* Use git diff if in git repo */
    if (checkpoint_id) {
        snprintf(cmd, sizeof(cmd), "cd '%s' && git diff %s 2>/dev/null",
                 c->cwd, checkpoint_id);
    } else {
        snprintf(cmd, sizeof(cmd), "cd '%s' && git diff HEAD 2>/dev/null",
                 c->cwd);
    }

    fp = popen(cmd, "r");
    if (!fp) {
        free(result);
        return strdup("Error: Unable to run diff command");
    }

    while (fgets(line, sizeof(line), fp)) {
        size_t len = strlen(line);
        if (size + len + 1 >= capacity) {
            capacity *= 2;
            char *new_result = realloc(result, capacity);
            if (!new_result) {
                free(result);
                pclose(fp);
                return NULL;
            }
            result = new_result;
        }
        strcat(result, line);
        size += len;
    }

    pclose(fp);

    if (size == 0) {
        free(result);
        return strdup("No changes detected");
    }

    return result;
}

/* Show all changed files in working directory */
char *vs_diff_working_tree(VSContext *c) {
    char cmd[2048];
    FILE *fp;
    char *result;
    size_t size = 0;
    size_t capacity = 4096;
    char line[1024];

    if (!c) return NULL;

    result = malloc(capacity);
    if (!result) return NULL;
    result[0] = 0;

    /* Use git status to list changed files */
    snprintf(cmd, sizeof(cmd),
             "cd '%s' && git status --short 2>/dev/null",
             c->cwd);

    fp = popen(cmd, "r");
    if (!fp) {
        free(result);
        return strdup("Error: Unable to run git status");
    }

    while (fgets(line, sizeof(line), fp)) {
        size_t len = strlen(line);
        if (size + len + 1 >= capacity) {
            capacity *= 2;
            char *new_result = realloc(result, capacity);
            if (!new_result) {
                free(result);
                pclose(fp);
                return NULL;
            }
            result = new_result;
        }
        strcat(result, line);
        size += len;
    }

    pclose(fp);

    if (size == 0) {
        free(result);
        return strdup("No changes in working tree");
    }

    return result;
}

/* Show diff for specific file */
char *vs_diff_file(const char *path, const char *checkpoint_id) {
    char cmd[2048];
    FILE *fp;
    char *result;
    size_t size = 0;
    size_t capacity = 8192;
    char line[1024];

    if (!path) return NULL;

    result = malloc(capacity);
    if (!result) return NULL;
    result[0] = 0;

    if (checkpoint_id) {
        snprintf(cmd, sizeof(cmd), "git diff %s -- '%s' 2>/dev/null",
                 checkpoint_id, path);
    } else {
        snprintf(cmd, sizeof(cmd), "git diff HEAD -- '%s' 2>/dev/null",
                 path);
    }

    fp = popen(cmd, "r");
    if (!fp) {
        free(result);
        return strdup("Error: Unable to run diff command");
    }

    while (fgets(line, sizeof(line), fp)) {
        size_t len = strlen(line);
        if (size + len + 1 >= capacity) {
            capacity *= 2;
            char *new_result = realloc(result, capacity);
            if (!new_result) {
                free(result);
                pclose(fp);
                return NULL;
            }
            result = new_result;
        }
        strcat(result, line);
        size += len;
    }

    pclose(fp);

    if (size == 0) {
        free(result);
        return strdup("No changes in file");
    }

    return result;
}

/* Show summary of changes (file list only) */
char *vs_diff_summary(VSContext *c) {
    char cmd[2048];
    FILE *fp;
    char *result;
    size_t size = 0;
    size_t capacity = 2048;
    char line[512];
    int modified = 0, added = 0, deleted = 0;

    if (!c) return NULL;

    result = malloc(capacity);
    if (!result) return NULL;

    snprintf(result, capacity, "File Changes Summary:\n");
    size = strlen(result);

    /* Count modified, added, deleted files */
    snprintf(cmd, sizeof(cmd),
             "cd '%s' && git status --short 2>/dev/null",
             c->cwd);

    fp = popen(cmd, "r");
    if (!fp) {
        free(result);
        return strdup("Error: Unable to run git status");
    }

    while (fgets(line, sizeof(line), fp)) {
        /* Parse git status short format */
        if (line[0] == 'M' || line[1] == 'M') modified++;
        else if (line[0] == 'A' || line[1] == 'A') added++;
        else if (line[0] == 'D' || line[1] == 'D') deleted++;
        else if (line[0] == '?') added++; /* Untracked */
    }

    pclose(fp);

    snprintf(result + size, capacity - size,
             "  Modified: %d\n  Added: %d\n  Deleted: %d\n",
             modified, added, deleted);

    return result;
}
