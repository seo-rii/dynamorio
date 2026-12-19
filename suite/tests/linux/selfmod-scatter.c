/* **********************************************************
 * Copyright (c) 2026 The DynamoRIO contributors.  All rights reserved.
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
 * ARE DISCLAIMED. IN NO EVENT SHALL GOOGLE, INC. OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
 * SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
 * CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH
 * DAMAGE.
 */

/* Even without AVX-512, DR must translate this block before the CPU can
 * deliver SIGILL. On capable hosts also check all sixteen scattered stores.
 */
#include "tools.h"
#include <setjmp.h>
#include <signal.h>
#include <string.h>
#include <sys/mman.h>

static sigjmp_buf unsupported;

static void
handle_ill(int sig)
{
    siglongjmp(unsupported, 1);
}

static const unsigned char scatter[] = {
    0xb8, 0xff, 0xff, 0x00, 0x00,             /* mov eax, 0xffff */
    0xc5, 0xf8, 0x92, 0xc8,                   /* kmovw k1, eax */
    0x62, 0xf1, 0x7e, 0x48, 0x6f, 0x06,       /* vmovdqu32 zmm0, [rsi] */
    0x62, 0xf1, 0x7e, 0x48, 0x6f, 0x0a,       /* vmovdqu32 zmm1, [rdx] */
    0x62, 0xf2, 0x7d, 0x49, 0xa0, 0x04, 0x8f, /* vpscatterdd [rdi+zmm1*4]{k1}, zmm0 */
    0xc5, 0xf8, 0x77,                         /* vzeroupper */
    0xc3,                                     /* ret */
};

int
main(void)
{
    typedef void (*scatter_func_t)(int *, int *, int *);
    int data[16], indices[16], output[16] = { 0 };
    for (int i = 0; i < 16; ++i) {
        data[i] = i + 1;
        indices[i] = 15 - i;
    }
    void *code = mmap(NULL, PAGE_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC,
                      MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (code == MAP_FAILED)
        return 1;
    memcpy(code, scatter, sizeof(scatter));
    if (!__builtin_cpu_supports("avx512f"))
        signal(SIGILL, handle_ill);
    if (sigsetjmp(unsupported, 1) == 0) {
        ((scatter_func_t)code)(output, data, indices);
        for (int i = 0; i < 16; ++i) {
            if (output[indices[i]] != data[i])
                return 1;
        }
    }
    munmap(code, PAGE_SIZE);
    print("scatter translation complete\n");
    return 0;
}
