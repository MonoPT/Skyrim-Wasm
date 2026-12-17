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

    enum class ScalarKind { Int, Float, Bool, None };

    struct ScalarValue {
        ScalarKind kind{ScalarKind::Int};
        uint32_t raw_bits{0};
    };

    struct TimedResult {
        int32_t value{};
        uint64_t store_ns{};
        uint64_t exec_ns{};
    };

    struct ScalarTimedResult {
        ScalarValue value{};
        uint64_t store_ns{};
        uint64_t exec_ns{};
    };

    struct HostCallbacks {
        void *user_data{nullptr};
        // Returns true on success and writes out_value; false traps the guest.
        bool (*native_read)(void *user_data, int32_t *out_value){nullptr};
        // Returns true when wait completes; false traps/cancels the guest.
        bool (*wait_ms)(void *user_data, int32_t ms){nullptr};
        // Optional diagnostic log from guest linear memory.
        void (*log_msg)(void *user_data, const char *msg, size_t len){nullptr};
        // Optional TESGlobal read by FormID.
        bool (*read_global_i32)(void *user_data, uint32_t form_id, int32_t *out_value){nullptr};
        // Optional ActorValue read by Actor FormID and ActorValue index.
        bool (*get_actor_value)(void *user_data, uint32_t form_id, uint32_t av_index,
                                float *out_value){nullptr};
        // Optional TESObjectREFR Z-position read by FormID.
        bool (*get_ref_pos_z)(void *user_data, uint32_t form_id, float *out_value){nullptr};
        // Optional in-game HUD notification from guest linear memory.
        void (*notify)(void *user_data, const char *msg, size_t len){nullptr};
        // Optional self FormID lookup for the active Papyrus frame.
        bool (*get_self_form_id)(void *user_data, uint32_t *out_form_id){nullptr};
        // Optional TESGlobal float read by FormID.
        bool (*read_global_f32)(void *user_data, uint32_t form_id, float *out_value){nullptr};
        // Optional TESQuest current stage read by FormID.
        bool (*get_quest_stage)(void *user_data, uint32_t form_id, int32_t *out_stage){nullptr};
        // Optional TESQuest stage-done check by FormID and stage index.
        bool (*is_quest_stage_done)(void *user_data, uint32_t form_id, int32_t stage,
                                    bool *out_done){nullptr};
        // Optional member object FormID lookup on the active Papyrus self object.
        bool (*get_member_form_id)(void *user_data, uint32_t member_index,
                                   uint32_t *out_form_id){nullptr};
        // Optional TESQuest completed check by FormID.
        bool (*is_quest_completed)(void *user_data, uint32_t form_id, bool *out_completed){nullptr};
        // Optional Actor mount check by FormID.
        bool (*is_actor_on_mount)(void *user_data, uint32_t form_id, bool *out_on_mount){nullptr};
        // Optional scalar member read/write on the active Papyrus self object.
        bool (*read_member_i32)(void *user_data, uint32_t member_index,
                                int32_t *out_value){nullptr};
        bool (*read_member_f32)(void *user_data, uint32_t member_index, float *out_value){nullptr};
        bool (*write_member_i32)(void *user_data, uint32_t member_index, int32_t value){nullptr};
        bool (*write_member_f32)(void *user_data, uint32_t member_index, float value){nullptr};
        // Optional auto-property scalar read (obj_form_id == 0 reads from active self object).
        bool (*prop_get_i32)(void *user_data, uint32_t obj_form_id, uint32_t prop_hash,
                             int32_t *out_value){nullptr};
        bool (*prop_get_f32)(void *user_data, uint32_t obj_form_id, uint32_t prop_hash,
                             float *out_value){nullptr};
        // Optional TESQuest::Start() by FormID.
        bool (*start_quest)(void *user_data, uint32_t form_id, bool *out_started){nullptr};
    };

    // Thread-safe for concurrent callers: each call owns an isolated store and instance.
    int32_t invoke(int32_t input) const;
    TimedResult invokeTimed(int32_t input) const;
    ScalarTimedResult invokeScalarTimed(std::span<const ScalarValue> args,
                                        ScalarKind expected_return,
                                        const HostCallbacks *callbacks = nullptr) const;
    int32_t invokeWithHost(int32_t input, const HostCallbacks &callbacks) const;

  private:
    struct State;
    std::unique_ptr<State> state;
};

} // namespace skyrim_wasm::runtime
