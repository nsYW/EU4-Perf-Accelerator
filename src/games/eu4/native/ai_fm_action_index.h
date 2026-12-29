#pragma once
#include <cstddef>
#include <cstdint>
#include "duplicate_key_index.h"

namespace eu4_simcache {

struct AiFmAction {
    uint64_t actor_tag;
    uint64_t target_tag;
    uint64_t third_tag;
    int32_t  field_18;
    int32_t  action_type;
    int32_t  extra_val;
    uint8_t  active;
    uint8_t  pad25[3];
    int32_t  score;
    int32_t  field_2c;
};

static_assert(sizeof(AiFmAction) == 0x30, "AiFmAction must be 48 bytes");
static_assert(offsetof(AiFmAction, actor_tag)   == 0x00, "actor_tag offset");
static_assert(offsetof(AiFmAction, target_tag)  == 0x08, "target_tag offset");
static_assert(offsetof(AiFmAction, third_tag)   == 0x10, "third_tag offset");
static_assert(offsetof(AiFmAction, field_18)    == 0x18, "field_18 offset");
static_assert(offsetof(AiFmAction, action_type) == 0x1C, "action_type offset");
static_assert(offsetof(AiFmAction, extra_val)   == 0x20, "extra_val offset");
static_assert(offsetof(AiFmAction, active)      == 0x24, "active offset");
static_assert(offsetof(AiFmAction, score)       == 0x28, "score offset");
static_assert(offsetof(AiFmAction, field_2c)    == 0x2C, "field_2c offset");

struct AiFmActionKey : eng::algo::IndexKey80 {
    static __forceinline AiFmActionKey Make(int32_t action_type,
                                            uint64_t actor_tag,
                                            uint64_t target_tag,
                                            uint64_t third_tag) noexcept {
        const uint64_t a = static_cast<uint16_t>(actor_tag >> 32);
        const uint64_t t = static_cast<uint16_t>(target_tag >> 32);
        const uint16_t h = static_cast<uint16_t>(third_tag >> 32);
        return AiFmActionKey{{
            (static_cast<uint64_t>(static_cast<uint32_t>(action_type)) << 32) | (a << 16) | t,
            h
        }};
    }

    static __forceinline AiFmActionKey FromAction(const AiFmAction& e) noexcept {
        return Make(e.action_type, e.actor_tag, e.target_tag, e.third_tag);
    }

    static __forceinline bool Project(const AiFmAction& e, eng::algo::IndexKey80& key) noexcept {
        if (e.field_18 != 0) return false;
        key = FromAction(e);
        return true;
    }
};

using AiFmLookupState = eng::algo::IndexLookupState;
using AiFmLookupResult = eng::algo::IndexLookupResult<AiFmAction>;
using AiFmActionHashTable = eng::algo::DuplicateKeyIndex80<AiFmAction, AiFmActionKey>;

}
