/*
 * jit_ios3.c -- translation cache allocation for gpSP's ARM dynarec on
 * iPhone OS 3. Replaces gpSP's memmap.c, whose Apple path asks for MAP_JIT
 * (a macOS 10.14 / iOS 12 flag the iPhone OS 3 kernel does not know).
 *
 * The cache must be readable, writable and executable at the same time. If
 * the kernel refuses, gpSP falls back to its interpreter (libretro.c checks
 * for a NULL cache).
 *
 * GPL-2.0, like gpSP.
 */
#include <libkern/OSCacheControl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/mman.h>

/*
 * gpSP calls __clear_cache() after writing new code. On iPhone OS 3.1.3 the
 * system's ___clear_cache (libgcc_s and libSystem) is a bare "bx lr", so the
 * CPU would run stale cache contents: it crashes on hardware but not in
 * NanoEmu, which has no caches. Defining the symbol here makes the static
 * link use this version. sys_icache_invalidate is Apple's call for "prepare
 * memory for execution"; the n31 kernel implements it as a write-back and
 * invalidate of the whole data and instruction caches.
 */
unsigned nanoboy_cache_syncs; /* shown in the stats line */

void nanoboy_clear_cache(char *start, char *end) __asm__("___clear_cache");
void nanoboy_clear_cache(char *start, char *end)
{
    nanoboy_cache_syncs++;
    if (end > start)
        sys_icache_invalidate(start, (size_t)(end - start));
}

void *map_jit_block(unsigned size)
{
    void *p = mmap(NULL, size, PROT_READ | PROT_WRITE | PROT_EXEC,
                   MAP_ANON | MAP_PRIVATE, -1, 0);
    if (p == MAP_FAILED) {
        perror("gba: mmap RWX translation cache");
        return NULL;
    }
    fprintf(stderr, "gba: %u byte translation cache at %p\n", size, p);
    return p;
}

void unmap_jit_block(void *bufptr, unsigned size)
{
    munmap(bufptr, size);
}
