#include "guest_call.h"
#include "rust_runtime.h"

#include <stdexcept>
#include <string>
#include <vector>

namespace skyrim_wasm::runtime {
namespace {

struct OwnedHostBuffer {
    RustHostBuffer raw{nullptr, 0, 0};

    OwnedHostBuffer() = default;
    OwnedHostBuffer(const OwnedHostBuffer &) = delete;
    OwnedHostBuffer &operator=(const OwnedHostBuffer &) = delete;

    ~OwnedHostBuffer() {
        if (raw.ptr != nullptr && raw.cap > 0) {
            skyrim_host_buffer_free_v1(raw);
        }
    }

    std::string toString() const {
        if (raw.ptr == nullptr || raw.len == 0) {
            return {};
        }

        return std::string(reinterpret_cast<const char *>(raw.ptr), raw.len);
    }
};

[[noreturn]] void throwBufferError(const OwnedHostBuffer &err, const char *fallback) {
    std::string detail = err.toString();
    if (detail.empty()) {
        detail = fallback;
    }

    throw std::runtime_error(detail);
}

RustScalarArg toRawScalarArg(const PreparedGuest::ScalarValue &value) {
    const auto *str_ptr = value.str_value.empty()
                              ? nullptr
                              : reinterpret_cast<const std::uint8_t *>(value.str_value.data());
    return RustScalarArg{
        static_cast<std::uint32_t>(value.kind),
        value.raw_bits,
        str_ptr,
        value.str_value.size(),
    };
}

PreparedGuest::ScalarValue consumeScalarResult(RustScalarResult &raw) {
    OwnedHostBuffer str_owner;
    str_owner.raw = raw.str_buf;
    raw.str_buf = {nullptr, 0, 0};

    PreparedGuest::ScalarValue out{};
    out.kind = static_cast<PreparedGuest::ScalarKind>(raw.kind);
    out.raw_bits = raw.raw_bits;
    out.str_value = str_owner.toString();
    return out;
}

} // namespace

struct GuestCall::State {
    explicit State(std::span<const uint8_t> moduleBytes) {
        OwnedHostBuffer err;
        handle = skyrim_host_guest_new_v1(moduleBytes.data(), moduleBytes.size(), &err.raw);
        if (handle == nullptr) {
            throwBufferError(err, "Failed to initialize Rust Wasmtime guest");
        }
    }

    ~State() {
        skyrim_host_guest_free_v1(handle);
    }

    RustHostGuest *handle{nullptr};
};

GuestCall::GuestCall(std::span<const uint8_t> moduleBytes)
    : state(std::make_unique<State>(moduleBytes)) {
}

GuestCall::~GuestCall() = default;

int32_t GuestCall::invoke(int32_t input) {
    int32_t output = 0;
    OwnedHostBuffer err;
    if (!skyrim_host_guest_invoke_v1(state->handle, input, &output, &err.raw)) {
        throwBufferError(err, "Rust Wasmtime guest invocation failed");
    }

    return output;
}

struct PreparedGuest::State {
    explicit State(std::span<const uint8_t> moduleBytes) {
        OwnedHostBuffer err;
        handle = skyrim_host_prepared_new_v1(moduleBytes.data(), moduleBytes.size(), &err.raw);
        if (handle == nullptr) {
            throwBufferError(err, "Failed to compile Wasm module in Rust Wasmtime");
        }
    }

    ~State() {
        skyrim_host_prepared_free_v1(handle);
    }

    RustPreparedHost *handle{nullptr};
};

PreparedGuest::PreparedGuest(std::span<const uint8_t> moduleBytes)
    : state(std::make_unique<State>(moduleBytes)) {
}

PreparedGuest::~PreparedGuest() = default;

int32_t PreparedGuest::invoke(int32_t input) const {
    return invokeTimed(input).value;
}

PreparedGuest::TimedResult PreparedGuest::invokeTimed(int32_t input) const {
    const ScalarValue arg{ScalarKind::Int, static_cast<uint32_t>(input)};
    const auto res = invokeScalarTimed(std::span<const ScalarValue>{&arg, 1}, ScalarKind::Int);
    return TimedResult{static_cast<int32_t>(res.value.raw_bits), res.store_ns, res.exec_ns};
}

PreparedGuest::ScalarTimedResult
PreparedGuest::invokeScalarTimed(std::span<const ScalarValue> args, ScalarKind expected_return,
                                 const HostCallbacks *callbacks) const {
    std::vector<RustScalarArg> raw_args;
    raw_args.reserve(args.size());
    for (const auto &arg : args) {
        raw_args.push_back(toRawScalarArg(arg));
    }

    RustScalarResult raw_result{};
    OwnedHostBuffer err;
    const bool ok = skyrim_host_prepared_invoke_scalar_v1(
        state->handle, raw_args.empty() ? nullptr : raw_args.data(), raw_args.size(),
        static_cast<std::uint32_t>(expected_return), callbacks, &raw_result, &err.raw);
    if (!ok) {
        throwBufferError(err, "Rust Wasmtime scalar invocation failed");
    }

    ScalarValue value = consumeScalarResult(raw_result);
    return ScalarTimedResult{std::move(value), raw_result.store_ns, raw_result.exec_ns};
}

int32_t PreparedGuest::invokeWithHost(int32_t input, const HostCallbacks &callbacks) const {
    int32_t output = 0;
    OwnedHostBuffer err;
    if (!skyrim_host_prepared_invoke_with_host_v1(state->handle, input, &callbacks, &output,
                                                  &err.raw)) {
        throwBufferError(err, "Rust Wasmtime host invocation failed");
    }

    return output;
}

int32_t PreparedGuest::invokeResumableStep(std::vector<uint8_t> &memory_snapshot,
                                           uint32_t state_ptr,
                                           std::span<const ScalarValue> initial_args,
                                           int32_t resume_dst_local,
                                           const ScalarValue *resume_value,
                                           ScalarKind expected_return, ScalarValue &out_return,
                                           const HostCallbacks *callbacks) const {
    std::vector<RustScalarArg> raw_initial;
    raw_initial.reserve(initial_args.size());
    for (const auto &arg : initial_args) {
        raw_initial.push_back(toRawScalarArg(arg));
    }

    RustScalarArg raw_resume{};
    const RustScalarArg *resume_ptr = nullptr;
    if (resume_value != nullptr) {
        raw_resume = toRawScalarArg(*resume_value);
        resume_ptr = &raw_resume;
    }

    std::int32_t status = 0;
    OwnedHostBuffer out_snapshot;
    RustScalarResult raw_return{};
    OwnedHostBuffer err;

    const bool ok = skyrim_host_prepared_resumable_step_v1(
        state->handle, memory_snapshot.empty() ? nullptr : memory_snapshot.data(),
        memory_snapshot.size(), state_ptr, raw_initial.empty() ? nullptr : raw_initial.data(),
        raw_initial.size(), resume_dst_local, resume_ptr,
        static_cast<std::uint32_t>(expected_return), callbacks, &status, &out_snapshot.raw,
        &raw_return, &err.raw);
    if (!ok) {
        throwBufferError(err, "Rust Wasmtime resumable step failed");
    }

    if (out_snapshot.raw.ptr != nullptr && out_snapshot.raw.len > 0) {
        memory_snapshot.assign(out_snapshot.raw.ptr, out_snapshot.raw.ptr + out_snapshot.raw.len);
    } else {
        memory_snapshot.clear();
    }

    ScalarValue decoded_return = consumeScalarResult(raw_return);
    if (status == 0) {
        out_return = std::move(decoded_return);
    }

    return status;
}

} // namespace skyrim_wasm::runtime
