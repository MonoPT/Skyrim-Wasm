#include "../src/plugin/selection.h"
#include "../src/plugin/address_library.h"
#include "../src/plugin/durable_store.h"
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

bool TestConfigAndCacheKey() {
    const auto cfg = skyrim_wasm::ParseSelectionConfig(R"(
# Global settings
[General]
bEnabled = 1
bLogSkips = true

[Allow]
Probe, ModA.Compute

[Deny]
Probe.Divide
)");
    if (!cfg.enabled || !cfg.log_skips) {
        return false;
    }
    if (!skyrim_wasm::IsFunctionAllowed(cfg, "probe", "Sum") ||
        !skyrim_wasm::IsFunctionAllowed(cfg, "ModA", "compute")) {
        return false;
    }
    if (skyrim_wasm::IsFunctionAllowed(cfg, "Probe", "divide") ||
        skyrim_wasm::IsFunctionAllowed(cfg, "ModB", "Compute")) {
        return false;
    }

    const auto disabled_cfg = skyrim_wasm::ParseSelectionConfig("[General]\nbEnabled = 0\n");
    if (skyrim_wasm::IsFunctionAllowed(disabled_cfg, "Probe", "Sum")) {
        return false;
    }

    const std::uint64_t code_a[1]{0x123456789abcdef0ULL};
    const std::uint64_t code_b[1]{0x123456789abcdef1ULL};
    const std::uint64_t types[2]{3, 3};
    const auto h1 = skyrim_wasm::ComputePackedBytecodeHash(64, 8, 1, 0, code_a, types);
    const auto h2 = skyrim_wasm::ComputePackedBytecodeHash(64, 8, 1, 0, code_b, types);
    if (h1 == h2) {
        return false;
    }

    skyrim_wasm::DurableTaskStore store;
    const auto id = store.StartTask(48);
    if (id != 1 || !store.IsReady(id)) {
        return false;
    }
    auto bytes = store.Serialize();
    skyrim_wasm::DurableTaskStore restored;
    std::string err;
    if (!restored.Deserialize(bytes, &err) || !restored.IsReady(id)) {
        return false;
    }
    std::int32_t acc = 0;
    if (!restored.TryConsumeForFinish(id, acc) || acc != 48 || restored.IsReady(id) ||
        restored.TryConsumeForFinish(id, acc)) {
        return false;
    }

    // Reject schema version mismatch and truncated record.
    auto bad_ver = bytes;
    bad_ver[0] = 99;
    if (restored.Deserialize(bad_ver, &err)) {
        return false;
    }
    if (restored.Deserialize(std::span<const std::uint8_t>{bytes.data(), 4}, &err)) {
        return false;
    }

    // Synthetic Address Library format 2 test (entry 0: id=100, off=0x1000; entry 1: id=101,
    // off=0x1010).
    std::vector<std::uint8_t> al_buf;
    auto push_u32 = [&](std::uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            al_buf.push_back(static_cast<std::uint8_t>((v >> (i * 8)) & 0xff));
        }
    };
    auto push_u64 = [&](std::uint64_t v) {
        for (int i = 0; i < 8; ++i) {
            al_buf.push_back(static_cast<std::uint8_t>((v >> (i * 8)) & 0xff));
        }
    };
    push_u32(2); // format 2
    push_u32(1);
    push_u32(6);
    push_u32(1170);
    push_u32(0);
    push_u32(1); // name_len
    al_buf.push_back('S');
    push_u32(8);            // ptr_size
    push_u32(2);            // count
    al_buf.push_back(0x00); // lo=0 (u64 id), hi=0 (u64 off)
    push_u64(100);
    push_u64(0x1000);
    al_buf.push_back(0xa1); // lo=1 (+1 id -> 101), hi=0x8|2 (scaled +u8*8: 2*8=+0x10 -> 0x1010)
    al_buf.push_back(2);

    std::uint64_t rva = 0;
    if (!skyrim_wasm::LookupAddressLibraryOffset(al_buf, 101, rva) || rva != 0x1010) {
        return false;
    }
    if (skyrim_wasm::LookupAddressLibraryOffset(al_buf, 999, rva)) {
        return false;
    }
    return true;
}

} // namespace

int main() {
    return TestConfigAndCacheKey() ? 0 : 1;
}
