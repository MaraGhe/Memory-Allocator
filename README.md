# Custom Memory Allocator

Author: Gheorghe Mara, Politehnica University of Bucharest

*The `utils` folder containing helper functions was provided by the Operating Systems team at the University*

### Overview

This project involves building a reliable, minimalistic memory allocator library. It provides manual management of virtual memory through explicit allocation, reallocation, and initialization of memory blocks, utilizing both the heap (via `brk()`) and mapped memory (via `mmap()`).

### Core Objectives
*   **Manual Memory Management**: Implement foundational memory operations (`malloc`, `calloc`, `realloc`, `free`).
*   **System Interaction**: Manage virtual memory using Linux system calls while checking for error codes.
*   **Efficiency**: Optimize performance through block reuse, alignment, and fragmentation reduction techniques.

---

## API Reference

The library provides the following core functions for memory management:

### 1. `void *os_malloc(size_t size)`
Allocates a block of `size` uninitialized bytes. Chunks smaller than `MMAP_THRESHOLD` are allocated on the heap using `brk()`, while larger chunks use `mmap()`. It returns `NULL` if `size` is `0`.

### 2. `void *os_calloc(size_t nmemb, size_t size)`
Allocates memory for an array of `nmemb` elements, each of `size` bytes, and initializes the memory to zero. Chunks smaller than one `page_size` are allocated with `brk()`, while larger chunks use `mmap()`. It returns `NULL` if `nmemb` or `size` is `0`.

### 3. `void *os_realloc(void *ptr, size_t size)`
Resizes the memory block pointed to by `ptr` to `size` bytes. For heap blocks, it attempts to expand the current block by coalescing adjacent free blocks before moving it. Coalesced blocks remain merged even if the resulting size is insufficient. It returns `NULL` if `ptr` is already marked as free.

### 4. `void os_free(void *ptr)`
Releases memory previously allocated by the library. Heap blocks are marked as free to be reused in future allocations rather than being returned to the OS via `brk()`. Mapped blocks are immediately released using `munmap()`.

---

## Implementation Details

### Memory Alignment and Metadata
To ensure atomicity and hardware efficiency, all allocations—including the metadata header and the payload—are aligned to **8 bytes**.

**The `block_meta` Structure:**
Each memory block is preceded by a metadata header to track its properties:
```C
struct block_meta {
   size_t size;
   int status;
   struct block_meta *prev;
   struct block_meta *next;
};
```


### Efficiency Strategies
To combat fragmentation and reduce system call overhead, the library employs the following techniques:

*   **Block Splitting**: When a free block is significantly larger than the requested size, it is truncated. the remainder is converted into a new free block, provided it is large enough to hold metadata and at least 1 byte of payload.
    
*   **Block Coalescing**: Adjacent free blocks are merged into a single contiguous chunk before searching for a fit or during reallocation to reduce external fragmentation.
    
*   **Find Best Fit**: On every allocation, the allocator searches the entire block list to find the free block that most closely matches the requested size.
*   **Heap Preallocation**: Upon the first heap-based request, the library preallocates a large **128 KB** chunk. This minimizes the frequency of `brk()` calls, as subsequent small requests can be satisfied by splitting this preallocated zone.

---

## Building the Library

Navigate to the main directory and use `make` to generate the shared object file:

This will produce `libosmem.so`, which can be linked to your applications to provide custom memory management.