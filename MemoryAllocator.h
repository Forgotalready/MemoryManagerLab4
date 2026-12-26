#pragma once

#include <cstddef>

constexpr size_t FSA_CLASSES = 6;
constexpr size_t FSA_MAX_SIZE = 512;
constexpr size_t FSA_PAGE_SIZE = 64 * 1024;
constexpr size_t BIG_SIZE = 10 * 1024 * 1024;
constexpr size_t CHUNK_SIZE = 1024 * 1024;

struct FsaPage {
    FsaPage *next;
    size_t blockSize;
};

struct Chunk {
    Chunk *next;
    size_t size;
};

struct Block {
    size_t size;
    bool used;
    Block *prev;
    Block *next;
    Block *prevFree;
    Block *nextFree;
};

struct BigBlock {
    BigBlock *next;
    BigBlock *prev;
    size_t size;
};

class MemoryAllocator final{
public:
    MemoryAllocator();
    ~MemoryAllocator();

    void init();
    void destroy();
    void *alloc(size_t size);
    void free(void *p);

#ifndef NDEBUG
    void dumpStat() const;
    void dumpBlocks() const;
#endif

private:
    bool addFsaPage(int c);
    void *allocFsa(int c);
    void freeFsa(int c, void *p);
    bool isFsaBlockFree(int c, void *p) const;

    Block *addChunk(size_t need);
    void *allocCoalesce(size_t size);
    void freeCoalesce(Chunk *chunk, void *p);
    void addToFreeList(Block *b);
    void removeFromFreeList(Block *b);

    void *allocBig(size_t size);
    void freeBig(void *p);

    void releaseAll();

    bool initialized;

    FsaPage *fsaPages[FSA_CLASSES];
    void *fsaFree[FSA_CLASSES];
    size_t fsaUsed[FSA_CLASSES];
    size_t fsaPageCount[FSA_CLASSES];

    Chunk *chunks;
    Block *freeList;
    size_t coalesceUsed;

    BigBlock *bigBlocks;
    size_t bigCount;
};
