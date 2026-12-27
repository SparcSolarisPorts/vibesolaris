/* SPDX-License-Identifier: Unlicense */
/* VibeSolaris markdown layout (src/markdown.c)
 *
 * UI-agnostic markdown parser shared by the GUI renderer, the TUI final-
 * answer printer, and the test suite. It converts raw message text into
 * display lines with styled runs:
 *
 *   - fenced code blocks (``` ... ```) become CODE lines carrying the
 *     fence language in `tag` on the first line;
 *   - ATX headings (# .. ######), thematic breaks (---), block quotes (>),
 *     and bullet/numbered lists are recognised;
 *   - inline `code`, **bold**, *italic*, and [links](url) become styled
 *     runs; link URLs remain visible as a separate run;
 *   - every run points contiguously into the source string, and raw_off maps
 *     displayed bytes back to source offsets so selection and hit-testing
 *     stay on the original text.
 *
 * Anything not recognised passes through as plain text, so feeding this
 * parser non-markdown output is lossless. */

#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* Append a run, merging into the trailing plain run when contiguous. */
static void md_add_run(VSMDLine *ln, int style, const char *t, int len, int raw_off)
{
    if (len <= 0) return;
    if (ln->run_count > 0) {
        VSMDRun *last = &ln->runs[ln->run_count - 1];
        if (last->style == VS_MD_RUN_PLAIN && style == VS_MD_RUN_PLAIN &&
            last->text + last->len == t) {
            last->len += len;
            return;
        }
    }
    if (ln->run_count >= VS_MD_MAX_RUNS_PER_LINE) return;
    ln->runs[ln->run_count].style = style;
    ln->runs[ln->run_count].text = t;
    ln->runs[ln->run_count].len = len;
    ln->runs[ln->run_count].raw_off = raw_off;
    ln->run_count++;
}

static void md_flush_plain(VSMDLine *ln, const char *s, int len, int base)
{
    if (len > 0) md_add_run(ln, VS_MD_RUN_PLAIN, s, len, base);
}

/* Parse inline styles within one line's content. `s`/`len` describe the
 * content; `base` is the source offset of s[0]. */
static void md_parse_inline(VSMDLine *ln, const char *s, int len, int base)
{
    int i = 0, plain_start = 0;
    while (i < len) {
        char ch = s[i];
        if (ch == '`') {
            int j = i + 1;
            while (j < len && s[j] != '`') j++;
            if (j < len && j > i + 1) {
                md_flush_plain(ln, s + plain_start, i - plain_start, base + plain_start);
                md_add_run(ln, VS_MD_RUN_CODE, s + i + 1, j - i - 1, base + i + 1);
                i = j + 1; plain_start = i; continue;
            }
        } else if (ch == '*' && i + 1 < len && s[i + 1] == '*') {
            int j = i + 2;
            while (j + 1 < len && !(s[j] == '*' && s[j + 1] == '*')) j++;
            if (j + 1 < len && j > i + 2 && s[j - 1] != ' ') {
                md_flush_plain(ln, s + plain_start, i - plain_start, base + plain_start);
                md_add_run(ln, VS_MD_RUN_BOLD, s + i + 2, j - i - 2, base + i + 2);
                i = j + 2; plain_start = i; continue;
            }
        } else if ((ch == '*' || ch == '_') && i + 1 < len && !isspace((unsigned char)s[i + 1]) &&
                   !(ch == '_' && i > 0 && (isalnum((unsigned char)s[i - 1]) || s[i - 1] == '_'))) {
            int j = i + 1;
            /* Underscore emphasis must not start or end inside an identifier
             * (CommonMark intraword rule: function_call_output, call_id, etc.). */
            while (j < len && s[j] != ch) j++;
            while (j < len && ch == '_' && s[j] == '_' && j + 1 < len &&
                   (isalnum((unsigned char)s[j + 1]) || s[j + 1] == '_')) {
                j++;
                while (j < len && s[j] != ch) j++;
            }
            if (j < len && j > i + 1 && !isspace((unsigned char)s[j - 1])) {
                md_flush_plain(ln, s + plain_start, i - plain_start, base + plain_start);
                md_add_run(ln, VS_MD_RUN_ITALIC, s + i + 1, j - i - 1, base + i + 1);
                i = j + 1; plain_start = i; continue;
            }
        } else if (ch == '[') {
            int j = i + 1;
            while (j < len && s[j] != ']') j++;
            if (j + 1 < len && s[j] == ']' && s[j + 1] == '(') {
                int k = j + 2;
                while (k < len && s[k] != ')') k++;
                if (k < len && k > j + 2) {
                    /* Link text stays visible; the URL follows in parens
                     * (the parens are source bytes, so the run stays
                     * contiguous and reads naturally after the text). */
                    md_flush_plain(ln, s + plain_start, i - plain_start, base + plain_start);
                    md_add_run(ln, VS_MD_RUN_PLAIN, s + i + 1, j - i - 1, base + i + 1);
                    md_add_run(ln, VS_MD_RUN_PLAIN, s + j + 1, k - j, base + j + 1);
                    i = k + 1; plain_start = i; continue;
                }
            }
        }
        i++;
    }
    md_flush_plain(ln, s + plain_start, len - plain_start, base + plain_start);
}

