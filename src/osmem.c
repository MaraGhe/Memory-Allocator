// SPDX-License-Identifier: BSD-3-Clause

#include <unistd.h>
#include <string.h>
#include <sys/mman.h>
#include "osmem.h"
#include "../utils/block_meta.h"

#define MMAP_THRESHOLD	(128 * 1024)
#define TSIZE	sizeof(size_t)
#define BLOCK_META_SIZE	sizeof(struct block_meta)
#define ALIGNED_BMETA_SIZE	align(BLOCK_META_SIZE)
#define MIN_SIZE (ALIGNED_BMETA_SIZE + align(1))

size_t align(long size)
{
	return (size + (8 - 1)) & -8;
}

struct block_meta *heap_start;

// for heap preallocation
void preallocate(void)
{
	void *new_mem = sbrk(align(MMAP_THRESHOLD));

	if (new_mem == (void *) -1)	// sbrk() error
		return;
	heap_start = (struct block_meta *)new_mem;
	heap_start->next = NULL;
	heap_start->prev = NULL;
	heap_start->size = align(MMAP_THRESHOLD) - ALIGNED_BMETA_SIZE;
	heap_start->status = STATUS_FREE;
}

// adds a block to the end of the list
void add_block(struct block_meta *block)
{
	if (!block)
		return;

	if (!heap_start) {
		heap_start = block;
		return;
	}
	struct block_meta *heap = heap_start;

	while (heap->next)
		heap = heap->next;
	heap->next = block;
	block->prev = heap;
	block->next = NULL;
}

void remove_block(struct block_meta *block)
{
	if (!block)
		return;

	if (block->next)
		block->next->prev = block->prev;

	if (block->prev)
		block->prev->next = block->next;
}

struct block_meta *last_block(void)
{
	if (!heap_start) {
		//preallocate();
		return heap_start;
	}
	struct block_meta *block = heap_start;

	while (block->next)
		block = block->next;
	return block;
}

void split(struct block_meta *block, size_t size)
{
	if (!block)
		return;

	if (block->size >= align(size) + MIN_SIZE) {
		struct block_meta *new_block = (struct block_meta *)((char *)block + ALIGNED_BMETA_SIZE + align(size));

		new_block->size = block->size - ALIGNED_BMETA_SIZE - align(size);
		new_block->status = STATUS_FREE;
		block->size = align(size);

		// add the new block aright fter the old one
		new_block->next = block->next;
		if (block->next)
			block->next->prev = new_block;
		block->next = new_block;
		new_block->prev = block;
	}
}

struct block_meta *find_best_space(struct block_meta *start, size_t size)
{
	struct block_meta *block = start;
	struct block_meta *best_fit = NULL;
	size_t diff = -1;

	while (block) {
		if (block->status == STATUS_FREE && block->size >= align(size))
			if (block->size - align(size) < diff || diff == (size_t)-1) {
				diff = block->size - align(size) < diff;
				best_fit = block;
			}
		block = block->next;
	}

	if (best_fit)
		return best_fit;

	// expand if possible
	struct block_meta *last = last_block();

	if (last && last->status == STATUS_FREE) {
		size_t diff = align(size) - last->size;
		void *new_mem = sbrk(diff);

		if (new_mem == (void *) -1)	// sbrk() error
			return NULL;
		last->size += diff;
		return last;
	}
	return NULL;
}

void coalesce(void)
{
	struct block_meta *heap = heap_start;

	if (!heap)
		return;

	// at least 2 blocks
	while (heap->next) {
		while (heap->status == STATUS_FREE && heap->next->status == STATUS_FREE) {
			heap->size = align(align(heap->size) + ALIGNED_BMETA_SIZE + align(heap->next->size));
			heap->next = heap->next->next;
			if (heap->next)
				heap->next->prev = heap;

			// reached end of list
			if (!heap->next)
				return;
		}
		heap = heap->next;
	}
}

// returns header and payload
struct block_meta *sbrk_new_space(size_t size)
{
	void *new_mem = sbrk(align(size) + ALIGNED_BMETA_SIZE);

	if (new_mem == (void *) -1)	// sbrk() error
		return NULL;

	struct block_meta *block = (struct block_meta *)new_mem;

	block->size = align(size);
	block->next = NULL;
	block->prev = NULL;
	block->status = STATUS_ALLOC;
	return block;
}

