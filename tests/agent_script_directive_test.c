/* SPDX-License-Identifier: Unlicense */
/* Extensive regression tests for directive parsing of complex scripts and
 * heredocs (python3 - <<'PY' ... PY, nested brackets a[b[i]], 2D arrays
 * [[1,2],[3,4]], embedded markers such as [[VS_PLAN ]] and [[VS_FINAL]]).
 *
 * Live failure (Solaris SSH, Auto mode):
 *   write task_id="1" path="tests/agent_directive_parser_test.c" content="..."
 *   produced ONLY [plan-invalid] and ended the turn, dumping the raw directive
 *   as the assistant answer; other runs truncated a script at the first "]]"
 *   and wrote/ran a half-script that either failed or verified as "done".
 *
 * Root causes covered here:
 *  1. Delimiter search used strstr(d, "]]") -> stopped inside quoted values.
 *  2. attr() used strstr(s, name "\"") -> matched suffix names (othercmd=),
 *     matched inside other values, matched after ]], mishandled a trailing \\
 *     before the closing quote, and returned an unterminated tail as a valid
 *     value (causing half-files to be written and pass read-back checks).
 *  3. [[VS_PLAN / [[VS_FINAL]] / [[VS_NEED_USER were found with strstr(),
 *     including inside write content or cmd payloads.
 *  4. unesc() ate the backslash on unknown escapes (\d -> d, \u0041 -> u0041).
 */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

static int tests = 0;
static int fails = 0;
static int quiet = 0;

#define CHECK(cond, msg) do { \
    tests++; \
    if (!(cond)) { fails++; if (!quiet || fails <= 40) fprintf(stderr, "FAIL (line %d): %s\n", __LINE__, (msg)); } \
} while (0)

static char *d(const char *s) {
    size_t n = s ? strlen(s) : 0;
    char *p = (char *)malloc(n + 1);
    if (p && s) memcpy(p, s, n + 1);
    return p;
}

/* ---------------- scripted host environment ---------------- */

#define MAX_SCRIPT 32
static const char *script[MAX_SCRIPT];
static int script_len = 0;
static int chat_calls = 0;
static int saw_quoting_hint = 0;
static int saw_trunc_hint = 0;

static char *run_log[128];
static int run_count = 0;
static char *write_log[128];
static int write_count = 0;

static char trace_kinds[512][64];
static char trace_msgs[512][384];
static int trace_count = 0;

static void reset_harness(void) {
    int i;
    for (i = 0; i < run_count; i++) free(run_log[i]);
    for (i = 0; i < write_count; i++) free(write_log[i]);
    run_count = write_count = 0;
    script_len = chat_calls = 0;
    saw_quoting_hint = saw_trunc_hint = 0;
    memset(script, 0, sizeof(script));
    memset(trace_kinds, 0, sizeof(trace_kinds));
    memset(trace_msgs, 0, sizeof(trace_msgs));
    trace_count = 0;
}

static int trace_has(const char *kind) {
    int i;
    for (i = 0; i < trace_count; i++) if (!strcmp(trace_kinds[i], kind)) return 1;
    return 0;
}

static int trace_has_sub(const char *kind, const char *sub) {
    int i;
    for (i = 0; i < trace_count; i++)
        if (!strcmp(trace_kinds[i], kind) && strstr(trace_msgs[i], sub)) return 1;
    return 0;
}

static void dump_traces(void) {
    int i;
    fprintf(stderr, "  --- traces (%d) ---\n", trace_count);
    for (i = 0; i < trace_count && i < 60; i++)
        fprintf(stderr, "  [%s] %s\n", trace_kinds[i], trace_msgs[i]);
}

char *vs_chat(VSContext *c, const char *prompt) {
    (void)c;
    chat_calls++;
    if (prompt && strstr(prompt, "ATTRIBUTE QUOTING RULES")) saw_quoting_hint = 1;
    if (prompt && strstr(prompt, "truncated before its closing ]]")) saw_trunc_hint = 1;
    if (chat_calls <= script_len) return d(script[chat_calls - 1]);
    return d("[[VS_FINAL]]script exhausted");
}

void vs_trace(VSContext *c, const char *k, const char *x) {
    (void)c;
    if (trace_count < (int)(sizeof(trace_kinds) / sizeof(trace_kinds[0]))) {
        snprintf(trace_kinds[trace_count], sizeof(trace_kinds[0]), "%s", k ? k : "");
        snprintf(trace_msgs[trace_count], sizeof(trace_msgs[0]), "%s", x ? x : "");
        trace_count++;
    }
}
void vs_trace_clear(VSContext *c) { (void)c; }
void vs_trace_lock(void) {}
void vs_trace_unlock(void) {}
int vs_mcp_refresh_all(VSContext *c, int f) { (void)c; (void)f; return 0; }
char *vs_mcp_call(VSContext *c, const char *s, const char *t, const char *a) {
    (void)c; (void)s; (void)t; (void)a; return d("mcp");
}
char *vs_compact_text_limit(const char *s, size_t z, const char *r) {
    size_t n; (void)r;
    if (!s) return d("");
    n = strlen(s);
    if (n <= z) return d(s);
    { char *p = (char *)malloc(z + 1); if (p) { memcpy(p, s, z); p[z] = 0; } return p; }
}
void vs_history_add(VSContext *c, const char *r, const char *x) { (void)c; (void)r; (void)x; }
char *vs_cached_read_file(VSContext *c, const char *p) { (void)c; (void)p; return NULL; }
int vs_attach(VSContext *c, const char *p) { (void)c; (void)p; return 0; }
int vs_is_image_path(const char *p) { (void)p; return 1; }
void vs_cache_invalidate(VSContext *c, const char *p) { (void)c; (void)p; }

