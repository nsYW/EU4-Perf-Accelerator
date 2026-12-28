#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>

namespace eu4_text {

// std::vector<CDefinedText*> as EU4 lays it out.
struct DefinedTextList {
    const uint8_t* const* begin;
    const uint8_t* const* end;
    const uint8_t* const* cap;
};

struct TextView {
    const char* ptr;
    int32_t     len;
};

// The name is an MSVC std::string at +0x18.
inline const char* DefinedTextName(const uint8_t* text) noexcept {
    const uint8_t* name = text + 0x18;
    size_t capacity = 0;
    std::memcpy(&capacity, name + 0x18, sizeof(capacity));
    if (capacity < 0x10u) return reinterpret_cast<const char*>(name);
    const char* heap = nullptr;
    std::memcpy(&heap, name, sizeof(heap));
    return heap;
}

// Name -> position in the list. Of several texts with the same name the first one counts, as in EU4's search.
class DefinedTextIndex {
public:
    static std::unique_ptr<const DefinedTextIndex> Build(const DefinedTextList& list, uint32_t count) {
        std::unique_ptr<DefinedTextIndex> index(new (std::nothrow) DefinedTextIndex);
        if (!index || count > (1u << 24)) return nullptr;
        uint32_t size = 64u;
        while (size < count * 2u) size *= 2u;
        index->slots_.reset(new (std::nothrow) Slot[size]());
        if (!index->slots_) return nullptr;
        index->begin_ = list.begin;
        index->count_ = count;
        index->mask_  = size - 1u;
        for (uint32_t i = 0; i < count; ++i) {
            const char* name = DefinedTextName(list.begin[i]);
            const size_t len = std::strlen(name);
            const uint32_t hash = Hash(name, len);
            Slot& slot = index->slots_[index->FindSlot(name, len, hash)];
            if (slot.position == 0u) slot = {hash, i + 1u};
        }
        return index;
    }

    bool Matches(const DefinedTextList& list, uint32_t count) const noexcept {
        return begin_ == list.begin && count_ == count;
    }

    // 0 if there is no such text: EU4 then searches the whole list itself.
    uint32_t Find(const char* name, size_t len) const noexcept {
        const Slot& slot = slots_[FindSlot(name, len, Hash(name, len))];
        return slot.position ? slot.position - 1u : 0u;
    }

private:
    struct Slot {
        uint32_t hash;
        uint32_t position;  // + 1, 0 = free
    };

    static uint32_t Hash(const char* name, size_t len) noexcept {
        uint64_t h = 14695981039346656037ULL;
        for (size_t i = 0; i < len; ++i) h = (h ^ static_cast<uint8_t>(name[i])) * 1099511628211ULL;
        return static_cast<uint32_t>(h ^ (h >> 32));
    }

    uint32_t FindSlot(const char* name, size_t len, uint32_t hash) const noexcept {
        for (uint32_t i = hash & mask_;; i = (i + 1u) & mask_) {
            const Slot& slot = slots_[i];
            if (slot.position == 0u) return i;
            if (slot.hash != hash) continue;
            const char* other = DefinedTextName(begin_[slot.position - 1u]);
            if (std::strncmp(other, name, len) == 0 && other[len] == '\0') return i;
        }
    }

    const uint8_t* const* begin_ = nullptr;
    uint32_t count_ = 0;
    uint32_t mask_  = 0;
    std::unique_ptr<Slot[]> slots_;
};

// Position from which EU4's own search starts.
class DefinedTextLookup {
public:
    uint32_t Start(const DefinedTextList* list, const TextView* name, int32_t count) noexcept {
        if (!list || !name || !name->ptr || name->len <= 0 || count <= 0) return 0u;
        const DefinedTextIndex* index = index_.load(std::memory_order_acquire);
        if (!index || !index->Matches(*list, static_cast<uint32_t>(count))) {
            index = Rebuild(*list, static_cast<uint32_t>(count));
            if (!index) return 0u;
        }
        return index->Find(name->ptr, static_cast<size_t>(name->len));
    }

private:
    const DefinedTextIndex* Rebuild(const DefinedTextList& list, uint32_t count) noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        const DefinedTextIndex* index = index_.load(std::memory_order_relaxed);
        if (index && index->Matches(list, count)) return index;
        // EU4 fills the list once at startup. The old index stays, another thread may still be reading it.
        index = DefinedTextIndex::Build(list, count).release();
        if (index) index_.store(index, std::memory_order_release);
        return index;
    }

    std::atomic<const DefinedTextIndex*> index_{nullptr};
    std::mutex mutex_;
};

// Replaces the 8 alignment bytes in front of the search loop. There r12 = list, r14 = name, r13d = count and
// r15d = rdi = 0 is the position the loop starts at.
inline constexpr size_t kSearchStubSize = 35u;

inline void WriteSearchStub(uint8_t* out, uint64_t helper) noexcept {
    static constexpr uint8_t code[kSearchStubSize] = {
        0x48, 0x83, 0xEC, 0x28,              // sub  rsp, 28h
        0x4C, 0x89, 0xE1,                    // mov  rcx, r12
        0x4C, 0x89, 0xF2,                    // mov  rdx, r14
        0x45, 0x89, 0xE8,                    // mov  r8d, r13d
        0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0,  // mov  rax, helper
        0xFF, 0xD0,                          // call rax
        0x48, 0x83, 0xC4, 0x28,              // add  rsp, 28h
        0x41, 0x89, 0xC7,                    // mov  r15d, eax
        0x89, 0xC7,                          // mov  edi, eax
        0xC3,                                // ret
    };
    std::memcpy(out, code, sizeof(code));
    std::memcpy(out + 15, &helper, sizeof(helper));
}

}
