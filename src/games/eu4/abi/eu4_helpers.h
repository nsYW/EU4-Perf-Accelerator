#pragma once
#include "eu4_rvas.h"
#include "hook_spec.h"
#include "msvc_layout.h"
#include "seqlock_ring.h"
#include "mod_detect.h"

namespace eu4 {

using eng::hook::InstallNear5Typed;
using eng::hook::InstallVTableTyped;
using eng::abi::SafeReadPod;
using eng::abi::ScopedBoolGuard;
using eng::algo::LockFreePtrCache;

inline ckit::mod::ModProfileConfig DefaultModProfileConfig() {
    ckit::mod::ModProfileConfig cfg{};
    cfg.docs_rel_dir = L"Paradox Interactive\\Europa Universalis IV";
    return cfg;
}

}