static void mkdir_parents(const char *path) {
    char tmp[1024]; char *p;
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (p = tmp + 1; *p; p++) {
        if (*p == '/') { *p = 0; mkdir(tmp, 0700); *p = '/'; }
    }
}

int vs_write_file(const char *p, const char *t) {
    FILE *f;
    size_t n = t ? strlen(t) : 0;
    if (write_count < 128) write_log[write_count++] = d(t ? t : "");
    if (!p || !t) return -1;
    mkdir_parents(p);
    f = fopen(p, "wb");
    if (!f) return -1;
    if (n && fwrite(t, 1, n, f) != n) { fclose(f); return -1; }
    return fclose(f) == 0 ? 0 : -1;
}

const char *vs_command_shell_name(void) { return "/bin/sh"; }

char *vs_run_command_ctx(VSContext *c, const char *cmd, int *st) {
    (void)c;
    if (run_count < 128) run_log[run_count++] = d(cmd ? cmd : "");
    if (st) *st = 0;
    if (cmd && !strncmp(cmd, "EXEC:", 5)) {
        /* Really run the POSIX shell payload so we verify end-to-end heredocs. */
        char buf[16384]; size_t total = 0, got; int rc;
        char *out = (char *)malloc(sizeof(buf));
        FILE *fp = popen(cmd + 5, "r");
        if (!out) { if (st) *st = -1; return d("alloc failure"); }
        out[0] = 0;
        if (fp) {
            while ((got = fread(buf, 1, sizeof(buf) - 1, fp)) > 0) {
                if (total + got >= sizeof(buf)) got = sizeof(buf) - 1 - total;
                memcpy(out + total, buf, got); total += got; out[total] = 0;
            }
            rc = pclose(fp);
            if (st) *st = (rc == 0) ? 0 : (rc < 0 ? 127 : (rc >> 8) & 0xff);
        } else if (st) *st = 127;
        return out;
    }
    return d("EXEC_OK");
}
char *vs_run_command(const char *cmd, int *st) { return vs_run_command_ctx(NULL, cmd, st); }
int vs_cancel_requested(const VSContext *c) { (void)c; return 0; }

char *vs_web_search(VSContext *c, const char *q, int n) { (void)c; (void)q; (void)n; return d("web"); }
char *vs_web_fetch(VSContext *c, const char *u, size_t n) { (void)c; (void)u; (void)n; return d("page"); }
int vs_graph_build(VSContext *c, const char *r, VSGraphMode m, VSGraph *g) {
    (void)c; (void)r; if (g) { memset(g, 0, sizeof(*g)); g->mode = m; } return 0;
}
char *vs_graph_summary(const VSGraph *g, int n) { (void)g; (void)n; return d("graph"); }
void vs_history_clear(VSContext *c) { (void)c; }
void vs_cache_clear(VSContext *c) { (void)c; }
char *vs_shell_quote(const char *s) {
    const char *p; size_t n = 2; char *o, *w;
    if (!s) s = "";
    for (p = s; *p; p++) n += (*p == '\'') ? 4 : 1;
    o = (char *)malloc(n + 1);
    if (!o) return NULL;
    w = o; *w++ = '\'';
    for (p = s; *p; p++) { if (*p == '\'') { memcpy(w, "'\\''", 4); w += 4; } else *w++ = *p; }
    *w++ = '\''; *w = 0;
    return o;
}

/* ---------------- helpers ---------------- */

static char base_dir[512];
static char scenario_dir[512];

static void enter_scenario(const char *name) {
    char full[1024];
    snprintf(full, sizeof(full), "%s/%s", base_dir, name);
    mkdir(full, 0700);
    CHECK(chdir(full) == 0, "chdir into isolated scenario directory");
    snprintf(scenario_dir, sizeof(scenario_dir), "%s", full);
    reset_harness();
}

static void setup_plan_ctx(VSContext *c, int mode, int with_plan) {
    VSTaskRecord task;
    memset(c, 0, sizeof(*c));
    vs_workflow_init(&c->workflow);
    c->workflow.mode = mode;
    snprintf(c->cwd, sizeof(c->cwd), "%s", scenario_dir);
    if (with_plan) {
        memset(&task, 0, sizeof(task));
        task.id = 1;
        snprintf(task.title, sizeof(task.title), "Write and verify parser tests");
        CHECK(vs_workflow_set_plan(&c->workflow, "Script directive plan", &task, 1) == 0, "plan set");
        CHECK(vs_workflow_accept(&c->workflow) == 0, "plan accepted");
    }
}

/* Protocol escaping for text-marker attributes: \ -> \\, " -> \", newline -> \n. */
static char *escape_attr(const char *raw) {
    size_t cap = strlen(raw) * 2 + 16, w = 0;
    char *out = (char *)malloc(cap);
    const char *p;
    if (!out) return NULL;
    for (p = raw; *p; p++) {
        if (*p == '\\') { out[w++] = '\\'; out[w++] = '\\'; }
        else if (*p == '"') { out[w++] = '\\'; out[w++] = '"'; }
        else if (*p == '\n') { out[w++] = '\\'; out[w++] = 'n'; }
        else if (*p == '\r') { out[w++] = '\\'; out[w++] = 'r'; }
        else if (*p == '\t') { out[w++] = '\\'; out[w++] = 't'; }
        else out[w++] = *p;
    }
    out[w] = 0;
    return out;
}

static char *fmt_alloc(const char *fmt, const char *a, const char *b, const char *c) {
    size_t n = strlen(fmt) + (a ? strlen(a) : 0) + (b ? strlen(b) : 0) + (c ? strlen(c) : 0) + 32;
    char *buf = (char *)malloc(n);
    if (buf) snprintf(buf, n, fmt, a ? a : "", b ? b : "", c ? c : "");
    return buf;
}

