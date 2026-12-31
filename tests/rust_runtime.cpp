#include "../src/runtime/rust_runtime.h"
#include "../src/runtime/rust_bridge.h"

#include <bit>
#include <cstring>
#include <memory>
#include <vector>

namespace {
using Session = std::unique_ptr<RustSession, decltype(&skyrim_runtime_free_v1)>;

// Same latent fixture as wasm-runtime/tests/lifecycle.rs.
// The caller owns scheduling. No Wasmtime headers or C runtime are linked here.
bool CompileWait(std::vector<std::uint8_t> &out_wasm) {
    const std::uint8_t slot_types[2]{3, 3};
    const RustStepV8 steps[4]{
        {5, 0, 3},
        {25, 3, 4},
        {1, 7, 3},
        {26, 10, 1},
    };
    const RustOperandV8 args[11]{
        {6, 1}, {6, 0}, {3, 3}, {2, 0}, {2, 8}, {0, 0}, {4, std::bit_cast<std::int32_t>(5.0F)},
        {6, 1}, {6, 1}, {3, 7}, {6, 1},
    };
    constexpr std::uint8_t text[] = {'U', 't', 'i', 'l', 'i', 't', 'y', 0, 'W', 'a', 'i', 't', 0};
    const std::uint8_t sync_flags[4]{0, 0, 0, 0};

    RustProgramV8 program{};
    program.slot_types = slot_types;
    program.steps = steps;
    program.args = args;
    program.text = text;
    program.sync_flags = sync_flags;
    program.slot_count = 2;
    program.parameter_count = 1;
    program.step_count = 4;
    program.arg_count = 11;
    program.text_len = sizeof(text);
    program.result_type = 3;
    program.mode = 1;
    program.reserved = 0;

    RustCompileBuffer buf{};
    if (skyrim_compile_program_v8(8, &program, &buf) != 0 || buf.ptr == nullptr || buf.len == 0) {
        skyrim_compile_buffer_free_v8(buf);
        return false;
    }
    out_wasm.assign(buf.ptr, buf.ptr + buf.len);
    skyrim_compile_buffer_free_v8(buf);
    return true;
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
    std::vector<std::uint8_t> module;
    if (!CompileWait(module)) {
        return 1;
    }
    const auto create = [&](std::uint64_t fuel) {
        return Session(skyrim_runtime_new_v1(1, module.data(),
                                             static_cast<std::uint32_t>(module.size()), fuel),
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