static int md_line_blank(const char *p, size_t ll)
{
    size_t i;
    for (i = 0; i < ll; i++)
        if (p[i] != ' ' && p[i] != '\t') return 0;
    return 1;
}

static int md_fence_at(const char *p, size_t ll)
{
    size_t j = 0;
    while (j < ll && (p[j] == ' ' || p[j] == '\t')) j++;
    return (ll - j >= 3 && p[j] == '`' && p[j + 1] == '`' && p[j + 2] == '`');
}

int vs_markdown_layout(const char *text, VSMDLine *out, int max_lines)
{
    const char *p;
    int n = 0, in_code = 0, pending_blank = 1;
    char lang[16];
    lang[0] = 0;
    if (!text || !out || max_lines <= 0) return 0;
    p = text;
    while (*p && n < max_lines) {
        const char *eol = strchr(p, '\n');
        size_t ll = eol ? (size_t)(eol - p) : strlen(p);
        VSMDLine *ln;
        const char *content;
        size_t cl, i;
        while (ll && p[ll - 1] == '\r') ll--;

        if (in_code) {
            if (md_fence_at(p, ll)) {
                in_code = 0; lang[0] = 0;
            } else {
                ln = &out[n++];
                memset(ln, 0, sizeof(*ln));
                ln->kind = VS_MD_LINE_CODE;
                if (lang[0]) { snprintf(ln->tag, sizeof(ln->tag), "%s", lang); lang[0] = 0; }
                if (ll > 0) {
                    ln->runs[0].style = VS_MD_RUN_PLAIN;
                    ln->runs[0].text = p;
                    ln->runs[0].len = (int)ll;
                    ln->runs[0].raw_off = (int)(p - text);
                    ln->run_count = 1;
                }
            }
            p = eol ? eol + 1 : p + ll;
            continue;
        }

        if (md_line_blank(p, ll)) { pending_blank = 1; p = eol ? eol + 1 : p + ll; continue; }

        if (md_fence_at(p, ll)) {
            size_t k, m = 0;
            in_code = 1;
            k = 0;
            while (k < ll && (p[k] == ' ' || p[k] == '\t')) k++;
            k += 3;
            while (k < ll && p[k] == ' ') k++;
            while (k < ll && m < sizeof(lang) - 1 &&
                   (isalnum((unsigned char)p[k]) || p[k] == '+' || p[k] == '-' || p[k] == '#'))
                lang[m++] = p[k++];
            lang[m] = 0;
            p = eol ? eol + 1 : p + ll;
            continue;
        }

        ln = &out[n++];
        memset(ln, 0, sizeof(*ln));
        ln->blank_before = pending_blank;
        pending_blank = 0;
        content = p;
        cl = ll;

        if (p[0] == '#') {
            int lvl = 0;
            while ((size_t)lvl < ll && p[lvl] == '#') lvl++;
            if (lvl <= 6 && (size_t)lvl < ll && p[lvl] == ' ') {
                ln->kind = VS_MD_LINE_HEADING;
                ln->level = lvl;
                content = p + lvl;
                cl = ll - (size_t)lvl;
                while (cl && *content == ' ') { content++; cl--; }
                goto inline_parse;
            }
        }
        {
            int cnt = 0, ok = 1;
            char mc = 0;
            for (i = 0; i < ll; i++) {
                char ch = p[i];
                if (ch == ' ') continue;
                if (ch == '-' || ch == '*' || ch == '_') {
                    if (!mc) mc = ch;
                    else if (ch != mc) { ok = 0; break; }
                    cnt++;
                } else { ok = 0; break; }
            }
            if (ok && cnt >= 3) { ln->kind = VS_MD_LINE_HR; goto line_done; }
        }
        {
            size_t j = 0;
            int depth = 0;
            while (j < ll && p[j] == '>') { depth++; j++; if (j < ll && p[j] == ' ') j++; }
            if (depth) {
                ln->kind = VS_MD_LINE_QUOTE;
                ln->level = depth;
                content = p + j;
                cl = ll - j;
                goto inline_parse;
            }
        }
        {
            size_t j = 0;
            int ind = 0;
            while (j < ll && p[j] == ' ') j++;
            ind = (int)(j / 2);
            if (ind > 4) ind = 4;
            if (j + 1 < ll && (p[j] == '-' || p[j] == '*' || p[j] == '+') && p[j + 1] == ' ') {
                ln->kind = VS_MD_LINE_LIST;
                ln->indent = ind;
                content = p + j + 2;
                cl = ll - (j + 2);
                goto inline_parse;
            }
            if (j < ll && isdigit((unsigned char)p[j])) {
                size_t k = j;
                int num = 0;
                while (k < ll && isdigit((unsigned char)p[k])) { num = num * 10 + (p[k] - '0'); k++; }
                if (k + 1 < ll && (p[k] == '.' || p[k] == ')') && p[k + 1] == ' ') {
                    ln->kind = VS_MD_LINE_LIST;
                    ln->indent = ind;
                    ln->ordered = 1;
                    ln->number = num;
                    content = p + k + 2;
                    cl = ll - (k + 2);
                    goto inline_parse;
                }
            }
        }
        ln->kind = VS_MD_LINE_TEXT;

    inline_parse:
        md_parse_inline(ln, content, (int)cl, (int)(content - text));
    line_done:
        p = eol ? eol + 1 : p + ll;
    }
    return n;
}

