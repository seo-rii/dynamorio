/* **********************************************************
 * Copyright (c) 2026 Google, Inc.  All rights reserved.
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
 * * Neither the name of Google, Inc. nor the names of its contributors may be
 *   used to endorse or promote products derived from this software without
 *   specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL VMWARE, INC. OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
 * SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
 * CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH
 * DAMAGE.
 */

/* Test close_range emulation: a range ending at UINT_MAX (as passed by glibc's
 * closefrom() and posix_spawn()) must finish promptly, application descriptors
 * in the range must be closed or marked close-on-exec, and failures must report
 * a positive errno through the usual -1 return.
 */

#include "tools.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <sys/signalfd.h>
#include <sys/syscall.h>
#include <unistd.h>

#ifndef SYS_close_range
#    define SYS_close_range 436
#endif
#ifndef CLOSE_RANGE_CLOEXEC
#    define CLOSE_RANGE_CLOEXEC (1U << 2)
#endif
#ifndef CLOSE_RANGE_UNSHARE
#    define CLOSE_RANGE_UNSHARE (1U << 1)
#endif

static long
do_close_range(unsigned int first, unsigned int last, unsigned int flags)
{
    return syscall(SYS_close_range, first, last, flags);
}

static bool
is_open(int fd)
{
    return fcntl(fd, F_GETFD) != -1;
}

static void *
close_private_copy(void *arg)
{
    int fd = *(int *)arg;
    if (do_close_range(fd, fd, CLOSE_RANGE_UNSHARE) != 0 || is_open(fd))
        print("ERROR: private descriptor did not close\n");
    return NULL;
}

static void *
close_shared_copy(void *arg)
{
    int fd = *(int *)arg;
    if (do_close_range(fd, fd, 0) != 0)
        print("ERROR: shared close_range failed\n");
    return NULL;
}

/* Either the new signalfd gets a different number, or the kernel has
 * already closed the old descriptor and it can reuse the same number.
 * In neither case may the worker erase the new signalfd registration.
 */
static void
test_signalfd_reuse(void)
{
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGUSR1);
    for (int i = 0; i < 16; ++i) {
        pthread_t worker;
        int old = open("/dev/null", O_RDONLY);
        if (old < 0 || pthread_create(&worker, NULL, close_shared_copy, &old) != 0)
            exit(1);
        int fd = signalfd(-1, &mask, SFD_NONBLOCK);
        if (pthread_join(worker, NULL) != 0 || fd < 0)
            exit(1);
        if (signalfd(fd, &mask, 0) != fd)
            print("ERROR: range cleanup removed a new signalfd\n");
        close(fd);
    }
}

static void
test_unshared_signalfd(void)
{
    sigset_t mask, saved;
    sigemptyset(&mask);
    sigaddset(&mask, SIGUSR1);
    sigprocmask(SIG_BLOCK, &mask, &saved);
    int fd = signalfd(-1, &mask, SFD_NONBLOCK);
    pthread_t worker;
    if (fd < 0 || pthread_create(&worker, NULL, close_private_copy, &fd) != 0 ||
        pthread_join(worker, NULL) != 0) {
        print("ERROR: failed to prepare private close\n");
        return;
    }
    struct signalfd_siginfo info;
    if (!is_open(fd) || raise(SIGUSR1) != 0 ||
        read(fd, &info, sizeof(info)) != sizeof(info) || info.ssi_signo != SIGUSR1)
        print("ERROR: private close affected the original signalfd\n");
    close(fd);
    sigprocmask(SIG_SETMASK, &saved, NULL);
}

int
main(void)
{
    int fds[4];
    for (int i = 0; i < 4; i++)
        fds[i] = open("/dev/null", O_RDONLY);
    if (do_close_range(fds[0], fds[0], 0) != 0 && errno == ENOSYS) {
        /* Kernels before 5.9: nothing to test. */
        print("close_range done\n");
        return 0;
    }
    if (is_open(fds[0]))
        print("ERROR: single descriptor still open\n");
    test_unshared_signalfd();
    test_signalfd_reuse();

    /* Invalid arguments must fail with a positive errno. */
    errno = 0;
    long res = do_close_range(fds[2], fds[1], 0);
    if (res != -1 || errno != EINVAL)
        print("ERROR: reversed range returned %ld errno %d\n", res, errno);
    errno = 0;
    res = do_close_range(fds[1], fds[3], 0x80000000U);
    if (res != -1 || errno != EINVAL)
        print("ERROR: invalid flags returned %ld errno %d\n", res, errno);
    if (!is_open(fds[1]) || !is_open(fds[3]))
        print("ERROR: a failed call closed descriptors\n");

    /* Marking a range close-on-exec keeps it open. */
    if (do_close_range(fds[1], UINT_MAX, CLOSE_RANGE_CLOEXEC) == 0) {
        for (int i = 1; i < 4; i++) {
            int flags = fcntl(fds[i], F_GETFD);
            if (flags == -1 || !(flags & FD_CLOEXEC))
                print("ERROR: descriptor %d not marked close-on-exec\n", i);
        }
    } else if (errno != EINVAL) {
        /* CLOSE_RANGE_CLOEXEC needs Linux 5.11. */
        print("ERROR: CLOSE_RANGE_CLOEXEC failed with errno %d\n", errno);
    }

    /* Exercise both the INT_MAX bound in i#8222 and the full UINT_MAX range
     * used by closefrom(3).  Reuse a number from the first closed range.
     */
    if (do_close_range(fds[3], INT_MAX, 0) != 0 || is_open(fds[3]))
        print("ERROR: close_range to INT_MAX failed\n");
    fds[3] = fcntl(fds[2], F_DUPFD, fds[3]);
    if (fds[3] < 0)
        return 1;
    if (do_close_range(fds[1], UINT_MAX, 0) != 0)
        print("ERROR: close_range to UINT_MAX failed with errno %d\n", errno);
    for (int i = 1; i < 4; i++) {
        if (is_open(fds[i]))
            print("ERROR: descriptor %d still open\n", i);
    }
    /* The runtime must still be able to write. */
    print("close_range done\n");
    return 0;
}
