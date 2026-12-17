#include "guest_call.h"

#include <chrono>
#include <cstring>
#include <stdexcept>
#include <string>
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

void defineHostCallbacks(wasmtime_linker_t *linker, const PreparedGuest::HostCallbacks &callbacks) {
    auto *mutable_callbacks = const_cast<PreparedGuest::HostCallbacks *>(&callbacks);
    if (callbacks.native_read != nullptr) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_0_1(wasm_valtype_new_i32()), wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_native_read", 16, ty.get(),
                                          hostNativeReadCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.wait_ms != nullptr) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_1_1(wasm_valtype_new_i32(), wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_wait_ms", 12, ty.get(),
                                          hostWaitMsCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.log_msg != nullptr) {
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
    if (callbacks.read_global_i32 != nullptr) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_1_1(wasm_valtype_new_i32(), wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_read_global_i32", 20, ty.get(),
                                          hostReadGlobalI32Callback, mutable_callbacks, nullptr));
    }
    if (callbacks.notify != nullptr) {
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
    if (callbacks.get_actor_value != nullptr) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_2_1(wasm_valtype_new_i32(), wasm_valtype_new_i32(),
                                  wasm_valtype_new_f32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_get_actor_value", 20, ty.get(),
                                          hostGetActorValueCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.get_ref_pos_z != nullptr) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_1_1(wasm_valtype_new_i32(), wasm_valtype_new_f32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_get_ref_pos_z", 18, ty.get(),
                                          hostGetRefPosZCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.get_self_form_id != nullptr) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_0_1(wasm_valtype_new_i32()), wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_self_form_id", 17, ty.get(),
                                          hostSelfFormIdCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.read_global_f32 != nullptr) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_1_1(wasm_valtype_new_i32(), wasm_valtype_new_f32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_read_global_f32", 20, ty.get(),
                                          hostReadGlobalF32Callback, mutable_callbacks, nullptr));
    }
    if (callbacks.get_quest_stage != nullptr) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_1_1(wasm_valtype_new_i32(), wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_get_quest_stage", 20, ty.get(),
                                          hostGetQuestStageCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.is_quest_stage_done != nullptr) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_2_1(wasm_valtype_new_i32(), wasm_valtype_new_i32(),
                                  wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_is_quest_stage_done", 24,
                                          ty.get(), hostIsQuestStageDoneCallback, mutable_callbacks,
                                          nullptr));
    }
    if (callbacks.get_member_form_id != nullptr) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_1_1(wasm_valtype_new_i32(), wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_member_form_id", 19, ty.get(),
                                          hostMemberFormIdCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.is_quest_completed != nullptr) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_1_1(wasm_valtype_new_i32(), wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_is_quest_completed", 23, ty.get(),
                                          hostIsQuestCompletedCallback, mutable_callbacks,
                                          nullptr));
    }
    if (callbacks.is_actor_on_mount != nullptr) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_1_1(wasm_valtype_new_i32(), wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_is_actor_on_mount", 22, ty.get(),
                                          hostIsActorOnMountCallback, mutable_callbacks, nullptr));
    }
    if (callbacks.read_member_i32 != nullptr) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_1_1(wasm_valtype_new_i32(), wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_read_member_i32", 20, ty.get(),
                                          hostReadMemberI32Callback, mutable_callbacks, nullptr));
    }
    if (callbacks.read_member_f32 != nullptr) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_1_1(wasm_valtype_new_i32(), wasm_valtype_new_f32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_read_member_f32", 20, ty.get(),
                                          hostReadMemberF32Callback, mutable_callbacks, nullptr));
    }
    if (callbacks.write_member_i32 != nullptr) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_2_0(wasm_valtype_new_i32(), wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_write_member_i32", 21, ty.get(),
                                          hostWriteMemberI32Callback, mutable_callbacks, nullptr));
    }
    if (callbacks.write_member_f32 != nullptr) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_2_0(wasm_valtype_new_f32(), wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_write_member_f32", 21, ty.get(),
                                          hostWriteMemberF32Callback, mutable_callbacks, nullptr));
    }
    if (callbacks.prop_get_i32 != nullptr) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_2_1(wasm_valtype_new_i32(), wasm_valtype_new_i32(),
                                  wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_prop_get_i32", 17, ty.get(),
                                          hostPropGetI32Callback, mutable_callbacks, nullptr));
    }
    if (callbacks.prop_get_f32 != nullptr) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_2_1(wasm_valtype_new_i32(), wasm_valtype_new_i32(),
                                  wasm_valtype_new_f32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_prop_get_f32", 17, ty.get(),
                                          hostPropGetF32Callback, mutable_callbacks, nullptr));
    }
    if (callbacks.start_quest != nullptr) {
        std::unique_ptr<wasm_functype_t, decltype(&wasm_functype_delete)> ty{
            wasm_functype_new_1_1(wasm_valtype_new_i32(), wasm_valtype_new_i32()),
            wasm_functype_delete};
        check(wasmtime_linker_define_func(linker, "env", 3, "host_start_quest", 16, ty.get(),
                                          hostStartQuestCallback, mutable_callbacks, nullptr));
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
    }

    // Member destruction releases the module before the engine.
    std::unique_ptr<wasm_engine_t, decltype(&wasm_engine_delete)> engine{nullptr,
                                                                         wasm_engine_delete};
    std::unique_ptr<wasmtime_module_t, decltype(&wasmtime_module_delete)> module{
        nullptr, wasmtime_module_delete};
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
    if (callbacks != nullptr) {
        std::unique_ptr<wasmtime_linker_t, decltype(&wasmtime_linker_delete)> linker{
            wasmtime_linker_new(state->engine.get()), wasmtime_linker_delete};
        defineHostCallbacks(linker.get(), *callbacks);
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
    for (const auto &arg : args) {
        wasmtime_val_t val{};
        if (arg.kind == ScalarKind::Float) {
            val.kind = WASMTIME_F32;
            std::memcpy(&val.of.f32, &arg.raw_bits, sizeof(float));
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
            wasmtime_val_unroot(&result);
            throw std::runtime_error("Expected an f32 result");
        }
        std::memcpy(&out.raw_bits, &result.of.f32, sizeof(uint32_t));
    } else {
        if (result.kind != WASMTIME_I32) {
            wasmtime_val_unroot(&result);
            throw std::runtime_error("Expected an i32 result");
        }
        out.raw_bits = static_cast<uint32_t>(result.of.i32);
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

} // namespace skyrim_wasm::runtime
