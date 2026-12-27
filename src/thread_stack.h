/* SPDX-License-Identifier: Unlicense */
/* Shared large-stack pthread creation for agent and tool worker threads. */
#ifndef VS_THREAD_STACK_H
#define VS_THREAD_STACK_H

#include <pthread.h>
#include <stddef.h>

/* Platform default secondary-thread stacks are tiny (512 KiB on macOS, often
 * 512 KiB-1 MiB elsewhere).  Agent turns and tool dispatch reserve multi-
 * hundred-KiB frames (plan/task arrays, glob/graph structs) and recurse during
 * directory walks.  Running them on default stacks overflows the guard page
 * and dies with SIGBUS ("zsh: bus error") or SIGSEGV.  Use an 8 MiB stack like
 * the main thread on macOS/Linux; fall back to defaults if unavailable. */
#define VS_THREAD_LARGE_STACK_SIZE (8UL * 1024UL * 1024UL)

static inline int vs_thread_create_large_stack(pthread_t *thread,
                                               void *(*fn)(void *),
                                               void *arg)
{
    pthread_attr_t attr;
    int rc;
    if (!thread || !fn) return -1;
    if (pthread_attr_init(&attr) != 0)
        return pthread_create(thread, NULL, fn, arg);
    if (pthread_attr_setstacksize(&attr, (size_t)VS_THREAD_LARGE_STACK_SIZE) != 0) {
        pthread_attr_destroy(&attr);
        return pthread_create(thread, NULL, fn, arg);
    }
    rc = pthread_create(thread, &attr, fn, arg);
    pthread_attr_destroy(&attr);
    return rc;
}

#endif /* VS_THREAD_STACK_H */
