#include "MemoryAllocator.h"

#include <cassert>
#include <cstdio>
#include <windows.h>

static size_t fsaBlockSize(int c) {
    return (size_t)16 << c;
}

MemoryAllocator::MemoryAllocator() {
    initialized = false;
    for (size_t i = 0; i < FSA_CLASSES; i++) {
        fsaPages[i] = nullptr;
        fsaFree[i] = nullptr;
        fsaUsed[i] = 0;
        fsaPageCount[i] = 0;
    }
    chunks = nullptr;
    freeList = nullptr;
    coalesceUsed = 0;
    bigBlocks = nullptr;
    bigCount = 0;
}

MemoryAllocator::~MemoryAllocator() {
    assert(!initialized && "call destroy() before deleting the allocator");
    if (initialized) {
        releaseAll();
    }
}

void MemoryAllocator::init() {
    assert(!initialized && "allocator is already initialized");

    for (int c = 0; c < (int)FSA_CLASSES; c++) {
        addFsaPage(c);
    }
    addChunk(8);

    initialized = true;
}

void MemoryAllocator::destroy() {
    assert(initialized && "allocator is not initialized");

#ifndef NDEBUG
    for (size_t i = 0; i < FSA_CLASSES; i++) {
        assert(fsaUsed[i] == 0 && "memory leak: FSA blocks are not freed");
    }
    assert(coalesceUsed == 0 && "memory leak: Coalesce blocks are not freed");
    assert(bigCount == 0 && "memory leak: big blocks are not freed");
#endif

    releaseAll();
    initialized = false;
}

void MemoryAllocator::releaseAll() {
    for (size_t i = 0; i < FSA_CLASSES; i++) {
        FsaPage *page = fsaPages[i];
        while (page != nullptr) {
            FsaPage *next = page->next;
            VirtualFree(page, 0, MEM_RELEASE);
            page = next;
        }
        fsaPages[i] = nullptr;
        fsaFree[i] = nullptr;
        fsaUsed[i] = 0;
        fsaPageCount[i] = 0;
    }

    Chunk *chunk = chunks;
    while (chunk != nullptr) {
        Chunk *next = chunk->next;
        VirtualFree(chunk, 0, MEM_RELEASE);
        chunk = next;
    }
    chunks = nullptr;
    freeList = nullptr;
    coalesceUsed = 0;

    BigBlock *big = bigBlocks;
    while (big != nullptr) {
        BigBlock *next = big->next;
        VirtualFree(big, 0, MEM_RELEASE);
        big = next;
    }
    bigBlocks = nullptr;
    bigCount = 0;
}

void *MemoryAllocator::alloc(size_t size) {
    assert(initialized && "allocator is not initialized");

    if (size == 0) {
        size = 1;
    }

    if (size <= FSA_MAX_SIZE) {
        int c = 0;
        size_t blockSize = 16;
        while (blockSize < size) {
            blockSize *= 2;
            c++;
        }
        return allocFsa(c);
    }
    if (size <= BIG_SIZE) {
        return allocCoalesce(size);
    }
    return allocBig(size);
}

void MemoryAllocator::free(void *p) {
    assert(initialized && "allocator is not initialized");

    if (p == nullptr) {
        return;
    }
    char *ptr = (char *)p;

    for (int c = 0; c < (int)FSA_CLASSES; c++) {
        for (FsaPage *page = fsaPages[c]; page != nullptr; page = page->next) {
            char *start = (char *)page;
            if (ptr >= start + sizeof(FsaPage) && ptr < start + FSA_PAGE_SIZE) {
                freeFsa(c, p);
                return;
            }
        }
    }

    for (Chunk *chunk = chunks; chunk != nullptr; chunk = chunk->next) {
        char *start = (char *)chunk;
        if (ptr >= start + sizeof(Chunk) && ptr < start + chunk->size) {
            freeCoalesce(chunk, p);
            return;
        }
    }
    freeBig(p);
}

