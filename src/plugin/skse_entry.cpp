#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <bcrypt.h>
#include <shlobj.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "guest_call.h"
#include "openpapyrus_abi.h"
#include "pex_translator.h"
#include "skse_abi.h"

namespace {

constexpr std::uint32_t steam_runtime = 0x01064920;
constexpr std::uint32_t skse_226 = 0x02020060;
constexpr std::uint32_t messaging_interface = 5;
constexpr std::uint32_t post_load = 0;

struct StackSmartPtr {
    skyrim_wasm::StackView *ptr;
};

using ScriptFunctionCallFn = std::uint32_t (*)(skyrim_wasm::ScriptFunctionView *self,
                                               StackSmartPtr *stack_ptr, void *error_logger,
                                               void *vm, bool in_script_tasklet);

std::atomic<ScriptFunctionCallFn> g_original_call{nullptr};
std::atomic<bool> g_verified_module{false};
std::atomic<bool> g_observation_enabled{true};
std::atomic<bool> g_d12_enabled{false};
std::unique_ptr<skyrim_wasm::runtime::PreparedGuest> g_guest;
HMODULE g_wasmtime_dll = nullptr;
std::mutex g_cache_mutex;

struct TranslatedEntry {
    bool checked{false};
    std::shared_ptr<const skyrim_wasm::runtime::PreparedGuest> guest;
};

std::unordered_map<const void *, TranslatedEntry> g_translated_cache;
std::mutex g_log_mutex;
HANDLE g_log_file = INVALID_HANDLE_VALUE;

void EnsureLogDirectory(const std::wstring &dir) {
    for (std::size_t pos = dir.find(L'\\'); pos != std::wstring::npos;
         pos = dir.find(L'\\', pos + 1)) {
        if (pos > 2) {
            CreateDirectoryW(dir.substr(0, pos).c_str(), nullptr);
        }
    }
    CreateDirectoryW(dir.c_str(), nullptr);
}

void OpenLogFile() {
    std::lock_guard<std::mutex> lock(g_log_mutex);
    if (g_log_file != INVALID_HANDLE_VALUE) {
        return;
    }

    PWSTR docs_path = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &docs_path)) ||
        docs_path == nullptr) {
        return;
    }

    std::wstring dir(docs_path);
    CoTaskMemFree(docs_path);
    dir += L"\\My Games\\Skyrim Special Edition\\SKSE";
    EnsureLogDirectory(dir);

    const std::wstring log_path = dir + L"\\skyrimwasm.log";
    g_log_file = CreateFileW(log_path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                             CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
}

void WriteLog(const char *message) {
    OutputDebugStringA(message);
    std::lock_guard<std::mutex> lock(g_log_mutex);
    if (g_log_file == INVALID_HANDLE_VALUE || message == nullptr) {
        return;
    }
    DWORD written = 0;
    WriteFile(g_log_file, message, static_cast<DWORD>(std::strlen(message)), &written, nullptr);
    FlushFileBuffers(g_log_file);
}

bool ComputeFileSha256Hex(const wchar_t *path, std::string &out_hex) {
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }

    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool ok = false;

    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 &&
        BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == 0) {
        std::array<std::uint8_t, 8192> buffer{};
        DWORD bytes_read = 0;
        bool read_ok = true;

        while (ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &bytes_read,
                        nullptr) != 0) {
            if (bytes_read == 0) {
                break;
            }
            if (BCryptHashData(hash, buffer.data(), bytes_read, 0) != 0) {
                read_ok = false;
                break;
            }
        }

        std::array<std::uint8_t, 32> digest{};
        if (read_ok &&
            BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) == 0) {
            static constexpr char kHex[] = "0123456789abcdef";
            out_hex.clear();
            out_hex.reserve(64);
            for (const std::uint8_t byte : digest) {
                out_hex.push_back(kHex[byte >> 4]);
                out_hex.push_back(kHex[byte & 0x0f]);
            }
            ok = true;
        }
    }

    if (hash != nullptr) {
        BCryptDestroyHash(hash);
    }
    if (alg != nullptr) {
        BCryptCloseAlgorithmProvider(alg, 0);
    }
    CloseHandle(file);
    return ok;
}

