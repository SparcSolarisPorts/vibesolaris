/* SPDX-License-Identifier: Unlicense */
#ifndef VIBESOLARIS_STREAM_SANITIZE_H
#define VIBESOLARIS_STREAM_SANITIZE_H

#include <stddef.h>

/* Incremental stripper for [[...]] agent protocol blocks (VS_TOOL/VS_MCP/
   VS_FINAL etc.) in streamed model output.  Safe for blocks split across
   feed() calls and for blocks longer than any single chunk: at most one
   undecided byte ('[' opener or ']' closer) is retained between calls.
   Unterminated trailing blocks are dropped. */
typedef struct {
    char pending;
    int pending_len;
    int in_marker;
} VSProtocolStrip;

void vs_protocol_strip_init(VSProtocolStrip *ps);

/* Feed a chunk; clean segments are delivered via emit (may be called
   multiple times per chunk).  emit may be NULL to discard. */
void vs_protocol_strip_feed(VSProtocolStrip *ps, const char *data, size_t len,
                            void (*emit)(void *ud, const char *data, size_t len),
                            void *ud);

/* One-shot variant: returns a malloc'd copy of s with all [[...]] blocks
   removed (caller frees).  Returns NULL only on allocation failure. */
char *vs_protocol_strip(const char *s);

#endif
