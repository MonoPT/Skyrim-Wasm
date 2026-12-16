#pragma once

#include <cstdint>
#include <memory>
#include <span>

namespace skyrim_wasm::runtime {

class GuestCall {
  public:
    // Borrows module bytes only during construction. Each object owns one store and instance.
    explicit GuestCall(std::span<const uint8_t> moduleBytes);
    ~GuestCall();

    GuestCall(const GuestCall &) = delete;
    GuestCall &operator=(const GuestCall &) = delete;

    // Calls run in the same instance and throw on Wasmtime errors, traps or non-i32 results.
    int32_t invoke(int32_t input);

  private:
    struct State;
    std::unique_ptr<State> state;
};

// Compiles a module once and creates a fresh store and instance for each invoke() call.
class PreparedGuest {
  public:
    explicit PreparedGuest(std::span<const uint8_t> moduleBytes);
    ~PreparedGuest();

    PreparedGuest(const PreparedGuest &) = delete;
    PreparedGuest &operator=(const PreparedGuest &) = delete;

    struct TimedResult {
        int32_t value{};
        uint64_t store_ns{};
        uint64_t exec_ns{};
    };

    // Thread-safe for concurrent callers: each call owns an isolated store and instance.
    int32_t invoke(int32_t input) const;
    TimedResult invokeTimed(int32_t input) const;

  private:
    struct State;
    std::unique_ptr<State> state;
};

} // namespace skyrim_wasm::runtime