bool ReadFileBytes(const wchar_t *path, std::vector<std::uint8_t> &out_bytes) {
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }

    LARGE_INTEGER file_size{};
    if (GetFileSizeEx(file, &file_size) == 0 || file_size.QuadPart <= 0 ||
        file_size.QuadPart > 4 * 1024 * 1024) {
        CloseHandle(file);
        return false;
    }

    out_bytes.resize(static_cast<std::size_t>(file_size.QuadPart));
    DWORD total_read = 0;
    const auto target_size = static_cast<DWORD>(out_bytes.size());
    while (total_read < target_size) {
        DWORD chunk = 0;
        if (ReadFile(file, out_bytes.data() + total_read, target_size - total_read, &chunk,
                     nullptr) == 0 ||
            chunk == 0) {
            CloseHandle(file);
            out_bytes.clear();
            return false;
        }
        total_read += chunk;
    }

    CloseHandle(file);
    return true;
}

bool GetPluginDirectory(std::wstring &out_dir) {
    HMODULE self = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&GetPluginDirectory), &self) == 0 ||
        self == nullptr) {
        return false;
    }

    wchar_t path[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(self, path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return false;
    }

    std::wstring full(path, len);
    const std::size_t slash = full.find_last_of(L"\\/");
    if (slash == std::wstring::npos) {
        return false;
    }

    out_dir = full.substr(0, slash);
    return true;
}

bool InitializeGuestRuntime() {
    std::wstring plugin_dir;
    if (!GetPluginDirectory(plugin_dir)) {
        WriteLog("Skyrim-Wasm: failed to resolve plugin directory for Wasmtime.\n");
        return false;
    }

    if (g_wasmtime_dll == nullptr) {
        const std::wstring wasmtime_path = plugin_dir + L"\\wasmtime.dll";
        g_wasmtime_dll = LoadLibraryW(wasmtime_path.c_str());
        if (g_wasmtime_dll == nullptr) {
            WriteLog("Skyrim-Wasm: failed to load wasmtime.dll from SKSE\\Plugins.\n");
            return false;
        }
    }

    std::wstring module_path;
    wchar_t env_module[MAX_PATH]{};
    const DWORD env_len = GetEnvironmentVariableW(L"SKYRIM_WASM_MODULE", env_module, MAX_PATH);
    if (env_len > 0 && env_len < MAX_PATH) {
        module_path.assign(env_module, env_len);
    } else {
        module_path = plugin_dir + L"\\skyrim-wasm-guest.wasm";
    }

    std::vector<std::uint8_t> module_bytes;
    if (!ReadFileBytes(module_path.c_str(), module_bytes)) {
        WriteLog("Skyrim-Wasm: failed to read skyrim-wasm-guest.wasm.\n");
        return false;
    }

    try {
        g_guest = std::make_unique<skyrim_wasm::runtime::PreparedGuest>(module_bytes);
        WriteLog("Skyrim-Wasm: D12 Wasmtime runtime and guest module initialized.\n");
        return true;
    } catch (const std::exception &err) {
        char message[512]{};
        std::snprintf(message, sizeof(message), "Skyrim-Wasm: Wasmtime initialization failed: %s\n",
                      err.what());
        WriteLog(message);
        return false;
    } catch (...) {
        WriteLog("Skyrim-Wasm: Wasmtime initialization failed with unknown error.\n");
        return false;
    }
}

bool IsD12Enabled() {
    wchar_t value[8]{};
    const DWORD len =
        GetEnvironmentVariableW(L"SKYRIM_WASM_D12", value, static_cast<DWORD>(std::size(value)));
    return len == 1 && value[0] == L'1';
}

bool IsObservationEnabled() {
    wchar_t value[8]{};
    const DWORD len = GetEnvironmentVariableW(L"SKYRIM_WASM_OBSERVE_D10", value,
                                              static_cast<DWORD>(std::size(value)));
    if (len == 1 && value[0] == L'0') {
        return false;
    }
    return true;
}