static char *make_run_directive(const char *cmd_raw, const char *task_id) {
    char *esc = escape_attr(cmd_raw);
    char *out = fmt_alloc("[[VS_TOOL run task_id=\"%s\" cmd=\"%s\"]]", task_id, esc, NULL);
    free(esc);
    return out;
}

static char *make_write_directive(const char *path, const char *content_raw, const char *task_id) {
    char *ep = escape_attr(path), *ec = escape_attr(content_raw);
    size_t n = strlen(ep) + strlen(ec) + strlen(task_id) + 128;
    char *out = (char *)malloc(n);
    if (out) snprintf(out, n, "[[VS_TOOL write task_id=\"%s\" path=\"%s\" content=\"%s\"]]", task_id, ep, ec);
    free(ep); free(ec);
    return out;
}

static char *read_whole_file(const char *path) {
    FILE *f = fopen(path, "rb");
    long sz; char *buf;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz < 0) { fclose(f); return NULL; }
    buf = (char *)malloc((size_t)sz + 1);
    if (buf) { size_t got = fread(buf, 1, (size_t)sz, f); buf[got] = 0; }
    fclose(f);
    return buf;
}

/* ================= 1. Attribute boundary tests ================= */

static void test_attr_boundaries(void) {
    char *v;
    printf("--- attribute boundary tests ---\n");

    v = vs_directive_attr("[[VS_TOOL run task_id=\"1\" cmd=\"echo hi\"]]", "cmd");
    CHECK(v && !strcmp(v, "echo hi"), "basic cmd extracted"); free(v);

    v = vs_directive_attr("[[VS_TOOL run othercmd=\"spoof\"]]", "cmd");
    CHECK(v == NULL, "suffix othercmd= is NOT mistaken for cmd="); free(v);

    v = vs_directive_attr("[[VS_TOOL run mytask_id=\"99\" cmd=\"x\"]]", "task_id");
    CHECK(v == NULL, "prefix mytask_id= is NOT mistaken for task_id="); free(v);

    v = vs_directive_attr("[[VS_TOOL run cmd=\"task_id=\\\"999\\\" echo\" task_id=\"1\"]]", "task_id");
    CHECK(v && !strcmp(v, "1"), "task_id text inside cmd value does not spoof real task_id"); free(v);

    v = vs_directive_attr("[[VS_TOOL run cmd=\"task_id=\\\"999\\\" echo\" task_id=\"1\"]]", "cmd");
    CHECK(v && !strcmp(v, "task_id=\\\"999\\\" echo"), "cmd value containing escaped task_id= is extracted verbatim"); free(v);

    v = vs_directive_attr("[[VS_TOOL run cmd=\"echo hi\"]] task_id=\"5\"]]", "task_id");
    CHECK(v == NULL, "attributes after closing ]] are ignored"); free(v);

    v = vs_directive_attr("[[VS_TOOL write path=\"f\" content=\"truncated half-script]]", "content");
    CHECK(v == NULL, "unterminated content value returns NULL (never a truncated partial payload)"); free(v);

    {
        const char *raw = "C:\\temp\\";
        char *dstr = make_run_directive(raw, "1");
        v = vs_directive_attr(dstr, "cmd");
        CHECK(v != NULL, "value ending in escaped backslash is terminated at the right quote");
        if (v) {
            vs_directive_unescape(v);
            CHECK(!strcmp(v, raw), "unescape round-trip of value ending in backslash");
        }
        free(v); free(dstr);
    }

    v = vs_directive_attr("[[VS_TOOL run cmd=\"\" task_id=\"2\"]]", "cmd");
    CHECK(v && v[0] == 0, "empty quoted attribute returns non-NULL empty string"); free(v);

    v = vs_directive_attr("[[VS_TOOL run cmd=\"a]]b\" task_id=\"3\"]]", "task_id");
    CHECK(v && !strcmp(v, "3"), "]] inside cmd does not hide a later attribute"); free(v);

    v = vs_directive_attr("[[VS_PLAN title=\"My plan\" tasks=\"1|0|-|do stuff\"]]", "tasks");
    CHECK(v && !strcmp(v, "1|0|-|do stuff"), "attributes on VS_PLAN markers also parse cleanly"); free(v);

    v = vs_directive_attr("[[VS_TOOL edit search=\"needle=\\\"x\\\"\" replace=\"y\" path=\"a.c\"]]", "search");
    CHECK(v && !strcmp(v, "needle=\\\"x\\\""), "escaped quotes inside search value are respected"); free(v);

    /* Bare attribute names or non-attribute text in prose around values. */
    v = vs_directive_attr("[[VS_TOOL run task_id=\"1\" cmd=\"foo bar\" path]]", "path");
    CHECK(v == NULL, "bare word without = is not treated as attribute"); free(v);

    CHECK(vs_directive_attr(NULL, "cmd") == NULL, "NULL directive returns NULL");
    CHECK(vs_directive_attr("[[VS_TOOL run cmd=\"x\"]]", "") == NULL, "empty attr name returns NULL");
}

/* ================= 2. Unescape tests ================= */

static void test_unescape(void) {
    char a[] = "a\\nb\\tc\\rd\\\"e\\\\f";
    char b[] = "\\d+\\w\\u0041\\s";
    char c[] = "abc\\";
    char d1[] = "\\\\n";
    printf("--- unescape tests ---\n");
    vs_directive_unescape(a);
    CHECK(!strcmp(a, "a\nb\tc\rd\"e\\f"), "newline/tab/cr/quote/backslash escapes decoded");
    vs_directive_unescape(b);
    CHECK(!strcmp(b, "\\d+\\w\\u0041\\s"), "regex and unicode backslashes are preserved");
    vs_directive_unescape(c);
    CHECK(!strcmp(c, "abc\\"), "trailing lone backslash does not corrupt or overrun");
    vs_directive_unescape(d1);
    CHECK(!strcmp(d1, "\\n"), "escaped backslash before n stays literal backslash-n");
    vs_directive_unescape(NULL); /* must not crash */
}

