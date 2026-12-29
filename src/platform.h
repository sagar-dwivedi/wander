#ifndef PLATFORM_H
#define PLATFORM_H

#include <stddef.h>

// Does work(NULL, 0) to work(NULL, count - 1) on several cores, and waits for them all
#ifdef __APPLE__
#include <dispatch/dispatch.h>
static inline void DoTogether(size_t count, void (*work)(void *unused, size_t i)) {
    dispatch_apply_f(count, DISPATCH_APPLY_AUTO, NULL, work);
}
#else
static inline void DoTogether(size_t count, void (*work)(void *unused, size_t i)) {
    #pragma omp parallel for schedule(dynamic)
    for (long long i = 0; i < (long long)count; i++) work(NULL, (size_t)i);
}
#endif

#endif