bool IsG09BenchmarkEnabled() {
    wchar_t value[8]{};
    const DWORD len =
        GetEnvironmentVariableW(L"SKYRIM_WASM_G09", value, static_cast<DWORD>(std::size(value)));
    if (len == 1 && value[0] == L'0') {
        return false;
    }
    return true;
}

struct G09Bucket {
    std::vector<std::uint64_t> store_ns;
    std::vector<std::uint64_t> exec_ns;
    std::vector<std::uint64_t> total_ns;
};

std::mutex g_g09_mutex;
std::unordered_map<std::string, G09Bucket> g_g09_buckets;

std::uint64_t PercentileNs(std::vector<std::uint64_t> values, double pct) {
    if (values.empty()) {
        return 0;
    }
    std::sort(values.begin(), values.end());
    const auto idx = static_cast<std::size_t>(pct * static_cast<double>(values.size() - 1));
    return values[idx];
}

void FlushG09BucketLocked(const std::string &key, G09Bucket &bucket) {
    if (bucket.total_ns.empty()) {
        return;
    }
    const std::size_t n = bucket.total_ns.size();
    const auto med_store = PercentileNs(bucket.store_ns, 0.50);
    const auto med_exec = PercentileNs(bucket.exec_ns, 0.50);
    const auto med_total = PercentileNs(bucket.total_ns, 0.50);
    const auto p95_total = PercentileNs(bucket.total_ns, 0.95);
    const auto p99_total = PercentileNs(bucket.total_ns, 0.99);

    char msg[384]{};
    std::snprintf(
        msg, sizeof(msg),
        "Skyrim-Wasm: G09 %s n=%zu med_store_ns=%llu med_exec_ns=%llu "
        "med_total_ns=%llu p95_total_ns=%llu p99_total_ns=%llu\n",
        key.c_str(), n, static_cast<unsigned long long>(med_store),
        static_cast<unsigned long long>(med_exec), static_cast<unsigned long long>(med_total),
        static_cast<unsigned long long>(p95_total), static_cast<unsigned long long>(p99_total));
    WriteLog(msg);

    bucket.store_ns.clear();
    bucket.exec_ns.clear();
    bucket.total_ns.clear();
}

void RecordG09Sample(const char *script_name, const char *func_name, std::int32_t arg0,
                     std::uint64_t store_ns, std::uint64_t exec_ns, std::uint64_t total_ns) {
    const std::string key = std::string(script_name != nullptr ? script_name : "?") + "." +
                            (func_name != nullptr ? func_name : "?") + "(" + std::to_string(arg0) +
                            ")";
    std::lock_guard<std::mutex> lock(g_g09_mutex);
    auto &bucket = g_g09_buckets[key];
    bucket.store_ns.push_back(store_ns);
    bucket.exec_ns.push_back(exec_ns);
    bucket.total_ns.push_back(total_ns);
    if (bucket.total_ns.size() >= 50) {
        FlushG09BucketLocked(key, bucket);
    }
}

void FlushAllG09Buckets() {
    std::lock_guard<std::mutex> lock(g_g09_mutex);
    for (auto &[key, bucket] : g_g09_buckets) {
        FlushG09BucketLocked(key, bucket);
    }
}

const char *SkseMessageName(std::uint32_t type) {
    switch (type) {
    case 0:
        return "PostLoad";
    case 1:
        return "PostPostLoad";
    case 2:
        return "PreLoadGame";
    case 3:
        return "PostLoadGame";
    case 4:
        return "SaveGame";
    case 5:
        return "DeleteGame";
    case 6:
        return "InputLoaded";
    case 7:
        return "NewGame";
    case 8:
        return "DataLoaded";
    default:
        return "Unknown";
    }
}