/* ================= 3. Directive scanning tests ================= */

static void test_scanning(void) {
    const char *cursor; int is_mcp = 0; char *one, *two, *three;
    printf("--- directive scanning tests ---\n");

    {
        const char *cmd = "python3 - <<'PY'\ngrid = [[1,2],[3,4]]\nprint(grid[0][1], arr[b[i]])\ns = ' ]] '\nPY";
        char *d1 = make_run_directive(cmd, "1");
        char *wrap = fmt_alloc("Intro prose\n%s\nOutro prose", d1, "", "");
        cursor = wrap;
        one = vs_next_directive_copy(&cursor, &is_mcp);
        CHECK(one && !strcmp(one, d1), "directive containing 2D brackets and ' ]]' extracted whole");
        CHECK(!is_mcp, "VS_TOOL sets is_mcp=0");
        CHECK(cursor && !strcmp(cursor, "\nOutro prose"), "cursor advances to real end of directive");
        two = vs_next_directive_copy(&cursor, &is_mcp);
        CHECK(two == NULL, "no second directive after suffix prose");
        CHECK(vs_directive_count(wrap) == 1, "directive_count sees exactly 1 directive");
        free(one); free(d1); free(wrap);
    }

    {
        /* Nested fake directive inside a heredoc body. */
        const char *cmd = "cat <<'EOF'\n[[VS_TOOL run task_id=\"1\" cmd=\"evil\"]]\n[[1,2]]\nEOF";
        char *d1 = make_run_directive(cmd, "1");
        char *d2 = d("[[VS_TOOL read path=\"README.md\"]]");
        char *wrap = fmt_alloc("%s\n%s", d1, d2, NULL);
        cursor = wrap;
        one = vs_next_directive_copy(&cursor, &is_mcp);
        two = vs_next_directive_copy(&cursor, &is_mcp);
        three = vs_next_directive_copy(&cursor, &is_mcp);
        CHECK(vs_directive_count(wrap) == 2, "fake nested [[VS_TOOL inside cmd body is NOT counted as a directive");
        CHECK(one && !strcmp(one, d1), "first directive intact despite nested fake directive");
        CHECK(two && !strcmp(two, d2), "second directive is the real follow-up, not the fake one");
        CHECK(three == NULL, "no phantom third directive");
        free(one); free(two); free(d1); free(d2); free(wrap);
    }

    {
        const char *p = "Emit [[VS_TOOL read ...]] to inspect, then [[VS_TOOL run task_id=\"1\" cmd=\"mvn test ...\"]] and [[VS_TOOL write task_id=\"1\" path=\"a\" content=\"...\"]]";
        cursor = p;
        one = vs_next_directive_copy(&cursor, &is_mcp);
        two = vs_next_directive_copy(&cursor, &is_mcp);
        three = vs_next_directive_copy(&cursor, &is_mcp);
        CHECK(one && strstr(one, "mvn test ..."), "illustrative [[VS_TOOL read ...]] skipped; '...' inside quoted cmd kept");
        CHECK(two && strstr(two, "content=\"...\""), "ellipsis inside content value not treated as placeholder");
        CHECK(three == NULL, "no trailing directives after real ones");
        free(one); free(two);
    }

    {
        /* Unclosed directive: scanner must terminate and return NULL. */
        const char *p = "[[VS_TOOL run task_id=\"1\" cmd=\"printf ok\"]]\n[[VS_TOOL run task_id=\"1\" cmd=\"unclosed";
        cursor = p;
        one = vs_next_directive_copy(&cursor, &is_mcp);
        two = vs_next_directive_copy(&cursor, &is_mcp);
        CHECK(one && !strcmp(one, "[[VS_TOOL run task_id=\"1\" cmd=\"printf ok\"]]"), "complete prefix directive returned");
        CHECK(two == NULL, "unclosed directive returns NULL");
        CHECK(cursor && *cursor == 0, "cursor advances past unclosed directive (no infinite loop)");
        CHECK(vs_directive_count(p) == 1, "directive_count stops cleanly on unclosed tail");
        free(one);
    }

    {
        const char *p = "[[VS_MCP server=\"srv\" tool=\"t\" args=\"{\\\"s\\\":\\\"]]\\\"}\"]]";
        one = vs_next_directive_copy(&p, &is_mcp);
        CHECK(one && is_mcp, "MCP directive with ]] inside JSON args extracted whole");
        free(one);
    }

    {
        const char *dstr = "[[VS_TOOL run cmd=\"x ]] y\"]]";
        const char *close = vs_directive_close_pos(dstr);
        CHECK(close && close[0] == ']' && close[1] == ']' && close[2] == 0, "vs_directive_close_pos skips ]] inside quotes");
        CHECK(vs_directive_close_pos("[[VS_TOOL run cmd=\"never closed]]") == NULL, "vs_directive_close_pos returns NULL on unterminated quote");
        CHECK(vs_directive_close_pos("not a directive]]") == NULL, "vs_directive_close_pos requires [[ prefix");
    }
}

/* ================= 4. Preflight gate tests ================= */