/* ---- Terminal printer (TUI final answers) ---- */

static void md_print_runs(const VSMDLine *ln, int colour)
{
    int r;
    for (r = 0; r < ln->run_count; r++) {
        const VSMDRun *run = &ln->runs[r];
        if (colour) {
            if (run->style == VS_MD_RUN_BOLD) fputs("\033[1m", stdout);
            else if (run->style == VS_MD_RUN_ITALIC) fputs("\033[3m", stdout);
            else if (run->style == VS_MD_RUN_CODE) fputs("\033[7m", stdout);
        }
        fwrite(run->text, 1, (size_t)run->len, stdout);
        if (colour && run->style != VS_MD_RUN_PLAIN) fputs("\033[0m", stdout);
    }
}

void vs_markdown_print(const char *text, int colour)
{
    static VSMDLine lines[1024];
    int n, i, k;
    if (!text) return;
    n = vs_markdown_layout(text, lines, 1024);
    for (i = 0; i < n; i++) {
        VSMDLine *ln = &lines[i];
        if (ln->blank_before) putchar('\n');
        switch (ln->kind) {
        case VS_MD_LINE_CODE:
            if (colour) fputs("\033[2m", stdout);
            if (ln->run_count > 0 && ln->runs[0].len > 0) {
                fputs("  ", stdout);
                fwrite(ln->runs[0].text, 1, (size_t)ln->runs[0].len, stdout);
            }
            if (colour) fputs("\033[0m", stdout);
            putchar('\n');
            break;
        case VS_MD_LINE_HEADING:
            if (colour) fputs(ln->level <= 2 ? "\033[1;36m" : "\033[1m", stdout);
            md_print_runs(ln, colour);
            if (colour) fputs("\033[0m", stdout);
            putchar('\n');
            break;
        case VS_MD_LINE_HR:
            if (colour) fputs("\033[2m", stdout);
            for (k = 0; k < 48; k++) fputs("\xe2\x94\x80", stdout); /* ─ */
            if (colour) fputs("\033[0m", stdout);
            putchar('\n');
            break;
        case VS_MD_LINE_QUOTE:
            if (colour) fputs("\033[33m", stdout);
            for (k = 0; k < ln->level; k++) fputs("> ", stdout);
            if (colour) fputs("\033[0m", stdout);
            md_print_runs(ln, colour);
            putchar('\n');
            break;
        case VS_MD_LINE_LIST: {
            char marker[16];
            int ind = ln->indent * 2 + 2;
            for (k = 0; k < ind; k++) putchar(' ');
            if (ln->ordered) {
                snprintf(marker, sizeof(marker), "%d. ", ln->number);
                fputs(marker, stdout);
            } else {
                fputs("\xe2\x80\xa2 ", stdout); /* • */
            }
            md_print_runs(ln, colour);
            putchar('\n');
            break;
        }
        default:
            md_print_runs(ln, colour);
            putchar('\n');
            break;
        }
    }
    fflush(stdout);
}