std::shared_ptr<const skyrim_wasm::runtime::PreparedGuest>
GetOrTranslateProbeFunction(const skyrim_wasm::ScriptFunctionView *self) {
    {
        std::lock_guard<std::mutex> lock(g_cache_mutex);
        const auto it = g_translated_cache.find(self);
        if (it != g_translated_cache.end()) {
            return it->second.guest;
        }
    }

    if (self->desc_entries == nullptr || self->total_entries < 1 || self->total_entries > 256) {
        std::lock_guard<std::mutex> lock(g_cache_mutex);
        g_translated_cache[self] = TranslatedEntry{true, nullptr};
        return nullptr;
    }

    std::vector<std::uint64_t> raw_types;
    raw_types.reserve(self->total_entries);
    for (std::uint16_t i = 0; i < self->total_entries; ++i) {
        raw_types.push_back(self->desc_entries[i].raw_type);
    }

    const skyrim_wasm::runtime::PackedFunctionView packed{
        self->num_instruction_bits,
        self->jump_target_bit_count,
        self->local_var_bit_count,
        self->member_var_bit_count,
        self->instructions,
        self->parameter_count,
        raw_types,
    };

    std::string reject_reason;
    const auto wasm = skyrim_wasm::runtime::TranslatePackedFunction(packed, &reject_reason);
    if (!wasm.has_value()) {
        std::lock_guard<std::mutex> lock(g_cache_mutex);
        g_translated_cache[self] = TranslatedEntry{true, nullptr};
        char msg[384]{};
        std::snprintf(msg, sizeof(msg),
                      "Skyrim-Wasm: G07 skipped ineligible %s.%s (%s; bits=%u jbits=%u lbits=%u "
                      "vars=%u).\n",
                      self->object_name != nullptr ? self->object_name : "?",
                      self->name != nullptr ? self->name : "?", reject_reason.c_str(),
                      self->num_instruction_bits, self->jump_target_bit_count,
                      self->local_var_bit_count, self->total_entries);
        WriteLog(msg);
        return nullptr;
    }

    std::shared_ptr<const skyrim_wasm::runtime::PreparedGuest> compiled;
    try {
        compiled = std::make_shared<skyrim_wasm::runtime::PreparedGuest>(*wasm);
    } catch (const std::exception &err) {
        char msg[512]{};
        std::snprintf(msg, sizeof(msg), "Skyrim-Wasm: G07 compile failed for %s.%s: %s\n",
                      self->object_name != nullptr ? self->object_name : "?",
                      self->name != nullptr ? self->name : "?", err.what());
        WriteLog(msg);
        std::lock_guard<std::mutex> lock(g_cache_mutex);
        g_translated_cache[self] = TranslatedEntry{true, nullptr};
        return nullptr;
    }

    {
        std::lock_guard<std::mutex> lock(g_cache_mutex);
        auto &entry = g_translated_cache[self];
        if (!entry.checked) {
            entry.checked = true;
            entry.guest = compiled;
        }
        compiled = entry.guest;
    }

    char msg[256]{};
    std::snprintf(msg, sizeof(msg), "Skyrim-Wasm: G07 translated and cached %s.%s (%zu bytes).\n",
                  self->object_name != nullptr ? self->object_name : "?",
                  self->name != nullptr ? self->name : "?", wasm->size());
    WriteLog(msg);
    return compiled;
}