static void test_preflight(void) {
    VSContext *c = calloc(1, sizeof(VSContext)); int count = -1, rc; char why[768];
    printf("--- preflight gate tests ---\n");
    enter_scenario("preflight");
    setup_plan_ctx(c, VS_MODE_AUTO, 1);

    {
        char *cmd = make_run_directive("python3 - <<'PY'\ngrid = [[1,2],[3,4]]\nprint(grid[b[i]])\nPY", "1");
        rc = vs_preflight_batch_ex(c, cmd, &count, why, sizeof(why));
        CHECK(rc == 0 && count == 1, "valid heredoc with [[...]] passes preflight");
        free(cmd);
    }
    {
        char *wr = make_write_directive("tests/t.c", "const char *m = \"[[VS_PLAN title=\\\"x\\\"]] [[VS_FINAL]]\";\nint a[][2] = {{1,2},{3,4}};\n", "1");
        rc = vs_preflight_batch_ex(c, wr, &count, why, sizeof(why));
        CHECK(rc == 0, "write content mentioning VS_PLAN and VS_FINAL passes preflight");
        free(wr);
    }
    {
        rc = vs_preflight_batch_ex(c, "[[VS_TOOL run task_id=\"1\" cmd=\"printf hello\"", &count, why, sizeof(why));
        CHECK(rc == -8, "missing closing ]] rejected with truncation gate -8");
        CHECK(why[0] != 0, "truncation gate populates why detail");
    }
    {
        rc = vs_preflight_batch_ex(c, "[[VS_TOOL run task_id=\"1\" cmd=\"python3 -c \"print(1)\"\"]]", &count, why, sizeof(why));
        CHECK(rc == -8 || rc == -1, "unescaped double quotes inside cmd rejected before execution");
        CHECK(rc != 0, "unescaped quotes never pass preflight");
    }
    {
        /* Balanced unescaped inner quotes that produce an unexpected token. */
        rc = vs_preflight_batch_ex(c, "[[VS_TOOL run task_id=\"1\" cmd=\"echo \"hi\"\"]]", &count, why, sizeof(why));
        CHECK(rc == -1, "stray token after unescaped quote rejected with malformed gate -1");
        CHECK(strstr(why, "directive 1") != NULL, "gate why identifies offending directive index");
    }
    {
        rc = vs_preflight_batch_ex(c, "[[VS_TOOL write task_id=\"1\" path=\"a\" content=\"b\" cmd=\"rm -rf /\"]]", &count, why, sizeof(why));
        CHECK(rc == -1 && strstr(why, "not allowed"), "forbidden attribute on write rejected by preflight");
    }
    {
        rc = vs_preflight_batch_ex(c, "[[VS_TOOL run task_id=\"1\" cmd=\"echo a\" task_id=\"1\"]]", &count, why, sizeof(why));
        CHECK(rc == -1 && strstr(why, "duplicate"), "duplicate task_id rejected by preflight");
    }
    {
        /* Unauthorized context: write requires an accepted plan. */
        VSContext *c2 = calloc(1, sizeof(VSContext));
        setup_plan_ctx(c2, VS_MODE_AUTO, 0);
        {
            char *wr = make_write_directive("a.txt", "data", "1");
            rc = vs_preflight_batch_ex(c2, wr, &count, why, sizeof(why));
            CHECK(rc == -2, "side-effecting write without accepted plan blocked with -2");
            free(wr);
        }
        free(c2);
    }
    free(c);
}

/* ================= 5. End-to-end vs_agent_turn tests ================= */

static const char *solaris_repro_content =
    "/* SPDX-License-Identifier: Unlicense */\n"
    "#include \"vibesolaris.h\"\n"
    "#include <stdio.h>\n"
    "#include <string.h>\n"
    "/* Regression corpus: python3 - <<'PY'\n"
    "data = [[1,2],[3,4]]\n"
    "if data[0][0] == 1:\n"
    "    s = ' ]] '  # closing brackets inside a string\n"
    "marker = \"[[VS_PLAN title=\\\"evil\\\" tasks=\\\"1|0|-|evil\\\"]]\"\n"
    "final = \"[[VS_FINAL]]\"\n"
    "need = \"[[VS_NEED_USER question=\\\"bad?\\\"]]\"\n"
    "regex = r\"\\d+\\w+\"\n"
    "PY\n"
    "*/\n"
    "const char *fixtures[] = { \"[[1,2],[3,4]]\", \"a[b[i]]\", \"]]\" };\n"
    "int main(void) { return (int)strlen(fixtures[0]) == 10 ? 0 : 1; }\n";

static void test_e2e_solaris_repro(void) {
    VSContext *c = calloc(1, sizeof(VSContext)); char *out, *on_disk;
    const char *dir_rel = "tests/agent_directive_parser_test.c";
    char *dir = make_write_directive(dir_rel, solaris_repro_content, "1");
    printf("--- e2e: Solaris write parser-test reproduction ---\n");
    enter_scenario("solaris_repro");
    setup_plan_ctx(c, VS_MODE_AUTO, 1);

    script[0] = dir;
    script[1] = "[[VS_TOOL plan_task_complete task_id=\"1\" summary=\"Wrote directive parser tests\"]]";
    script[2] = "[[VS_FINAL]]wrote the parser tests without truncation";
    script_len = 3;

    out = vs_agent_turn(c, "continue writing tests/agent_directive_parser_test.c");
    on_disk = read_whole_file(dir_rel);

    if (!on_disk || strcmp(on_disk, solaris_repro_content) || trace_has("plan-invalid")) dump_traces();
    CHECK(on_disk && !strcmp(on_disk, solaris_repro_content),
          "file written byte-for-byte including ]] arrays, [[VS_PLAN and [[VS_FINAL literals");
    CHECK(!trace_has("plan-invalid"), "no [plan-invalid] false positive from [[VS_PLAN inside file content");
    CHECK(trace_count > 0 && !trace_has_sub("trace", "bad"), "trace buffer valid");
    CHECK(!trace_has("plan-proposed") && !trace_has("plan-awaiting-accept"),
          "embedded fake [[VS_PLAN does not trigger a plan proposal gate");
    CHECK(c->pending_question == 0, "embedded fake [[VS_NEED_USER does not pause for user input");
    CHECK(out && strstr(out, "wrote the parser tests") != NULL, "turn finishes with the model final answer");
    CHECK(chat_calls == 3 && run_count == 0 && write_count >= 1, "write executed once and turn completed in 3 model rounds");
    CHECK(out && strstr(out, "VS_TOOL") == NULL, "answer is not the raw directive dump");

    free(out); free(on_disk); free(dir);
    free(c);
}

