/* SPDX-License-Identifier: Unlicense */
#ifndef VS_DIFF_H
#define VS_DIFF_H

#include "vibesolaris.h"

/* Show file changes since last checkpoint */
char *vs_diff_since_checkpoint(VSContext *c, const char *checkpoint_id);

/* Show all changed files in working directory */
char *vs_diff_working_tree(VSContext *c);

/* Show diff for specific file */
char *vs_diff_file(const char *path, const char *checkpoint_id);

/* Show summary of changes (file list only) */
char *vs_diff_summary(VSContext *c);

#endif /* VS_DIFF_H */