bool MemoryAllocator::addFsaPage(int c) {
    void *mem = VirtualAlloc(NULL, FSA_PAGE_SIZE, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (mem == nullptr) {
        return false;
    }

    size_t blockSize = fsaBlockSize(c);
    FsaPage *page = (FsaPage *)mem;
    page->blockSize = blockSize;
    page->next = fsaPages[c];
    fsaPages[c] = page;
    fsaPageCount[c]++;

    char *first = (char *)mem + sizeof(FsaPage);
    size_t count = (FSA_PAGE_SIZE - sizeof(FsaPage)) / blockSize;
    for (size_t i = count; i > 0; i--) {
        void *block = first + (i - 1) * blockSize;
        *(void **)block = fsaFree[c];
        fsaFree[c] = block;
    }
    return true;
}

void *MemoryAllocator::allocFsa(int c) {
    if (fsaFree[c] == nullptr) {
        if (!addFsaPage(c)) {
            return nullptr;
        }
    }
    void *block = fsaFree[c];
    fsaFree[c] = *(void **)block;
    fsaUsed[c]++;
    return block;
}

bool MemoryAllocator::isFsaBlockFree(int c, void *p) const {
    for (void *b = fsaFree[c]; b != nullptr; b = *(void **)b) {
        if (b == p) {
            return true;
        }
    }
    return false;
}

void MemoryAllocator::freeFsa(int c, void *p) {
#ifndef NDEBUG
    bool correct = false;
    for (FsaPage *page = fsaPages[c]; page != nullptr; page = page->next) {
        char *first = (char *)page + sizeof(FsaPage);
        if ((char *)p >= first && ((char *)p - first) % page->blockSize == 0) {
            correct = true;
        }
    }
    assert(correct && "free(): pointer is not the start of a block");
    assert(!isFsaBlockFree(c, p) && "free(): double free");
#endif

    *(void **)p = fsaFree[c];
    fsaFree[c] = p;
    fsaUsed[c]--;
}

void MemoryAllocator::addToFreeList(Block *b) {
    b->prevFree = nullptr;
    b->nextFree = freeList;
    if (freeList != nullptr) {
        freeList->prevFree = b;
    }
    freeList = b;
}

void MemoryAllocator::removeFromFreeList(Block *b) {
    if (b->prevFree != nullptr) {
        b->prevFree->nextFree = b->nextFree;
    } else {
        freeList = b->nextFree;
    }
    if (b->nextFree != nullptr) {
        b->nextFree->prevFree = b->prevFree;
    }
}

Block *MemoryAllocator::addChunk(size_t need) {
    size_t size = CHUNK_SIZE;
    if (need + sizeof(Chunk) + sizeof(Block) > size) {
        size = need + sizeof(Chunk) + sizeof(Block);
    }

    void *mem = VirtualAlloc(NULL, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (mem == nullptr) {
        return nullptr;
    }

    Chunk *chunk = (Chunk *)mem;
    chunk->size = size;
    chunk->next = chunks;
    chunks = chunk;

    Block *b = (Block *)((char *)mem + sizeof(Chunk));
    b->size = size - sizeof(Chunk) - sizeof(Block);
    b->used = false;
    b->prev = nullptr;
    b->next = nullptr;
    addToFreeList(b);
    return b;
}

void *MemoryAllocator::allocCoalesce(size_t size) {
    size_t need = (size + 7) / 8 * 8;

    Block *b = freeList;
    while (b != nullptr && b->size < need) {
        b = b->nextFree;
    }
    if (b == nullptr) {
        b = addChunk(need);
        if (b == nullptr) {
            return nullptr;
        }
    }
    removeFromFreeList(b);

    if (b->size >= need + sizeof(Block) + 8) {
        Block *rest = (Block *)((char *)(b + 1) + need);
        rest->size = b->size - need - sizeof(Block);
        rest->used = false;
        rest->prev = b;
        rest->next = b->next;
        if (b->next != nullptr) {
            b->next->prev = rest;
        }
        b->next = rest;
        b->size = need;
        addToFreeList(rest);
    }

    b->used = true;
    coalesceUsed++;
    return b + 1;
}

void MemoryAllocator::freeCoalesce(Chunk *chunk, void *p) {
    Block *b = (Block *)p - 1;

#ifndef NDEBUG
    Block *x = (Block *)((char *)chunk + sizeof(Chunk));
    while (x != nullptr && x != b) {
        x = x->next;
    }
    assert(x != nullptr && "free(): pointer is not the start of a block");
    assert(b->used && "free(): double free");
#else
    (void)chunk;
#endif

    b->used = false;
    coalesceUsed--;

    if (b->next != nullptr && !b->next->used) {
        Block *n = b->next;
        removeFromFreeList(n);
        b->size = b->size + sizeof(Block) + n->size;
        b->next = n->next;
        if (n->next != nullptr) {
            n->next->prev = b;
        }
    }

    if (b->prev != nullptr && !b->prev->used) {
        Block *left = b->prev;
        removeFromFreeList(left);
        left->size = left->size + sizeof(Block) + b->size;
        left->next = b->next;
        if (b->next != nullptr) {
            b->next->prev = left;
        }
        b = left;
    }

    addToFreeList(b);
}

void *MemoryAllocator::allocBig(size_t size) {
    size_t total = size + sizeof(BigBlock);
    if (total < size) {
        return nullptr;
    }

    void *mem = VirtualAlloc(NULL, total, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (mem == nullptr) {
        return nullptr;
    }

    BigBlock *big = (BigBlock *)mem;
    big->size = total;
    big->prev = nullptr;
    big->next = bigBlocks;
    if (bigBlocks != nullptr) {
        bigBlocks->prev = big;
    }
    bigBlocks = big;
    bigCount++;
    return big + 1;
}

void MemoryAllocator::freeBig(void *p) {
    BigBlock *big = (BigBlock *)p - 1;

#ifndef NDEBUG
    bool found = false;
    for (BigBlock *x = bigBlocks; x != nullptr; x = x->next) {
        if (x == big) {
            found = true;
        }
    }
    assert(found && "free(): pointer was not allocated by this allocator");
#endif

    if (big->prev != nullptr) {
        big->prev->next = big->next;
    } else {
        bigBlocks = big->next;
    }
    if (big->next != nullptr) {
        big->next->prev = big->prev;
    }
    bigCount--;
    VirtualFree(big, 0, MEM_RELEASE);
}

#ifndef NDEBUG

void MemoryAllocator::dumpStat() const {
    assert(initialized && "allocator is not initialized");
    printf("===== Allocator statistics =====\n");

    printf("FSA:\n");
    printf("  %-10s %-7s %-8s %-8s %-8s\n", "blockSize", "pages", "total", "used", "free");
    for (int c = 0; c < (int)FSA_CLASSES; c++) {
        size_t total = fsaPageCount[c] * ((FSA_PAGE_SIZE - sizeof(FsaPage)) / fsaBlockSize(c));
        printf("  %-10zu %-7zu %-8zu %-8zu %-8zu\n", fsaBlockSize(c), fsaPageCount[c], total, fsaUsed[c],
               total - fsaUsed[c]);
    }

    size_t freeBlocks = 0;
    for (Block *b = freeList; b != nullptr; b = b->nextFree) {
        freeBlocks++;
    }
    printf("Coalesce:\n");
    printf("  used blocks: %zu\n", coalesceUsed);
    printf("  free blocks: %zu\n", freeBlocks);

    printf("Big blocks from OS: %zu\n", bigCount);

    printf("Blocks requested from OS:\n");
    for (int c = 0; c < (int)FSA_CLASSES; c++) {
        for (FsaPage *page = fsaPages[c]; page != nullptr; page = page->next) {
            printf("  FSA-%-4zu page  %p  %zu bytes\n", fsaBlockSize(c), (void *)page, FSA_PAGE_SIZE);
        }
    }
    for (Chunk *chunk = chunks; chunk != nullptr; chunk = chunk->next) {
        printf("  Coalesce chunk  %p  %zu bytes\n", (void *)chunk, chunk->size);
    }
    for (BigBlock *big = bigBlocks; big != nullptr; big = big->next) {
        printf("  Big block       %p  %zu bytes\n", (void *)big, big->size);
    }
    printf("================================\n");
}

void MemoryAllocator::dumpBlocks() const {
    assert(initialized && "allocator is not initialized");
    printf("===== Occupied blocks =====\n");
    size_t count = 0;

    for (int c = 0; c < (int)FSA_CLASSES; c++) {
        size_t blockSize = fsaBlockSize(c);
        for (FsaPage *page = fsaPages[c]; page != nullptr; page = page->next) {
            char *first = (char *)page + sizeof(FsaPage);
            size_t n = (FSA_PAGE_SIZE - sizeof(FsaPage)) / blockSize;
            for (size_t i = 0; i < n; i++) {
                void *block = first + i * blockSize;
                if (!isFsaBlockFree(c, block)) {
                    printf("  FSA       %p  %zu bytes\n", block, blockSize);
                    count++;
                }
            }
        }
    }

    for (Chunk *chunk = chunks; chunk != nullptr; chunk = chunk->next) {
        for (Block *b = (Block *)((char *)chunk + sizeof(Chunk)); b != nullptr; b = b->next) {
            if (b->used) {
                printf("  Coalesce  %p  %zu bytes\n", (void *)(b + 1), b->size);
                count++;
            }
        }
    }

    for (BigBlock *big = bigBlocks; big != nullptr; big = big->next) {
        printf("  Big       %p  %zu bytes\n", (void *)(big + 1), big->size - sizeof(BigBlock));
        count++;
    }

    printf("Total occupied blocks: %zu\n", count);
    printf("===========================\n");
}

#endif