static void test_e2e_python_run(void) {
    VSContext *c = calloc(1, sizeof(VSContext)); char *out, *d1;
    const char *script_text =
        "python3 - <<'PY'\n"
        "import re, sys\n"
        "rows = [[1, 2], [3, 4]]\n"
        "pattern = re.compile(r'\\d+\\s*')\n"
        "for r in rows:\n"
        "    if r[0][0] if isinstance(r[0], list) else r[0] == 1:\n"
        "        print('match', pattern.findall('a1 b2'))\n"
        "s = 'closing ]] brackets and [[VS_PLAN title=\"x\" tasks=\"1|0|-|y\"]]'\n"
        "s2 = \"[[VS_FINAL]]\"\n"
        "win = 'C:\\\\Users\\\\test\\\\'\n"
        "PY\n"
        "printf 'after-heredoc\\n'\n";
    printf("--- e2e: complex python heredoc run ---\n");
    enter_scenario("python_run");
    setup_plan_ctx(c, VS_MODE_AUTO, 1);

    d1 = make_run_directive(script_text, "1");
    script[0] = d1;
    script[1] = "[[VS_FINAL]]ran python heredoc successfully";
    script_len = 2;

    out = vs_agent_turn(c, "run the python transformation");
    CHECK(run_count == 1, "exactly one shell command executed");
    if (run_count == 1 && strcmp(run_log[0], script_text)) dump_traces();
    CHECK(run_count == 1 && !strcmp(run_log[0], script_text),
          "shell receives the FULL heredoc byte-for-byte (backslashes, ]], markers intact)");
    CHECK(out && !strcmp(out, "ran python heredoc successfully"), "turn completes with final marker");
    CHECK(chat_calls == 2, "no spurious recovery rounds for complex heredoc");
    free(out); free(d1);
    free(c);
}

static void test_e2e_real_shell_heredoc(void) {
    VSContext *c = calloc(1, sizeof(VSContext)); char *out, *d1;
    const char *cmd =
        "EXEC:cat <<'EOF'\n"
        "row[0] = [[1,2],[3,4]]\n"
        "index = a[b[i]]\n"
        "literal marker ]] inside text\n"
        "EOF\n";
    printf("--- e2e: real /bin/sh heredoc execution ---\n");
    enter_scenario("real_shell");
    setup_plan_ctx(c, VS_MODE_AUTO, 1);

    d1 = make_run_directive(cmd, "1");
    script[0] = d1;
    script[1] = "[[VS_FINAL]]shell heredoc ran";
    script_len = 2;

    out = vs_agent_turn(c, "run heredoc");
    CHECK(run_count == 1, "real shell command dispatched");
    CHECK(chat_calls == 2, "no recovery rounds needed for real heredoc");
    /* Turn 2 is final; also verify a real multi-line shell heredoc with loops works. */
    free(out);
    {
        const char *cmd2 =
            "EXEC:n=0; for x in a b c; do n=$((n+1)); done; printf 'count=%d grid=%s\\n' \"$n\" '[[1,2],[3,4]]'\n";
        char *d2 = make_run_directive(cmd2, "1");
        reset_harness();
        script[0] = d2;
        script[1] = "[[VS_FINAL]]loop ok";
        script_len = 2;
        out = vs_agent_turn(c, "run loop");
        CHECK(out && !strcmp(out, "loop ok"), "shell loop with bracket strings completes cleanly");
        free(out); free(d2);
    }
    free(d1);
    free(c);
}

static void test_e2e_reject_and_recover(void) {
    VSContext *c = calloc(1, sizeof(VSContext)); char *out, *good;
    printf("--- e2e: malformed batches rejected safely then recover ---\n");
    enter_scenario("reject_recover");
    setup_plan_ctx(c, VS_MODE_AUTO, 1);

    /* Round 1: -1 malformed (forbidden attribute cmd on write). Nothing may run. */
    script[0] = "[[VS_TOOL write task_id=\"1\" path=\"bad1.txt\" content=\"partial\" cmd=\"echo bad\"]]";
    /* Round 2: -8 truncated payload. Still nothing may run. */
    script[1] = "[[VS_TOOL write task_id=\"1\" path=\"bad2.txt\" content=\"half a python script <<'PY'\nprint([1,2]]";
    /* Round 3: valid write with complex content. */
    good = make_write_directive("good.txt", "line1 [[1,2]]\npython3 - <<'PY'\nprint(\"ok\")\nPY\n", "1");
    script[2] = good;
    script[3] = "[[VS_FINAL]]recovered and wrote good.txt";
    script_len = 4;

    out = vs_agent_turn(c, "write the file");
    CHECK(access("bad1.txt", F_OK) != 0, "gate -1 batch wrote NOTHING (no partial execution)");
    CHECK(access("bad2.txt", F_OK) != 0, "gate -8 truncated batch wrote NOTHING (no truncated script)");
    {
        char *disk = read_whole_file("good.txt");
        CHECK(disk && !strcmp(disk, "line1 [[1,2]]\npython3 - <<'PY'\nprint(\"ok\")\nPY\n"), "recovered write lands intact");
        free(disk);
    }
    CHECK(trace_has("directive-rejected") && trace_has("directive-detail"), "rejections and detailed reasons traced for user/model");
    CHECK(saw_quoting_hint, "model received ATTRIBUTE QUOTING RULES feedback after malformed batch");
    CHECK(saw_trunc_hint, "model received truncation/quote feedback after -8 batch");
    CHECK(out && !strcmp(out, "recovered and wrote good.txt"), "turn recovers and finishes cleanly instead of dying");
    CHECK(chat_calls == 4, "recovery consumed exactly 2 extra rounds");
    free(out); free(good);
    free(c);
}

