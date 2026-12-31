#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace skyrim_wasm::runtime {

class GuestCall {
  public:
    // Borrows module bytes only during construction. Each object owns one store and instance.
    explicit GuestCall(std::span<const uint8_t> moduleBytes);
    ~GuestCall();

    GuestCall(const GuestCall &) = delete;
    GuestCall &operator=(const GuestCall &) = delete;

    // Calls run in the same instance and throws on Wasmtime errors, traps or non-i32 results.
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

    enum class ScalarKind : uint32_t {
        Int = 0,
        Float = 1,
        Bool = 2,
        None = 3,
        String = 4,
        Object = 5,
        Array = 6
    };

    struct ScalarValue {
        ScalarKind kind{ScalarKind::Int};
        uint32_t raw_bits{0};
        std::string str_value{};
    };

    struct NativeArg {
        enum class Kind : uint32_t {
            Int = 0,
            Float = 1,
            Bool = 2,
            None = 3,
            String = 4,
            Object = 5,
            Array = 6
        };

        Kind kind{Kind::None};
        uint32_t raw_bits{0};
        const char *str_ptr{nullptr};
        size_t str_len{0};
    };

    static_assert(sizeof(NativeArg) == 24);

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

    // Layout matches `wasm_runtime::host::RawHostCallbacks` across the C ABI boundary.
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
        bool (*prop_get_str)(void *user_data, uint32_t obj_form_id, uint32_t prop_hash,
                             char *out_buf, size_t out_cap, size_t *out_len){nullptr};
        bool (*read_member_str)(void *user_data, uint32_t member_index, char *out_buf,
                                size_t out_cap, size_t *out_len){nullptr};
        // Optional TESQuest::Start() by FormID.
        bool (*start_quest)(void *user_data, uint32_t form_id, bool *out_started){nullptr};
        // Generic synchronous native static/method call fallback.
        bool (*call_native_static)(void *user_data, const char *class_name, size_t class_len,
                                   const char *fn_name, size_t fn_len, const NativeArg *args_ptr,
                                   size_t args_len, ScalarKind ret_kind,
                                   uint32_t *out_raw_bits){nullptr};
        bool (*call_native_method)(void *user_data, int32_t receiver_kind, uint32_t member_index,
                                   const char *fn_name, size_t fn_len, const NativeArg *args_ptr,
                                   size_t args_len, ScalarKind ret_kind,
                                   uint32_t *out_raw_bits){nullptr};
        // Optional Papyrus array helpers (handle > 0 = local array, < 0 = -member_index).
        bool (*array_create)(void *user_data, uint32_t elem_raw_type, int32_t length,
                             int32_t *out_handle){nullptr};
        bool (*array_length)(void *user_data, int32_t array_handle, int32_t *out_length){nullptr};
        bool (*array_get)(void *user_data, int32_t array_handle, int32_t index,
                          ScalarKind elem_kind, uint32_t *out_raw_bits){nullptr};
        bool (*array_get_str)(void *user_data, int32_t array_handle, int32_t index, char *out_buf,
                              size_t out_cap, size_t *out_len){nullptr};
        bool (*array_set)(void *user_data, int32_t array_handle, int32_t index,
                          ScalarKind elem_kind, uint32_t raw_bits){nullptr};
        bool (*array_set_str)(void *user_data, int32_t array_handle, int32_t index,
                              const char *str_ptr, size_t str_len){nullptr};
        bool (*array_find)(void *user_data, int32_t array_handle, ScalarKind elem_kind,
                           uint32_t raw_bits, int32_t start_index, bool reverse,
                           int32_t *out_index){nullptr};
        bool (*array_find_str)(void *user_data, int32_t array_handle, const char *str_ptr,
                               size_t str_len, int32_t start_index, bool reverse,
                               int32_t *out_index){nullptr};
        // Object handles, casts, member/property object & string access, and string native returns.
        bool (*obj_to_str)(void *user_data, int32_t obj_handle, char *out_buf, size_t out_cap,
                           size_t *out_len){nullptr};
        bool (*obj_cast)(void *user_data, int32_t obj_handle, const char *type_ptr, size_t type_len,
                         int32_t *out_handle){nullptr};
        bool (*read_member_obj)(void *user_data, uint32_t member_index,
                                int32_t *out_handle){nullptr};
        bool (*write_member_obj)(void *user_data, uint32_t member_index,
                                 int32_t obj_handle){nullptr};
        bool (*write_member_arr)(void *user_data, uint32_t member_index,
                                 int32_t arr_handle){nullptr};
        bool (*write_member_str)(void *user_data, uint32_t member_index, const char *str_ptr,
                                 size_t str_len){nullptr};
        bool (*prop_get_obj)(void *user_data, uint32_t obj_handle, uint32_t prop_hash,
                             int32_t *out_handle){nullptr};
        bool (*prop_set)(void *user_data, int32_t obj_handle, const char *prop_ptr, size_t prop_len,
                         ScalarKind val_kind, uint32_t raw_bits, const char *str_ptr,
                         size_t str_len){nullptr};
        bool (*call_native_static_str)(void *user_data, const char *class_ptr, size_t class_len,
                                       const char *fn_ptr, size_t fn_len, const NativeArg *args_ptr,
                                       size_t args_len, char *out_buf, size_t out_cap,
                                       size_t *out_len){nullptr};
        bool (*call_native_method_str)(void *user_data, int32_t receiver_kind,
                                       uint32_t member_index, const char *fn_ptr, size_t fn_len,
                                       const NativeArg *args_ptr, size_t args_len, char *out_buf,
                                       size_t out_cap, size_t *out_len){nullptr};
        // Records a suspending call (latent native or Papyrus-to-Papyrus) before guest returns 1.
        bool (*suspend_call)(void *user_data, bool is_static, int32_t receiver_kind,
                             uint32_t member_or_obj, const char *class_ptr, size_t class_len,
                             const char *fn_ptr, size_t fn_len, const NativeArg *args_ptr,
                             size_t args_len, ScalarKind ret_kind, int32_t dst_local){nullptr};
        // Element-wise Papyrus array equality (null array equals empty array).
        bool (*array_eq)(void *user_data, int32_t lhs_handle, int32_t rhs_handle,
                         bool *out_equal){nullptr};
    };

    static_assert(sizeof(HostCallbacks) == 46 * sizeof(void *));

    // Thread-safe for concurrent callers: each call owns an isolated store and instance.
    int32_t invoke(int32_t input) const;
    TimedResult invokeTimed(int32_t input) const;
    ScalarTimedResult invokeScalarTimed(std::span<const ScalarValue> args,
                                        ScalarKind expected_return,
                                        const HostCallbacks *callbacks = nullptr) const;
    int32_t invokeWithHost(int32_t input, const HostCallbacks &callbacks) const;

    // Executes one step of a resumable WASM state machine (`run(state_ptr) -> 0|1`).
    // On initial call (memory_snapshot empty), initializes state_ptr with pc=0 and initial_args.
    // On resume, writes resume_value into state_ptr + 12 + resume_dst_local * 4.
    // Returns 0 when completed (writing return value to out_return), 1 when suspended.
    int32_t invokeResumableStep(std::vector<uint8_t> &memory_snapshot, uint32_t state_ptr,
                                std::span<const ScalarValue> initial_args, int32_t resume_dst_local,
                                const ScalarValue *resume_value, ScalarKind expected_return,
                                ScalarValue &out_return,
                                const HostCallbacks *callbacks = nullptr) const;

  private:
    struct State;
    std::unique_ptr<State> state;
};

} // namespace skyrim_wasm::runtime
