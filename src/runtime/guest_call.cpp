#include "guest_call.h"

#include <chrono>
#include <cstring>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <vector>

#include <wasmtime.h>

namespace skyrim_wasm::runtime {
namespace {

void check(wasmtime_error_t *error) {
    if (!error) {
        return;
    }

    wasm_name_t message;
    wasmtime_error_message(error, &message);
    std::string detail(message.data, message.size);

    wasm_name_delete(&message);
    wasmtime_error_delete(error);

    throw std::runtime_error(detail);
}

void checkTrap(wasm_trap_t *trap) {
    if (!trap) {
        return;
    }

    wasm_name_t message;
    wasm_trap_message(trap, &message);
    std::string detail(message.data, message.size);

    wasm_name_delete(&message);
    wasm_trap_delete(trap);

    throw std::runtime_error(detail);
}

int32_t invokeInContext(wasmtime_context_t *context, const wasmtime_func_t &function,
                        int32_t input) {
    check(wasmtime_context_set_fuel(context, 5000000));

    wasmtime_val_t argument{};
    argument.kind = WASMTIME_I32;
    argument.of.i32 = input;

    wasmtime_val_t result{};
    wasm_trap_t *trap = nullptr;
    check(wasmtime_func_call(context, &function, &argument, 1, &result, 1, &trap));
    checkTrap(trap);

    if (result.kind != WASMTIME_I32) {
        wasmtime_val_unroot(&result);
        throw std::runtime_error("Expected an i32 result");
    }

    return result.of.i32;
}

wasm_trap_t *hostNativeReadCallback(void *env, wasmtime_caller_t *, const wasmtime_val_t *, size_t,
                                    wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->native_read == nullptr || nresults < 1) {
        const char *msg = "invalid native_read callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    int32_t val = 0;
    if (!callbacks->native_read(callbacks->user_data, &val)) {
        const char *msg = "native_read cancelled or failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = val;
    return nullptr;
}

wasm_trap_t *hostWaitMsCallback(void *env, wasmtime_caller_t *, const wasmtime_val_t *args,
                                size_t nargs, wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->wait_ms == nullptr || nargs < 1 || nresults < 1 ||
        args[0].kind != WASMTIME_I32) {
        const char *msg = "invalid wait_ms callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    if (!callbacks->wait_ms(callbacks->user_data, args[0].of.i32)) {
        const char *msg = "wait_ms cancelled";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = 0;
    return nullptr;
}

void dispatchGuestString(wasmtime_caller_t *caller, const wasmtime_val_t *args, size_t nargs,
                         void (*sink)(void *, const char *, size_t), void *user_data) {
    if (sink == nullptr || nargs < 2 || args[0].kind != WASMTIME_I32 ||
        args[1].kind != WASMTIME_I32) {
        return;
    }
    const auto ptr = static_cast<uint32_t>(args[0].of.i32);
    const auto len = static_cast<uint32_t>(args[1].of.i32);
    if (len == 0 || len > 512) {
        return;
    }
    wasmtime_extern_t mem_ext{};
    if (!wasmtime_caller_export_get(caller, "memory", 6, &mem_ext) ||
        mem_ext.kind != WASMTIME_EXTERN_MEMORY) {
        wasmtime_extern_delete(&mem_ext);
        return;
    }
    auto *context = wasmtime_caller_context(caller);
    const uint8_t *data = wasmtime_memory_data(context, &mem_ext.of.memory);
    const size_t data_size = wasmtime_memory_data_size(context, &mem_ext.of.memory);
    if (static_cast<size_t>(ptr) + len <= data_size) {
        sink(user_data, reinterpret_cast<const char *>(data + ptr), len);
    }
    wasmtime_extern_delete(&mem_ext);
}

wasm_trap_t *hostLogCallback(void *env, wasmtime_caller_t *caller, const wasmtime_val_t *args,
                             size_t nargs, wasmtime_val_t *, size_t) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks != nullptr) {
        dispatchGuestString(caller, args, nargs, callbacks->log_msg, callbacks->user_data);
    }
    return nullptr;
}

wasm_trap_t *hostNotifyCallback(void *env, wasmtime_caller_t *caller, const wasmtime_val_t *args,
                                size_t nargs, wasmtime_val_t *, size_t) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks != nullptr) {
        dispatchGuestString(caller, args, nargs, callbacks->notify, callbacks->user_data);
    }
    return nullptr;
}

