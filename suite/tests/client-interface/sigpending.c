/* **********************************************************
 * Copyright (c) 2026 Seohyun Lee  All rights reserved.
 * **********************************************************/

/*
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
 * * Redistributions of source code must retain the above copyright notice,
 *   this list of conditions and the following disclaimer.
 *
 * * Redistributions in binary form must reproduce the above copyright notice,
 *   this list of conditions and the following disclaimer in the documentation
 *   and/or other materials provided with the distribution.
 *
 * * Neither the name of the copyright holder nor the names of its contributors may be
 *   used to endorse or promote products derived from this software without
 *   specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
 * SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
 * CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH
 * DAMAGE.
 */

/* Check the application-visible pending signal set before and after synchronous
 * delivery. Run both on its own and with a signal observer intercepting read.
 */
#include "tools.h"
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            print("Failed at %d: %s, errno %d\n", __LINE__, #cond, errno); \
            exit(1);                                                       \
        }                                                                  \
    } while (0)

static volatile sig_atomic_t handled;
static pthread_t reader;

static void
handler(int sig)
{
    ++handled;
}

static void
test_pending(void)
{
    sigset_t set, old, pending;
    const struct timespec poll = { 0, 0 };
    const struct timespec invalid = { 0, 1000000000 };
    siginfo_t info;
    struct sigaction act = { 0 };
    act.sa_handler = handler;
    CHECK(sigaction(SIGUSR1, &act, NULL) == 0);
    sigemptyset(&set);
    sigaddset(&set, SIGUSR1);
    CHECK(sigprocmask(SIG_BLOCK, &set, &old) == 0);
    CHECK(sigpending(&pending) == 0 && !sigismember(&pending, SIGUSR1));
    CHECK(kill(getpid(), SIGUSR1) == 0);
    CHECK(sigpending(&pending) == 0 && sigismember(&pending, SIGUSR1));
    unsigned char prefix[4] = { 0, 0, 0xab, 0xcd };
    CHECK(syscall(SYS_rt_sigpending, prefix, 2) == 0);
    CHECK(memcmp(prefix, &pending, 2) == 0 && prefix[2] == 0xab && prefix[3] == 0xcd);
    CHECK(syscall(SYS_rt_sigpending, &pending, 16) == -1 && errno == EINVAL);
    CHECK(syscall(SYS_rt_sigpending, NULL, 8) == -1 && errno == EFAULT);
    CHECK(sigtimedwait(&set, &info, &invalid) == -1 && errno == EINVAL);
    CHECK(sigtimedwait(&set, &info, &poll) == SIGUSR1);
    CHECK(info.si_signo == SIGUSR1 && info.si_code == SI_USER && info.si_pid == getpid());
    CHECK(sigpending(&pending) == 0 && !sigismember(&pending, SIGUSR1));
    CHECK(sigtimedwait(&set, NULL, &poll) == -1 && errno == EAGAIN);
    CHECK(sigprocmask(SIG_SETMASK, &old, NULL) == 0);
    CHECK(handled == 0);
    CHECK(raise(SIGUSR1) == 0 && handled == 1);

    /* A blocked signal remains waitable even with an ignored disposition. */
    act.sa_handler = SIG_IGN;
    CHECK(sigaction(SIGUSR1, &act, NULL) == 0);
    CHECK(sigprocmask(SIG_BLOCK, &set, &old) == 0);
    CHECK(kill(getpid(), SIGUSR1) == 0);
    CHECK(sigpending(&pending) == 0 && sigismember(&pending, SIGUSR1));
    CHECK(sigtimedwait(&set, NULL, &poll) == SIGUSR1);
    CHECK(sigprocmask(SIG_SETMASK, &old, NULL) == 0);

    /* Realtime signals retain their payloads in FIFO order. */
    sigemptyset(&set);
    sigaddset(&set, SIGRTMIN);
    CHECK(sigprocmask(SIG_BLOCK, &set, &old) == 0);
    for (int i = 1; i <= 2; ++i) {
        union sigval value = { .sival_int = i };
        CHECK(sigqueue(getpid(), SIGRTMIN, value) == 0);
    }
    for (int i = 1; i <= 2; ++i) {
        CHECK(sigtimedwait(&set, &info, &poll) == SIGRTMIN);
        CHECK(info.si_code == SI_QUEUE && info.si_value.sival_int == i);
    }
    CHECK(sigprocmask(SIG_SETMASK, &old, NULL) == 0);
}

static void *
send_signal(void *arg)
{
    int fd = *(int *)arg;
    /* As in linux.eintr, allow the reader to enter read before sending. */
    usleep(100000);
    CHECK(pthread_kill(reader, SIGUSR2) == 0);
    usleep(100000);
    CHECK(write(fd, "x", 1) == 1);
    return NULL;
}

int
main(void)
{
    test_pending();

    /* With a client, DR queues the ignored signal for observation. No application
     * handler runs, so the intercepted read must still complete normally.
     */
    struct sigaction act = { 0 };
    act.sa_handler = SIG_IGN;
    CHECK(sigaction(SIGUSR2, &act, NULL) == 0);
    int fds[2];
    CHECK(pipe(fds) == 0);
    reader = pthread_self();
    pthread_t sender;
    CHECK(pthread_create(&sender, NULL, send_signal, &fds[1]) == 0);
    char byte;
    CHECK(read(fds[0], &byte, 1) == 1 && byte == 'x');
    CHECK(pthread_join(sender, NULL) == 0);
    close(fds[0]);
    close(fds[1]);
    print("All done\n");
    return 0;
}
