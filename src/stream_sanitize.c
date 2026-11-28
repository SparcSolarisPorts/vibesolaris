/* SPDX-License-Identifier: Unlicense */
#include "stream_sanitize.h"

#include <stdlib.h>
#include <string.h>

void vs_protocol_strip_init(VSProtocolStrip *ps)
{
    if (!ps) return;
    ps->pending = 0;
    ps->pending_len = 0;
    ps->in_marker = 0;
}

void vs_protocol_strip_feed(VSProtocolStrip *ps, const char *data, size_t len,
                            void (*emit)(void *ud, const char *data, size_t len),
                            void *ud)
{
    size_t i = 0;
    if (!ps || (!data && len)) return;
    while (i < len) {
        if (ps->in_marker) {
            /* A pending ']' may complete "]]" at the start of this chunk. */
            if (ps->pending_len == 1 && data[i] == ']') {
                ps->pending_len = 0; ps->in_marker = 0; i++;
                continue;
            }
            ps->pending_len = 0;
            for (; i + 1 < len; i++) {
                if (data[i] == ']' && data[i + 1] == ']') {
                    ps->in_marker = 0; i += 2;
                    break;
                }
            }
            if (ps->in_marker) {
                /* No closer in this chunk: keep a trailing ']' as a
                   possibly split closer; the rest of the block streams
                   through without buffering. */
                if (data[len - 1] == ']') {
                    ps->pending = ']'; ps->pending_len = 1;
                }
                i = len;
            }
            continue;
        }
        /* Plain text.  A pending '[' may open "[[" at the chunk start. */
        if (ps->pending_len == 1 && data[i] == '[') {
            ps->pending_len = 0; ps->in_marker = 1; i++;
            continue;
        }
        if (ps->pending_len == 1) {
            if (emit) emit(ud, &ps->pending, 1);
            ps->pending_len = 0;
        }
        {
            size_t q = i;
            while (q + 1 < len) {
                if (data[q] == '[' && data[q + 1] == '[') break;
                q++;
            }
            if (q + 1 >= len) {
                /* No opener: emit up to the last byte, keep a trailing '['. */
                size_t emit_end = len;
                if (data[len - 1] == '[') emit_end = len - 1;
                if (emit_end > i && emit) emit(ud, data + i, emit_end - i);
                if (emit_end < len) {
                    ps->pending = '['; ps->pending_len = 1;
                }
                i = len;
            } else {
                if (q > i && emit) emit(ud, data + i, q - i);
                ps->in_marker = 1;
                i = q + 2;
            }
        }
    }
}

char *vs_protocol_strip(const char *s)
{
    size_t n = s ? strlen(s) : 0, i = 0, o = 0;
    int in = 0;
    char *out = (char *)malloc(n + 1);
    if (!out) return NULL;
    while (i < n) {
        if (!in) {
            if (i + 1 < n && s[i] == '[' && s[i + 1] == '[') { in = 1; i += 2; }
            else out[o++] = s[i++];
        } else {
            if (i + 1 < n && s[i] == ']' && s[i + 1] == ']') { in = 0; i += 2; }
            else i++;
        }
    }
    out[o] = 0;
    return out;
}
