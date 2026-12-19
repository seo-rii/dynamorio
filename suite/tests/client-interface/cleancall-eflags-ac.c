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

/* The application enables alignment checking (EFLAGS.AC) for a short window,
 * as HotSpot does while detecting CPU features.  The client's clean-call callee
 * performs an unaligned access, which must not fault when the runtime is asked
 * to clear eflags around clean calls (-no_cleancall_ignore_eflags).
 */

#include "tools.h"

#define EFLAGS_AC 0x40000

int
main(void)
{
    int sum;
    /* Keep a real loop with block entries under AC even in optimized builds.
     * Save and restore the original flags around the entire window.
     */
    __asm__ __volatile__("pushfq\n\t"
                         "pushfq\n\t"
                         "orq %1, (%%rsp)\n\t"
                         "popfq\n\t"
                         "xorl %0, %0\n\t"
                         "movl $100, %%ecx\n\t"
                         "1: decl %%ecx\n\t"
                         "addl %%ecx, %0\n\t"
                         "testl %%ecx, %%ecx\n\t"
                         "jnz 1b\n\t"
                         "popfq"
                         : "=r"(sum)
                         : "i"(EFLAGS_AC)
                         : "rcx", "memory", "cc");
    print("alignment-checked work: %d\n", sum);
    return 0;
}
