#ifndef S31_TEST_CORE_ALLOC_TRACKER_H
#define S31_TEST_CORE_ALLOC_TRACKER_H
#include <stddef.h>
#ifdef S31_TRACK_ALLOCATIONS
size_t s31_test_allocations_outstanding(void);
void s31_test_allocations_fail_after(int count);
#else
static inline size_t s31_test_allocations_outstanding(void) { return 0; }
static inline void s31_test_allocations_fail_after(int count) { (void)count; }
#endif
#endif
