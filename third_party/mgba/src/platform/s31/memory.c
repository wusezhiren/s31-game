/* 基于标准堆分配的 S31 匿名内存映射实现，替代 POSIX mmap */
#include <mgba-util/memory.h>
#include <stdlib.h>

void* anonymousMemoryMap(size_t size) {
	if (size == 0) {
		return NULL;
	}
	return calloc(1, size);
}

void mappedMemoryFree(void* memory, size_t size) {
	(void) size;
	free(memory);
}
