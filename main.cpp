#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "MemoryAllocator.h"

void testExample() {
    printf("\n===== 1. Example from the task =====\n");
    MemoryAllocator allocator;
    allocator.init();

    int *pi = (int *)allocator.alloc(sizeof(int));
    double *pd = (double *)allocator.alloc(sizeof(double));
    int *pa = (int *)allocator.alloc(10 * sizeof(int));
    printf("int     -> %p\n", (void *)pi);
    printf("double  -> %p\n", (void *)pd);
    printf("int[10] -> %p\n", (void *)pa);

#ifndef NDEBUG
    allocator.dumpStat();
    allocator.dumpBlocks();
#endif

    allocator.free(pa);
    allocator.free(pd);
    allocator.free(pi);
    allocator.destroy();
}

void testSizes() {
    printf("\n===== 2. Different sizes =====\n");
    MemoryAllocator allocator;
    allocator.init();

    size_t sizes[] = {0, 1, 16, 17, 100, 512, 513, 4096, 100000, 10 * 1024 * 1024, 10 * 1024 * 1024 + 1};
    int n = sizeof(sizes) / sizeof(sizes[0]);
    void *ptrs[11];

    printf("%-10s %-10s %-18s %s\n", "size", "who", "address", "address % 8");
    for (int i = 0; i < n; i++) {
        ptrs[i] = allocator.alloc(sizes[i]);

        const char *who = "Coalesce";
        if (sizes[i] <= FSA_MAX_SIZE) {
            who = "FSA";
        } else if (sizes[i] > BIG_SIZE) {
            who = "OS";
        }
        printf("%-10zu %-10s %-18p %zu\n", sizes[i], who, ptrs[i], (size_t)((size_t)ptrs[i] % 8));

        if (sizes[i] > 0) {
            memset(ptrs[i], 1, sizes[i]);
        }
    }

#ifndef NDEBUG
    allocator.dumpBlocks();
#endif

    for (int i = 0; i < n; i++) {
        allocator.free(ptrs[i]);
    }
    allocator.destroy();
}

void testFsa() {
    printf("\n===== 3. FSA reuse =====\n");
    MemoryAllocator allocator;
    allocator.init();

    void *p1 = allocator.alloc(48);
    void *p2 = allocator.alloc(48);
    printf("p1 = %p, p2 = %p\n", p1, p2);

    allocator.free(p1);
    void *p3 = allocator.alloc(48);
    printf("free(p1), alloc(48): p3 = %p\n", p3);
    if (p3 == p1) {
        printf("p3 == p1, the block was reused\n");
    } else {
        printf("p3 != p1, the block was NOT reused\n");
    }

    void *many[2000];
    for (int i = 0; i < 2000; i++) {
        many[i] = allocator.alloc(512);
    }
    printf("allocated 2000 blocks of 512 bytes\n");
#ifndef NDEBUG
    allocator.dumpStat();
#endif
    for (int i = 0; i < 2000; i++) {
        allocator.free(many[i]);
    }

    allocator.free(p2);
    allocator.free(p3);
    allocator.destroy();
}

void testCoalesce() {
    printf("\n===== 4. Coalesce =====\n");
    MemoryAllocator allocator;
    allocator.init();

    void *p1 = allocator.alloc(1000);
    void *p2 = allocator.alloc(1000);
    void *p3 = allocator.alloc(1000);
    printf("p1 = %p, p2 = %p, p3 = %p\n", p1, p2, p3);

    allocator.free(p2);
    allocator.free(p1);
    printf("free(p2), free(p1) -> two neighbours must merge into one block\n");

    void *p4 = allocator.alloc(2000);
    printf("alloc(2000) = %p\n", p4);
    if (p4 == p1) {
        printf("p4 == p1, blocks were merged\n");
    } else {
        printf("p4 != p1, blocks were NOT merged\n");
    }
    allocator.free(p4);
    allocator.free(p3);

#ifndef NDEBUG
    printf("everything is freed, there must be one free block per arena:\n");
    allocator.dumpStat();
#endif

    void *a = allocator.alloc(600);
    void *b = allocator.alloc(600);
    void *c = allocator.alloc(600);
    allocator.free(a);
    allocator.free(c);
    allocator.free(b);
    void *d = allocator.alloc(1800);
    printf("a = %p, d = alloc(1800) = %p\n", a, d);
    if (d == a) {
        printf("d == a, merge on both sides works\n");
    } else {
        printf("d != a, merge on both sides does NOT work\n");
    }
    allocator.free(d);

    allocator.destroy();
}

void testBig() {
    printf("\n===== 5. Big blocks =====\n");
    MemoryAllocator allocator;
    allocator.init();

    size_t size1 = BIG_SIZE;
    size_t size2 = BIG_SIZE + 1;
    char *p1 = (char *)allocator.alloc(size1);
    char *p2 = (char *)allocator.alloc(size2);
    printf("alloc(10 Mb)     = %p\n", (void *)p1);
    printf("alloc(10 Mb + 1) = %p\n", (void *)p2);

    p1[0] = 1;
    p1[size1 - 1] = 2;
    p2[0] = 3;
    p2[size2 - 1] = 4;
    printf("first and last bytes: %d %d %d %d\n", p1[0], p1[size1 - 1], p2[0], p2[size2 - 1]);

#ifndef NDEBUG
    allocator.dumpStat();
#endif

    allocator.free(p1);
    allocator.free(p2);
    allocator.destroy();
}

void testRandom() {
    printf("\n===== 6. Random alloc/free =====\n");
    MemoryAllocator allocator;
    allocator.init();
    srand(12345);

    const int N = 1000;
    void *ptrs[N];
    size_t sizes[N];
    unsigned char values[N];
    for (int i = 0; i < N; i++) {
        ptrs[i] = nullptr;
    }

    int allocCount = 0;
    int freeCount = 0;
    int errors = 0;

    for (int step = 0; step < 100000; step++) {
        int i = rand() % N;
        if (ptrs[i] == nullptr) {
            int r = rand() % 100;
            size_t size;
            if (r < 70) {
                size = 1 + rand() % 512;
            } else if (r < 98) {
                size = 513 + rand() % 20000;
            } else {
                size = 100000 + rand() % 500000;
            }
            ptrs[i] = allocator.alloc(size);
            sizes[i] = size;
            values[i] = (unsigned char)rand();
            memset(ptrs[i], values[i], size);
            allocCount++;
        } else {
            unsigned char *data = (unsigned char *)ptrs[i];
            for (size_t k = 0; k < sizes[i]; k++) {
                if (data[k] != values[i]) {
                    errors++;
                    break;
                }
            }
            allocator.free(ptrs[i]);
            ptrs[i] = nullptr;
            freeCount++;
        }
    }

    printf("alloc: %d, free: %d\n", allocCount, freeCount);
#ifndef NDEBUG
    allocator.dumpStat();
#endif

    for (int i = 0; i < N; i++) {
        if (ptrs[i] != nullptr) {
            allocator.free(ptrs[i]);
        }
    }
    printf("blocks with broken data: %d (must be 0)\n", errors);
    allocator.destroy();
}

int main() {
    testExample();
    testSizes();
    testFsa();
    testCoalesce();
    testBig();
    testRandom();
    printf("\nAll done\n");
    return 0;
}
