#pragma once
#include <cstddef>
#include <cstdint>

namespace eu4_slab {

struct SlabStats {
    uint64_t alloc_hits;
    uint64_t free_hits;
    uint64_t realloc_hits;
    uint64_t size_hits;
    uint64_t passthrough_allocs;
    uint64_t cross_dll_frees;
    uint64_t shielded_dlls;
    uint64_t current_commit_mb;
    uint64_t peak_commit_mb;
    bool     active;
};

// Install Zero-.text IAT hooks on eu4.exe KERNEL32!HeapAlloc/HeapFree/HeapReAlloc/HeapSize
// powered by official Microsoft mimalloc v2.1.9 + Cross-DLL Free Shield on game DLLs!
bool InitSlabAllocator(uintptr_t eu4_base, const char* log_path);

// Stop routing new allocations to mimalloc (keeps free/realloc/size routing alive for safe CRT exit!)
void ShutdownSlabAllocator();

SlabStats GetSlabStats();

// Standalone unit-test API (test_offline.exe 16-thread mimalloc stress test)
bool InitSlabArenaForTest();
void* TestSlabAlloc(size_t bytes, bool zero_mem);
void  TestSlabFree(void* ptr);
void* TestSlabReAlloc(void* ptr, size_t new_bytes, bool zero_mem, bool in_place_only);
size_t TestSlabSize(void* ptr);
bool  TestIsInSlabArena(const void* ptr);
bool  TestVerifyNtdllPrologues();

} // namespace eu4_slab
