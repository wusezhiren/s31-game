#include <assert.h>
#include <stddef.h>
#include <stdint.h>

void *__real_malloc(size_t size);
void *__real_calloc(size_t count, size_t size);
void *__real_realloc(void *pointer, size_t size);
void __real_free(void *pointer);

static void *live_pointers[4096];
static size_t outstanding;
static int fail_after = -1;

static int allocation_should_fail(void)
{
    if (fail_after < 0) return 0;
    if (!fail_after) return 1;
    --fail_after;
    return 0;
}

void s31_test_allocations_fail_after(int count)
{
    fail_after = count;
}

static void track(void *pointer)
{
    if (!pointer) return;
    for (size_t index = 0; index < 4096; ++index) {
        if (!live_pointers[index]) {
            live_pointers[index] = pointer;
            ++outstanding;
            return;
        }
    }
    assert(0 && "Allocation tracker capacity exceeded");
}

static void untrack(uintptr_t address)
{
    if (!address) return;
    for (size_t index = 0; index < 4096; ++index) {
        if ((uintptr_t)live_pointers[index] == address) {
            live_pointers[index] = NULL;
            --outstanding;
            return;
        }
    }
}

void *__wrap_malloc(size_t size)
{
    if (allocation_should_fail()) return NULL;
    void *pointer = __real_malloc(size);
    track(pointer);
    return pointer;
}

void *__wrap_calloc(size_t count, size_t size)
{
    if (allocation_should_fail()) return NULL;
    void *pointer = __real_calloc(count, size);
    track(pointer);
    return pointer;
}

void *__wrap_realloc(void *pointer, size_t size)
{
    if (size && allocation_should_fail()) return NULL;
    uintptr_t address = (uintptr_t)pointer;
    void *replacement = __real_realloc(pointer, size);
    if (replacement || !size) untrack(address);
    if (replacement) track(replacement);
    return replacement;
}

void __wrap_free(void *pointer)
{
    untrack((uintptr_t)pointer);
    __real_free(pointer);
}

size_t s31_test_allocations_outstanding(void)
{
    return outstanding;
}
