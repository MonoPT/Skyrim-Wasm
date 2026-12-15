#include "../src/plugin/selection.h"
#include "../src/plugin/openpapyrus_abi.h"

namespace {

using skyrim_wasm::CallMetadata;
using skyrim_wasm::ExtractCallMetadata;
using skyrim_wasm::kFunctionTypeNormal;
using skyrim_wasm::kRawTypeInt;
using skyrim_wasm::ScriptFunctionView;
using skyrim_wasm::SelectBaselineCall;
using skyrim_wasm::StackFrameView;
using skyrim_wasm::StackView;

constexpr CallMetadata target{"PhaseECaller", "", "Original", 0, true, true, true, true};

template <typename Field> constexpr bool Rejects(Field CallMetadata::*field, Field value) {
    auto call = target;
    call.*field = value;

    return !SelectBaselineCall(true, true, call);
}

static_assert(SelectBaselineCall(true, true, target));
static_assert(SelectBaselineCall(true, true,
                                 CallMetadata{"phaseECaller", "", "original", 0, true, true, true,
                                              true}));
static_assert(!SelectBaselineCall(false, true, target));
static_assert(!SelectBaselineCall(true, false, target));
static_assert(Rejects(&CallMetadata::script, std::string_view{"PhaseEControl"}));
static_assert(Rejects(&CallMetadata::script, std::string_view{"phaseEControl"}));
static_assert(Rejects(&CallMetadata::state, std::string_view{"Active"}));
static_assert(Rejects(&CallMetadata::function, std::string_view{"Baseline"}));
static_assert(Rejects(&CallMetadata::parameter_count, std::uint32_t{1}));
static_assert(Rejects(&CallMetadata::global, false));
static_assert(Rejects(&CallMetadata::returns_int, false));
static_assert(Rejects(&CallMetadata::from_tasklet, false));
static_assert(Rejects(&CallMetadata::has_caller_frame, false));

constexpr StackFrameView caller_frame{nullptr, nullptr};
constexpr StackFrameView callee_frame{nullptr, &caller_frame};

constexpr StackView MakeNestedStack() {
    StackView stack{};
    stack.frames = 2;
    stack.top = &callee_frame;
    stack.stack_id = 7;
    return stack;
}

constexpr ScriptFunctionView MakeTargetFunction() {
    ScriptFunctionView fn{};
    fn.name = "Original";
    fn.object_name = "PhaseECaller";
    fn.state_name = "";
    fn.return_type = kRawTypeInt;
    fn.parameter_count = 0;
    fn.function_type = kFunctionTypeNormal;
    fn.is_static = 1;
    return fn;
}

constexpr StackView nested_stack = MakeNestedStack();
constexpr ScriptFunctionView target_fn = MakeTargetFunction();

static_assert(SelectBaselineCall(true, true, ExtractCallMetadata(&target_fn, &nested_stack, true)));
static_assert(!SelectBaselineCall(false, true,
                                  ExtractCallMetadata(&target_fn, &nested_stack, true)));
static_assert(!SelectBaselineCall(true, false,
                                  ExtractCallMetadata(&target_fn, &nested_stack, true)));
static_assert(!SelectBaselineCall(true, true, ExtractCallMetadata(nullptr, &nested_stack, true)));
static_assert(!SelectBaselineCall(true, true, ExtractCallMetadata(&target_fn, nullptr, true)));
static_assert(!SelectBaselineCall(true, true,
                                  ExtractCallMetadata(&target_fn, &nested_stack, false)));

constexpr bool TestExtractedRejections() {
    {
        auto control_fn = target_fn;
        control_fn.object_name = "PhaseEControl";
        if (SelectBaselineCall(true, true, ExtractCallMetadata(&control_fn, &nested_stack, true))) {
            return false;
        }
    }
    {
        auto stateful_fn = target_fn;
        stateful_fn.state_name = "Active";
        if (SelectBaselineCall(true, true,
                               ExtractCallMetadata(&stateful_fn, &nested_stack, true))) {
            return false;
        }
    }
    {
        auto bad_sig_fn = target_fn;
        bad_sig_fn.parameter_count = 1;
        if (SelectBaselineCall(true, true, ExtractCallMetadata(&bad_sig_fn, &nested_stack, true))) {
            return false;
        }
    }
    {
        auto getter_fn = target_fn;
        getter_fn.function_type = 1;
        if (SelectBaselineCall(true, true, ExtractCallMetadata(&getter_fn, &nested_stack, true))) {
            return false;
        }
    }
    {
        auto top_level_stack = nested_stack;
        top_level_stack.frames = 1;
        top_level_stack.top = &caller_frame;
        if (SelectBaselineCall(true, true,
                               ExtractCallMetadata(&target_fn, &top_level_stack, true))) {
            return false;
        }
    }
    return true;
}

static_assert(TestExtractedRejections());

} // namespace

int main() {
    return 0;
}