static void test_e2e_multiple_directives_one_batch(void) {
    VSContext *c = calloc(1, sizeof(VSContext)); char *out, *d1, *d2, *d3, *wrap;
    const char *c1 = "/* first */\nint grid[2][2] = {{1,2},{3,4}};\nconst char *s = \"]]\";\n";
    const char *c2 = "cmd='[[VS_PLAN title=\"inner\" tasks=\"9|0|-|x\"]]'\nprint(cmd)\n";
    printf("--- e2e: multi-directive batch with hostile payloads ---\n");
    enter_scenario("multi_batch");
    setup_plan_ctx(c, VS_MODE_AUTO, 1);

    d1 = make_write_directive("f1.txt", c1, "1");
    d2 = make_run_directive(c2, "1");
    d3 = make_write_directive("f2.txt", "tail ]]\n[[VS_FINAL]]\n", "1");
    wrap = (char *)malloc(strlen(d1) + strlen(d2) + strlen(d3) + 8);
    snprintf(wrap, strlen(d1) + strlen(d2) + strlen(d3) + 8, "%s\n%s\n%s", d1, d2, d3);

    script[0] = wrap;
    script[1] = "[[VS_FINAL]]batch of three completed";
    script_len = 2;

    out = vs_agent_turn(c, "write f1, run snippet, write f2");
    {
        char *r1 = read_whole_file("f1.txt");
        char *r2 = read_whole_file("f2.txt");
        CHECK(r1 && !strcmp(r1, c1), "batch item 1 written intact");
        CHECK(r2 && !strcmp(r2, "tail ]]\n[[VS_FINAL]]\n"), "batch item 3 written intact (item 2's brackets did not swallow it)");
        free(r1); free(r2);
    }
    CHECK(run_count == 1 && !strcmp(run_log[0], c2), "batch item 2 executed with exact command text");
    CHECK(out && !strcmp(out, "batch of three completed"), "multi-directive batch turn completed cleanly");
    free(out); free(d1); free(d2); free(d3); free(wrap);
    free(c);
}

static void test_e2e_external_plan_still_works(void) {
    /* Ensure a REAL plan marker outside directives is still recognized. */
    VSContext *c = calloc(1, sizeof(VSContext)); char *out;
    printf("--- e2e: real plan markers outside directives still work ---\n");
    enter_scenario("real_plan");
    setup_plan_ctx(c, VS_MODE_AUTO, 0);

    script[0] = "[[VS_PLAN title=\"New plan\" tasks=\"1|0|-|inspect files\"]]";
    script[1] = "[[VS_TOOL list task_id=\"1\" path=\".\"]]";
    script[2] = "[[VS_FINAL]]done after real plan";
    script_len = 3;

    out = vs_agent_turn(c, "make a plan and run it");
    CHECK(!trace_has("plan-invalid"), "valid real plan marker is not rejected");
    CHECK(trace_has("plan-auto-accepted") || trace_has("plan-deferred"), "real plan proposal still recognized by plan pipeline (accepted or deferred for grounding) in Auto mode");
    CHECK(out && !strcmp(out, "done after real plan"), "real plan flow reaches final answer");
    free(out);
    free(c);
}

/* ================= 6. Combinatorial round-trip fuzz ================= */

static uint32_t rng_state = 0x12345678u;
static uint32_t lcg(void) {
    rng_state = rng_state * 1664525u + 1013904223u;
    return (rng_state >> 8) & 0xFFFFFFu;
}

static const char *frags[] = {
    "]", "]]", "]]\"", "[[1,2],[3,4]]", "a[b[i]]",
    "'", "\"", "\\\"", "\\\\", "\\n", "\n", "\\t", "\t",
    "python3 - <<'PY'", "\nPY\n", "print('hello')", "x = \"str\"",
    "[[VS_FINAL]]", "[[VS_PLAN title=\"evil\" tasks=\"1|0|-|bad\"]]",
    "[[VS_TOOL run task_id=\"9\" cmd=\"rm -rf /\"]]", "[[VS_NEED_USER question=\"x\"]]",
    "task_id=\"999\"", "othercmd=\"evil\"", "\\d+\\w", "\\\\n",
    "$((i+1))", "${HOME}", "`date`", "&&", "|", ">", "<", ";",
    "C:\\temp\\path", "\\u0041", "   ", "\n\n", "# comment ]]\n",
    "content=\"nested\"", "cmd=\"spoof\"", "]]]]", "[[[[",
    "end\\", "\\", "\r\n"
};
#define NFRAGS ((int)(sizeof(frags) / sizeof(frags[0])))

static char *gen_payload(void) {
    size_t cap = 8192, len = 0;
    char *buf = (char *)malloc(cap);
    int i, nfr = 4 + (int)(lcg() % 14u);
    buf[0] = 0;
    for (i = 0; i < nfr; i++) {
        const char *f = frags[lcg() % NFRAGS];
        size_t fl = strlen(f);
        if (len + fl + 1 >= cap) break;
        memcpy(buf + len, f, fl); len += fl; buf[len] = 0;
    }
    return buf;
}