std::uint32_t HookedScriptFunctionCall(skyrim_wasm::ScriptFunctionView *self,
                                       StackSmartPtr *stack_ptr, void *error_logger, void *vm,
                                       bool in_script_tasklet) {
    const auto original = g_original_call.load(std::memory_order_acquire);
    skyrim_wasm::StackView *stack = (stack_ptr != nullptr) ? stack_ptr->ptr : nullptr;
    const auto metadata = skyrim_wasm::ExtractCallMetadata(self, stack, in_script_tasklet);

    const bool verified = g_verified_module.load(std::memory_order_acquire);
    const bool enabled = g_observation_enabled.load(std::memory_order_acquire);

    // G07: in-process PEX-to-WASM translation for eligible global Int(Int) Probe functions.
    if (verified && enabled && metadata.from_tasklet && metadata.has_caller_frame &&
        skyrim_wasm::EqualsIgnoreAsciiCase(metadata.script, "Probe") && metadata.state.empty() &&
        metadata.global && metadata.parameter_count == 1 && metadata.returns_int &&
        g_wasmtime_dll != nullptr && stack->top->size >= 1) {
        const auto *frame_vars = reinterpret_cast<const skyrim_wasm::VariableView *>(
            reinterpret_cast<const std::byte *>(stack->top) + sizeof(skyrim_wasm::StackFrameView));
        if (frame_vars[0].raw_type == skyrim_wasm::kRawTypeInt) {
            const auto guest = GetOrTranslateProbeFunction(self);
            if (guest != nullptr) {
                const auto arg0 = static_cast<std::int32_t>(frame_vars[0].raw_value);
                try {
                    const auto t_start = std::chrono::steady_clock::now();
                    const auto timed = guest->invokeTimed(arg0);
                    const auto t_end = std::chrono::steady_clock::now();
                    const auto total_ns = static_cast<std::uint64_t>(
                        std::chrono::duration_cast<std::chrono::nanoseconds>(t_end - t_start)
                            .count());

                    stack->return_value.raw_type = skyrim_wasm::kRawTypeInt;
                    stack->return_value.raw_value =
                        static_cast<std::uint64_t>(static_cast<std::uint32_t>(timed.value));

                    if (IsG09BenchmarkEnabled()) {
                        RecordG09Sample(self->object_name, self->name, arg0, timed.store_ns,
                                        timed.exec_ns, total_ns);
                    } else {
                        char message[256]{};
                        std::snprintf(message, sizeof(message),
                                      "Skyrim-Wasm: G07 %s.%s(%d) -> %d (stackID=%u, frames=%u, "
                                      "thread=%lu).\n",
                                      self->object_name, self->name, arg0, timed.value,
                                      stack->stack_id, stack->frames,
                                      static_cast<unsigned long>(GetCurrentThreadId()));
                        WriteLog(message);
                    }
                    return skyrim_wasm::kCallResultCompleted;
                } catch (const std::exception &err) {
                    char message[512]{};
                    std::snprintf(message, sizeof(message),
                                  "Skyrim-Wasm: G07 execution failed (aborting): %s\n", err.what());
                    WriteLog(message);
                    return skyrim_wasm::kCallResultFailedAbort;
                } catch (...) {
                    WriteLog("Skyrim-Wasm: G07 execution failed with unknown error (aborting).\n");
                    return skyrim_wasm::kCallResultFailedAbort;
                }
            }
        }
    }

    if (!skyrim_wasm::SelectBaselineCall(verified, g_d12_enabled.load(std::memory_order_acquire),
                                         metadata)) {
        return original(self, stack_ptr, error_logger, vm, in_script_tasklet);
    }

    if (g_guest == nullptr) {
        WriteLog("Skyrim-Wasm: D12 guest runtime not initialized; aborting selected call.\n");
        return skyrim_wasm::kCallResultFailedAbort;
    }

    try {
        const std::int32_t guest_result = g_guest->invoke(0);
        stack->return_value.raw_type = skyrim_wasm::kRawTypeInt;
        stack->return_value.raw_value =
            static_cast<std::uint64_t>(static_cast<std::uint32_t>(guest_result));

        char message[256]{};
        std::snprintf(
            message, sizeof(message),
            "Skyrim-Wasm: D12 guest returned %d for PhaseECaller.Original (stackID=%u, frames=%u, "
            "thread=%lu).\n",
            guest_result, stack->stack_id, stack->frames,
            static_cast<unsigned long>(GetCurrentThreadId()));
        WriteLog(message);
        return skyrim_wasm::kCallResultCompleted;
    } catch (const std::exception &err) {
        char message[512]{};
        std::snprintf(message, sizeof(message),
                      "Skyrim-Wasm: D12 guest execution failed (aborting): %s\n", err.what());
        WriteLog(message);
        return skyrim_wasm::kCallResultFailedAbort;
    } catch (...) {
        WriteLog("Skyrim-Wasm: D12 guest execution failed with unknown error (aborting).\n");
        return skyrim_wasm::kCallResultFailedAbort;
    }
}