wasm_trap_t *hostGetActorValueCallback(void *env, wasmtime_caller_t *, const wasmtime_val_t *args,
                                       size_t nargs, wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->get_actor_value == nullptr || nargs < 2 ||
        nresults < 1 || args[0].kind != WASMTIME_I32 || args[1].kind != WASMTIME_I32) {
        const char *msg = "invalid get_actor_value callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    float val = 0.0f;
    if (!callbacks->get_actor_value(callbacks->user_data, static_cast<uint32_t>(args[0].of.i32),
                                    static_cast<uint32_t>(args[1].of.i32), &val)) {
        const char *msg = "get_actor_value failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_F32;
    results[0].of.f32 = val;
    return nullptr;
}

wasm_trap_t *hostGetRefPosZCallback(void *env, wasmtime_caller_t *, const wasmtime_val_t *args,
                                    size_t nargs, wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->get_ref_pos_z == nullptr || nargs < 1 || nresults < 1 ||
        args[0].kind != WASMTIME_I32) {
        const char *msg = "invalid get_ref_pos_z callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    float val = 0.0f;
    if (!callbacks->get_ref_pos_z(callbacks->user_data, static_cast<uint32_t>(args[0].of.i32),
                                  &val)) {
        const char *msg = "get_ref_pos_z failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_F32;
    results[0].of.f32 = val;
    return nullptr;
}

wasm_trap_t *hostReadGlobalI32Callback(void *env, wasmtime_caller_t *, const wasmtime_val_t *args,
                                       size_t nargs, wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->read_global_i32 == nullptr || nargs < 1 ||
        nresults < 1 || args[0].kind != WASMTIME_I32) {
        const char *msg = "invalid read_global_i32 callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    int32_t val = 0;
    if (!callbacks->read_global_i32(callbacks->user_data, static_cast<uint32_t>(args[0].of.i32),
                                    &val)) {
        const char *msg = "read_global_i32 failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = val;
    return nullptr;
}

wasm_trap_t *hostSelfFormIdCallback(void *env, wasmtime_caller_t *, const wasmtime_val_t *, size_t,
                                    wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->get_self_form_id == nullptr || nresults < 1) {
        const char *msg = "invalid get_self_form_id callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    uint32_t form_id = 0;
    if (!callbacks->get_self_form_id(callbacks->user_data, &form_id)) {
        const char *msg = "get_self_form_id failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = static_cast<int32_t>(form_id);
    return nullptr;
}

wasm_trap_t *hostReadGlobalF32Callback(void *env, wasmtime_caller_t *, const wasmtime_val_t *args,
                                       size_t nargs, wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->read_global_f32 == nullptr || nargs < 1 ||
        nresults < 1 || args[0].kind != WASMTIME_I32) {
        const char *msg = "invalid read_global_f32 callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    float val = 0.0f;
    if (!callbacks->read_global_f32(callbacks->user_data, static_cast<uint32_t>(args[0].of.i32),
                                    &val)) {
        const char *msg = "read_global_f32 failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_F32;
    results[0].of.f32 = val;
    return nullptr;
}

wasm_trap_t *hostGetQuestStageCallback(void *env, wasmtime_caller_t *, const wasmtime_val_t *args,
                                       size_t nargs, wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->get_quest_stage == nullptr || nargs < 1 ||
        nresults < 1 || args[0].kind != WASMTIME_I32) {
        const char *msg = "invalid get_quest_stage callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    int32_t stage = 0;
    if (!callbacks->get_quest_stage(callbacks->user_data, static_cast<uint32_t>(args[0].of.i32),
                                    &stage)) {
        const char *msg = "get_quest_stage failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = stage;
    return nullptr;
}

wasm_trap_t *hostIsQuestStageDoneCallback(void *env, wasmtime_caller_t *,
                                          const wasmtime_val_t *args, size_t nargs,
                                          wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->is_quest_stage_done == nullptr || nargs < 2 ||
        nresults < 1 || args[0].kind != WASMTIME_I32 || args[1].kind != WASMTIME_I32) {
        const char *msg = "invalid is_quest_stage_done callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    bool done = false;
    if (!callbacks->is_quest_stage_done(callbacks->user_data, static_cast<uint32_t>(args[0].of.i32),
                                        args[1].of.i32, &done)) {
        const char *msg = "is_quest_stage_done failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = done ? 1 : 0;
    return nullptr;
}

wasm_trap_t *hostMemberFormIdCallback(void *env, wasmtime_caller_t *, const wasmtime_val_t *args,
                                      size_t nargs, wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->get_member_form_id == nullptr || nargs < 1 ||
        nresults < 1 || args[0].kind != WASMTIME_I32) {
        const char *msg = "invalid get_member_form_id callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    uint32_t form_id = 0;
    if (!callbacks->get_member_form_id(callbacks->user_data, static_cast<uint32_t>(args[0].of.i32),
                                       &form_id)) {
        const char *msg = "get_member_form_id failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = static_cast<int32_t>(form_id);
    return nullptr;
}

wasm_trap_t *hostIsQuestCompletedCallback(void *env, wasmtime_caller_t *,
                                          const wasmtime_val_t *args, size_t nargs,
                                          wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->is_quest_completed == nullptr || nargs < 1 ||
        nresults < 1 || args[0].kind != WASMTIME_I32) {
        const char *msg = "invalid is_quest_completed callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    bool completed = false;
    if (!callbacks->is_quest_completed(callbacks->user_data, static_cast<uint32_t>(args[0].of.i32),
                                       &completed)) {
        const char *msg = "is_quest_completed failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = completed ? 1 : 0;
    return nullptr;
}

wasm_trap_t *hostIsActorOnMountCallback(void *env, wasmtime_caller_t *, const wasmtime_val_t *args,
                                        size_t nargs, wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->is_actor_on_mount == nullptr || nargs < 1 ||
        nresults < 1 || args[0].kind != WASMTIME_I32) {
        const char *msg = "invalid is_actor_on_mount callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    bool on_mount = false;
    if (!callbacks->is_actor_on_mount(callbacks->user_data, static_cast<uint32_t>(args[0].of.i32),
                                      &on_mount)) {
        const char *msg = "is_actor_on_mount failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = on_mount ? 1 : 0;
    return nullptr;
}

wasm_trap_t *hostReadMemberI32Callback(void *env, wasmtime_caller_t *, const wasmtime_val_t *args,
                                       size_t nargs, wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->read_member_i32 == nullptr || nargs < 1 ||
        nresults < 1 || args[0].kind != WASMTIME_I32) {
        const char *msg = "invalid read_member_i32 callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    int32_t val = 0;
    if (!callbacks->read_member_i32(callbacks->user_data, static_cast<uint32_t>(args[0].of.i32),
                                    &val)) {
        const char *msg = "read_member_i32 failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = val;
    return nullptr;
}

wasm_trap_t *hostReadMemberF32Callback(void *env, wasmtime_caller_t *, const wasmtime_val_t *args,
                                       size_t nargs, wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->read_member_f32 == nullptr || nargs < 1 ||
        nresults < 1 || args[0].kind != WASMTIME_I32) {
        const char *msg = "invalid read_member_f32 callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    float val = 0.0f;
    if (!callbacks->read_member_f32(callbacks->user_data, static_cast<uint32_t>(args[0].of.i32),
                                    &val)) {
        const char *msg = "read_member_f32 failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_F32;
    results[0].of.f32 = val;
    return nullptr;
}

wasm_trap_t *hostWriteMemberI32Callback(void *env, wasmtime_caller_t *, const wasmtime_val_t *args,
                                        size_t nargs, wasmtime_val_t *, size_t) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->write_member_i32 == nullptr || nargs < 2 ||
        args[0].kind != WASMTIME_I32 || args[1].kind != WASMTIME_I32) {
        const char *msg = "invalid write_member_i32 callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    if (!callbacks->write_member_i32(callbacks->user_data, static_cast<uint32_t>(args[1].of.i32),
                                     args[0].of.i32)) {
        const char *msg = "write_member_i32 failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    return nullptr;
}

wasm_trap_t *hostWriteMemberF32Callback(void *env, wasmtime_caller_t *, const wasmtime_val_t *args,
                                        size_t nargs, wasmtime_val_t *, size_t) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->write_member_f32 == nullptr || nargs < 2 ||
        args[0].kind != WASMTIME_F32 || args[1].kind != WASMTIME_I32) {
        const char *msg = "invalid write_member_f32 callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    if (!callbacks->write_member_f32(callbacks->user_data, static_cast<uint32_t>(args[1].of.i32),
                                     args[0].of.f32)) {
        const char *msg = "write_member_f32 failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    return nullptr;
}

wasm_trap_t *hostPropGetI32Callback(void *env, wasmtime_caller_t *, const wasmtime_val_t *args,
                                    size_t nargs, wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->prop_get_i32 == nullptr || nargs < 2 || nresults < 1 ||
        args[0].kind != WASMTIME_I32 || args[1].kind != WASMTIME_I32) {
        const char *msg = "invalid prop_get_i32 callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    int32_t val = 0;
    if (!callbacks->prop_get_i32(callbacks->user_data, static_cast<uint32_t>(args[0].of.i32),
                                 static_cast<uint32_t>(args[1].of.i32), &val)) {
        const char *msg = "prop_get_i32 failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = val;
    return nullptr;
}

wasm_trap_t *hostPropGetF32Callback(void *env, wasmtime_caller_t *, const wasmtime_val_t *args,
                                    size_t nargs, wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->prop_get_f32 == nullptr || nargs < 2 || nresults < 1 ||
        args[0].kind != WASMTIME_I32 || args[1].kind != WASMTIME_I32) {
        const char *msg = "invalid prop_get_f32 callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    float val = 0.0f;
    if (!callbacks->prop_get_f32(callbacks->user_data, static_cast<uint32_t>(args[0].of.i32),
                                 static_cast<uint32_t>(args[1].of.i32), &val)) {
        const char *msg = "prop_get_f32 failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_F32;
    results[0].of.f32 = val;
    return nullptr;
}

wasm_trap_t *hostStartQuestCallback(void *env, wasmtime_caller_t *, const wasmtime_val_t *args,
                                    size_t nargs, wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->start_quest == nullptr || nargs < 1 || nresults < 1 ||
        args[0].kind != WASMTIME_I32) {
        const char *msg = "invalid start_quest callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    bool started = false;
    if (!callbacks->start_quest(callbacks->user_data, static_cast<uint32_t>(args[0].of.i32),
                                &started)) {
        const char *msg = "start_quest failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = started ? 1 : 0;
    return nullptr;
}

bool decodeGuestStringSpan(const uint8_t *mem_data, size_t mem_size, uint32_t ptr, uint32_t len,
                           const char *&out_ptr, size_t &out_len) {
    if (len > 4096 || static_cast<size_t>(ptr) + len > mem_size) {
        return false;
    }
    out_ptr = reinterpret_cast<const char *>(mem_data + ptr);
    out_len = len;
    return true;
}

bool decodeNativeArgs(const uint8_t *mem_data, size_t mem_size, uint32_t args_ptr,
                      uint32_t arg_count, std::vector<PreparedGuest::NativeArg> &out_args) {
    if (arg_count > 32) {
        return false;
    }
    const size_t byte_size = static_cast<size_t>(arg_count) * 16;
    if (static_cast<size_t>(args_ptr) + byte_size > mem_size) {
        return false;
    }
    out_args.clear();
    out_args.reserve(arg_count);
    for (uint32_t i = 0; i < arg_count; ++i) {
        const size_t base = static_cast<size_t>(args_ptr) + static_cast<size_t>(i) * 16;
        uint32_t kind_raw = 0;
        uint32_t w1 = 0;
        uint32_t w2 = 0;
        std::memcpy(&kind_raw, mem_data + base, sizeof(uint32_t));
        std::memcpy(&w1, mem_data + base + 4, sizeof(uint32_t));
        std::memcpy(&w2, mem_data + base + 8, sizeof(uint32_t));
        if (kind_raw > static_cast<uint32_t>(PreparedGuest::NativeArg::Kind::Array)) {
            return false;
        }
        PreparedGuest::NativeArg arg{};
        arg.kind = static_cast<PreparedGuest::NativeArg::Kind>(kind_raw);
        arg.raw_bits = w1;
        if (arg.kind == PreparedGuest::NativeArg::Kind::String) {
            if (!decodeGuestStringSpan(mem_data, mem_size, w1, w2, arg.str_ptr, arg.str_len)) {
                return false;
            }
        }
        out_args.push_back(arg);
    }
    return true;
}

bool toScalarKind(uint32_t raw_kind, PreparedGuest::ScalarKind &out_kind) {
    if (raw_kind > static_cast<uint32_t>(PreparedGuest::ScalarKind::Array)) {
        return false;
    }
    out_kind = static_cast<PreparedGuest::ScalarKind>(raw_kind);
    return true;
}

wasm_trap_t *allocGuestStringHandle(wasmtime_caller_t *caller, std::string_view text,
                                    int32_t &out_handle);

wasm_trap_t *hostCallNativeStaticCallback(void *env, wasmtime_caller_t *caller,
                                          const wasmtime_val_t *args, size_t nargs,
                                          wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || nargs < 7 || nresults < 1) {
        const char *msg = "invalid call_native_static callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    for (size_t i = 0; i < 7; ++i) {
        if (args[i].kind != WASMTIME_I32) {
            const char *msg = "invalid call_native_static arg type";
            return wasmtime_trap_new(msg, std::strlen(msg));
        }
    }
    wasmtime_extern_t mem_ext{};
    if (!wasmtime_caller_export_get(caller, "memory", 6, &mem_ext) ||
        mem_ext.kind != WASMTIME_EXTERN_MEMORY) {
        wasmtime_extern_delete(&mem_ext);
        const char *msg = "missing guest memory for call_native_static";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    auto *context = wasmtime_caller_context(caller);
    const uint8_t *mem_data = wasmtime_memory_data(context, &mem_ext.of.memory);
    const size_t mem_size = wasmtime_memory_data_size(context, &mem_ext.of.memory);

    const char *class_ptr = nullptr;
    size_t class_len = 0;
    const char *fn_ptr = nullptr;
    size_t fn_len = 0;
    std::vector<PreparedGuest::NativeArg> native_args;
    PreparedGuest::ScalarKind ret_kind = PreparedGuest::ScalarKind::None;
    const bool valid =
        decodeGuestStringSpan(mem_data, mem_size, static_cast<uint32_t>(args[0].of.i32),
                              static_cast<uint32_t>(args[1].of.i32), class_ptr, class_len) &&
        decodeGuestStringSpan(mem_data, mem_size, static_cast<uint32_t>(args[2].of.i32),
                              static_cast<uint32_t>(args[3].of.i32), fn_ptr, fn_len) &&
        decodeNativeArgs(mem_data, mem_size, static_cast<uint32_t>(args[4].of.i32),
                         static_cast<uint32_t>(args[5].of.i32), native_args) &&
        toScalarKind(static_cast<uint32_t>(args[6].of.i32), ret_kind);
    if (!valid) {
        wasmtime_extern_delete(&mem_ext);
        const char *msg = "invalid call_native_static memory bounds";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }

    if (ret_kind == PreparedGuest::ScalarKind::String) {
        if (callbacks->call_native_static_str == nullptr) {
            wasmtime_extern_delete(&mem_ext);
            const char *msg = "missing call_native_static_str callback";
            return wasmtime_trap_new(msg, std::strlen(msg));
        }
        char buf[4096]{};
        size_t len = 0;
        const bool ok =
            callbacks->call_native_static_str(callbacks->user_data, class_ptr, class_len, fn_ptr,
                                              fn_len, native_args, buf, sizeof(buf), &len);
        wasmtime_extern_delete(&mem_ext);
        if (!ok || len > sizeof(buf)) {
            const char *msg = "call_native_static_str failed";
            return wasmtime_trap_new(msg, std::strlen(msg));
        }
        int32_t handle = 0;
        if (auto *trap = allocGuestStringHandle(caller, std::string_view(buf, len), handle)) {
            return trap;
        }
        results[0].kind = WASMTIME_I32;
        results[0].of.i32 = handle;
        return nullptr;
    }

    if (callbacks->call_native_static == nullptr) {
        wasmtime_extern_delete(&mem_ext);
        const char *msg = "missing call_native_static callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    uint32_t out_raw_bits = 0;
    const bool ok =
        callbacks->call_native_static(callbacks->user_data, class_ptr, class_len, fn_ptr, fn_len,
                                      native_args, ret_kind, &out_raw_bits);
    wasmtime_extern_delete(&mem_ext);
    if (!ok) {
        const char *msg = "call_native_static failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = static_cast<int32_t>(out_raw_bits);
    return nullptr;
}

wasm_trap_t *hostCallNativeMethodCallback(void *env, wasmtime_caller_t *caller,
                                          const wasmtime_val_t *args, size_t nargs,
                                          wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->call_native_method == nullptr || nargs < 7 ||
        nresults < 1) {
        const char *msg = "invalid call_native_method callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    for (size_t i = 0; i < 7; ++i) {
        if (args[i].kind != WASMTIME_I32) {
            const char *msg = "invalid call_native_method arg type";
            return wasmtime_trap_new(msg, std::strlen(msg));
        }
    }
    wasmtime_extern_t mem_ext{};
    if (!wasmtime_caller_export_get(caller, "memory", 6, &mem_ext) ||
        mem_ext.kind != WASMTIME_EXTERN_MEMORY) {
        wasmtime_extern_delete(&mem_ext);
        const char *msg = "missing guest memory for call_native_method";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    auto *context = wasmtime_caller_context(caller);
    const uint8_t *mem_data = wasmtime_memory_data(context, &mem_ext.of.memory);
    const size_t mem_size = wasmtime_memory_data_size(context, &mem_ext.of.memory);

    const char *fn_ptr = nullptr;
    size_t fn_len = 0;
    std::vector<PreparedGuest::NativeArg> native_args;
    PreparedGuest::ScalarKind ret_kind = PreparedGuest::ScalarKind::None;
    const bool valid =
        decodeGuestStringSpan(mem_data, mem_size, static_cast<uint32_t>(args[2].of.i32),
                              static_cast<uint32_t>(args[3].of.i32), fn_ptr, fn_len) &&
        decodeNativeArgs(mem_data, mem_size, static_cast<uint32_t>(args[4].of.i32),
                         static_cast<uint32_t>(args[5].of.i32), native_args) &&
        toScalarKind(static_cast<uint32_t>(args[6].of.i32), ret_kind);
    if (!valid) {
        wasmtime_extern_delete(&mem_ext);
        const char *msg = "invalid call_native_method memory bounds";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }

    if (ret_kind == PreparedGuest::ScalarKind::String) {
        if (callbacks->call_native_method_str == nullptr) {
            wasmtime_extern_delete(&mem_ext);
            const char *msg = "missing call_native_method_str callback";
            return wasmtime_trap_new(msg, std::strlen(msg));
        }
        char buf[4096]{};
        size_t len = 0;
        const bool ok = callbacks->call_native_method_str(
            callbacks->user_data, args[0].of.i32, static_cast<uint32_t>(args[1].of.i32), fn_ptr,
            fn_len, native_args, buf, sizeof(buf), &len);
        wasmtime_extern_delete(&mem_ext);
        if (!ok || len > sizeof(buf)) {
            const char *msg = "call_native_method_str failed";
            return wasmtime_trap_new(msg, std::strlen(msg));
        }
        int32_t handle = 0;
        if (auto *trap = allocGuestStringHandle(caller, std::string_view(buf, len), handle)) {
            return trap;
        }
        results[0].kind = WASMTIME_I32;
        results[0].of.i32 = handle;
        return nullptr;
    }

    if (callbacks->call_native_method == nullptr) {
        wasmtime_extern_delete(&mem_ext);
        const char *msg = "missing call_native_method callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    uint32_t out_raw_bits = 0;
    const bool ok = callbacks->call_native_method(callbacks->user_data, args[0].of.i32,
                                                  static_cast<uint32_t>(args[1].of.i32), fn_ptr,
                                                  fn_len, native_args, ret_kind, &out_raw_bits);
    wasmtime_extern_delete(&mem_ext);
    if (!ok) {
        const char *msg = "call_native_method failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = static_cast<int32_t>(out_raw_bits);
    return nullptr;
}

std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> make7I32To1I32Type() {
    wasm_valtype_t *params[7];
    for (int i = 0; i < 7; ++i) {
        params[i] = wasm_valtype_new_i32();
    }
    wasm_valtype_t *results[1] = {wasm_valtype_new_i32()};
    wasm_valtype_vec_t params_vec{};
    wasm_valtype_vec_t results_vec{};
    wasm_valtype_vec_new(&params_vec, 7, params);
    wasm_valtype_vec_new(&results_vec, 1, results);
    std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
        wasm_functype_new(&params_vec, &results_vec), wasm_functype_delete};
    wasm_valtype_vec_delete(&params_vec);
    wasm_valtype_vec_delete(&results_vec);
    return ty;
}

bool unpackPackedString(const uint8_t *mem_data, size_t mem_size, int32_t handle,
                        std::string_view &out) {
    const auto u = static_cast<uint32_t>(handle);
    const uint32_t ptr = (u >> 16U) & 0xFFFFU;
    const uint32_t len = u & 0xFFFFU;
    if (len == 0) {
        out = {};
        return true;
    }
    if (static_cast<size_t>(ptr) + len > mem_size) {
        return false;
    }
    out = std::string_view(reinterpret_cast<const char *>(mem_data + ptr), len);
    return true;
}

const char *allocGuestStringInMemory(wasmtime_context_t *context, const wasmtime_memory_t *mem,
                                     std::string_view text, int32_t &out_handle) {
    if (text.empty()) {
        out_handle = 0;
        return nullptr;
    }
    if (text.size() > 0xFFFFU) {
        return "guest string too long";
    }
    uint8_t *mem_data = wasmtime_memory_data(context, mem);
    const size_t mem_size = wasmtime_memory_data_size(context, mem);
    constexpr uint32_t kCursorOffset = 1024;
    constexpr uint32_t kHeapBase = 32768;
    if (kCursorOffset + 4 > mem_size) {
        return "guest memory too small for string heap";
    }
    uint32_t cursor = 0;
    std::memcpy(&cursor, mem_data + kCursorOffset, sizeof(cursor));
    if (cursor < kHeapBase) {
        cursor = kHeapBase;
    }
    if (static_cast<size_t>(cursor) + text.size() > mem_size || cursor > 0xFFFFU) {
        return "guest string heap exhausted";
    }
    std::memcpy(mem_data + cursor, text.data(), text.size());
    const uint32_t next_cursor = cursor + static_cast<uint32_t>(text.size());
    std::memcpy(mem_data + kCursorOffset, &next_cursor, sizeof(next_cursor));
    out_handle = static_cast<int32_t>((cursor << 16U) | static_cast<uint32_t>(text.size()));
    return nullptr;
}

wasm_trap_t *allocGuestStringHandle(wasmtime_caller_t *caller, std::string_view text,
                                    int32_t &out_handle) {
    if (text.empty()) {
        out_handle = 0;
        return nullptr;
    }
    wasmtime_extern_t mem_ext{};
    if (!wasmtime_caller_export_get(caller, "memory", 6, &mem_ext) ||
        mem_ext.kind != WASMTIME_EXTERN_MEMORY) {
        wasmtime_extern_delete(&mem_ext);
        const char *msg = "missing guest memory for string allocation";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    auto *context = wasmtime_caller_context(caller);
    const char *err = allocGuestStringInMemory(context, &mem_ext.of.memory, text, out_handle);
    wasmtime_extern_delete(&mem_ext);
    if (err != nullptr) {
        return wasmtime_trap_new(err, std::strlen(err));
    }
    return nullptr;
}

wasm_trap_t *hostStrEqCallback(void *, wasmtime_caller_t *caller, const wasmtime_val_t *args,
                               size_t nargs, wasmtime_val_t *results, size_t nresults) {
    if (nargs < 2 || nresults < 1 || args[0].kind != WASMTIME_I32 || args[1].kind != WASMTIME_I32) {
        const char *msg = "invalid host_str_eq args";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    wasmtime_extern_t mem_ext{};
    if (!wasmtime_caller_export_get(caller, "memory", 6, &mem_ext) ||
        mem_ext.kind != WASMTIME_EXTERN_MEMORY) {
        wasmtime_extern_delete(&mem_ext);
        const char *msg = "missing guest memory for host_str_eq";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    auto *context = wasmtime_caller_context(caller);
    const uint8_t *mem_data = wasmtime_memory_data(context, &mem_ext.of.memory);
    const size_t mem_size = wasmtime_memory_data_size(context, &mem_ext.of.memory);
    std::string_view s0;
    std::string_view s1;
    const bool ok = unpackPackedString(mem_data, mem_size, args[0].of.i32, s0) &&
                    unpackPackedString(mem_data, mem_size, args[1].of.i32, s1);
    bool equal = false;
    if (ok && s0.size() == s1.size()) {
        equal = true;
        for (size_t i = 0; i < s0.size(); ++i) {
            const auto c0 = static_cast<unsigned char>(s0[i]);
            const auto c1 = static_cast<unsigned char>(s1[i]);
            if (std::tolower(c0) != std::tolower(c1)) {
                equal = false;
                break;
            }
        }
    }
    wasmtime_extern_delete(&mem_ext);
    if (!ok) {
        const char *msg = "invalid string handle in host_str_eq";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = equal ? 1 : 0;
    return nullptr;
}

wasm_trap_t *hostStrCatCallback(void *, wasmtime_caller_t *caller, const wasmtime_val_t *args,
                                size_t nargs, wasmtime_val_t *results, size_t nresults) {
    if (nargs < 2 || nresults < 1 || args[0].kind != WASMTIME_I32 || args[1].kind != WASMTIME_I32) {
        const char *msg = "invalid host_strcat args";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    wasmtime_extern_t mem_ext{};
    if (!wasmtime_caller_export_get(caller, "memory", 6, &mem_ext) ||
        mem_ext.kind != WASMTIME_EXTERN_MEMORY) {
        wasmtime_extern_delete(&mem_ext);
        const char *msg = "missing guest memory for host_strcat";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    auto *context = wasmtime_caller_context(caller);
    const uint8_t *mem_data = wasmtime_memory_data(context, &mem_ext.of.memory);
    const size_t mem_size = wasmtime_memory_data_size(context, &mem_ext.of.memory);
    std::string_view s0;
    std::string_view s1;
    const bool ok = unpackPackedString(mem_data, mem_size, args[0].of.i32, s0) &&
                    unpackPackedString(mem_data, mem_size, args[1].of.i32, s1);
    std::string combined;
    if (ok) {
        combined.reserve(s0.size() + s1.size());
        combined.append(s0);
        combined.append(s1);
    }
    wasmtime_extern_delete(&mem_ext);
    if (!ok) {
        const char *msg = "invalid string handle in host_strcat";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    int32_t handle = 0;
    if (auto *trap = allocGuestStringHandle(caller, combined, handle)) {
        return trap;
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = handle;
    return nullptr;
}

wasm_trap_t *hostI32ToStrCallback(void *, wasmtime_caller_t *caller, const wasmtime_val_t *args,
                                  size_t nargs, wasmtime_val_t *results, size_t nresults) {
    if (nargs < 1 || nresults < 1 || args[0].kind != WASMTIME_I32) {
        const char *msg = "invalid host_i32_to_str args";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    char buf[32]{};
    const int n = std::snprintf(buf, sizeof(buf), "%d", args[0].of.i32);
    int32_t handle = 0;
    if (auto *trap = allocGuestStringHandle(caller, std::string_view(buf, n > 0 ? n : 0), handle)) {
        return trap;
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = handle;
    return nullptr;
}

wasm_trap_t *hostF32ToStrCallback(void *, wasmtime_caller_t *caller, const wasmtime_val_t *args,
                                  size_t nargs, wasmtime_val_t *results, size_t nresults) {
    if (nargs < 1 || nresults < 1 || args[0].kind != WASMTIME_F32) {
        const char *msg = "invalid host_f32_to_str args";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    char buf[48]{};
    const int n = std::snprintf(buf, sizeof(buf), "%f", static_cast<double>(args[0].of.f32));
    int32_t handle = 0;
    if (auto *trap = allocGuestStringHandle(caller, std::string_view(buf, n > 0 ? n : 0), handle)) {
        return trap;
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = handle;
    return nullptr;
}

wasm_trap_t *hostPropGetStrCallback(void *env, wasmtime_caller_t *caller,
                                    const wasmtime_val_t *args, size_t nargs,
                                    wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->prop_get_str == nullptr || nargs < 2 || nresults < 1 ||
        args[0].kind != WASMTIME_I32 || args[1].kind != WASMTIME_I32) {
        const char *msg = "invalid prop_get_str callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    char buf[4096]{};
    size_t len = 0;
    if (!callbacks->prop_get_str(callbacks->user_data, static_cast<uint32_t>(args[0].of.i32),
                                 static_cast<uint32_t>(args[1].of.i32), buf, sizeof(buf), &len) ||
        len > sizeof(buf)) {
        const char *msg = "prop_get_str failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    int32_t handle = 0;
    if (auto *trap = allocGuestStringHandle(caller, std::string_view(buf, len), handle)) {
        return trap;
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = handle;
    return nullptr;
}

wasm_trap_t *hostReadMemberStrCallback(void *env, wasmtime_caller_t *caller,
                                       const wasmtime_val_t *args, size_t nargs,
                                       wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->read_member_str == nullptr || nargs < 1 ||
        nresults < 1 || args[0].kind != WASMTIME_I32) {
        const char *msg = "invalid read_member_str callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    char buf[4096]{};
    size_t len = 0;
    if (!callbacks->read_member_str(callbacks->user_data, static_cast<uint32_t>(args[0].of.i32),
                                    buf, sizeof(buf), &len) ||
        len > sizeof(buf)) {
        const char *msg = "read_member_str failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    int32_t handle = 0;
    if (auto *trap = allocGuestStringHandle(caller, std::string_view(buf, len), handle)) {
        return trap;
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = handle;
    return nullptr;
}

wasm_trap_t *hostArrayCreateCallback(void *env, wasmtime_caller_t *, const wasmtime_val_t *args,
                                     size_t nargs, wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->array_create == nullptr || nargs < 2 || nresults < 1 ||
        args[0].kind != WASMTIME_I32 || args[1].kind != WASMTIME_I32) {
        const char *msg = "invalid array_create callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    int32_t handle = 0;
    if (!callbacks->array_create(callbacks->user_data, static_cast<uint32_t>(args[0].of.i32),
                                 args[1].of.i32, &handle)) {
        const char *msg = "array_create failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = handle;
    return nullptr;
}

wasm_trap_t *hostArrayLengthCallback(void *env, wasmtime_caller_t *, const wasmtime_val_t *args,
                                     size_t nargs, wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->array_length == nullptr || nargs < 1 || nresults < 1 ||
        args[0].kind != WASMTIME_I32) {
        const char *msg = "invalid array_length callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    int32_t len = 0;
    if (!callbacks->array_length(callbacks->user_data, args[0].of.i32, &len)) {
        const char *msg = "array_length failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = len;
    return nullptr;
}

wasm_trap_t *hostArrayGetI32Callback(void *env, wasmtime_caller_t *, const wasmtime_val_t *args,
                                     size_t nargs, wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    PreparedGuest::ScalarKind elem_kind = PreparedGuest::ScalarKind::Int;
    if (callbacks == nullptr || callbacks->array_get == nullptr || nargs < 3 || nresults < 1 ||
        args[0].kind != WASMTIME_I32 || args[1].kind != WASMTIME_I32 ||
        args[2].kind != WASMTIME_I32 ||
        !toScalarKind(static_cast<uint32_t>(args[2].of.i32), elem_kind)) {
        const char *msg = "invalid array_get callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    uint32_t bits = 0;
    if (!callbacks->array_get(callbacks->user_data, args[0].of.i32, args[1].of.i32, elem_kind,
                              &bits)) {
        const char *msg = "array_get failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = static_cast<int32_t>(bits);
    return nullptr;
}

wasm_trap_t *hostArrayGetStrCallback(void *env, wasmtime_caller_t *caller,
                                     const wasmtime_val_t *args, size_t nargs,
                                     wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->array_get_str == nullptr || nargs < 2 || nresults < 1 ||
        args[0].kind != WASMTIME_I32 || args[1].kind != WASMTIME_I32) {
        const char *msg = "invalid array_get_str callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    char buf[4096]{};
    size_t len = 0;
    if (!callbacks->array_get_str(callbacks->user_data, args[0].of.i32, args[1].of.i32, buf,
                                  sizeof(buf), &len) ||
        len > sizeof(buf)) {
        const char *msg = "array_get_str failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    int32_t handle = 0;
    if (auto *trap = allocGuestStringHandle(caller, std::string_view(buf, len), handle)) {
        return trap;
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = handle;
    return nullptr;
}

wasm_trap_t *hostArraySetI32Callback(void *env, wasmtime_caller_t *, const wasmtime_val_t *args,
                                     size_t nargs, wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    PreparedGuest::ScalarKind elem_kind = PreparedGuest::ScalarKind::Int;
    if (callbacks == nullptr || callbacks->array_set == nullptr || nargs < 4 || nresults < 1 ||
        args[0].kind != WASMTIME_I32 || args[1].kind != WASMTIME_I32 ||
        args[2].kind != WASMTIME_I32 || args[3].kind != WASMTIME_I32 ||
        !toScalarKind(static_cast<uint32_t>(args[2].of.i32), elem_kind)) {
        const char *msg = "invalid array_set callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    if (!callbacks->array_set(callbacks->user_data, args[0].of.i32, args[1].of.i32, elem_kind,
                              static_cast<uint32_t>(args[3].of.i32))) {
        const char *msg = "array_set failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = 1;
    return nullptr;
}

wasm_trap_t *hostArrayFindCallback(void *env, wasmtime_caller_t *, const wasmtime_val_t *args,
                                   size_t nargs, wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    PreparedGuest::ScalarKind elem_kind = PreparedGuest::ScalarKind::Int;
    if (callbacks == nullptr || callbacks->array_find == nullptr || nargs < 5 || nresults < 1 ||
        args[0].kind != WASMTIME_I32 || args[1].kind != WASMTIME_I32 ||
        args[2].kind != WASMTIME_I32 || args[3].kind != WASMTIME_I32 ||
        args[4].kind != WASMTIME_I32 ||
        !toScalarKind(static_cast<uint32_t>(args[1].of.i32), elem_kind)) {
        const char *msg = "invalid array_find callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    int32_t found = -1;
    if (!callbacks->array_find(callbacks->user_data, args[0].of.i32, elem_kind,
                               static_cast<uint32_t>(args[2].of.i32), args[3].of.i32,
                               args[4].of.i32 != 0, &found)) {
        const char *msg = "array_find failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = found;
    return nullptr;
}

wasm_trap_t *hostArrayFindStrCallback(void *env, wasmtime_caller_t *caller,
                                      const wasmtime_val_t *args, size_t nargs,
                                      wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->array_find_str == nullptr || nargs < 5 || nresults < 1 ||
        args[0].kind != WASMTIME_I32 || args[1].kind != WASMTIME_I32 ||
        args[2].kind != WASMTIME_I32 || args[3].kind != WASMTIME_I32 ||
        args[4].kind != WASMTIME_I32) {
        const char *msg = "invalid array_find_str callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    wasmtime_extern_t mem_ext{};
    if (!wasmtime_caller_export_get(caller, "memory", 6, &mem_ext) ||
        mem_ext.kind != WASMTIME_EXTERN_MEMORY) {
        wasmtime_extern_delete(&mem_ext);
        const char *msg = "missing guest memory for array_find_str";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    auto *context = wasmtime_caller_context(caller);
    const uint8_t *mem_data = wasmtime_memory_data(context, &mem_ext.of.memory);
    const size_t mem_size = wasmtime_memory_data_size(context, &mem_ext.of.memory);
    const char *str_ptr = nullptr;
    size_t str_len = 0;
    const bool valid =
        decodeGuestStringSpan(mem_data, mem_size, static_cast<uint32_t>(args[1].of.i32),
                              static_cast<uint32_t>(args[2].of.i32), str_ptr, str_len);
    int32_t found = -1;
    const bool ok =
        valid && callbacks->array_find_str(callbacks->user_data, args[0].of.i32, str_ptr, str_len,
                                           args[3].of.i32, args[4].of.i32 != 0, &found);
    wasmtime_extern_delete(&mem_ext);
    if (!ok) {
        const char *msg = "array_find_str failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = found;
    return nullptr;
}

wasm_trap_t *hostObjToStrCallback(void *env, wasmtime_caller_t *caller, const wasmtime_val_t *args,
                                  size_t nargs, wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->obj_to_str == nullptr || nargs < 1 || nresults < 1 ||
        args[0].kind != WASMTIME_I32) {
        const char *msg = "invalid obj_to_str callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    char buf[1024]{};
    size_t len = 0;
    if (!callbacks->obj_to_str(callbacks->user_data, args[0].of.i32, buf, sizeof(buf), &len) ||
        len > sizeof(buf)) {
        const char *msg = "obj_to_str failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    int32_t handle = 0;
    if (auto *trap = allocGuestStringHandle(caller, std::string_view(buf, len), handle)) {
        return trap;
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = handle;
    return nullptr;
}

wasm_trap_t *hostObjCastCallback(void *env, wasmtime_caller_t *caller, const wasmtime_val_t *args,
                                 size_t nargs, wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->obj_cast == nullptr || nargs < 3 || nresults < 1 ||
        args[0].kind != WASMTIME_I32 || args[1].kind != WASMTIME_I32 ||
        args[2].kind != WASMTIME_I32) {
        const char *msg = "invalid obj_cast callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    wasmtime_extern_t mem_ext{};
    if (!wasmtime_caller_export_get(caller, "memory", 6, &mem_ext) ||
        mem_ext.kind != WASMTIME_EXTERN_MEMORY) {
        wasmtime_extern_delete(&mem_ext);
        const char *msg = "missing guest memory for obj_cast";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    auto *context = wasmtime_caller_context(caller);
    const uint8_t *mem_data = wasmtime_memory_data(context, &mem_ext.of.memory);
    const size_t mem_size = wasmtime_memory_data_size(context, &mem_ext.of.memory);
    const char *type_ptr = nullptr;
    size_t type_len = 0;
    const bool valid =
        decodeGuestStringSpan(mem_data, mem_size, static_cast<uint32_t>(args[1].of.i32),
                              static_cast<uint32_t>(args[2].of.i32), type_ptr, type_len);
    int32_t out_handle = 0;
    const bool ok = valid && callbacks->obj_cast(callbacks->user_data, args[0].of.i32, type_ptr,
                                                 type_len, &out_handle);
    wasmtime_extern_delete(&mem_ext);
    if (!ok) {
        const char *msg = "obj_cast failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = out_handle;
    return nullptr;
}

wasm_trap_t *hostReadMemberObjCallback(void *env, wasmtime_caller_t *, const wasmtime_val_t *args,
                                       size_t nargs, wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->read_member_obj == nullptr || nargs < 1 ||
        nresults < 1 || args[0].kind != WASMTIME_I32) {
        const char *msg = "invalid read_member_obj callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    int32_t handle = 0;
    if (!callbacks->read_member_obj(callbacks->user_data, static_cast<uint32_t>(args[0].of.i32),
                                    &handle)) {
        const char *msg = "read_member_obj failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = handle;
    return nullptr;
}

wasm_trap_t *hostWriteMemberObjCallback(void *env, wasmtime_caller_t *, const wasmtime_val_t *args,
                                        size_t nargs, wasmtime_val_t *, size_t) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->write_member_obj == nullptr || nargs < 2 ||
        args[0].kind != WASMTIME_I32 || args[1].kind != WASMTIME_I32) {
        const char *msg = "invalid write_member_obj callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    if (!callbacks->write_member_obj(callbacks->user_data, static_cast<uint32_t>(args[0].of.i32),
                                     args[1].of.i32)) {
        const char *msg = "write_member_obj failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    return nullptr;
}

wasm_trap_t *hostWriteMemberArrCallback(void *env, wasmtime_caller_t *, const wasmtime_val_t *args,
                                        size_t nargs, wasmtime_val_t *, size_t) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->write_member_arr == nullptr || nargs < 2 ||
        args[0].kind != WASMTIME_I32 || args[1].kind != WASMTIME_I32) {
        const char *msg = "invalid write_member_arr callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    if (!callbacks->write_member_arr(callbacks->user_data, static_cast<uint32_t>(args[0].of.i32),
                                     args[1].of.i32)) {
        const char *msg = "write_member_arr failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    return nullptr;
}

wasm_trap_t *hostWriteMemberStrCallback(void *env, wasmtime_caller_t *caller,
                                        const wasmtime_val_t *args, size_t nargs, wasmtime_val_t *,
                                        size_t) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->write_member_str == nullptr || nargs < 2 ||
        args[0].kind != WASMTIME_I32 || args[1].kind != WASMTIME_I32) {
        const char *msg = "invalid write_member_str callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    wasmtime_extern_t mem_ext{};
    if (!wasmtime_caller_export_get(caller, "memory", 6, &mem_ext) ||
        mem_ext.kind != WASMTIME_EXTERN_MEMORY) {
        wasmtime_extern_delete(&mem_ext);
        const char *msg = "missing guest memory for write_member_str";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    auto *context = wasmtime_caller_context(caller);
    const uint8_t *mem_data = wasmtime_memory_data(context, &mem_ext.of.memory);
    const size_t mem_size = wasmtime_memory_data_size(context, &mem_ext.of.memory);
    std::string_view str;
    const bool valid = unpackPackedString(mem_data, mem_size, args[1].of.i32, str);
    const bool ok = valid && callbacks->write_member_str(callbacks->user_data,
                                                         static_cast<uint32_t>(args[0].of.i32),
                                                         str.data(), str.size());
    wasmtime_extern_delete(&mem_ext);
    if (!ok) {
        const char *msg = "write_member_str failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    return nullptr;
}

wasm_trap_t *hostPropGetObjCallback(void *env, wasmtime_caller_t *, const wasmtime_val_t *args,
                                    size_t nargs, wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->prop_get_obj == nullptr || nargs < 2 || nresults < 1 ||
        args[0].kind != WASMTIME_I32 || args[1].kind != WASMTIME_I32) {
        const char *msg = "invalid prop_get_obj callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    int32_t out_handle = 0;
    if (!callbacks->prop_get_obj(callbacks->user_data, static_cast<uint32_t>(args[0].of.i32),
                                 static_cast<uint32_t>(args[1].of.i32), &out_handle)) {
        const char *msg = "prop_get_obj failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = out_handle;
    return nullptr;
}

wasm_trap_t *hostPropSetCallback(void *env, wasmtime_caller_t *caller, const wasmtime_val_t *args,
                                 size_t nargs, wasmtime_val_t *, size_t) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    PreparedGuest::ScalarKind val_kind = PreparedGuest::ScalarKind::Int;
    if (callbacks == nullptr || callbacks->prop_set == nullptr || nargs < 6 ||
        args[0].kind != WASMTIME_I32 || args[1].kind != WASMTIME_I32 ||
        args[2].kind != WASMTIME_I32 || args[3].kind != WASMTIME_I32 ||
        args[4].kind != WASMTIME_I32 || args[5].kind != WASMTIME_I32 ||
        !toScalarKind(static_cast<uint32_t>(args[3].of.i32), val_kind)) {
        const char *msg = "invalid prop_set callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    wasmtime_extern_t mem_ext{};
    if (!wasmtime_caller_export_get(caller, "memory", 6, &mem_ext) ||
        mem_ext.kind != WASMTIME_EXTERN_MEMORY) {
        wasmtime_extern_delete(&mem_ext);
        const char *msg = "missing guest memory for prop_set";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    auto *context = wasmtime_caller_context(caller);
    const uint8_t *mem_data = wasmtime_memory_data(context, &mem_ext.of.memory);
    const size_t mem_size = wasmtime_memory_data_size(context, &mem_ext.of.memory);
    const char *prop_ptr = nullptr;
    size_t prop_len = 0;
    bool valid = decodeGuestStringSpan(mem_data, mem_size, static_cast<uint32_t>(args[1].of.i32),
                                       static_cast<uint32_t>(args[2].of.i32), prop_ptr, prop_len);
    const char *str_ptr = nullptr;
    size_t str_len = 0;
    if (valid && val_kind == PreparedGuest::ScalarKind::String) {
        valid = decodeGuestStringSpan(mem_data, mem_size, static_cast<uint32_t>(args[4].of.i32),
                                      static_cast<uint32_t>(args[5].of.i32), str_ptr, str_len);
    }
    const bool ok = valid && callbacks->prop_set(
                                 callbacks->user_data, args[0].of.i32, prop_ptr, prop_len, val_kind,
                                 static_cast<uint32_t>(args[4].of.i32), str_ptr, str_len);
    wasmtime_extern_delete(&mem_ext);
    if (!ok) {
        const char *msg = "prop_set failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    return nullptr;
}

wasm_trap_t *hostSuspendCallCallback(void *env, wasmtime_caller_t *caller,
                                     const wasmtime_val_t *args, size_t nargs, wasmtime_val_t *,
                                     size_t) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->suspend_call == nullptr || nargs < 11) {
        const char *msg = "invalid suspend_call callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    for (size_t i = 0; i < 11; ++i) {
        if (args[i].kind != WASMTIME_I32) {
            const char *msg = "invalid suspend_call arg type";
            return wasmtime_trap_new(msg, std::strlen(msg));
        }
    }
    wasmtime_extern_t mem_ext{};
    if (!wasmtime_caller_export_get(caller, "memory", 6, &mem_ext) ||
        mem_ext.kind != WASMTIME_EXTERN_MEMORY) {
        wasmtime_extern_delete(&mem_ext);
        const char *msg = "missing guest memory for suspend_call";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    auto *context = wasmtime_caller_context(caller);
    const uint8_t *mem_data = wasmtime_memory_data(context, &mem_ext.of.memory);
    const size_t mem_size = wasmtime_memory_data_size(context, &mem_ext.of.memory);

    const char *class_ptr = nullptr;
    size_t class_len = 0;
    const char *fn_ptr = nullptr;
    size_t fn_len = 0;
    std::vector<PreparedGuest::NativeArg> native_args;
    PreparedGuest::ScalarKind ret_kind = PreparedGuest::ScalarKind::None;
    const bool valid =
        decodeGuestStringSpan(mem_data, mem_size, static_cast<uint32_t>(args[3].of.i32),
                              static_cast<uint32_t>(args[4].of.i32), class_ptr, class_len) &&
        decodeGuestStringSpan(mem_data, mem_size, static_cast<uint32_t>(args[5].of.i32),
                              static_cast<uint32_t>(args[6].of.i32), fn_ptr, fn_len) &&
        decodeNativeArgs(mem_data, mem_size, static_cast<uint32_t>(args[7].of.i32),
                         static_cast<uint32_t>(args[8].of.i32), native_args) &&
        toScalarKind(static_cast<uint32_t>(args[9].of.i32), ret_kind);
    const bool ok = valid && callbacks->suspend_call(
                                 callbacks->user_data, args[0].of.i32 != 0, args[1].of.i32,
                                 static_cast<uint32_t>(args[2].of.i32), class_ptr, class_len,
                                 fn_ptr, fn_len, native_args, ret_kind, args[10].of.i32);
    wasmtime_extern_delete(&mem_ext);
    if (!ok) {
        const char *msg = "suspend_call failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    return nullptr;
}

wasm_trap_t *hostArraySetStrCallback(void *env, wasmtime_caller_t *caller,
                                     const wasmtime_val_t *args, size_t nargs,
                                     wasmtime_val_t *results, size_t nresults) {
    const auto *callbacks = static_cast<const PreparedGuest::HostCallbacks *>(env);
    if (callbacks == nullptr || callbacks->array_set_str == nullptr || nargs < 4 || nresults < 1 ||
        args[0].kind != WASMTIME_I32 || args[1].kind != WASMTIME_I32 ||
        args[2].kind != WASMTIME_I32 || args[3].kind != WASMTIME_I32) {
        const char *msg = "invalid array_set_str callback";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    wasmtime_extern_t mem_ext{};
    if (!wasmtime_caller_export_get(caller, "memory", 6, &mem_ext) ||
        mem_ext.kind != WASMTIME_EXTERN_MEMORY) {
        wasmtime_extern_delete(&mem_ext);
        const char *msg = "missing guest memory for array_set_str";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    auto *context = wasmtime_caller_context(caller);
    const uint8_t *mem_data = wasmtime_memory_data(context, &mem_ext.of.memory);
    const size_t mem_size = wasmtime_memory_data_size(context, &mem_ext.of.memory);
    const char *str_ptr = nullptr;
    size_t str_len = 0;
    const bool valid =
        decodeGuestStringSpan(mem_data, mem_size, static_cast<uint32_t>(args[2].of.i32),
                              static_cast<uint32_t>(args[3].of.i32), str_ptr, str_len);
    bool ok = false;
    if (valid) {
        ok = callbacks->array_set_str(callbacks->user_data, args[0].of.i32, args[1].of.i32, str_ptr,
                                      str_len);
    }
    wasmtime_extern_delete(&mem_ext);
    if (!valid || !ok) {
        const char *msg = "array_set_str failed";
        return wasmtime_trap_new(msg, std::strlen(msg));
    }
    results[0].kind = WASMTIME_I32;
    results[0].of.i32 = 1;
    return nullptr;
}

std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> makeNI32To1I32Type(size_t n) {
    std::vector<wasm_valtype_t *> params(n, nullptr);
    for (size_t i = 0; i < n; ++i) {
        params[i] = wasm_valtype_new_i32();
    }
    wasm_valtype_t *results[1] = {wasm_valtype_new_i32()};
    wasm_valtype_vec_t params_vec{};
    wasm_valtype_vec_t results_vec{};
    wasm_valtype_vec_new(&params_vec, n, params.data());
    wasm_valtype_vec_new(&results_vec, 1, results);
    std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
        wasm_functype_new(&params_vec, &results_vec), wasm_functype_delete};
    wasm_valtype_vec_delete(&params_vec);
    wasm_valtype_vec_delete(&results_vec);
    return ty;
}

void defineHostCallbacks(wasmtime_linker_t *linker, const PreparedGuest::HostCallbacks &callbacks,
                         const std::unordered_set<std::string> *needed_imports = nullptr) {
    auto is_needed = [&](const char *name) -> bool {
        return needed_imports == nullptr || needed_imports->contains(name);
    };
    auto *mutable_callbacks = const_cast<PreparedGuest::HostCallbacks *>(&callbacks);
    if (callbacks.native_read != nullptr && is_needed("host_native_read")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_0_1(wasm_valtype_new_i32()), wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_native_read", 16, ty.get(),
                                          hostNativeReadCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.wait_ms != nullptr && is_needed("host_wait_ms")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_1_1(wasm_valtype_new_i32(), wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_wait_ms", 12, ty.get(),
                                          hostWaitMsCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.log_msg != nullptr && is_needed("host_log")) {
        wasm_valtype_t *params[2]{wasm_valtype_new_i32(), wasm_valtype_new_i32()};
        wasm_valtype_vec_t params_vec{};
        wasm_valtype_vec_new(&params_vec, 2, params);
        wasm_valtype_vec_t results_vec{};
        wasm_valtype_vec_new_empty(&results_vec);
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new(&params_vec, &results_vec), wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_log", 8, ty.get(),
                                          hostLogCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.read_global_i32 != nullptr && is_needed("host_read_global_i32")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_1_1(wasm_valtype_new_i32(), wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_read_global_i32", 20, ty.get(),
                                          hostReadGlobalI32Callback, mutable_callbacks, nullptr));
    }
    if (callbacks.notify != nullptr && is_needed("host_notify")) {
        wasm_valtype_t *params[2]{wasm_valtype_new_i32(), wasm_valtype_new_i32()};
        wasm_valtype_vec_t params_vec{};
        wasm_valtype_vec_new(&params_vec, 2, params);
        wasm_valtype_vec_t results_vec{};
        wasm_valtype_vec_new_empty(&results_vec);
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new(&params_vec, &results_vec), wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_notify", 11, ty.get(),
                                          hostNotifyCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.get_actor_value != nullptr && is_needed("host_get_actor_value")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_2_1(wasm_valtype_new_i32(), wasm_valtype_new_i32(),
                                  wasm_valtype_new_f32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_get_actor_value", 20, ty.get(),
                                          hostGetActorValueCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.get_ref_pos_z != nullptr && is_needed("host_get_ref_pos_z")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_1_1(wasm_valtype_new_i32(), wasm_valtype_new_f32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_get_ref_pos_z", 18, ty.get(),
                                          hostGetRefPosZCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.get_self_form_id != nullptr && is_needed("host_self_form_id")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_0_1(wasm_valtype_new_i32()), wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_self_form_id", 17, ty.get(),
                                          hostSelfFormIdCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.read_global_f32 != nullptr && is_needed("host_read_global_f32")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_1_1(wasm_valtype_new_i32(), wasm_valtype_new_f32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_read_global_f32", 20, ty.get(),
                                          hostReadGlobalF32Callback, mutable_callbacks, nullptr));
    }
    if (callbacks.get_quest_stage != nullptr && is_needed("host_get_quest_stage")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_1_1(wasm_valtype_new_i32(), wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_get_quest_stage", 20, ty.get(),
                                          hostGetQuestStageCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.is_quest_stage_done != nullptr && is_needed("host_is_quest_stage_done")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_2_1(wasm_valtype_new_i32(), wasm_valtype_new_i32(),
                                  wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_is_quest_stage_done", 24,
                                          ty.get(), hostIsQuestStageDoneCallback, mutable_callbacks,
                                          nullptr));
    }
    if (callbacks.get_member_form_id != nullptr && is_needed("host_member_form_id")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_1_1(wasm_valtype_new_i32(), wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_member_form_id", 19, ty.get(),
                                          hostMemberFormIdCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.is_quest_completed != nullptr && is_needed("host_is_quest_completed")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_1_1(wasm_valtype_new_i32(), wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_is_quest_completed", 23, ty.get(),
                                          hostIsQuestCompletedCallback, mutable_callbacks,
                                          nullptr));
    }
    if (callbacks.is_actor_on_mount != nullptr && is_needed("host_is_actor_on_mount")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_1_1(wasm_valtype_new_i32(), wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_is_actor_on_mount", 22, ty.get(),
                                          hostIsActorOnMountCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.read_member_i32 != nullptr && is_needed("host_read_member_i32")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_1_1(wasm_valtype_new_i32(), wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_read_member_i32", 20, ty.get(),
                                          hostReadMemberI32Callback, mutable_callbacks, nullptr));
    }
    if (callbacks.read_member_f32 != nullptr && is_needed("host_read_member_f32")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_1_1(wasm_valtype_new_i32(), wasm_valtype_new_f32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_read_member_f32", 20, ty.get(),
                                          hostReadMemberF32Callback, mutable_callbacks, nullptr));
    }
    if (callbacks.write_member_i32 != nullptr && is_needed("host_write_member_i32")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_2_0(wasm_valtype_new_i32(), wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_write_member_i32", 21, ty.get(),
                                          hostWriteMemberI32Callback, mutable_callbacks, nullptr));
    }
    if (callbacks.write_member_f32 != nullptr && is_needed("host_write_member_f32")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_2_0(wasm_valtype_new_f32(), wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_write_member_f32", 21, ty.get(),
                                          hostWriteMemberF32Callback, mutable_callbacks, nullptr));
    }
    if (callbacks.prop_get_i32 != nullptr && is_needed("host_prop_get_i32")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_2_1(wasm_valtype_new_i32(), wasm_valtype_new_i32(),
                                  wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_prop_get_i32", 17, ty.get(),
                                          hostPropGetI32Callback, mutable_callbacks, nullptr));
    }
    if (callbacks.prop_get_f32 != nullptr && is_needed("host_prop_get_f32")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_2_1(wasm_valtype_new_i32(), wasm_valtype_new_i32(),
                                  wasm_valtype_new_f32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_prop_get_f32", 17, ty.get(),
                                          hostPropGetF32Callback, mutable_callbacks, nullptr));
    }
    if (callbacks.start_quest != nullptr && is_needed("host_start_quest")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_1_1(wasm_valtype_new_i32(), wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_start_quest", 16, ty.get(),
                                          hostStartQuestCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.call_native_static != nullptr && is_needed("host_call_native_static")) {
        auto ty = make7I32To1I32Type();
        check(wasmtime_linker_define_func(linker, "env", 3, "host_call_native_static", 23, ty.get(),
                                          hostCallNativeStaticCallback, mutable_callbacks,
                                          nullptr));
    }
    if (callbacks.call_native_method != nullptr && is_needed("host_call_native_method")) {
        auto ty = make7I32To1I32Type();
        check(wasmtime_linker_define_func(linker, "env", 3, "host_call_native_method", 23, ty.get(),
                                          hostCallNativeMethodCallback, mutable_callbacks,
                                          nullptr));
    }
    if (is_needed("host_str_eq")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_2_1(wasm_valtype_new_i32(), wasm_valtype_new_i32(),
                                  wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_str_eq", 11, ty.get(),
                                          hostStrEqCallback, nullptr, nullptr));
    }
    if (is_needed("host_strcat")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_2_1(wasm_valtype_new_i32(), wasm_valtype_new_i32(),
                                  wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_strcat", 11, ty.get(),
                                          hostStrCatCallback, nullptr, nullptr));
    }
    if (is_needed("host_i32_to_str")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_1_1(wasm_valtype_new_i32(), wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_i32_to_str", 15, ty.get(),
                                          hostI32ToStrCallback, nullptr, nullptr));
    }
    if (is_needed("host_f32_to_str")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_1_1(wasm_valtype_new_f32(), wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_f32_to_str", 15, ty.get(),
                                          hostF32ToStrCallback, nullptr, nullptr));
    }
    if (callbacks.prop_get_str != nullptr && is_needed("host_prop_get_str")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_2_1(wasm_valtype_new_i32(), wasm_valtype_new_i32(),
                                  wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_prop_get_str", 17, ty.get(),
                                          hostPropGetStrCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.read_member_str != nullptr && is_needed("host_read_member_str")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_1_1(wasm_valtype_new_i32(), wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_read_member_str", 20, ty.get(),
                                          hostReadMemberStrCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.array_create != nullptr && is_needed("host_array_create")) {
        auto ty = makeNI32To1I32Type(2);
        check(wasmtime_linker_define_func(linker, "env", 3, "host_array_create", 17, ty.get(),
                                          hostArrayCreateCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.array_length != nullptr && is_needed("host_array_length")) {
        auto ty = makeNI32To1I32Type(1);
        check(wasmtime_linker_define_func(linker, "env", 3, "host_array_length", 17, ty.get(),
                                          hostArrayLengthCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.array_get != nullptr && is_needed("host_array_get_i32")) {
        auto ty = makeNI32To1I32Type(3);
        check(wasmtime_linker_define_func(linker, "env", 3, "host_array_get_i32", 18, ty.get(),
                                          hostArrayGetI32Callback, mutable_callbacks, nullptr));
    }
    if (callbacks.array_get_str != nullptr && is_needed("host_array_get_str")) {
        auto ty = makeNI32To1I32Type(2);
        check(wasmtime_linker_define_func(linker, "env", 3, "host_array_get_str", 18, ty.get(),
                                          hostArrayGetStrCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.array_set != nullptr && is_needed("host_array_set_i32")) {
        auto ty = makeNI32To1I32Type(4);
        check(wasmtime_linker_define_func(linker, "env", 3, "host_array_set_i32", 18, ty.get(),
                                          hostArraySetI32Callback, mutable_callbacks, nullptr));
    }
    if (callbacks.array_set_str != nullptr && is_needed("host_array_set_str")) {
        auto ty = makeNI32To1I32Type(4);
        check(wasmtime_linker_define_func(linker, "env", 3, "host_array_set_str", 18, ty.get(),
                                          hostArraySetStrCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.array_find != nullptr && is_needed("host_array_find")) {
        auto ty = makeNI32To1I32Type(5);
        check(wasmtime_linker_define_func(linker, "env", 3, "host_array_find", 15, ty.get(),
                                          hostArrayFindCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.array_find_str != nullptr && is_needed("host_array_find_str")) {
        auto ty = makeNI32To1I32Type(5);
        check(wasmtime_linker_define_func(linker, "env", 3, "host_array_find_str", 19, ty.get(),
                                          hostArrayFindStrCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.obj_to_str != nullptr && is_needed("host_obj_to_str")) {
        auto ty = makeNI32To1I32Type(1);
        check(wasmtime_linker_define_func(linker, "env", 3, "host_obj_to_str", 15, ty.get(),
                                          hostObjToStrCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.obj_cast != nullptr && is_needed("host_obj_cast")) {
        auto ty = makeNI32To1I32Type(3);
        check(wasmtime_linker_define_func(linker, "env", 3, "host_obj_cast", 13, ty.get(),
                                          hostObjCastCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.read_member_obj != nullptr && is_needed("host_read_member_obj")) {
        auto ty = makeNI32To1I32Type(1);
        check(wasmtime_linker_define_func(linker, "env", 3, "host_read_member_obj", 20, ty.get(),
                                          hostReadMemberObjCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.write_member_obj != nullptr && is_needed("host_write_member_obj")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_2_0(wasm_valtype_new_i32(), wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_write_member_obj", 21, ty.get(),
                                          hostWriteMemberObjCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.write_member_arr != nullptr && is_needed("host_write_member_arr")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_2_0(wasm_valtype_new_i32(), wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_write_member_arr", 21, ty.get(),
                                          hostWriteMemberArrCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.write_member_str != nullptr && is_needed("host_write_member_str")) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_2_0(wasm_valtype_new_i32(), wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_write_member_str", 21, ty.get(),
                                          hostWriteMemberStrCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.prop_get_obj != nullptr && is_needed("host_prop_get_obj")) {
        auto ty = makeNI32To1I32Type(2);
        check(wasmtime_linker_define_func(linker, "env", 3, "host_prop_get_obj", 17, ty.get(),
                                          hostPropGetObjCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.prop_set != nullptr && is_needed("host_prop_set")) {
        std::vector<wasm_valtype_t *> params(6, nullptr);
        for (size_t i = 0; i < 6; ++i) {
            params[i] = wasm_valtype_new_i32();
        }
        wasm_valtype_vec_t params_vec{};
        wasm_valtype_vec_t results_vec{};
        wasm_valtype_vec_new(&params_vec, 6, params.data());
        wasm_valtype_vec_new_empty(&results_vec);
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new(&params_vec, &results_vec), wasm_functype_delete};
        wasm_valtype_vec_delete(&params_vec);
        wasm_valtype_vec_delete(&results_vec);
        check(wasmtime_linker_define_func(linker, "env", 3, "host_prop_set", 13, ty.get(),
                                          hostPropSetCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.suspend_call != nullptr && is_needed("host_suspend_call")) {
        std::vector<wasm_valtype_t *> params(11, nullptr);
        for (size_t i = 0; i < 11; ++i) {
            params[i] = wasm_valtype_new_i32();
        }
        wasm_valtype_vec_t params_vec{};
        wasm_valtype_vec_t results_vec{};
        wasm_valtype_vec_new(&params_vec, 11, params.data());
        wasm_valtype_vec_new_empty(&results_vec);
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new(&params_vec, &results_vec), wasm_functype_delete};
        wasm_valtype_vec_delete(&params_vec);
        wasm_valtype_vec_delete(&results_vec);
        check(wasmtime_linker_define_func(linker, "env", 3, "host_suspend_call", 17, ty.get(),
                                          hostSuspendCallCallback, mutable_callbacks, nullptr));
    }
}

} // namespace

struct GuestCall::State {
    explicit State(std::span<const uint8_t> moduleBytes) {
        auto *config = wasm_config_new();
        wasmtime_config_consume_fuel_set(config, true);
        engine.reset(wasm_engine_new_with_config(config));

        wasmtime_module_t *compiled = nullptr;
        check(wasmtime_module_new(engine.get(), moduleBytes.data(), moduleBytes.size(), &compiled));
        module.reset(compiled);
        store.reset(wasmtime_store_new(engine.get(), nullptr, nullptr));

        wasmtime_store_limiter(store.get(), 4194304, 1024, 1, 1, 1);
        context = wasmtime_store_context(store.get());
        check(wasmtime_context_set_fuel(context, 5000000));

        wasmtime_instance_t instance{};
        wasm_trap_t *trap = nullptr;
        check(wasmtime_instance_new(context, module.get(), nullptr, 0, &instance, &trap));
        checkTrap(trap);

        wasmtime_extern_t entry{};
        if (!wasmtime_instance_export_get(context, &instance, "run", 3, &entry)) {
            throw std::runtime_error("Missing export run");
        }

        if (entry.kind != WASMTIME_EXTERN_FUNC) {
            wasmtime_extern_delete(&entry);
            throw std::runtime_error("Expected run to be a function");
        }

        function = entry.of.func;
        wasmtime_extern_delete(&entry);
    }

    // Member destruction releases the store before the module and engine.
    std::unique_ptr<wasm_engine_t, decltype(&wasm_engine_delete)> engine{nullptr,
                                                                         wasm_engine_delete};
    std::unique_ptr<wasmtime_module_t, decltype(&wasmtime_module_delete)> module{
        nullptr, wasmtime_module_delete};
    std::unique_ptr<wasmtime_store_t, decltype(&wasmtime_store_delete)> store{
        nullptr, wasmtime_store_delete};
    wasmtime_context_t *context = nullptr;
    wasmtime_func_t function{};
};

GuestCall::GuestCall(std::span<const uint8_t> moduleBytes)
    : state(std::make_unique<State>(moduleBytes)) {
}

GuestCall::~GuestCall() = default;

int32_t GuestCall::invoke(int32_t input) {
    return invokeInContext(state->context, state->function, input);
}

struct PreparedGuest::State {
    explicit State(std::span<const uint8_t> moduleBytes) {
        auto *config = wasm_config_new();
        wasmtime_config_consume_fuel_set(config, true);
        engine.reset(wasm_engine_new_with_config(config));

        wasmtime_module_t *compiled = nullptr;
        check(wasmtime_module_new(engine.get(), moduleBytes.data(), moduleBytes.size(), &compiled));
        module.reset(compiled);

        wasm_importtype_vec_t imports{};
        wasmtime_module_imports(module.get(), &imports);
        for (size_t i = 0; i < imports.size; ++i) {
            const wasm_name_t *mod_name = wasm_importtype_module(imports.data[i]);
            const wasm_name_t *name = wasm_importtype_name(imports.data[i]);
            if (mod_name != nullptr && name != nullptr &&
                std::string_view(mod_name->data, mod_name->size) == "env") {
                imported_env_names.emplace(name->data, name->size);
            }
        }
        wasm_importtype_vec_delete(&imports);
    }

    // Member destruction releases the module before the engine.
    std::unique_ptr<wasm_engine_t, decltype(&wasm_engine_delete)> engine{nullptr,
                                                                         wasm_engine_delete};
    std::unique_ptr<wasmtime_module_t, decltype(&wasmtime_module_delete)> module{
        nullptr, wasmtime_module_delete};
    std::unordered_set<std::string> imported_env_names;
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
    const auto t0 = std::chrono::steady_clock::now();

    std::unique_ptr<wasmtime_store_t, decltype(&wasmtime_store_delete)> store{
        wasmtime_store_new(state->engine.get(), nullptr, nullptr), wasmtime_store_delete};
    auto *context = wasmtime_store_context(store.get());
    wasmtime_store_limiter(store.get(), 4194304, 1024, 1, 1, 1);
    check(wasmtime_context_set_fuel(context, 5000000));

    wasmtime_instance_t instance{};
    wasm_trap_t *trap = nullptr;
    if (!state->imported_env_names.empty()) {
        const HostCallbacks default_callbacks{};
        const HostCallbacks &effective_callbacks =
            (callbacks != nullptr) ? *callbacks : default_callbacks;
        std::unique_ptr<wasmtime_linker_t, decltype(&wasmtime_linker_delete)> linker{
            wasmtime_linker_new(state->engine.get()), wasmtime_linker_delete};
        defineHostCallbacks(linker.get(), effective_callbacks, &state->imported_env_names);
        check(wasmtime_linker_instantiate(linker.get(), context, state->module.get(), &instance,
                                          &trap));
    } else {
        check(wasmtime_instance_new(context, state->module.get(), nullptr, 0, &instance, &trap));
    }
    checkTrap(trap);

    wasmtime_extern_t entry{};
    if (!wasmtime_instance_export_get(context, &instance, "run", 3, &entry)) {
        throw std::runtime_error("Missing export run");
    }

    if (entry.kind != WASMTIME_EXTERN_FUNC) {
        wasmtime_extern_delete(&entry);
        throw std::runtime_error("Expected run to be a function");
    }

    const wasmtime_func_t function = entry.of.func;
    wasmtime_extern_delete(&entry);

    std::vector<wasmtime_val_t> wasm_args;
    wasm_args.reserve(args.size());
    bool has_string_arg = false;
    for (const auto &arg : args) {
        if (arg.kind == ScalarKind::String && !arg.str_value.empty()) {
            has_string_arg = true;
            break;
        }
    }
    wasmtime_extern_t mem_ext{};
    bool has_mem = false;
    if (has_string_arg || expected_return == ScalarKind::String) {
        has_mem = wasmtime_instance_export_get(context, &instance, "memory", 6, &mem_ext) &&
                  mem_ext.kind == WASMTIME_EXTERN_MEMORY;
    }

    for (const auto &arg : args) {
        wasmtime_val_t val{};
        if (arg.kind == ScalarKind::Float) {
            val.kind = WASMTIME_F32;
            std::memcpy(&val.of.f32, &arg.raw_bits, sizeof(float));
        } else if (arg.kind == ScalarKind::String) {
            int32_t handle = 0;
            if (!arg.str_value.empty()) {
                if (!has_mem) {
                    wasmtime_extern_delete(&mem_ext);
                    throw std::runtime_error("Missing guest memory for string argument");
                }
                const char *err =
                    allocGuestStringInMemory(context, &mem_ext.of.memory, arg.str_value, handle);
                if (err != nullptr) {
                    wasmtime_extern_delete(&mem_ext);
                    throw std::runtime_error(err);
                }
            }
            val.kind = WASMTIME_I32;
            val.of.i32 = handle;
        } else {
            val.kind = WASMTIME_I32;
            val.of.i32 = static_cast<int32_t>(arg.raw_bits);
        }
        wasm_args.push_back(val);
    }

    const auto t1 = std::chrono::steady_clock::now();
    check(wasmtime_context_set_fuel(context, 5000000));
    wasmtime_val_t result{};
    const size_t expected_results = (expected_return == ScalarKind::None) ? 0U : 1U;
    check(wasmtime_func_call(context, &function, wasm_args.empty() ? nullptr : wasm_args.data(),
                             wasm_args.size(), expected_results == 0 ? nullptr : &result,
                             expected_results, &trap));
    checkTrap(trap);
    const auto t2 = std::chrono::steady_clock::now();

    ScalarValue out{};
    out.kind = expected_return;
    if (expected_return == ScalarKind::None) {
        out.raw_bits = 0;
    } else if (expected_return == ScalarKind::Float) {
        if (result.kind != WASMTIME_F32) {
            if (has_mem) {
                wasmtime_extern_delete(&mem_ext);
            }
            wasmtime_val_unroot(&result);
            throw std::runtime_error("Expected an f32 result");
        }
        std::memcpy(&out.raw_bits, &result.of.f32, sizeof(uint32_t));
    } else {
        if (result.kind != WASMTIME_I32) {
            if (has_mem) {
                wasmtime_extern_delete(&mem_ext);
            }
            wasmtime_val_unroot(&result);
            throw std::runtime_error("Expected an i32 result");
        }
        out.raw_bits = static_cast<uint32_t>(result.of.i32);
        if (expected_return == ScalarKind::String && result.of.i32 != 0) {
            if (!has_mem) {
                throw std::runtime_error("Missing guest memory for string return");
            }
            const uint8_t *mem_data = wasmtime_memory_data(context, &mem_ext.of.memory);
            const size_t mem_size = wasmtime_memory_data_size(context, &mem_ext.of.memory);
            std::string_view sv;
            if (!unpackPackedString(mem_data, mem_size, result.of.i32, sv)) {
                wasmtime_extern_delete(&mem_ext);
                throw std::runtime_error("Invalid string handle returned from guest");
            }
            out.str_value.assign(sv.data(), sv.size());
        }
    }
    if (has_mem) {
        wasmtime_extern_delete(&mem_ext);
    }

    const auto store_ns = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
    const auto exec_ns = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(t2 - t1).count());
    return ScalarTimedResult{out, store_ns, exec_ns};
}

int32_t PreparedGuest::invokeWithHost(int32_t input, const HostCallbacks &callbacks) const {
    std::unique_ptr<wasmtime_store_t, decltype(&wasmtime_store_delete)> store{
        wasmtime_store_new(state->engine.get(), nullptr, nullptr), wasmtime_store_delete};
    auto *context = wasmtime_store_context(store.get());
    wasmtime_store_limiter(store.get(), 4194304, 1024, 1, 1, 1);
    check(wasmtime_context_set_fuel(context, 5000000));

    std::unique_ptr<wasmtime_linker_t, decltype(&wasmtime_linker_delete)> linker{
        wasmtime_linker_new(state->engine.get()), wasmtime_linker_delete};
    defineHostCallbacks(linker.get(), callbacks);

    wasmtime_instance_t instance{};
    wasm_trap_t *trap = nullptr;
    check(
        wasmtime_linker_instantiate(linker.get(), context, state->module.get(), &instance, &trap));
    checkTrap(trap);

    wasmtime_extern_t entry{};
    if (!wasmtime_instance_export_get(context, &instance, "run", 3, &entry)) {
        throw std::runtime_error("Missing export run");
    }

    if (entry.kind != WASMTIME_EXTERN_FUNC) {
        wasmtime_extern_delete(&entry);
        throw std::runtime_error("Expected run to be a function");
    }

    const wasmtime_func_t function = entry.of.func;
    wasmtime_extern_delete(&entry);

    return invokeInContext(context, function, input);
}

int32_t PreparedGuest::invokeResumableStep(std::vector<uint8_t> &memory_snapshot,
                                           uint32_t state_ptr,
                                           std::span<const ScalarValue> initial_args,
                                           int32_t resume_dst_local,
                                           const ScalarValue *resume_value,
                                           ScalarKind expected_return, ScalarValue &out_return,
                                           const HostCallbacks *callbacks) const {
    std::unique_ptr<wasmtime_store_t, decltype(&wasmtime_store_delete)> store{
        wasmtime_store_new(state->engine.get(), nullptr, nullptr), wasmtime_store_delete};
    auto *context = wasmtime_store_context(store.get());
    wasmtime_store_limiter(store.get(), 4194304, 1024, 1, 1, 1);
    check(wasmtime_context_set_fuel(context, 5000000));

    wasmtime_instance_t instance{};
    wasm_trap_t *trap = nullptr;
    if (!state->imported_env_names.empty()) {
        const HostCallbacks default_callbacks{};
        const HostCallbacks &effective_callbacks =
            (callbacks != nullptr) ? *callbacks : default_callbacks;
        std::unique_ptr<wasmtime_linker_t, decltype(&wasmtime_linker_delete)> linker{
            wasmtime_linker_new(state->engine.get()), wasmtime_linker_delete};
        defineHostCallbacks(linker.get(), effective_callbacks, &state->imported_env_names);
        check(wasmtime_linker_instantiate(linker.get(), context, state->module.get(), &instance,
                                          &trap));
    } else {
        check(wasmtime_instance_new(context, state->module.get(), nullptr, 0, &instance, &trap));
    }
    checkTrap(trap);

    wasmtime_extern_t entry{};
    if (!wasmtime_instance_export_get(context, &instance, "run", 3, &entry)) {
        throw std::runtime_error("Missing export run");
    }
    if (entry.kind != WASMTIME_EXTERN_FUNC) {
        wasmtime_extern_delete(&entry);
        throw std::runtime_error("Expected run to be a function");
    }
    const wasmtime_func_t function = entry.of.func;
    wasmtime_extern_delete(&entry);

    wasmtime_extern_t mem_ext{};
    if (!wasmtime_instance_export_get(context, &instance, "memory", 6, &mem_ext) ||
        mem_ext.kind != WASMTIME_EXTERN_MEMORY) {
        wasmtime_extern_delete(&mem_ext);
        throw std::runtime_error("Missing guest memory for resumable execution");
    }
    uint8_t *mem_data = wasmtime_memory_data(context, &mem_ext.of.memory);
    const size_t mem_size = wasmtime_memory_data_size(context, &mem_ext.of.memory);

    auto write_scalar_slot = [&](uint32_t offset, const ScalarValue &sv) {
        if (static_cast<size_t>(offset) + 4 > mem_size) {
            throw std::runtime_error("Resumable state offset out of bounds");
        }
        uint32_t bits = sv.raw_bits;
        if (sv.kind == ScalarKind::String) {
            int32_t handle = 0;
            if (!sv.str_value.empty()) {
                const char *err =
                    allocGuestStringInMemory(context, &mem_ext.of.memory, sv.str_value, handle);
                if (err != nullptr) {
                    throw std::runtime_error(err);
                }
            }
            bits = static_cast<uint32_t>(handle);
        }
        std::memcpy(mem_data + offset, &bits, sizeof(bits));
    };

    if (memory_snapshot.empty()) {
        const uint32_t zero = 0;
        if (static_cast<size_t>(state_ptr) + 12 + initial_args.size() * 4 > mem_size) {
            wasmtime_extern_delete(&mem_ext);
            throw std::runtime_error("Resumable initial state out of bounds");
        }
        std::memcpy(mem_data + state_ptr, &zero, sizeof(zero));
        for (size_t i = 0; i < initial_args.size(); ++i) {
            write_scalar_slot(state_ptr + 12U + static_cast<uint32_t>(i) * 4U, initial_args[i]);
        }
    } else {
        const size_t copy_len = std::min(memory_snapshot.size(), mem_size);
        std::memcpy(mem_data, memory_snapshot.data(), copy_len);
        if (resume_value != nullptr && resume_dst_local >= 0) {
            write_scalar_slot(state_ptr + 12U + static_cast<uint32_t>(resume_dst_local) * 4U,
                              *resume_value);
        }
    }

    wasmtime_val_t arg_val{};
    arg_val.kind = WASMTIME_I32;
    arg_val.of.i32 = static_cast<int32_t>(state_ptr);
    wasmtime_val_t result{};
    check(wasmtime_context_set_fuel(context, 5000000));
    check(wasmtime_func_call(context, &function, &arg_val, 1, &result, 1, &trap));
    checkTrap(trap);

    if (result.kind != WASMTIME_I32) {
        wasmtime_extern_delete(&mem_ext);
        wasmtime_val_unroot(&result);
        throw std::runtime_error("Expected i32 status from resumable run");
    }
    const int32_t status = result.of.i32;

    memory_snapshot.assign(mem_data, mem_data + mem_size);
    if (status == 0) {
        out_return = ScalarValue{};
        out_return.kind = expected_return;
        if (expected_return != ScalarKind::None && static_cast<size_t>(state_ptr) + 8 <= mem_size) {
            uint32_t ret_bits = 0;
            std::memcpy(&ret_bits, mem_data + state_ptr + 4U, sizeof(ret_bits));
            out_return.raw_bits = ret_bits;
            if (expected_return == ScalarKind::String && ret_bits != 0) {
                std::string_view sv;
                if (!unpackPackedString(mem_data, mem_size, static_cast<int32_t>(ret_bits), sv)) {
                    wasmtime_extern_delete(&mem_ext);
                    throw std::runtime_error("Invalid string handle in resumable return");
                }
                out_return.str_value.assign(sv.data(), sv.size());
            }
        }
    }

    wasmtime_extern_delete(&mem_ext);
    return status;
}

} // namespace skyrim_wasm::runtime