// returns header and payload
struct block_meta *mmap_new_space(size_t size)
{
	size_t *new_mem = mmap(NULL, align(size) + ALIGNED_BMETA_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);

	if (new_mem == MAP_FAILED)
		return NULL;

	struct block_meta *block = (struct block_meta *)new_mem;

	block->size = align(size);
	block->next = NULL;
	block->status = STATUS_MAPPED;
	return block;
}

struct block_meta *get_block(void *data)
{
	return (struct block_meta *)((char *)data - ALIGNED_BMETA_SIZE);
}

// returns payload only
void *os_malloc(size_t size)
{
	if (size == 0)
		return NULL;

	struct block_meta *block = NULL;

	if (size >= MMAP_THRESHOLD) {
		block = mmap_new_space(size);
	} else {
		// look for free space
		coalesce();
		block = find_best_space(heap_start, size);
		if (block) {
			split(block, size);
			block->status = (size < MMAP_THRESHOLD) ? STATUS_ALLOC : STATUS_MAPPED;
		} else {
			// preallocate to reduce number of sbrk calls
			if (!heap_start) {
				preallocate();
				block = find_best_space(heap_start, size);
				split(block, size);
				block->status = (size < MMAP_THRESHOLD) ? STATUS_ALLOC : STATUS_MAPPED;
			} else {
				block = sbrk_new_space(size);
				add_block(block);
			}
		}
	}

	return (block + 1);
}

void os_free(void *ptr)
{
	if (!ptr)
		return;

	// the header of the space to free
	struct block_meta *block = get_block(ptr);

	if (block->status == STATUS_MAPPED) {
		int out = munmap(block, block->size + ALIGNED_BMETA_SIZE);

		if (out == -1)	// munmap error
			return;
	} else {
		block->status = STATUS_FREE;
	}
}

void *os_calloc(size_t nmemb, size_t size)
{
	if (!nmemb || !size)
		return NULL;

	size = size * nmemb;
	void *mem;

	// some space on the page will be occupied by the meta_block
	if (ALIGNED_BMETA_SIZE + size < (size_t)getpagesize()) {
		mem = os_malloc(size);
	} else {
		struct block_meta *block = mmap_new_space(size);

		mem = (void *)(block + 1);
	}
	memset(mem, 0, size);
	return mem;
}

int is_on_heap(struct block_meta *block)
{
	if (!block)
		return 0;
	struct block_meta *list = heap_start;

	while (list) {
		if (list == block)
			return 1;
		list = list->next;
	}
	return 0;
}

void *os_realloc(void *ptr, size_t size)
{
	if (!ptr)
		return os_malloc(size);

	if (!size) {
		os_free(ptr);
		return NULL;
	}

	struct block_meta *block = get_block(ptr);

	if (!block)
		return NULL;
	if (block->status == STATUS_FREE)
		return NULL;

	// check if the block can be truncated
	if (block->size > align(size)) {
		if (is_on_heap(block)) {
			split(block, align(size));
			return ptr;
		}
		void *new_mem = os_malloc(size);

		memmove(new_mem, ptr, align(size));
		os_free(ptr);
		return new_mem;
	}

	// perfect fit; no need to do anything
	if (block->size == align(size))
		return ptr;

	// check if the block can be simply expanded
	if (block == last_block()) {
		void *new_mem = sbrk(align(size) - block->size);

		if (new_mem == (void *) -1)	// sbrk() error
			return ptr;
		block->size = align(size);
		return ptr;
	}

	// check if the block is followed by a free block
	if (is_on_heap(block)) {
		while (block->next && block->next->status == STATUS_FREE) {
			block->size = align(align(block->size) + ALIGNED_BMETA_SIZE + align(block->next->size));
			block->next = block->next->next;
			if (block->next)
				block->next->prev = block;

			if (block->size >= align(size)) {
				split(block, align(size));
				return ptr;
			}
			if (block->next)
				block = block->next;
		}

		// no suitable block has been found after coalescing
		block->status = STATUS_FREE;
		split(block, align(size));
		void *new_mem = os_malloc(align(size));

		memmove(new_mem, ptr, block->size);
		os_free(ptr);
		return new_mem;
	} else {
		return realloc(NULL, size);
	}
}