void OnSkseMessage(SKSEMessagingInterface::Message *message) {
    if (message == nullptr) {
        return;
    }

    {
        char msg[160]{};
        std::snprintf(msg, sizeof(msg), "Skyrim-Wasm: SKSE message %s (%u) on thread=%lu.\n",
                      SkseMessageName(message->type), message->type,
                      static_cast<unsigned long>(GetCurrentThreadId()));
        WriteLog(msg);
    }

    if (message->type == 2 || message->type == 4) {
        FlushAllG09Buckets();
    }

    if (message->type != post_load) {
        return;
    }

    if (g_original_call.load(std::memory_order_acquire) != nullptr) {
        return;
    }

    // Lookup borrows the handle. SKSE owns the loaded plugin.
    const HMODULE openpapyrus = GetModuleHandleW(L"OpenPapyrus.dll");
    if (openpapyrus == nullptr) {
        WriteLog(
            "Skyrim-Wasm: OpenPapyrus.dll was not loaded at SKSE PostLoad; hook not installed.\n");
        return;
    }

    wchar_t module_path[MAX_PATH]{};
    const DWORD path_len = GetModuleFileNameW(openpapyrus, module_path, MAX_PATH);
    if (path_len == 0 || path_len >= MAX_PATH) {
        WriteLog("Skyrim-Wasm: failed to resolve OpenPapyrus.dll path; hook not installed.\n");
        return;
    }

    std::string sha256;
    if (!ComputeFileSha256Hex(module_path, sha256) ||
        sha256 != skyrim_wasm::kOpenPapyrusAe110Sha256) {
        WriteLog("Skyrim-Wasm: OpenPapyrus.dll SHA-256 mismatch; hook not installed.\n");
        return;
    }

    const auto base = reinterpret_cast<std::uintptr_t>(openpapyrus);
    auto *vtable_slot =
        reinterpret_cast<std::uintptr_t *>(base + skyrim_wasm::kScriptFunctionVtableCallSlotRva);
    const std::uintptr_t expected_target = base + skyrim_wasm::kScriptFunctionCallRva;

    if (*vtable_slot != expected_target) {
        WriteLog("Skyrim-Wasm: ScriptFunction::Call vtable slot mismatch; hook not installed.\n");
        return;
    }

    InitializeGuestRuntime();

    g_observation_enabled.store(IsObservationEnabled(), std::memory_order_release);
    g_d12_enabled.store(IsD12Enabled(), std::memory_order_release);
    g_original_call.store(reinterpret_cast<ScriptFunctionCallFn>(*vtable_slot),
                          std::memory_order_release);
    g_verified_module.store(true, std::memory_order_release);

    DWORD old_protect = 0;
    if (VirtualProtect(vtable_slot, sizeof(*vtable_slot), PAGE_READWRITE, &old_protect) == 0) {
        g_verified_module.store(false, std::memory_order_release);
        g_original_call.store(nullptr, std::memory_order_release);
        WriteLog(
            "Skyrim-Wasm: VirtualProtect failed on ScriptFunction vtable; hook not installed.\n");
        return;
    }

    *vtable_slot = reinterpret_cast<std::uintptr_t>(&HookedScriptFunctionCall);
    DWORD unused_protect = 0;
    VirtualProtect(vtable_slot, sizeof(*vtable_slot), old_protect, &unused_protect);

    WriteLog("Skyrim-Wasm: D11/D12 hook installed for OpenPapyrus AE 1.1.0.\n");
}

} // namespace

extern "C" {

__declspec(dllexport) constinit SKSEPluginVersionData SKSEPlugin_Version{
    1, 1, "Skyrim-Wasm", "", "", 1, 0, {steam_runtime}, skse_226};

__declspec(dllexport) bool SKSEPlugin_Load(const SKSEInterface *skse) {
    if (skse == nullptr || skse->isEditor || skse->runtimeVersion != steam_runtime ||
        skse->skseVersion != skse_226 || skse->QueryInterface == nullptr ||
        skse->GetPluginHandle == nullptr) {
        return false;
    }

    const auto *messaging =
        static_cast<const SKSEMessagingInterface *>(skse->QueryInterface(messaging_interface));

    if (messaging == nullptr || messaging->interfaceVersion < 2 ||
        messaging->RegisterListener == nullptr) {
        return false;
    }

    OpenLogFile();
    WriteLog("Skyrim-Wasm: SKSEPlugin_Load registered PostLoad listener.\n");

    return messaging->RegisterListener(skse->GetPluginHandle(), "SKSE", OnSkseMessage);
}

} // extern "C"
