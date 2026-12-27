/* PTY tests for mouse + keyboard interaction in tui_choose and tui_choose_plan. */
#define _DARWIN_C_SOURCE 1
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#if defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
#include <util.h>
#else
#include <pty.h>
#endif

#define main vibesolaris_tui_program_main
#include "../src/tui.c"
#undef main

typedef struct {
    int ret;
    int mouse_active_after;
    char answer[256];
} ChooseResult;

static void drain_master(int master, char *capbuf, size_t cap, size_t *used)
{
    char tmp[2048];
    ssize_t n;
    for (;;) {
        n = read(master, tmp, sizeof(tmp));
        if (n <= 0) break;
        if (capbuf && *used < cap - 1) {
            size_t k = (size_t)n;
            if (k > cap - 1 - *used) k = cap - 1 - *used;
            memcpy(capbuf + *used, tmp, k);
            *used += k;
            capbuf[*used] = 0;
        }
    }
}

static int run_pty_case(int choose_plan, int mouse_mode, int opt_count,
                        const char *input, ChooseResult *out,
                        char *out_log, size_t out_log_cap)
{
    int master = -1, slave = -1;
    struct winsize ws;
    int res_pipe[2];
    pid_t pid;
    ChooseResult got;
    int status = 0, waited = 0, ok = 0;
    size_t log_used = 0;

    memset(&got, 0, sizeof(got));
    memset(&ws, 0, sizeof(ws));
    ws.ws_row = 24; ws.ws_col = 80;
    if (openpty(&master, &slave, NULL, NULL, &ws) != 0) { perror("openpty"); return 0; }
    if (pipe(res_pipe) != 0) { perror("pipe"); return 0; }
    fcntl(master, F_SETFL, O_NONBLOCK);

    pid = fork();
    if (pid < 0) { perror("fork"); return 0; }
    if (pid == 0) {
        VSContext *ctx;
        close(master);
        close(res_pipe[0]);
        if (setsid() < 0) _exit(120);
        ioctl(slave, TIOCSCTTY, 0);
        dup2(slave, 0); dup2(slave, 1); dup2(slave, 2);
        if (slave > 2) close(slave);
        setenv("TERM", "xterm-256color", 1);
        tui_colour = 0;
        tui_mouse_mode = mouse_mode;
        tui_mouse_active = 0;
        if (choose_plan) {
            ctx = (VSContext *)calloc(1, sizeof(VSContext));
            if (!ctx) _exit(121);
            ctx->workflow.phase = VS_WORKFLOW_AWAITING_ACCEPT;
            ctx->workflow.revision = 1;
            ctx->workflow.task_count = 1;
            got.ret = tui_choose_plan(ctx);
            free(ctx);
        } else {
            static const char *fixed_opts[] = {"Alpha", "Beta", "Gamma"};
            const char *dynamic_opts[16];
            const char *const *opts = fixed_opts;
            char labels[16][16];
            int i;
            if (opt_count > 3) {
                for (i = 0; i < opt_count && i < 16; i++) {
                    snprintf(labels[i], sizeof(labels[i]), "Opt %d", i + 1);
                    dynamic_opts[i] = labels[i];
                }
                opts = dynamic_opts;
            }
            got.ret = tui_choose("Pick one", opts, opt_count, got.answer, sizeof(got.answer));
        }
        got.mouse_active_after = tui_mouse_active;
        (void)write(res_pipe[1], &got, sizeof(got));
        close(res_pipe[1]);
        _exit(0);
    }

    close(slave);
    close(res_pipe[1]);
    usleep(200000);
    drain_master(master, out_log, out_log_cap, &log_used);
    {
        size_t ilen = strlen(input), off = 0;
        while (off < ilen) {
            ssize_t w = write(master, input + off, ilen - off);
            if (w > 0) off += (size_t)w;
            else usleep(10000);
            drain_master(master, out_log, out_log_cap, &log_used);
        }
    }

    while (waited < 400) { /* up to ~4s */
        pid_t r = waitpid(pid, &status, WNOHANG);
        drain_master(master, out_log, out_log_cap, &log_used);
        if (r == pid) { ok = 1; break; }
        usleep(10000);
        waited++;
    }
    if (!ok) {
        kill(pid, SIGKILL);
        waitpid(pid, &status, 0);
    } else {
        ssize_t n = read(res_pipe[0], &got, sizeof(got));
        if (n == (ssize_t)sizeof(got)) *out = got;
        else ok = 0;
    }
    close(master);
    close(res_pipe[0]);
    if (out_log) out_log[log_used] = 0;
    return ok;
}

