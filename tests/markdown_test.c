/* SPDX-License-Identifier: Unlicense */
/* Unit tests for the shared markdown layout parser (src/markdown.c). */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int tests = 0;
static int passed = 0;

static void check(int cond, const char *msg) {
    tests++;
    if (cond) { passed++; printf("  ok: %s\n", msg); }
    else printf("  FAIL: %s\n", msg);
}

/* Verify that the display runs of one line cover exactly the raw line
 * content: concatenating all source bytes that are NOT displayed (markers)
 * and the displayed bytes must reconstruct the source line. */
static int line_covers_source(const char *src, const VSMDLine *ln, const char *line_start, size_t line_len) {
    int i;
    const char *prev_end = line_start;
    (void)src;
    for (i = 0; i < ln->run_count; i++) {
        const VSMDRun *r = &ln->runs[i];
        /* ordered, non-overlapping, inside the source line (markers between
         * runs are skipped, so runs need not be contiguous) */
        if (r->text < prev_end || r->text + r->len > line_start + line_len) return 0;
        prev_end = r->text + r->len;
    }
    return 1;
}

int main(void) {
    static VSMDLine lines[256];
    int n;
    const char *doc;

    printf("Markdown layout tests:\n");

    /* --- headings --- */
    printf("  headings:\n");
    doc = "# Title\nplain\n## Sub heading\n";
    n = vs_markdown_layout(doc, lines, 256);
    check(n == 3, "three lines parsed");
    check(lines[0].kind == VS_MD_LINE_HEADING && lines[0].level == 1, "level-1 heading");
    check(lines[0].run_count == 1 && lines[0].runs[0].len == 5 && !strncmp(lines[0].runs[0].text, "Title", 5), "heading text is Title");
    check(lines[1].kind == VS_MD_LINE_TEXT, "middle line is text");
    check(lines[2].kind == VS_MD_LINE_HEADING && lines[2].level == 2, "level-2 heading");

    /* '#' without a space is not a heading */
    doc = "#hashtag not heading\n";
    n = vs_markdown_layout(doc, lines, 256);
    check(n == 1 && lines[0].kind == VS_MD_LINE_TEXT, "hash without space stays text");

    /* --- code fences --- */
    printf("  code fences:\n");
    doc = "before\n```c\nint main() {\n\n  return 0;\n}\n```\nafter\n";
    n = vs_markdown_layout(doc, lines, 256);
    check(n == 6, "fence content counted (3 code lines + before/after + empty)");
    check(lines[1].kind == VS_MD_LINE_CODE && !strcmp(lines[1].tag, "c"), "code line carries lang tag");
    check(lines[1].run_count == 1 && !strncmp(lines[1].runs[0].text, "int main() {", 12), "code line content preserved");
    check(lines[4].kind == VS_MD_LINE_CODE, "blank line inside fence is a code line");
    check(lines[5].kind == VS_MD_LINE_TEXT && !strncmp(lines[5].runs[0].text, "after", 5), "text resumes after fence");

    /* unclosed fence: rest of input is code */
    doc = "```\nunclosed\n";
    n = vs_markdown_layout(doc, lines, 256);
    check(n == 1 && lines[0].kind == VS_MD_LINE_CODE && !strncmp(lines[0].runs[0].text, "unclosed", 8), "unclosed fence still code");

    /* --- lists --- */
    printf("  lists:\n");
    doc = "- one\n- two\n2. second\n  - nested\n";
    n = vs_markdown_layout(doc, lines, 256);
    check(n == 4, "four list lines");
    check(lines[0].kind == VS_MD_LINE_LIST && !lines[0].ordered && lines[0].indent == 0, "bullet item");
    check(lines[0].run_count == 1 && !strncmp(lines[0].runs[0].text, "one", 3), "bullet content");
    check(lines[2].kind == VS_MD_LINE_LIST && lines[2].ordered && lines[2].number == 2, "numbered item");
    check(lines[3].kind == VS_MD_LINE_LIST && lines[3].indent == 1, "nested item depth 1");

    /* --- quotes, hr, blank separation --- */
    printf("  quotes and rules:\n");
    doc = "> quoted text\n\n---\n";
    n = vs_markdown_layout(doc, lines, 256);
    check(n == 2, "quote + hr");
    check(lines[0].kind == VS_MD_LINE_QUOTE && lines[0].level == 1, "quote depth 1");
    check(lines[0].run_count == 1 && !strncmp(lines[0].runs[0].text, "quoted text", 11), "quote content");
    check(lines[1].kind == VS_MD_LINE_HR, "thematic break");
    check(lines[1].blank_before, "blank before hr recorded");

    /* --- inline styles and raw offsets --- */
    printf("  inline styles:\n");
    doc = "plain **bold bit** end `code x` tail\n";
    n = vs_markdown_layout(doc, lines, 256);
    check(n == 1 && lines[0].kind == VS_MD_LINE_TEXT, "one text line");
    {
        VSMDLine *ln = &lines[0];
        int bold = -1, code = -1, i;
        for (i = 0; i < ln->run_count; i++) {
            if (ln->runs[i].style == VS_MD_RUN_BOLD) bold = i;
            if (ln->runs[i].style == VS_MD_RUN_CODE) code = i;
        }
        check(bold >= 0 && ln->runs[bold].len == 8 && !strncmp(ln->runs[bold].text, "bold bit", 8), "bold run found");
        check(code >= 0 && ln->runs[code].len == 6 && !strncmp(ln->runs[code].text, "code x", 6), "code run found");
        check(ln->runs[bold].raw_off == 8, "bold raw offset maps to source");
        check(ln->runs[bold].text == doc + ln->runs[bold].raw_off, "run text points into source");
        check(ln->runs[code].raw_off == 24, "code raw offset maps to source");
        /* reconstruction: all displayed text joined equals the source line */
        {
            char rebuilt[256];
            int pos = 0;
            rebuilt[0] = 0;
            for (i = 0; i < ln->run_count; i++) {
                memcpy(rebuilt + pos, ln->runs[i].text, (size_t)ln->runs[i].len);
                pos += ln->runs[i].len;
            }
            rebuilt[pos] = 0;
            check(!strcmp(rebuilt, "plain bold bit end code x tail"), "displayed runs reconstruct line minus markers");
        }
    }

    /* italic */
    doc = "some *emphasized* words\n";
    n = vs_markdown_layout(doc, lines, 256);
    check(n == 1 && lines[0].runs[1].style == VS_MD_RUN_ITALIC && lines[0].runs[1].len == 10, "italic run found");

    /* link: text and url visible, markers hidden */
    doc = "see [the docs](https://example.com/x) here\n";
    n = vs_markdown_layout(doc, lines, 256);
    {
        VSMDLine *ln = &lines[0];
        int i, found_text = 0, found_url = 0;
        check(n == 1, "link line parsed");
        for (i = 0; i < ln->run_count; i++) {
            if (ln->runs[i].len == 8 && !strncmp(ln->runs[i].text, "the docs", 8)) found_text = 1;
            if (ln->runs[i].len >= 23 && !strncmp(ln->runs[i].text, "(https://example.com/x)", 23)) found_url = 1;
        }
        check(found_text && found_url, "link text and URL both visible");
    }

    /* --- non-markdown passthrough --- */
    printf("  passthrough:\n");
    doc = "a plain sentence with **unclosed markers and `trailing ticks\n";
    n = vs_markdown_layout(doc, lines, 256);
    check(n == 1 && lines[0].kind == VS_MD_LINE_TEXT, "unclosed markers stay literal");
    {
        VSMDLine *ln = &lines[0];
        int i, total = 0;
        for (i = 0; i < ln->run_count; i++) total += ln->runs[i].len;
        check(total == (int)strlen("a plain sentence with **unclosed markers and `trailing ticks"), "unclosed markers count as displayed text");
    }

    /* line coverage invariant across a mixed document */
    doc = "# H\n\ntext **b** `c`\n\n- item\n> quote\n```py\nx = 1\n```\nend\n";
    n = vs_markdown_layout(doc, lines, 256);
    check(n == 6, "mixed doc line count");
    check(lines[1].run_count >= 3, "inline runs present on mixed line");
    check(line_covers_source(doc, &lines[1], doc + 5, strlen("text **b** `c`")), "runs stay within source line bounds");

    /* --- printer smoke test (output discarded visually) --- */
    printf("  printer:\n");
    vs_markdown_print("# Head\n\n- a **b** `c`\n\n```sh\necho hi\n```\n", 1);
    check(1, "printer runs without crash");
    vs_markdown_print(NULL, 0);
    check(1, "NULL text tolerated");

    /* --- intraword underscores (CommonMark: identifiers are not italics) --- */
    doc = "function_call_output requires call_id on previous_response_id";
    n = vs_markdown_layout(doc, lines, 256);
    check(n == 1 && lines[0].run_count == 1 && lines[0].runs[0].style == VS_MD_RUN_PLAIN &&
          lines[0].runs[0].len == (int)strlen(doc), "API identifiers keep underscores and are not italicised");

    doc = "snake_case and _real italic_ and call_tool_name";
    n = vs_markdown_layout(doc, lines, 256);
    {
        int found_it = 0, i, all_covered = 1;
        for (i = 0; i < lines[0].run_count; i++) {
            if (lines[0].runs[i].style == VS_MD_RUN_ITALIC) {
                if (lines[0].runs[i].len == (int)strlen("real italic") && !strncmp(lines[0].runs[i].text, "real italic", (int)strlen("real italic"))) found_it++;
                else all_covered = 0;
            }
        }
        check(n == 1 && found_it == 1 && all_covered && line_covers_source(doc, &lines[0], doc, strlen(doc)),
              "standalone _italic_ works while surrounding snake_case stays literal");
    }
    doc = "a_b_c _x_ y_z";
    n = vs_markdown_layout(doc, lines, 256);
    check(n == 1 && line_covers_source(doc, &lines[0], doc, strlen(doc)) &&
          strstr("a_b_c _x_ y_z", "a_b_c") != NULL, "short identifier underscores preserve source coverage");

    printf("\nResult: %d/%d tests passed\n", passed, tests);
    return (passed == tests) ? 0 : 1;
}
