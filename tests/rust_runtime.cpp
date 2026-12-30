#include "../src/runtime/rust_runtime.h"
#include "../src/runtime/rust_bridge.h"

#include <bit>
#include <cstring>
#include <memory>

namespace {
using Session = std::unique_ptr<RustSession, decltype(&skyrim_runtime_free_v1)>;

// Same latent fixture as TestLatentLowering and wasm-runtime/tests/lifecycle.rs.
// The caller owns scheduling. No Wasmtime headers or C runtime are linked here.
std::int32_t CompileWait(RustOutputV2 &output) {
    RustProgramV6 program{};
    program.slot_count = 2;
    program.types[0] = 3;
    program.types[1] = 3;
    program.step_count = 4;
    program.steps[0] = {5, 3, {{6, 1}, {6, 0}, {3, 3}}};
    program.steps[1] = {25, 4, {{2, 0}, {2, 8}, {0, 0}, {4, std::bit_cast<std::int32_t>(5.0F)}}};
    program.steps[2] = {1, 3, {{6, 1}, {6, 1}, {3, 7}}};
    program.steps[3] = {26, 1, {{6, 1}}};
    RustTextV4 text{};
    constexpr char names[] = "Utility\0Wait";
    text.length = sizeof(names);
    std::memcpy(text.bytes, names, sizeof(names));
    RustCallPolicyV7 policy{};
    return skyrim_compile_resumable_v7(7, &program, &output, 1, 3, &text, &policy);
}

bool VerifyReload(RustSession *session) {
    const auto wait = skyrim_runtime_step_v1(session, RustAction::Start, 16);
    if (wait.status != 1 || wait.ticket == 0 || std::bit_cast<float>(wait.bits) != 5.0F) {
        return false;
    }

    RustSave image{};
    if (skyrim_runtime_step_v1(session, RustAction::Save, 0, wait.ticket, &image).status != 0) {
        return false;
    }
    image[24] ^= 1;
    if (skyrim_runtime_step_v1(session, RustAction::Reload, 0, 0, &image).status != -6) {
        return false;
    }
    image[24] ^= 1;
    const auto restored = skyrim_runtime_step_v1(session, RustAction::Reload, 0, 0, &image);
    if (restored.status != 1 || restored.ticket == wait.ticket ||
        skyrim_runtime_step_v1(session, RustAction::Resume, 0, wait.ticket).status != -5) {
        return false;
    }

    const auto done = skyrim_runtime_step_v1(session, RustAction::Resume, 0, restored.ticket);
    return done.status == 0 && done.bits == 55 &&
           skyrim_runtime_step_v1(session, RustAction::Resume, 0, restored.ticket).status == -5;
}
} // namespace

int main() {
    RustOutputV2 module{};
    const auto length = CompileWait(module);
    if (length <= 0 || static_cast<std::size_t>(length) > sizeof(module.bytes)) {
        return 1;
    }
    const auto create = [&](std::uint64_t fuel) {
        return Session(
            skyrim_runtime_new_v1(1, module.bytes, static_cast<std::uint32_t>(length), fuel),
            skyrim_runtime_free_v1);
    };
    const auto session = create(10000);
    if (!session || !VerifyReload(session.get())) {
        return 2;
    }

    const auto cancelled = create(10000);
    const auto wait = skyrim_runtime_step_v1(cancelled.get(), RustAction::Start, 16);
    if (wait.status != 1 ||
        skyrim_runtime_step_v1(cancelled.get(), RustAction::Cancel, 0, wait.ticket).status != 0 ||
        skyrim_runtime_step_v1(cancelled.get(), RustAction::Resume, 0, wait.ticket).status != -5) {
        return 3;
    }
    const auto limited = create(1);
    if (skyrim_runtime_step_v1(limited.get(), RustAction::Start, 16).status != -3 ||
        skyrim_runtime_step_v1(nullptr, RustAction::Start).status != -2 ||
        skyrim_runtime_new_v1(1, nullptr, 1, 100) != nullptr) {
        return 4;
    }
    return 0;
}
