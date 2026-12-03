#pragma once
#include "eu4_rvas.h"
#include "hook_spec.h"
#include "msvc_layout.h"
#include "seqlock_ring.h"

namespace eu4 {

using eng::hook::InstallNear5Typed;
using eng::hook::InstallVTableTyped;
using eng::abi::SafeReadPod;
using eng::abi::ScopedBoolGuard;
using eng::algo::LockFreePtrCache;

}
