/* Rewind command - undo last N messages and restore from checkpoint
   Part of Stage 1 implementation */

#ifndef VS_REWIND_H
#define VS_REWIND_H

#include "vibesolaris.h"

/* Rewind the conversation by N turns, restoring files from checkpoint */
int vs_rewind(VSContext *c, int n_turns);

/* Get the checkpoint path for a specific turn number */
char *vs_get_checkpoint_path_for_turn(VSContext *c, int turn_number);

/* Restore files from a specific checkpoint */
int vs_restore_from_checkpoint(VSContext *c, const char *checkpoint_path);

/* Remove last N messages from history */
int vs_remove_last_messages(VSContext *c, int n_messages);

#endif /* VS_REWIND_H */
