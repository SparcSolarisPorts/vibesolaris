/* SPDX-License-Identifier: Unlicense */
/* MultiEdit tool: multi-hunk file editing (src/multi_edit.c).
 *
 * Each pair is applied sequentially to an in-memory snapshot.  The completed
 * snapshot is committed with a same-directory temporary file and rename, so a
 * failed edit or failed write cannot leave a partially transformed file.
 */
#include "vibesolaris.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* ---- Local helpers ---- */
static char *dupstr(const char *s)
{
    size_t n;
    char *r;

    if (!s) return NULL;
    n = strlen(s);
    r = (char *)malloc(n + 1);
    if (r) memcpy(r, s, n + 1);
    return r;
}

static char *error_message(const char *message)
{
    return dupstr(message);
}

/* Apply one replace-all pass without modifying input. */
static int replace_pass(const char *input, const char *search,
                        const char *replace, char **output, size_t *matches)
{
    const size_t max_size = (size_t)-1;
    size_t input_len = strlen(input);
    size_t search_len = strlen(search);
    size_t replace_len = strlen(replace);
    size_t count = 0;
    size_t output_len;
    const char *p;
    const char *match;
    char *result;
    char *w;

    if (!search_len) return -1;

    p = input;
    while ((match = strstr(p, search)) != NULL) {
        if (count == max_size) return -1;
        count++;
        p = match + search_len;
    }

    if (count == 0) {
        *output = dupstr(input);
        if (!*output) return -1;
        if (matches) *matches = 0;
        return 0;
    }

    if (replace_len >= search_len) {
        size_t delta = replace_len - search_len;
        if (delta != 0 && count > (max_size - input_len) / delta) return -1;
        output_len = input_len + count * delta;
    } else {
        size_t delta = search_len - replace_len;
        output_len = input_len - count * delta;
    }

    if (output_len == max_size) return -1;
    result = (char *)malloc(output_len + 1);
    if (!result) return -1;

    p = input;
    w = result;
    while ((match = strstr(p, search)) != NULL) {
        size_t before = (size_t)(match - p);
        memcpy(w, p, before);
        w += before;
        memcpy(w, replace, replace_len);
        w += replace_len;
        p = match + search_len;
    }
    strcpy(w, p);

    *output = result;
    if (matches) *matches = count;
    return 0;
}

/*
 * Write by creating the temporary file next to the destination and renaming
 * it only after the complete contents have been flushed.  A same-directory
 * rename is atomic on the filesystems this tool targets and also avoids the
 * truncation window caused by fopen(path, "w").
 */
static int me_write_file(const char *path, const char *text)
{
    struct stat original_stat;
    int have_original_stat = (stat(path, &original_stat) == 0);
    size_t template_len = strlen(path) + sizeof(".tmp.XXXXXX");
    char *temporary = (char *)malloc(template_len);
    int fd;
    FILE *f;
    size_t length;
    size_t offset = 0;
    int failed = 0;

    if (!temporary) return -1;
    snprintf(temporary, template_len, "%s.tmp.XXXXXX", path);

    fd = mkstemp(temporary);
    if (fd < 0) {
        free(temporary);
        return -1;
    }

    if (have_original_stat &&
        fchmod(fd, original_stat.st_mode & 07777) != 0) {
        close(fd);
        unlink(temporary);
        free(temporary);
        return -1;
    }

    f = fdopen(fd, "wb");
    if (!f) {
        close(fd);
        unlink(temporary);
        free(temporary);
        return -1;
    }

    length = strlen(text);
    while (offset < length) {
        size_t written = fwrite(text + offset, 1, length - offset, f);
        if (written == 0) {
            failed = 1;
            break;
        }
        offset += written;
    }
    if (!failed && fflush(f) != 0) failed = 1;
    if (!failed && fsync(fileno(f)) != 0) failed = 1;
    if (fclose(f) != 0) failed = 1;

    if (failed || rename(temporary, path) != 0) {
        unlink(temporary);
        free(temporary);
        return -1;
    }

    free(temporary);
    return 0;
}

char *vs_multi_edit(const char *path, const char **searches,
                    const char **replaces, int count, int *total_replacements)
{
    FILE *f;
    char *raw;
    long size;
    int i;
    int total = 0;

    if (total_replacements) *total_replacements = 0;

    /* Validate the whole batch before opening or changing the destination. */
    if (!path || !*path || !searches || !replaces || count <= 0) {
        return error_message("ERROR: multi_edit requires path, searches, replaces, and count");
    }
    if (count > VS_MAX_MULTI_EDIT_PAIRS) {
        return error_message("ERROR: multi_edit exceeds maximum edit pairs");
    }
    for (i = 0; i < count; i++) {
        if (!searches[i] || !*searches[i]) {
            return error_message("ERROR: multi_edit requires a non-empty search for every edit pair");
        }
        /* A NULL replacement intentionally means deletion, as before. */
    }

    f = fopen(path, "rb");
    if (!f) {
        char *err = (char *)malloc(256);
        if (!err) return NULL;
        snprintf(err, 256, "ERROR: cannot open %s", path);
        return err;
    }

    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return error_message("ERROR: cannot determine file size");
    }
    size = ftell(f);
    if (size < 0 || (unsigned long)size > (unsigned long)((size_t)-1 - 1)) {
        fclose(f);
        return error_message("ERROR: cannot determine file size");
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return error_message("ERROR: cannot read file");
    }

    raw = (char *)malloc((size_t)size + 1);
    if (!raw) {
        fclose(f);
        return error_message("ERROR: out of memory");
    }
    if (fread(raw, 1, (size_t)size, f) != (size_t)size || ferror(f)) {
        free(raw);
        fclose(f);
        return error_message("ERROR: failed to read file");
    }
    raw[size] = 0;
    fclose(f);

    /* Sequential ordering is intentional: later pairs see earlier results. */
    for (i = 0; i < count; i++) {
        const char *replace = replaces[i] ? replaces[i] : "";
        char *next = NULL;
        size_t matches = 0;

        if (replace_pass(raw, searches[i], replace, &next, &matches) != 0) {
            free(raw);
            return error_message("ERROR: could not construct multi_edit result");
        }
        if (matches > (size_t)INT_MAX || total > INT_MAX - (int)matches) {
            free(raw);
            free(next);
            return error_message("ERROR: multi_edit replacement count too large");
        }
        total += (int)matches;
        free(raw);
        raw = next;
    }

    /* No matches means no content change and no needless filesystem write. */
    if (total > 0 && me_write_file(path, raw) != 0) {
        free(raw);
        return error_message("ERROR: failed to write file");
    }
    free(raw);

    if (total_replacements) *total_replacements = total;
    {
        size_t result_size = strlen(path) + 128;
        char *result = (char *)malloc(result_size);
        if (!result) return NULL;
        snprintf(result, result_size,
                 "OK: %d replacement(s) across %d edit pair(s) in %s",
                 total, count, path);
        return result;
    }
}
