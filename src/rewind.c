/* Rewind command implementation */
#include "vibesolaris.h"
#include "rewind.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Initialize rewind system */
void vs_rewind_init(VSRewindStore *store) {
    if (!store) return;
    store->marker_count = 0;
}

/* Undo last N turns */
int vs_rewind_undo(VSRewindStore *store, VSContext *ctx, int n) {
    return vs_rewind(ctx, n);
}

/* Get the checkpoint path for a specific turn number */
char *vs_get_checkpoint_path_for_turn(VSContext *c, int turn_number) {
    char path[1024];

    if (!c || turn_number < 0) return NULL;

    /* Checkpoints are stored in .vibesolaris/checkpoints/ */
    snprintf(path, sizeof(path), "%s/.vibesolaris/checkpoints/turn_%d.checkpoint",
             c->cwd, turn_number);

    /* Check if checkpoint exists */
    if (access(path, R_OK) != 0) {
        return NULL;
    }

    return strdup(path);
}

static int vs_write_restored_file(const char *path, const char *content,
                                  size_t length) {
    FILE *out;
    size_t written;

    out = fopen(path, "wb");
    if (!out) return -1;
    written = length ? fwrite(content, 1, length, out) : 0;
    if (fclose(out) != 0) return -1;
    return written == length ? 0 : -1;
}

/* Restore files from a specific checkpoint */
int vs_restore_from_checkpoint(VSContext *c, const char *checkpoint_path) {
    FILE *f;
    char line[4096];
    char *file_path = NULL;
    char *file_content = NULL;
    size_t content_capacity = 0;
    size_t content_length = 0;
    int in_content = 0;
    int result = 0;

    if (!c || !checkpoint_path) return -1;

    f = fopen(checkpoint_path, "r");
    if (!f) {
        fprintf(stderr, "Failed to open checkpoint: %s\n", checkpoint_path);
        return -1;
    }

    /* Parse checkpoint file format:
       FILE: path/to/file.txt
       SIZE: 1234
       ---
       [content]
       ===

       Content is accumulated using the bytes read from the checkpoint rather
       than strcat: checkpoint contents need not be NUL-terminated strings and
       SIZE is only a useful initial capacity (some writers count newlines
       differently).
    */
    while (fgets(line, sizeof(line), f)) {
        size_t len = strlen(line);

        if (in_content) {
            size_t marker_len = len;
            if (marker_len > 0 && line[marker_len - 1] == '\n') marker_len--;
            if (marker_len > 0 && line[marker_len - 1] == '\r') marker_len--;
            if ((marker_len == 3 && strncmp(line, "===", 3) == 0)) {
                in_content = 0;
                continue;
            }

            if (len > (size_t)-1 - content_length - 1) {
                result = -1;
                break;
            }
            if (content_length + len + 1 > content_capacity) {
                size_t new_capacity = content_capacity ? content_capacity : 64;
                char *new_content;
                while (new_capacity < content_length + len + 1) {
                    if (new_capacity > ((size_t)-1) / 2) {
                        new_capacity = content_length + len + 1;
                        break;
                    }
                    new_capacity *= 2;
                }
                new_content = realloc(file_content, new_capacity);
                if (!new_content) {
                    result = -1;
                    break;
                }
                file_content = new_content;
                content_capacity = new_capacity;
            }
            memcpy(file_content + content_length, line, len);
            content_length += len;
            file_content[content_length] = '\0';
            continue;
        }

        /* Header lines are text; remove their line ending before parsing. */
        if (len > 0 && line[len - 1] == '\n') line[--len] = '\0';
        if (len > 0 && line[len - 1] == '\r') line[--len] = '\0';

        if (strncmp(line, "FILE: ", 6) == 0) {
            if (file_path) {
                if (vs_write_restored_file(file_path, file_content,
                                           content_length) != 0) {
                    result = -1;
                    break;
                }
                free(file_path);
                free(file_content);
                file_path = NULL;
                file_content = NULL;
                content_capacity = 0;
                content_length = 0;
            }
            file_path = strdup(line + 6);
            if (!file_path) {
                result = -1;
                break;
            }
        } else if (strncmp(line, "SIZE: ", 6) == 0) {
            char *end;
            unsigned long long declared_size = strtoull(line + 6, &end, 10);
            if (end == line + 6 || *end != '\0' ||
                declared_size > (unsigned long long)((size_t)-1 - 1)) {
                result = -1;
                break;
            }
            if ((size_t)declared_size + 1 > content_capacity) {
                char *new_content = realloc(file_content,
                                            (size_t)declared_size + 1);
                if (!new_content) {
                    result = -1;
                    break;
                }
                file_content = new_content;
                content_capacity = (size_t)declared_size + 1;
                file_content[0] = '\0';
            }
            content_length = 0;
        } else if (strcmp(line, "---") == 0) {
            in_content = 1;
        }
    }

    if (result == 0 && file_path &&
        vs_write_restored_file(file_path, file_content, content_length) != 0)
        result = -1;

    free(file_path);
    free(file_content);
    fclose(f);
    return result;
}

/* Remove last N messages from history */
int vs_remove_last_messages(VSContext *c, int n_messages) {
    int i;

    if (!c || n_messages <= 0) return -1;

    /* role is inline storage; content is a heap-owned pointer. */
    if (c->agent_history_count >= n_messages) {
        for (i = c->agent_history_count - n_messages; i < c->agent_history_count; i++) {
            free(c->agent_history[i].content);
            memset(&c->agent_history[i], 0, sizeof(c->agent_history[i]));
        }
        c->agent_history_count -= n_messages;
    } else {
        /* Remove all agent history */
        for (i = 0; i < c->agent_history_count; i++) {
            free(c->agent_history[i].content);
            memset(&c->agent_history[i], 0, sizeof(c->agent_history[i]));
        }
        c->agent_history_count = 0;
    }

    return 0;
}

/* Rewind the conversation by N turns */
int vs_rewind(VSContext *c, int n_turns) {
    char *checkpoint_path;
    int target_turn;

    if (!c || n_turns <= 0) return -1;

    /* Calculate target turn number based on history count */
    /* Each turn = 2 messages (user + assistant) */
    int current_turns = c->agent_history_count / 2;
    target_turn = current_turns - n_turns;
    if (target_turn < 0) target_turn = 0;

    /* Get checkpoint for target turn */
    checkpoint_path = vs_get_checkpoint_path_for_turn(c, target_turn);
    if (!checkpoint_path) {
        fprintf(stderr, "No checkpoint found for turn %d\n", target_turn);
        return -1;
    }

    /* Restore files from checkpoint */
    if (vs_restore_from_checkpoint(c, checkpoint_path) != 0) {
        fprintf(stderr, "Failed to restore from checkpoint\n");
        free(checkpoint_path);
        return -1;
    }

    /* Remove messages from history */
    vs_remove_last_messages(c, n_turns * 2); /* Each turn is user + assistant */

    fprintf(stderr, "Rewound %d turns to turn %d\n", n_turns, target_turn);

    free(checkpoint_path);
    return 0;
}
