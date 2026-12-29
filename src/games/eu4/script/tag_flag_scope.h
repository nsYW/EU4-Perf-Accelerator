#pragma once
#include "session_lifecycle.h"

namespace eu4_accel::detail {
struct CountryFlagDomain;
using TagFlagScope = ckit::lifecycle::MutationScope<CountryFlagDomain>;
}
