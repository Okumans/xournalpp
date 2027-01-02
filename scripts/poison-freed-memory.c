/*
 * A library which fills memory with 0xA5 when it is freed.
 *
 * A program which reads memory after freeing it mostly finds the old content there, so that the mistake shows only now
 * and then. With this library it finds rubbish, each time: a pointer of 0xA5A5A5A5A5A5A5A5 ends the program at once.
 * It costs far less time than AddressSanitizer, which also finds more: here a read counts only if its result does harm,
 * and memory which has been given out again in between has new content.
 *
 *   cc -shared -fPIC -O2 -o poison.so scripts/poison-freed-memory.c
 *   LD_PRELOAD=$PWD/poison.so <program>
 *
 * The same file is a program which tells (exit status 0) whether the library works, as the loader of glibc only prints
 * a warning if it cannot load it:
 *
 *   cc -O0 -DPOISON_CHECK -o poison-check scripts/poison-freed-memory.c && LD_PRELOAD=$PWD/poison.so ./poison-check
 *
 * Needs glibc: it goes on to its __libc_free. Memory which realloc moves is not filled.
 */
#include <stddef.h>

#ifndef POISON_CHECK

#include <malloc.h>
#include <string.h>

extern void __libc_free(void*);

static void poison(void* p) {
    if (!p) {
        return;
    }
    memset(p, 0xA5, malloc_usable_size(p));
    __libc_free(p);
}

void free(void* p) { poison(p); }

/* The two others of C23, which newer libraries call */
void free_sized(void* p, size_t size) {
    (void)size;
    poison(p);
}
void free_aligned_sized(void* p, size_t alignment, size_t size) {
    (void)alignment;
    (void)size;
    poison(p);
}

#else

#include <stdio.h>
#include <stdlib.h>

int main(void) {
    unsigned char* volatile p = malloc(100);
    unsigned char* volatile freed = p;
    p[50] = 1;
    free(p);
    /* Reading it is what this is about. The allocator itself writes only to the first 16 bytes */
    if (freed[50] != 0xA5) {
        fputs("Freed memory is NOT filled: the library is not loaded\n", stderr);
        return 1;
    }
    puts("Freed memory is filled");
    return 0;
}

#endif