static long burn_stack_recursive(int depth, unsigned long *check)
{
    volatile char frame[32768];
    size_t i;
    long sum = 0;
    for (i = 0; i < sizeof(frame); i++) frame[i] = (char)(((unsigned long)i + (unsigned long)depth) & 0x7fUL);
    if (depth > 0) sum = burn_stack_recursive(depth - 1, check);
    *check += (unsigned long)frame[(depth * 997) % (int)sizeof(frame)];
    return sum + (depth * 3);
}

static void *stack_probe_worker(void *arg)
{
    unsigned long *sum = (unsigned long *)arg;
    unsigned long acc = 0;
    /* ~2 MiB of live stack frames: overflows a 512 KiB default pthread stack. */
    burn_stack_recursive(64, &acc);
    *sum = acc;
    return NULL;
}

static int failures = 0, checks = 0;
static void expect_ret(const char *name, int got, int want)
{
    checks++;
    if (got != want) { printf("FAIL %s: got ret=%d want=%d\n", name, got, want); failures++; }
    else printf("ok   %s\n", name);
}

int main(void)
{
    ChooseResult r;
    char logbuf[65536];
    static const char *const three[] = {"Alpha", "Beta", "Gamma"};
    (void)three;

    /* Window 24 rows. tui_choose count=3: menu_rows=5, top_r=17, items rows 18,19,20. */
    memset(&r, 0, sizeof(r));
    if (run_pty_case(0, -1, 3, "\033[<0;5;20M", &r, logbuf, sizeof(logbuf))) {
        expect_ret("choose: click option 3 row", r.ret, 2);
        checks++; if (strcmp(r.answer, "Gamma") != 0) { printf("FAIL answer '%s'\n", r.answer); failures++; }
        expect_ret("choose: auto mode disables mouse after menu", r.mouse_active_after, 0);
    } else { printf("FAIL choose click timeout\n"); failures++; }

    if (run_pty_case(0, -1, 3, "\033[<0;3;18M", &r, NULL, 0) && (expect_ret("choose: click option 1 row", r.ret, 0), 1))
        expect_ret("choose: mouse disabled at idle in auto", r.mouse_active_after, 0);

    if (run_pty_case(0, -1, 3, "\033[<65;5;5M\r", &r, NULL, 0))
        expect_ret("choose: wheel down then Enter", r.ret, 1);

    if (run_pty_case(0, -1, 3, "\033[<64;5;5M\r", &r, NULL, 0))
        expect_ret("choose: wheel up clamps at 0", r.ret, 0);

    if (run_pty_case(0, -1, 3, "\033[B\033[B\033[A\r", &r, NULL, 0))
        expect_ret("choose: arrow keys still work", r.ret, 1);

    if (run_pty_case(0, -1, 3, "\033[<0;5;5M", &r, NULL, 0))
        expect_ret("choose: click outside cancels (-1)", r.ret, -1);

    if (run_pty_case(0, -1, 3, "y", &r, NULL, 0))
        expect_ret("choose: y shortcut picks option 1", r.ret, 0);

    if (run_pty_case(0, -1, 3, "n", &r, NULL, 0))
        expect_ret("choose: n shortcut picks option 2", r.ret, 1);

    /* Mouse off: click is ignored, keyboard works, ?1000h never emitted. */
    memset(logbuf, 0, sizeof(logbuf));
    if (run_pty_case(0, 0, 3, "\033[<0;5;20M\033[B\r", &r, logbuf, sizeof(logbuf))) {
        expect_ret("choose: /mouse off ignores click, arrows still select", r.ret, 1);
        checks++;
        if (strstr(logbuf, "\033[?1000h")) { printf("FAIL /mouse off emitted mouse enable\n"); failures++; }
        else printf("ok   choose: /mouse off emitted no mouse-enable sequence\n");
    }

    /* /mouse on keeps mouse enabled after choosing. */
    if (run_pty_case(0, 1, 3, "\033[<0;5;19M", &r, NULL, 0)) {
        expect_ret("choose: /mouse on click option 2", r.ret, 1);
        expect_ret("choose: /mouse on keeps mouse active", r.mouse_active_after, 1);
    }

    /* 12 options: show=8, menu_rows=10, top_r=12, item rows 13..20. */
    if (run_pty_case(0, -1, 12, "\033[<65;5;5M\033[<65;5;5M\033[<65;5;5M\033[<65;5;5M\033[<65;5;5M\033[<65;5;5M\033[<65;5;5M\033[<65;5;5M\033[<65;5;5M\033[<65;5;5M\033[<0;5;20M", &r, NULL, 0)) {
        /* after 10 wheel-downs selected=10, off=3, row 20 is index off+7 = 10 ("Opt 11") */
        expect_ret("choose: wheel scroll window + click scrolled row", r.ret, 10);
        checks++; if (strcmp(r.answer, "Opt 11") != 0) { printf("FAIL scrolled answer '%s'\n", r.answer); failures++; }
    }

    /* tui_choose_plan: menu_rows=3, top_r=19, buttons row 20. */
    if (run_pty_case(1, -1, 0, "\033[<0;5;20M", &r, NULL, 0))
        expect_ret("plan: click [ Accept ]", r.ret, 0);
    if (run_pty_case(1, -1, 0, "\033[<0;18;20M", &r, NULL, 0))
        expect_ret("plan: click [ Reject ]", r.ret, 1);
    if (run_pty_case(1, -1, 0, "\033[<0;30;20M", &r, NULL, 0))
        expect_ret("plan: click [ Defer ]", r.ret, -1);
    if (run_pty_case(1, -1, 0, "\033[<0;5;5M", &r, NULL, 0))
        expect_ret("plan: click outside defers", r.ret, -1);
    if (run_pty_case(1, -1, 0, "y\r", &r, NULL, 0))
        expect_ret("plan: typed y still accepts", r.ret, 0);
    if (run_pty_case(1, -1, 0, "ok\r", &r, NULL, 0))
        expect_ret("plan: typed ok consent still accepts", r.ret, 0);
    if (run_pty_case(1, -1, 0, "n\r", &r, NULL, 0))
        expect_ret("plan: typed n still rejects", r.ret, 1);
    if (run_pty_case(1, -1, 0, "\r", &r, NULL, 0))
        expect_ret("plan: bare Enter still defers", r.ret, -1);
    if (run_pty_case(1, -1, 0, "\033[<0;18;20m\033[<0;5;20M", &r, NULL, 0))
        expect_ret("plan: mouse release ('m') does not click, press does", r.ret, 0);

    /* Spinner + steering-line redraw must not march down the screen on ticks. */
    {
        int pfd[2], saved_fd, i;
        char buf[16384]; ssize_t got, total = 0;
        int nl = 0, up = 0, k;
        if (pipe(pfd) == 0) {
            fflush(stdout);
            saved_fd = dup(STDOUT_FILENO);
            dup2(pfd[1], STDOUT_FILENO);
            close(pfd[1]);
            spin_enabled = 1; spin_running = 1; spin_streaming = 0;
            mid_input_active = 1; spin_drawn = 0; mid_line_drawn = 0;
            spin_started = time(NULL); spin_frame = 0;
            vs_tui_midline_reset(&mid_line);
            (void)vs_tui_midline_byte(&mid_line, 'x');
            for (i = 0; i < 5; i++) spin_draw_locked(); /* 5 consecutive timer ticks */
            spin_running = 0; mid_input_active = 0;
            fflush(stdout);
            dup2(saved_fd, STDOUT_FILENO);
            close(saved_fd);
            while ((got = read(pfd[0], buf + total, sizeof(buf) - 1 - total)) > 0 && total < (ssize_t)sizeof(buf) - 1) total += got;
            close(pfd[0]);
            buf[total] = 0;
            for (k = 0; k < total; k++) {
                if (buf[k] == '\n') nl++;
                if (k + 3 < total && buf[k] == '\033' && buf[k+1] == '[' && buf[k+2] == '1' && buf[k+3] == 'A') up++;
            }
            checks++;
            if (nl - up != 1) { printf("FAIL spinner 5 ticks drifted cursor by %d lines (nl=%d up=%d)\n", nl - up, nl, up); failures++; }
            else printf("ok   spinner 5 ticks with steering line stay on same screen rows\n");
        }
    }

    {
        pthread_t pt;
        unsigned long sum = 0;
        int rc = vs_thread_create_large_stack(&pt, stack_probe_worker, &sum);
        checks++;
        if (rc != 0) { printf("FAIL large-stack worker spawn rc=%d\n", rc); failures++; }
        else {
            pthread_join(pt, NULL);
            checks++;
            if (sum == 0) { printf("FAIL large-stack worker stack burn returned 0\n"); failures++; }
            else printf("ok   large-stack worker survives 2 MiB stack recursion (got sum=%lu)\n", sum);
        }
#if defined(__APPLE__) || defined(__linux__)
        {
            pthread_attr_t a;
            size_t ssz = 0;
            pthread_attr_init(&a);
            if (pthread_attr_setstacksize(&a, VS_THREAD_LARGE_STACK_SIZE) == 0 &&
                pthread_attr_getstacksize(&a, &ssz) == 0) {
                checks++;
                if (ssz < 8UL * 1024UL * 1024UL) { printf("FAIL stack attr size %zu < 8 MiB\n", ssz); failures++; }
                else printf("ok   large-stack attr is at least 8 MiB (%zu bytes)\n", ssz);
            }
            pthread_attr_destroy(&a);
        }
#endif
    }

    printf("tui_choose_mouse_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
