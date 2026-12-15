/*
 * atomics.h - acquire loads and release stores on 32/64-bit values that live
 * in shared memory between two processes, for C and C++, on GCC, Clang and
 * MSVC. (MSVC's C11 <stdatomic.h> is still experimental.)
 */
#ifndef SVB_ATOMICS_H
#define SVB_ATOMICS_H

#include <stdint.h>

#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>

static inline uint32_t svb_load_acquire_u32(const volatile uint32_t *p)
{
    const uint32_t v = *p; /* volatile reads have acquire semantics on MSVC x86/x64 */
    _ReadWriteBarrier();
    return v;
}
static inline void svb_store_release_u32(volatile uint32_t *p, uint32_t v)
{
    _InterlockedExchange((volatile long *)p, (long)v);
}
static inline uint64_t svb_load_acquire_u64(const volatile uint64_t *p)
{
    const uint64_t v = *p;
    _ReadWriteBarrier();
    return v;
}
static inline void svb_store_release_u64(volatile uint64_t *p, uint64_t v)
{
    _InterlockedExchange64((volatile __int64 *)p, (__int64)v);
}
static inline void svb_fence_acquire(void)
{
    _ReadWriteBarrier();
}
static inline void svb_fence_release(void)
{
    _ReadWriteBarrier();
}
#else
static inline uint32_t svb_load_acquire_u32(const volatile uint32_t *p)
{
    return __atomic_load_n(p, __ATOMIC_ACQUIRE);
}
// NOLINTNEXTLINE(readability-non-const-parameter): written by the builtin
static inline void svb_store_release_u32(volatile uint32_t *p, uint32_t v)
{
    __atomic_store_n(p, v, __ATOMIC_RELEASE);
}
static inline uint64_t svb_load_acquire_u64(const volatile uint64_t *p)
{
    return __atomic_load_n(p, __ATOMIC_ACQUIRE);
}
// NOLINTNEXTLINE(readability-non-const-parameter): written by the builtin
static inline void svb_store_release_u64(volatile uint64_t *p, uint64_t v)
{
    __atomic_store_n(p, v, __ATOMIC_RELEASE);
}
static inline void svb_fence_acquire(void)
{
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
}
static inline void svb_fence_release(void)
{
    __atomic_thread_fence(__ATOMIC_RELEASE);
}
#endif

#endif /* SVB_ATOMICS_H */
