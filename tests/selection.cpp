#include "../src/plugin/selection.h"

namespace {

using skyrim_wasm::CallMetadata;
using skyrim_wasm::SelectBaselineCall;

constexpr CallMetadata target{"PhaseECaller", "", "Original", 0, true, true, true, true};

template <typename Field> constexpr bool Rejects(Field CallMetadata::*field, Field value) {
    auto call = target;
    call.*field = value;

    return !SelectBaselineCall(true, true, call);
}

static_assert(SelectBaselineCall(true, true, target));
static_assert(!SelectBaselineCall(false, true, target));
static_assert(!SelectBaselineCall(true, false, target));
static_assert(Rejects(&CallMetadata::script, std::string_view{"PhaseEControl"}));
static_assert(Rejects(&CallMetadata::state, std::string_view{"Active"}));
static_assert(Rejects(&CallMetadata::function, std::string_view{"Baseline"}));
static_assert(Rejects(&CallMetadata::parameter_count, std::uint32_t{1}));
static_assert(Rejects(&CallMetadata::global, false));
static_assert(Rejects(&CallMetadata::returns_int, false));
static_assert(Rejects(&CallMetadata::from_tasklet, false));
static_assert(Rejects(&CallMetadata::has_caller_frame, false));

} // namespace

int main() {
    return 0;
}