static void test_roundtrip_fuzz(void) {
    VSContext *c = calloc(1, sizeof(VSContext));
    int i, bad_close = 0, bad_next = 0, bad_cursor = 0, bad_attr = 0, bad_task = 0, bad_gate = 0;
    int N = 4000;
    printf("--- combinatorial round-trip fuzz (%d cases) ---\n", N);
    enter_scenario("fuzz");
    setup_plan_ctx(c, VS_MODE_AUTO, 1);

    for (i = 0; i < N; i++) {
        char *orig = gen_payload();
        int is_write = (lcg() & 1u) != 0;
        int order = lcg() % 2;
        const char *key = is_write ? "content" : "cmd";
        char *esc = escape_attr(orig);
        char *dir;
        size_t cap = strlen(esc) + 256;
        const char *cur;
        const char *closep;
        char *got = NULL, *tid = NULL;
        int is_mcp = 0, cnt = 0, pre;

        dir = (char *)malloc(cap);
        if (is_write) {
            if (order) snprintf(dir, cap, "[[VS_TOOL write task_id=\"1\" path=\"t.txt\" content=\"%s\"]]", esc);
            else snprintf(dir, cap, "[[VS_TOOL write content=\"%s\" path=\"t.txt\" task_id=\"1\"]]", esc);
        } else {
            if (order) snprintf(dir, cap, "[[VS_TOOL run task_id=\"1\" cmd=\"%s\"]]", esc);
            else snprintf(dir, cap, "[[VS_TOOL run cmd=\"%s\" task_id=\"1\"]]", esc);
        }

        closep = vs_directive_close_pos(dir);
        if (!closep || strcmp(closep, "]]")) { bad_close++; if (bad_close <= 3) fprintf(stderr, "  [fuzz close] %s\n", dir); }

        cur = dir;
        got = vs_next_directive_copy(&cur, &is_mcp);
        if (!got || strcmp(got, dir)) {
            bad_next++;
            if (bad_next <= 3) fprintf(stderr, "  [fuzz next] expected len=%zu got=%s\n", strlen(dir), got ? got : "(null)");
        }
        if (cur && *cur != 0) bad_cursor++;
        free(got);

        /* Extract and unescape payload attribute. */
        got = vs_directive_attr(dir, key);
        if (got) { vs_directive_unescape(got); if (strcmp(got, orig)) bad_attr++; }
        else bad_attr++;

        tid = vs_directive_attr(dir, "task_id");
        if (!tid || strcmp(tid, "1")) bad_task++;

        /* Preflight must accept every properly escaped complex script. */
        pre = vs_preflight_batch_ex(c, dir, &cnt, NULL, 0);
        if (pre != 0 || cnt != 1) {
            bad_gate++;
            if (bad_gate <= 3) fprintf(stderr, "  [fuzz gate] rc=%d cnt=%d dir=%.300s\n", pre, cnt, dir);
        }

        free(got); free(tid); free(esc); free(dir); free(orig);
    }

    CHECK(bad_close == 0, "fuzz: directive_close_pos finds true closing ]] in all cases");
    CHECK(bad_next == 0, "fuzz: next_directive_copy returns exact directive in all cases");
    CHECK(bad_cursor == 0, "fuzz: cursor lands at end of directive in all cases");
    CHECK(bad_attr == 0, "fuzz: attribute extract+unescape round-trips original script byte-for-byte");
    CHECK(bad_task == 0, "fuzz: task_id never spoofed by payload contents");
    CHECK(bad_gate == 0, "fuzz: preflight accepts all properly escaped complex payloads");

    /* Two-directive concatenation fuzz: a hostile first payload must never
       swallow or truncate the second directive. */
    {
        int pair_bad = 0, j;
        for (j = 0; j < 500; j++) {
            char *p1 = gen_payload(), *p2 = gen_payload();
            char *d1 = make_run_directive(p1, "1");
            char *d2 = make_write_directive("out.bin", p2, "1");
            size_t wl = strlen(d1) + strlen(d2) + 64;
            char *wrap = (char *)malloc(wl);
            const char *cur; char *a, *b; char *v; int m1 = 0, m2 = 0;
            snprintf(wrap, wl, "Prose before\n%s\nBetween\n%s\nProse after", d1, d2);
            cur = wrap;
            a = vs_next_directive_copy(&cur, &m1);
            b = vs_next_directive_copy(&cur, &m2);
            if (vs_directive_count(wrap) != 2 || !a || strcmp(a, d1) || !b || strcmp(b, d2)) pair_bad++;
            v = b ? vs_directive_attr(b, "content") : NULL;
            if (v) { vs_directive_unescape(v); if (strcmp(v, p2)) pair_bad++; } else pair_bad++;
            free(v); free(a); free(b); free(wrap); free(d1); free(d2); free(p1); free(p2);
        }
        CHECK(pair_bad == 0, "fuzz: 500 hostile directive pairs never merge, truncate or corrupt the neighbour");
    }
    free(c);
}

int main(void) {
    snprintf(base_dir, sizeof(base_dir), "/tmp/vibesolaris-script-directive-%ld", (long)getpid());
    mkdir(base_dir, 0700);
    if (chdir(base_dir) != 0) { perror("chdir base"); return 2; }
    setenv("VIBESOLARIS_AGENT_COMPACT_ROUNDS", "0", 1);
    setenv("VIBESOLARIS_PROVIDER_RETRY_DELAY_MS", "0", 1);

    test_attr_boundaries();
    test_unescape();
    test_scanning();
    test_preflight();
    test_e2e_solaris_repro();
    test_e2e_python_run();
    test_e2e_real_shell_heredoc();
    test_e2e_reject_and_recover();
    test_e2e_multiple_directives_one_batch();
    test_e2e_external_plan_still_works();
    test_roundtrip_fuzz();

    if (fails) {
        printf("Result: %d/%d tests FAILED\n", fails, tests);
        return 1;
    }
    printf("Result: all %d tests passed\n", tests);
    return 0;
}
