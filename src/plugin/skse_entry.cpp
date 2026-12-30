#if defined(SKYRIM_WASM_USE_COMMONLIB)
#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#endif

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <bcrypt.h>
#include <psapi.h>
#include <shlobj.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "address_library.h"
#include "concurrency_primitives.h"
#include "durable_store.h"
#include "guest_call.h"
#include "openpapyrus_abi.h"
#include "pex_translator.h"
#include "skse_abi.h"
#include "skyrim_wasm_api.h"

namespace {

constexpr std::uint32_t steam_runtime = 0x01064920;
constexpr std::uint32_t skse_226 = 0x02020060;
constexpr std::uint32_t serialization_interface = 3;
constexpr std::uint32_t task_interface = 4;
constexpr std::uint32_t messaging_interface = 5;
constexpr std::uint32_t post_load = 0;
constexpr std::uint32_t g06_plugin_uid = 0x5357534D; // 'SWSM'

struct StackSmartPtr {
    skyrim_wasm::StackView *ptr;
};

using ScriptFunctionCallFn = std::uint32_t (*)(skyrim_wasm::ScriptFunctionView *self,
                                               StackSmartPtr *stack_ptr, void *error_logger,
                                               void *vm, bool in_script_tasklet);
using AttemptFunctionReturnFn = bool (*)(void *vm, StackSmartPtr *stack_ptr, bool frame_completed,
                                         bool in_script_tasklet, bool wake_waiters);
using ObjectUnlockFromStackFn = void (*)(void *object, void *stack);
using LatentWaitFn = void(APIENTRY *)(void *vm, std::uint32_t stack_id);
using LoadGameFn = bool (*)(void *vm, void *a2, void *a3, void *a4, void *a5);
using DropAllRunningDataFn = void (*)(void *vm);
using LookupFormByIdFn = void *(*)(std::uint32_t form_id);

std::atomic<ScriptFunctionCallFn> g_original_call{nullptr};
std::atomic<AttemptFunctionReturnFn> g_attempt_function_return{nullptr};
std::atomic<ObjectUnlockFromStackFn> g_object_unlock_from_stack{nullptr};
std::atomic<LatentWaitFn> g_set_waiting_for_latent{nullptr};
std::atomic<LatentWaitFn> g_leave_waiting_for_latent{nullptr};
std::atomic<LoadGameFn> g_original_load_game{nullptr};
std::atomic<DropAllRunningDataFn> g_original_drop_all{nullptr};
std::atomic<LookupFormByIdFn> g_lookup_form_by_id{nullptr};
std::atomic<bool> g_verified_module{false};
std::atomic<bool> g_observation_enabled{true};
std::atomic<bool> g_d12_enabled{false};
std::atomic<std::uint64_t> g_world_epoch{1};
const SKSETaskInterface *g_task_interface = nullptr;
const SKSEMessagingInterface *g_messaging = nullptr;
std::uint32_t g_plugin_handle = 0;
std::atomic<bool> g_runtime_ready{false};
DWORD g_main_thread_id = 0;
std::unique_ptr<skyrim_wasm::runtime::PreparedGuest> g_guest;
std::unique_ptr<skyrim_wasm::runtime::PreparedGuest> g_g04_guest;
std::unique_ptr<skyrim_wasm::runtime::PreparedGuest> g_g05_cancel_guest;
std::unique_ptr<skyrim_wasm::runtime::PreparedGuest> g_g12_trap_guest;
std::unique_ptr<skyrim_wasm::runtime::PreparedGuest> g_rust_guest;
std::unique_ptr<skyrim_wasm::runtime::PreparedGuest> g_g06_stage1_guest;
std::unique_ptr<skyrim_wasm::runtime::PreparedGuest> g_g06_stage2_guest;
skyrim_wasm::SelectionConfig g_selection_config;
skyrim_wasm::DurableTaskStore g_durable_store;
std::mutex g_cache_mutex;

// Same as kG04LatentWasm, but host_wait_ms(15000) (signed LEB128 0x98 0xf5 0x00) for G05 test.
constexpr std::array<std::uint8_t, 96> kG05CancelWasm = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0a, 0x02, 0x60, 0x00, 0x01, 0x7f, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x02, 0x2b, 0x02, 0x03, 0x65, 0x6e, 0x76, 0x10, 0x68, 0x6f, 0x73, 0x74,
    0x5f, 0x6e, 0x61, 0x74, 0x69, 0x76, 0x65, 0x5f, 0x72, 0x65, 0x61, 0x64, 0x00, 0x00, 0x03, 0x65,
    0x6e, 0x76, 0x0c, 0x68, 0x6f, 0x73, 0x74, 0x5f, 0x77, 0x61, 0x69, 0x74, 0x5f, 0x6d, 0x73, 0x00,
    0x01, 0x03, 0x02, 0x01, 0x01, 0x07, 0x07, 0x01, 0x03, 0x72, 0x75, 0x6e, 0x00, 0x02, 0x0a, 0x10,
    0x01, 0x0e, 0x00, 0x10, 0x00, 0x41, 0x98, 0xf5, 0x00, 0x10, 0x01, 0x1a, 0x20, 0x00, 0x6a, 0x0b};

constexpr std::array<std::uint8_t, 36> kG12TrapWasm = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x06, 0x01, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x03, 0x02, 0x01, 0x00, 0x07, 0x07, 0x01, 0x03,
    0x72, 0x75, 0x6e, 0x00, 0x00, 0x0a, 0x05, 0x01, 0x03, 0x00, 0x00, 0x0b};

constexpr std::array<std::uint8_t, 40> kG06Stage1Wasm = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x06, 0x01, 0x60, 0x01, 0x7f,
    0x01, 0x7f, 0x03, 0x02, 0x01, 0x00, 0x07, 0x07, 0x01, 0x03, 0x72, 0x75, 0x6e, 0x00,
    0x00, 0x0a, 0x09, 0x01, 0x07, 0x00, 0x20, 0x00, 0x41, 0x03, 0x6c, 0x0b};

constexpr std::array<std::uint8_t, 40> kG06Stage2Wasm = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x06, 0x01, 0x60, 0x01, 0x7f,
    0x01, 0x7f, 0x03, 0x02, 0x01, 0x00, 0x07, 0x07, 0x01, 0x03, 0x72, 0x75, 0x6e, 0x00,
    0x00, 0x0a, 0x09, 0x01, 0x07, 0x00, 0x20, 0x00, 0x41, 0x07, 0x6a, 0x0b};

// Compiled WAT: (import "env" "host_native_read" ()->i32), (import "env" "host_wait_ms"
// (i32)->i32), (export "run" (i32)->i32): calls host_native_read, host_wait_ms(150), returns arg0 +
// native_val.
constexpr std::array<std::uint8_t, 95> kG04LatentWasm = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0a, 0x02, 0x60, 0x00, 0x01, 0x7f, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x02, 0x2b, 0x02, 0x03, 0x65, 0x6e, 0x76, 0x10, 0x68, 0x6f, 0x73, 0x74,
    0x5f, 0x6e, 0x61, 0x74, 0x69, 0x76, 0x65, 0x5f, 0x72, 0x65, 0x61, 0x64, 0x00, 0x00, 0x03, 0x65,
    0x6e, 0x76, 0x0c, 0x68, 0x6f, 0x73, 0x74, 0x5f, 0x77, 0x61, 0x69, 0x74, 0x5f, 0x6d, 0x73, 0x00,
    0x01, 0x03, 0x02, 0x01, 0x01, 0x07, 0x07, 0x01, 0x03, 0x72, 0x75, 0x6e, 0x00, 0x02, 0x0a, 0x0f,
    0x01, 0x0d, 0x00, 0x10, 0x00, 0x41, 0x96, 0x01, 0x10, 0x01, 0x1a, 0x20, 0x00, 0x6a, 0x0b};

struct TranslatedEntry {
    bool checked{false};
    bool is_resumable{false};
    std::shared_ptr<const skyrim_wasm::runtime::PreparedGuest> guest;
    std::uint32_t resumable_state_ptr{1028};
    bool rust_probe{false};
};

std::unordered_map<skyrim_wasm::FunctionCacheKey, TranslatedEntry,
                   skyrim_wasm::FunctionCacheKeyHash>
    g_translated_cache;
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

void LogMemoryUsage(const char *tag, std::int32_t marker) {
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof(pmc);
    if (K32GetProcessMemoryInfo(GetCurrentProcess(),
                                reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&pmc),
                                sizeof(pmc)) != 0) {
        char msg[192]{};
        std::snprintf(msg, sizeof(msg),
                      "Skyrim-Wasm: G12 mem[%s/%d] working_set_mb=%.2f private_mb=%.2f.\n", tag,
                      marker, static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0),
                      static_cast<double>(pmc.PrivateUsage) / (1024.0 * 1024.0));
        WriteLog(msg);
    }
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

#if !defined(SKYRIM_WASM_USE_COMMONLIB)
void InitializeAddressLibrary() {
    const HMODULE exe = GetModuleHandleW(nullptr);
    if (exe == nullptr) {
        return;
    }
    wchar_t exe_path[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(exe, exe_path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return;
    }
    std::wstring full(exe_path, len);
    const std::size_t slash = full.find_last_of(L"\\/");
    if (slash == std::wstring::npos) {
        return;
    }
    const std::wstring db_path =
        full.substr(0, slash) + L"\\Data\\SKSE\\Plugins\\versionlib-1-6-1170-0.bin";
    std::vector<std::uint8_t> bytes;
    if (!ReadFileBytes(db_path.c_str(), bytes)) {
        WriteLog("Skyrim-Wasm: failed to read versionlib-1-6-1170-0.bin.\n");
        return;
    }
    std::uint64_t rva = 0;
    if (!skyrim_wasm::LookupAddressLibraryOffset(bytes, skyrim_wasm::kAeIdLookupFormById, rva)) {
        WriteLog("Skyrim-Wasm: failed to resolve TESForm::LookupByID (14617).\n");
        return;
    }
    const auto addr = reinterpret_cast<std::uintptr_t>(exe) + static_cast<std::uintptr_t>(rva);
    g_lookup_form_by_id.store(reinterpret_cast<LookupFormByIdFn>(addr), std::memory_order_release);
    char msg[160]{};
    std::snprintf(msg, sizeof(msg),
                  "Skyrim-Wasm: resolved TESForm::LookupByID (14617) -> RVA 0x%llx.\n",
                  static_cast<unsigned long long>(rva));
    WriteLog(msg);
}
#endif

bool InitializeGuestRuntime() {
    std::wstring plugin_dir;
    if (!GetPluginDirectory(plugin_dir)) {
        WriteLog("Skyrim-Wasm: failed to resolve plugin directory for Wasmtime.\n");
        return false;
    }

    const std::wstring ini_path = plugin_dir + L"\\Skyrim-Wasm.ini";
    std::vector<std::uint8_t> ini_bytes;
    if (ReadFileBytes(ini_path.c_str(), ini_bytes)) {
        g_selection_config = skyrim_wasm::ParseSelectionConfig(
            std::string_view(reinterpret_cast<const char *>(ini_bytes.data()), ini_bytes.size()));
        char msg[160]{};
        std::snprintf(msg, sizeof(msg),
                      "Skyrim-Wasm: loaded Skyrim-Wasm.ini (enabled=%d, allow=%zu, deny=%zu).\n",
                      g_selection_config.enabled ? 1 : 0, g_selection_config.allow.size(),
                      g_selection_config.deny.size());
        WriteLog(msg);
    }

#ifdef SKYRIM_BATCH_VALIDATION
    if (!g_selection_config.enabled || !g_selection_config.deny.empty() ||
        g_selection_config.allow.size() != 1 ||
        g_selection_config.allow.front() != "rustportprobe.run") {
        WriteLog("Batch validation requires the original probe INI.\n");
        return false;
    }
#endif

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
        g_g04_guest = std::make_unique<skyrim_wasm::runtime::PreparedGuest>(kG04LatentWasm);
        g_g05_cancel_guest = std::make_unique<skyrim_wasm::runtime::PreparedGuest>(kG05CancelWasm);
        g_g12_trap_guest = std::make_unique<skyrim_wasm::runtime::PreparedGuest>(kG12TrapWasm);
        g_g06_stage1_guest = std::make_unique<skyrim_wasm::runtime::PreparedGuest>(kG06Stage1Wasm);
        g_g06_stage2_guest = std::make_unique<skyrim_wasm::runtime::PreparedGuest>(kG06Stage2Wasm);

        const std::wstring rust_path = plugin_dir + L"\\skyrim-wasm-rust-example.wasm";
        std::vector<std::uint8_t> rust_bytes;
        if (ReadFileBytes(rust_path.c_str(), rust_bytes)) {
            g_rust_guest = std::make_unique<skyrim_wasm::runtime::PreparedGuest>(rust_bytes);
            WriteLog("Skyrim-Wasm: S8 Rust guest module initialized.\n");
        }
        WriteLog("Skyrim-Wasm: D12/G04/G06 Wasmtime runtime and guest modules initialized.\n");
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

    return true;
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

bool ToScalarKind(std::uint64_t raw_type, skyrim_wasm::runtime::PreparedGuest::ScalarKind &out) {
    if (raw_type == 0) {
        out = skyrim_wasm::runtime::PreparedGuest::ScalarKind::None;
        return true;
    }
    if (raw_type == skyrim_wasm::kRawTypeInt) {
        out = skyrim_wasm::runtime::PreparedGuest::ScalarKind::Int;
        return true;
    }
    if (raw_type == skyrim_wasm::kRawTypeFloat) {
        out = skyrim_wasm::runtime::PreparedGuest::ScalarKind::Float;
        return true;
    }
    if (raw_type == skyrim_wasm::kRawTypeBool) {
        out = skyrim_wasm::runtime::PreparedGuest::ScalarKind::Bool;
        return true;
    }
    if (raw_type == 2ULL) {
        out = skyrim_wasm::runtime::PreparedGuest::ScalarKind::String;
        return true;
    }
    if (raw_type == 1 || (raw_type >= 16 && (raw_type & 1ULL) == 0ULL)) {
        out = skyrim_wasm::runtime::PreparedGuest::ScalarKind::Object;
        return true;
    }
    if ((raw_type >= 10 && raw_type <= 15) || (raw_type >= 16 && (raw_type & 1ULL) == 1ULL)) {
        out = skyrim_wasm::runtime::PreparedGuest::ScalarKind::Array;
        return true;
    }
    return false;
}

#if defined(SKYRIM_WASM_USE_COMMONLIB)
RE::BSTSmartPointer<RE::BSScript::IFunction>
FindSyncNativeFunction(const RE::BSScript::ObjectTypeInfo *type_info, const char *fn_name,
                       bool is_static) {
    if (type_info == nullptr || fn_name == nullptr) {
        return {};
    }
    const RE::BSFixedString target(fn_name);
    for (const auto *cur = type_info; cur != nullptr; cur = cur->GetParent()) {
        if (is_static) {
            const auto count = cur->GetNumGlobalFuncs();
            const auto *funcs = cur->GetGlobalFuncIter();
            if (funcs == nullptr) {
                continue;
            }
            for (std::uint32_t i = 0; i < count; ++i) {
                const auto &fn = funcs[i].func;
                if (fn && fn->GetName() == target) {
                    return fn;
                }
            }
        } else {
            const auto count = cur->GetNumMemberFuncs();
            const auto *funcs = cur->GetMemberFuncIter();
            if (funcs == nullptr) {
                continue;
            }
            for (std::uint32_t i = 0; i < count; ++i) {
                const auto &fn = funcs[i].func;
                if (fn && fn->GetName() == target) {
                    return fn;
                }
            }
        }
    }
    return {};
}

RE::BSTSmartPointer<RE::BSScript::IFunction>
FindCallableFunction(const RE::BSScript::ObjectTypeInfo *type_info,
                     const RE::BSFixedString &state_name, const RE::BSFixedString &fn_name,
                     bool is_static) {
    if (type_info == nullptr) {
        return {};
    }
    if (is_static) {
        for (const auto *cur = type_info; cur != nullptr; cur = cur->GetParent()) {
            const auto count = cur->GetNumGlobalFuncs();
            const auto *funcs = cur->GetGlobalFuncIter();
            if (funcs == nullptr) {
                continue;
            }
            for (std::uint32_t i = 0; i < count; ++i) {
                const auto &fn = funcs[i].func;
                if (fn && fn->GetName() == fn_name) {
                    return fn;
                }
            }
        }
        return {};
    }
    if (!state_name.empty()) {
        for (const auto *cur = type_info; cur != nullptr; cur = cur->GetParent()) {
            const auto state_count = cur->GetNumNamedStates();
            const auto *states = cur->GetNamedStateIter();
            if (states == nullptr) {
                continue;
            }
            for (std::uint32_t s = 0; s < state_count; ++s) {
                if (states[s].name != state_name) {
                    continue;
                }
                const auto fn_count = states[s].GetNumFuncs();
                const auto *funcs = states[s].GetFuncIter();
                if (funcs == nullptr) {
                    continue;
                }
                for (std::uint32_t i = 0; i < fn_count; ++i) {
                    const auto &fn = funcs[i].func;
                    if (fn && fn->GetName() == fn_name) {
                        return fn;
                    }
                }
            }
        }
    }
    for (const auto *cur = type_info; cur != nullptr; cur = cur->GetParent()) {
        const auto count = cur->GetNumMemberFuncs();
        const auto *funcs = cur->GetMemberFuncIter();
        if (funcs == nullptr) {
            continue;
        }
        for (std::uint32_t i = 0; i < count; ++i) {
            const auto &fn = funcs[i].func;
            if (fn && fn->GetName() == fn_name) {
                return fn;
            }
        }
    }
    return {};
}

RE::BSScript::TypeInfo ResolveMemberDeclaredType(const RE::BSScript::Object *obj,
                                                 std::uint32_t member_index) {
    if (obj == nullptr || member_index < 2) {
        return {};
    }
    const auto *self_type = obj->GetTypeInfo();
    if (self_type == nullptr) {
        return {};
    }
    std::vector<const RE::BSScript::ObjectTypeInfo *> chain;
    for (const auto *cur = self_type; cur != nullptr; cur = cur->GetParent()) {
        chain.push_back(cur);
    }
    std::uint32_t remaining = member_index - 2;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        const auto *cur = *it;
        const auto count = cur->GetNumVariables();
        if (remaining < count) {
            const auto *vars = cur->GetVariableIter();
            return vars != nullptr ? vars[remaining].type : RE::BSScript::TypeInfo{};
        }
        remaining -= count;
    }
    return {};
}

// Sets `dst` to `obj` typed as `target_type` (upcasting along the inheritance chain or via
// VM::CastObject for cross-script bound objects). Preserves `target_type` on null / failed cast.
void SetObjectWithType(RE::BSScript::Internal::VirtualMachine *vm, RE::BSScript::Variable &dst,
                       const RE::BSTSmartPointer<RE::BSScript::Object> &obj,
                       const RE::BSScript::TypeInfo &target_type) {
    if (!target_type.IsObject()) {
        if (obj) {
            dst.SetObject(obj);
        } else {
            dst.SetNone();
        }
        return;
    }
    auto *target_oti = target_type.GetTypeInfo();
    if (target_oti == nullptr) {
        if (obj) {
            dst.SetObject(obj);
        } else {
            dst.SetNone();
        }
        return;
    }
    const auto target_raw = target_type.GetRawType();
    if (!obj) {
        dst.SetObject(RE::BSTSmartPointer<RE::BSScript::Object>{}, target_raw);
        return;
    }
    for (const auto *cur = obj->GetTypeInfo(); cur != nullptr; cur = cur->GetParent()) {
        if (cur == target_oti) {
            dst.SetObject(obj, target_raw);
            return;
        }
    }
    if (vm != nullptr) {
        RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> target_ptr(target_oti);
        RE::BSTSmartPointer<RE::BSScript::Object> casted;
        if (vm->CastObject(obj, target_ptr, casted) && casted) {
            dst.SetObject(std::move(casted), target_raw);
            return;
        }
    }
    dst.SetObject(RE::BSTSmartPointer<RE::BSScript::Object>{}, target_raw);
}

const RE::BSScript::ObjectTypeInfo *
ResolveMemberObjectType(const RE::BSScript::ObjectTypeInfo *self_type, std::uint32_t member_index) {
    if (self_type == nullptr || member_index < 2) {
        return nullptr;
    }
    std::vector<const RE::BSScript::ObjectTypeInfo *> chain;
    for (const auto *cur = self_type; cur != nullptr; cur = cur->GetParent()) {
        chain.push_back(cur);
    }
    std::uint32_t remaining = member_index - 2;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        const auto *cur = *it;
        const std::uint32_t count = cur->GetNumVariables();
        if (remaining < count) {
            const auto *vars = cur->GetVariableIter();
            if (vars == nullptr || !vars[remaining].type.IsObject()) {
                return nullptr;
            }
            return vars[remaining].type.GetTypeInfo();
        }
        remaining -= count;
    }
    return nullptr;
}

void CollectMemberRawTypes(const char *object_name, std::vector<std::uint64_t> &out) {
    out.clear();
    if (object_name == nullptr) {
        return;
    }
    auto *vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
    if (vm == nullptr) {
        return;
    }
    RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> type_info;
    if (!vm->GetScriptObjectTypeNoLoad1(RE::BSFixedString(object_name), type_info) || !type_info ||
        !type_info->IsLinked()) {
        return;
    }
    std::vector<const RE::BSScript::ObjectTypeInfo *> chain;
    for (const auto *cur = type_info.get(); cur != nullptr; cur = cur->GetParent()) {
        chain.push_back(cur);
    }
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        const auto *cur = *it;
        const std::uint32_t count = cur->GetNumVariables();
        const auto *vars = cur->GetVariableIter();
        for (std::uint32_t i = 0; i < count; ++i) {
            out.push_back(vars != nullptr ? static_cast<std::uint64_t>(vars[i].type.GetRawType())
                                          : 0ULL);
        }
    }
}

bool IsPropertyReadable(const RE::BSScript::ObjectTypeInfo *type_info, const char *prop_name) {
    if (type_info == nullptr || prop_name == nullptr) {
        return false;
    }
    const std::uint32_t target_hash = [&]() {
        std::uint32_t hash = 2166136261U;
        for (const auto *p = reinterpret_cast<const unsigned char *>(prop_name); *p != 0; ++p) {
            unsigned char ch = *p;
            if (ch >= 'A' && ch <= 'Z') {
                ch = static_cast<unsigned char>(ch - 'A' + 'a');
            }
            hash ^= ch;
            hash *= 16777619U;
        }
        return hash;
    }();
    for (const auto *cur = type_info; cur != nullptr; cur = cur->GetParent()) {
        const auto count = cur->GetNumProperties();
        const auto *props = cur->GetPropertyIter();
        if (props == nullptr) {
            continue;
        }
        for (std::uint32_t i = 0; i < count; ++i) {
            std::uint32_t h = 2166136261U;
            for (const auto *p = reinterpret_cast<const unsigned char *>(props[i].name.c_str());
                 p != nullptr && *p != 0; ++p) {
                unsigned char ch = *p;
                if (ch >= 'A' && ch <= 'Z') {
                    ch = static_cast<unsigned char>(ch - 'A' + 'a');
                }
                h ^= ch;
                h *= 16777619U;
            }
            if (h == target_hash) {
                if (static_cast<std::int32_t>(props[i].info.autoVarIndex) >= 0) {
                    return true;
                }
                const auto *getter = props[i].info.getFunction.get();
                if (getter != nullptr && !getter->GetIsNative()) {
                    const auto *fn_view =
                        reinterpret_cast<const skyrim_wasm::ScriptFunctionView *>(getter);
                    if (fn_view->instructions != nullptr && fn_view->num_instruction_bits > 0) {
                        const skyrim_wasm::runtime::PackedFunctionView packed{
                            fn_view->num_instruction_bits,
                            fn_view->jump_target_bit_count,
                            fn_view->local_var_bit_count,
                            fn_view->member_var_bit_count,
                            fn_view->instructions,
                            fn_view->parameter_count,
                            {},
                            fn_view->return_type,
                            {},
                        };
                        return skyrim_wasm::runtime::TryDecodeConstReturn(packed).has_value();
                    }
                }
                return false;
            }
        }
    }
    return false;
}

bool IsAutoOrGlobalWritableProperty(const RE::BSScript::ObjectTypeInfo *type_info,
                                    const char *prop_name) {
    if (type_info == nullptr || prop_name == nullptr) {
        return false;
    }
    const std::string_view target_name(prop_name);
    for (const auto *cur = type_info; cur != nullptr; cur = cur->GetParent()) {
        if (cur->GetName() != nullptr &&
            skyrim_wasm::EqualsIgnoreAsciiCase(cur->GetName(), "GlobalVariable") &&
            skyrim_wasm::EqualsIgnoreAsciiCase(target_name, "value")) {
            return true;
        }
        const auto count = cur->GetNumProperties();
        const auto *props = cur->GetPropertyIter();
        if (props == nullptr) {
            continue;
        }
        for (std::uint32_t i = 0; i < count; ++i) {
            if (props[i].name.c_str() != nullptr &&
                skyrim_wasm::EqualsIgnoreAsciiCase(props[i].name.c_str(), target_name)) {
                return static_cast<std::int32_t>(props[i].info.autoVarIndex) >= 0;
            }
        }
    }
    return false;
}

bool IsSyncNativeEligible(const RE::BSScript::IFunction *fn) {
    if (fn == nullptr || !fn->GetIsNative()) {
        return false;
    }
    const auto *native_fn = static_cast<const RE::BSScript::NF_util::NativeFunctionBase *>(fn);
    // Only tasklet-safe natives may run synchronously on a VM tasklet thread; main-thread-only
    // natives must suspend and dispatch via AddTask so VM::Freeze() (Save/Wait/Exit) never
    // deadlocks.
    return !native_fn->GetIsLatent() && native_fn->HasStub() && fn->CanBeCalledFromTasklets();
}
#endif

bool IsNativeCallEligible(void *user_data, const skyrim_wasm::runtime::NativeCallQuery &query) {
#if defined(SKYRIM_WASM_USE_COMMONLIB)
    const char *self_object_name = static_cast<const char *>(user_data);
    auto *vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
    if (vm == nullptr) {
        return false;
    }
    auto check_fn = [&](const char *kind, const char *cls, const char *fn_name_c,
                        const RE::BSScript::IFunction *fn) -> bool {
        if (fn == nullptr) {
            if (g_selection_config.log_skips) {
                char msg[192]{};
                std::snprintf(msg, sizeof(msg),
                              "Skyrim-Wasm: native_check %s %s.%s -> not_found.\n", kind, cls,
                              fn_name_c);
                WriteLog(msg);
            }
            return false;
        }
        if (!IsSyncNativeEligible(fn)) {
            if (g_selection_config.log_skips) {
                const auto *nfn =
                    static_cast<const RE::BSScript::NF_util::NativeFunctionBase *>(fn);
                char msg[224]{};
                std::snprintf(
                    msg, sizeof(msg),
                    "Skyrim-Wasm: native_check %s %s.%s -> native=%d latent=%d stub=%d.\n", kind,
                    cls, fn_name_c, fn->GetIsNative() ? 1 : 0,
                    fn->GetIsNative() ? (nfn->GetIsLatent() ? 1 : 0) : -1,
                    fn->GetIsNative() ? (nfn->HasStub() ? 1 : 0) : -1);
                WriteLog(msg);
            }
            return false;
        }
        return true;
    };

    std::string fn_str(query.fn_name);
    RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> type_info;
    if (query.is_static || query.receiver_is_self || query.receiver_is_local) {
        const std::string class_str(query.class_name);
        if (class_str.empty() ||
            !vm->GetScriptObjectTypeNoLoad1(RE::BSFixedString(class_str.c_str()), type_info) ||
            !type_info) {
            if (g_selection_config.log_skips) {
                char msg[192]{};
                std::snprintf(msg, sizeof(msg), "Skyrim-Wasm: native_check %s %s.%s -> no_type.\n",
                              query.is_static ? "static"
                                              : (query.receiver_is_local ? "local" : "self"),
                              class_str.c_str(), fn_str.c_str());
                WriteLog(msg);
            }
            return false;
        }
        if (!type_info->IsLinked()) {
            if (g_selection_config.log_skips) {
                char msg[192]{};
                std::snprintf(
                    msg, sizeof(msg), "Skyrim-Wasm: native_check %s %s.%s -> not_linked.\n",
                    query.is_static ? "static" : (query.receiver_is_local ? "local" : "self"),
                    class_str.c_str(), fn_str.c_str());
                WriteLog(msg);
            }
            return false;
        }
        const auto *lookup_type = query.is_parent ? type_info->GetParent() : type_info.get();
        if (lookup_type == nullptr || !lookup_type->IsLinked()) {
            if (g_selection_config.log_skips) {
                char msg[192]{};
                std::snprintf(msg, sizeof(msg),
                              "Skyrim-Wasm: native_check %s %s.%s -> no_parent_or_unlinked.\n",
                              query.is_parent
                                  ? "parent"
                                  : (query.is_static
                                         ? "static"
                                         : (query.receiver_is_local ? "local" : "self")),
                              class_str.c_str(), fn_str.c_str());
                WriteLog(msg);
            }
            return false;
        }
        if (query.is_prop_get) {
            const bool ok = IsPropertyReadable(lookup_type, fn_str.c_str());
            if (!ok && g_selection_config.log_skips) {
                char msg[192]{};
                std::snprintf(msg, sizeof(msg),
                              "Skyrim-Wasm: native_check prop_get %s.%s -> not_simple.\n",
                              class_str.c_str(), fn_str.c_str());
                WriteLog(msg);
            }
            return ok;
        }
        if (query.is_prop_set) {
            return IsAutoOrGlobalWritableProperty(lookup_type, fn_str.c_str());
        }
        const auto fn = FindSyncNativeFunction(lookup_type, fn_str.c_str(), query.is_static);
        return check_fn(
            query.is_parent
                ? "parent"
                : (query.is_static ? "static" : (query.receiver_is_local ? "local" : "self")),
            class_str.c_str(), fn_str.c_str(), fn.get());
    }
    if (self_object_name == nullptr) {
        return false;
    }
    if (!vm->GetScriptObjectTypeNoLoad1(RE::BSFixedString(self_object_name), type_info) ||
        !type_info || !type_info->IsLinked()) {
        return false;
    }
    const auto *mem_type = ResolveMemberObjectType(type_info.get(), query.member_index);
    if (mem_type == nullptr || !mem_type->IsLinked()) {
        if (g_selection_config.log_skips) {
            char msg[192]{};
            std::snprintf(msg, sizeof(msg),
                          "Skyrim-Wasm: native_check mem(%u) on %s.%s -> no_mem_type.\n",
                          query.member_index, self_object_name, fn_str.c_str());
            WriteLog(msg);
        }
        return false;
    }
    if (query.is_prop_get) {
        return IsPropertyReadable(mem_type, fn_str.c_str());
    }
    if (query.is_prop_set) {
        return IsAutoOrGlobalWritableProperty(mem_type, fn_str.c_str());
    }
    const auto fn = FindSyncNativeFunction(mem_type, fn_str.c_str(), false);
    return check_fn("mem", mem_type->GetName() != nullptr ? mem_type->GetName() : "?",
                    fn_str.c_str(), fn.get());
#else
    (void)user_data;
    (void)query;
    return false;
#endif
}

#ifdef SKYRIM_BATCH_VALIDATION
#include "batch_validation.inl"
#endif

TranslatedEntry GetOrTranslateEntry(const skyrim_wasm::ScriptFunctionView *self) {
    if (self->desc_entries == nullptr || self->total_entries < self->parameter_count ||
        self->total_entries > 2048) {
        return {};
    }

    std::vector<std::uint64_t> raw_types;
    raw_types.reserve(self->total_entries);
    for (std::uint16_t i = 0; i < self->total_entries; ++i) {
        raw_types.push_back(self->desc_entries[i].raw_type);
    }

    const skyrim_wasm::FunctionCacheKey key{
        skyrim_wasm::ToLowerAsciiString(skyrim_wasm::FixedStringView(self->object_name)),
        skyrim_wasm::ToLowerAsciiString(skyrim_wasm::FixedStringView(self->state_name)),
        skyrim_wasm::ToLowerAsciiString(skyrim_wasm::FixedStringView(self->name)),
        self->return_type,
        self->parameter_count,
        self->function_type,
        self->is_static,
        skyrim_wasm::ComputePackedBytecodeHash(
            self->num_instruction_bits, self->jump_target_bit_count, self->local_var_bit_count,
            self->member_var_bit_count, self->instructions, raw_types),
    };

    {
        std::lock_guard<std::mutex> lock(g_cache_mutex);
        const auto it = g_translated_cache.find(key);
        if (it != g_translated_cache.end()) {
#ifdef SKYRIM_BATCH_VALIDATION
            BatchLog(self->object_name, self->name, "HIT");
#endif
            return it->second;
        }
    }

    std::vector<std::uint64_t> member_raw_types;
    std::vector<std::string_view> var_type_names;
    std::vector<std::string_view> member_type_names;
    var_type_names.reserve(raw_types.size());
#if defined(SKYRIM_WASM_USE_COMMONLIB)
    CollectMemberRawTypes(self->object_name, member_raw_types);
    auto append_type_names = [](const std::vector<std::uint64_t> &types,
                                std::vector<std::string_view> &out) {
        out.reserve(types.size());
        for (const auto rt : types) {
            if (rt >= 16) {
                const auto *oti = reinterpret_cast<const RE::BSScript::ObjectTypeInfo *>(
                    static_cast<std::uintptr_t>(rt & ~1ULL));
                const char *name = (oti != nullptr) ? oti->GetName() : nullptr;
                out.emplace_back(name != nullptr ? name : "");
            } else {
                out.emplace_back();
            }
        }
    };
    append_type_names(raw_types, var_type_names);
    append_type_names(member_raw_types, member_type_names);
#endif

    const skyrim_wasm::runtime::PackedFunctionView packed{
        self->num_instruction_bits,
        self->jump_target_bit_count,
        self->local_var_bit_count,
        self->member_var_bit_count,
        self->instructions,
        self->parameter_count,
        raw_types,
        self->return_type,
        self->object_name != nullptr ? std::string_view{self->object_name} : std::string_view{},
        member_raw_types,
        var_type_names,
        member_type_names,
    };

#ifdef SKYRIM_BATCH_VALIDATION
    if (!skyrim_wasm::EqualsIgnoreAsciiCase(packed.object_name, "RustPortProbe")) {
        return CompileBatchFixture(self, packed, key);
    }
#endif

    std::string reject_reason;
    std::optional<std::vector<std::uint8_t>> wasm;
    try {
        wasm = skyrim_wasm::runtime::TranslateRustScalar(
            packed, &IsNativeCallEligible, const_cast<char *>(self->object_name), &reject_reason);
    } catch (const std::exception &err) {
        reject_reason = err.what();
    }

    const bool rust_probe =
        wasm.has_value() &&
        skyrim_wasm::EqualsIgnoreAsciiCase(packed.object_name, "RustPortProbe") &&
        skyrim_wasm::EqualsIgnoreAsciiCase(skyrim_wasm::FixedStringView(self->name), "Run");
    if (rust_probe) {
        WriteLog("Skyrim-Wasm: selected Rust compiler for RustPortProbe.Run.\n");
    }

    if (!wasm.has_value()) {
        std::string resumable_reason;
        std::optional<skyrim_wasm::runtime::ResumablePlan> resumable;
        try {
            resumable = skyrim_wasm::runtime::TranslateRustResumable(
                packed, &IsNativeCallEligible, const_cast<char *>(self->object_name),
                &resumable_reason);
        } catch (const std::exception &err) {
            resumable_reason = err.what();
        }
        if (resumable.has_value()) {
            try {
                auto compiled_resumable =
                    std::make_shared<skyrim_wasm::runtime::PreparedGuest>(resumable->wasm);
                TranslatedEntry entry{
                    true, true, compiled_resumable, resumable->state_ptr, false,
                };
                {
                    std::lock_guard<std::mutex> lock(g_cache_mutex);
                    auto &slot = g_translated_cache[key];
                    if (!slot.checked) {
                        slot = entry;
                    }
                    entry = slot;
                }
                char msg[256]{};
                std::snprintf(msg, sizeof(msg),
                              "Skyrim-Wasm: G08/Resumable translated and cached %s.%s (%zu bytes, "
                              "hash=%016llx).\n",
                              self->object_name != nullptr ? self->object_name : "?",
                              self->name != nullptr ? self->name : "?", resumable->wasm.size(),
                              static_cast<unsigned long long>(key.bytecode_hash));
                WriteLog(msg);
                return entry;
            } catch (const std::exception &err) {
                char msg[384]{};
                std::snprintf(msg, sizeof(msg),
                              "Skyrim-Wasm: G08/Resumable compile failed for %s.%s: %s\n",
                              self->object_name != nullptr ? self->object_name : "?",
                              self->name != nullptr ? self->name : "?", err.what());
                WriteLog(msg);
            }
        }

        std::lock_guard<std::mutex> lock(g_cache_mutex);
        g_translated_cache[key] = TranslatedEntry{true, false, nullptr};
        if (g_selection_config.log_skips ||
            skyrim_wasm::EqualsIgnoreAsciiCase(skyrim_wasm::FixedStringView(self->object_name),
                                               "Probe")) {
            char msg[256]{};
            std::snprintf(msg, sizeof(msg), "Skyrim-Wasm: G08 skipped %s.%s (%s; resumable=%s).\n",
                          self->object_name != nullptr ? self->object_name : "?",
                          self->name != nullptr ? self->name : "?", reject_reason.c_str(),
                          resumable_reason.c_str());
            WriteLog(msg);
        }
        return {};
    }

    std::shared_ptr<const skyrim_wasm::runtime::PreparedGuest> compiled;
    try {
        compiled = std::make_shared<skyrim_wasm::runtime::PreparedGuest>(*wasm);
    } catch (const std::exception &err) {
        char msg[512]{};
        std::snprintf(msg, sizeof(msg), "Skyrim-Wasm: G08 compile failed for %s.%s: %s\n",
                      self->object_name != nullptr ? self->object_name : "?",
                      self->name != nullptr ? self->name : "?", err.what());
        WriteLog(msg);
        std::lock_guard<std::mutex> lock(g_cache_mutex);
        g_translated_cache[key] = TranslatedEntry{true, false, nullptr};
        return {};
    }

    TranslatedEntry result{true, false, compiled, 1028, rust_probe};
    {
        std::lock_guard<std::mutex> lock(g_cache_mutex);
        auto &entry = g_translated_cache[key];
        if (!entry.checked) {
            entry = result;
        }
        result = entry;
    }

    char msg[256]{};
    std::snprintf(msg, sizeof(msg),
                  "Skyrim-Wasm: G08 translated and cached %s.%s (%zu bytes, hash=%016llx).\n",
                  self->object_name != nullptr ? self->object_name : "?",
                  self->name != nullptr ? self->name : "?", wasm->size(),
                  static_cast<unsigned long long>(key.bytecode_hash));
    WriteLog(msg);
    return result;
}

class BSSpinLockGuard {
  public:
    explicit BSSpinLockGuard(void *vm)
        : guard_(reinterpret_cast<skyrim_wasm::ReentrantSpinLockView *>(
                     static_cast<std::byte *>(vm) + skyrim_wasm::kVmRunningStacksLockOffset),
                 static_cast<std::int32_t>(GetCurrentThreadId())) {
    }

  private:
    skyrim_wasm::ReentrantSpinLockGuard guard_;
};

bool HookedLoadGame(void *vm, void *a2, void *a3, void *a4, void *a5) {
    const auto epoch = g_world_epoch.fetch_add(1, std::memory_order_acq_rel) + 1;
    char msg[128]{};
    std::snprintf(msg, sizeof(msg), "Skyrim-Wasm: G05 LoadGame bumped world epoch=%llu.\n",
                  static_cast<unsigned long long>(epoch));
    WriteLog(msg);
    const auto original = g_original_load_game.load(std::memory_order_acquire);
    return original != nullptr ? original(vm, a2, a3, a4, a5) : false;
}

void HookedDropAllRunningData(void *vm) {
    const auto epoch = g_world_epoch.fetch_add(1, std::memory_order_acq_rel) + 1;
    char msg[128]{};
    std::snprintf(msg, sizeof(msg),
                  "Skyrim-Wasm: G05 DropAllRunningData bumped world epoch=%llu.\n",
                  static_cast<unsigned long long>(epoch));
    WriteLog(msg);
    const auto original = g_original_drop_all.load(std::memory_order_acquire);
    if (original != nullptr) {
        original(vm);
    }
}

struct ExternalGuestRoute {
    std::string mod_id;
    std::string script_name;
    std::string function_name;
    std::shared_ptr<const skyrim_wasm::runtime::PreparedGuest> guest;
};

std::mutex g_external_guests_mutex;
std::vector<ExternalGuestRoute> g_external_guests;

void WriteApiError(char *buf, std::size_t buf_len, const char *msg) {
    if (buf != nullptr && buf_len > 0) {
        std::snprintf(buf, buf_len, "%s", msg != nullptr ? msg : "unknown error");
    }
}

bool ApiRegisterGuest(const char *mod_id, const std::uint8_t *wasm_bytes, std::size_t wasm_len,
                      const char *script_name, const char *function_name, char *error_buf,
                      std::size_t error_buf_len) {
    if (!g_runtime_ready.load(std::memory_order_acquire)) {
        WriteApiError(error_buf, error_buf_len, "Skyrim-Wasm runtime not initialized");
        return false;
    }
    if (mod_id == nullptr || mod_id[0] == '\0' || script_name == nullptr ||
        script_name[0] == '\0' || function_name == nullptr || function_name[0] == '\0' ||
        wasm_bytes == nullptr || wasm_len == 0) {
        WriteApiError(error_buf, error_buf_len, "invalid registration argument");
        return false;
    }

    std::shared_ptr<const skyrim_wasm::runtime::PreparedGuest> compiled;
    try {
        compiled = std::make_shared<const skyrim_wasm::runtime::PreparedGuest>(
            std::span<const std::uint8_t>(wasm_bytes, wasm_len));
    } catch (const std::exception &err) {
        WriteApiError(error_buf, error_buf_len, err.what());
        return false;
    } catch (...) {
        WriteApiError(error_buf, error_buf_len, "failed to compile guest module");
        return false;
    }

    std::lock_guard<std::mutex> lock(g_external_guests_mutex);
    for (auto &route : g_external_guests) {
        const bool same_target =
            skyrim_wasm::EqualsIgnoreAsciiCase(route.script_name, script_name) &&
            skyrim_wasm::EqualsIgnoreAsciiCase(route.function_name, function_name);
        if (!same_target) {
            continue;
        }
        if (route.mod_id != mod_id) {
            WriteApiError(error_buf, error_buf_len, "route already registered by another mod");
            return false;
        }
        route.guest = std::move(compiled);
        return true;
    }

    g_external_guests.push_back(ExternalGuestRoute{mod_id, script_name, function_name, compiled});
    char msg[256]{};
    std::snprintf(msg, sizeof(msg),
                  "Skyrim-Wasm: G10 registered external guest mod='%s' -> %s.%s.\n", mod_id,
                  script_name, function_name);
    WriteLog(msg);
    return true;
}

bool ApiUnregisterGuest(const char *mod_id) {
    if (mod_id == nullptr || mod_id[0] == '\0') {
        return false;
    }
    std::lock_guard<std::mutex> lock(g_external_guests_mutex);
    const auto removed = std::erase_if(
        g_external_guests, [&](const ExternalGuestRoute &r) { return r.mod_id == mod_id; });
    return removed > 0;
}

std::uint32_t ApiRegisteredGuestCount() {
    std::lock_guard<std::mutex> lock(g_external_guests_mutex);
    return static_cast<std::uint32_t>(g_external_guests.size());
}

std::shared_ptr<const skyrim_wasm::runtime::PreparedGuest>
FindExternalGuest(std::string_view script_name, std::string_view function_name,
                  std::string &out_mod_id) {
    std::lock_guard<std::mutex> lock(g_external_guests_mutex);
    for (const auto &route : g_external_guests) {
        if (skyrim_wasm::EqualsIgnoreAsciiCase(route.script_name, script_name) &&
            skyrim_wasm::EqualsIgnoreAsciiCase(route.function_name, function_name)) {
            out_mod_id = route.mod_id;
            return route.guest;
        }
    }
    return nullptr;
}

const SkyrimWasmApiV1 g_skyrim_wasm_api_v1{kSkyrimWasmApiVersion, sizeof(SkyrimWasmApiV1),
                                           &ApiRegisterGuest, &ApiUnregisterGuest,
                                           &ApiRegisteredGuestCount};

void EnterWaitingOnLatent(void *vm_raw, skyrim_wasm::StackView *stack) {
    if (vm_raw == nullptr || stack == nullptr) {
        return;
    }
    if (const auto set_fn = g_set_waiting_for_latent.load(std::memory_order_acquire)) {
        // OpenPapyrus's own SetWaitingForLatent locks runningStacksLock, inserts into
        // waitingLatentReturns using OpenPapyrus's allocator, and unlocks top->self.
        set_fn(vm_raw, stack->stack_id);
        return;
    }
    BSSpinLockGuard vm_lock(vm_raw);
    stack->state = 2;
}

void LeaveWaitingOnLatentLocked(void *vm_raw, std::uint32_t stack_id) {
    if (vm_raw == nullptr) {
        return;
    }
    if (const auto leave_fn = g_leave_waiting_for_latent.load(std::memory_order_acquire)) {
        // Safe to call while holding BSSpinLockGuard (runningStacksLock is reentrant).
        leave_fn(vm_raw, stack_id);
    }
}

struct G04InvocationContext {
    std::shared_ptr<const skyrim_wasm::runtime::PreparedGuest> owned_guest;
    const skyrim_wasm::runtime::PreparedGuest *guest{nullptr};
    std::string owned_label;
    const char *label{"G04"};
    void *vm{nullptr};
    skyrim_wasm::StackView *stack{nullptr};
    std::uint32_t stack_id{0};
    std::int32_t arg0{0};
    std::uint64_t epoch{0};
    std::atomic<bool> vm_completed{false};
};

std::mutex g_async_mutex;
std::condition_variable g_async_cv;
std::vector<std::shared_ptr<G04InvocationContext>> g_active_async;

void RegisterActiveAsync(const std::shared_ptr<G04InvocationContext> &ctx) {
    std::lock_guard<std::mutex> lock(g_async_mutex);
    g_active_async.push_back(ctx);
}

void UnregisterActiveAsync(const G04InvocationContext *ctx) {
    {
        std::lock_guard<std::mutex> lock(g_async_mutex);
        std::erase_if(g_active_async, [ctx](const std::shared_ptr<G04InvocationContext> &p) {
            return p.get() == ctx;
        });
    }
    g_async_cv.notify_all();
}

void AbortAsyncContext(G04InvocationContext &ctx, const char *reason) {
    const auto attempt_return = g_attempt_function_return.load(std::memory_order_acquire);
    if (!ctx.vm_completed.exchange(true, std::memory_order_acq_rel) && attempt_return != nullptr &&
        ctx.vm != nullptr && ctx.stack != nullptr) {
        BSSpinLockGuard vm_lock(ctx.vm);
        LeaveWaitingOnLatentLocked(ctx.vm, ctx.stack_id);
        ctx.stack->state = 0;
        StackSmartPtr smart{ctx.stack};
        attempt_return(ctx.vm, &smart, false, false, true);

        char msg[256]{};
        std::snprintf(msg, sizeof(msg),
                      "Skyrim-Wasm: G05 aborted in-flight %s (stackID=%u, epoch=%llu, %s).\n",
                      ctx.label, ctx.stack_id, static_cast<unsigned long long>(ctx.epoch), reason);
        WriteLog(msg);
    }
}

void CancelAllInFlightAsync() {
    std::vector<std::shared_ptr<G04InvocationContext>> snapshot;
    {
        std::lock_guard<std::mutex> lock(g_async_mutex);
        snapshot = g_active_async;
    }

    for (const auto &ctx : snapshot) {
        if (ctx != nullptr) {
            AbortAsyncContext(*ctx, "PreLoadGame");
        }
    }

    std::unique_lock<std::mutex> lock(g_async_mutex);
    g_async_cv.wait(lock, [] { return g_active_async.empty(); });
}

struct G04NativeReadState {
    std::mutex mtx;
    std::condition_variable cv;
    bool done{false};
    std::int32_t value{0};
    bool ok{false};
};

class G04NativeReadTask final : public SKSETaskInterface::TaskDelegate {
  public:
    G04NativeReadTask(std::uint64_t epoch, std::shared_ptr<G04NativeReadState> state)
        : epoch_(epoch), state_(std::move(state)) {
    }

    void Run() override {
        const DWORD tid = GetCurrentThreadId();
        const bool epoch_ok = (epoch_ == g_world_epoch.load(std::memory_order_acquire));
        {
            std::lock_guard<std::mutex> lock(state_->mtx);
            state_->ok = epoch_ok;
            state_->value = 100;
            state_->done = true;
        }
        char msg[160]{};
        std::snprintf(msg, sizeof(msg),
                      "Skyrim-Wasm: G04 native_read on SKSE task thread=%lu (ok=%d).\n",
                      static_cast<unsigned long>(tid), epoch_ok ? 1 : 0);
        WriteLog(msg);
        state_->cv.notify_one();
    }

    void Dispose() override {
        delete this;
    }

  private:
    std::uint64_t epoch_;
    std::shared_ptr<G04NativeReadState> state_;
};

bool G04NativeReadCallback(void *user_data, std::int32_t *out_value) {
    const auto *ctx = static_cast<const G04InvocationContext *>(user_data);
    if (ctx == nullptr || g_task_interface == nullptr || g_task_interface->AddTask == nullptr ||
        out_value == nullptr) {
        return false;
    }
    if (ctx->epoch != g_world_epoch.load(std::memory_order_acquire)) {
        return false;
    }

    auto state = std::make_shared<G04NativeReadState>();
    g_task_interface->AddTask(new G04NativeReadTask(ctx->epoch, state));

    std::unique_lock<std::mutex> lock(state->mtx);
    while (!state->done) {
        if (ctx->epoch != g_world_epoch.load(std::memory_order_acquire)) {
            return false;
        }
        state->cv.wait_for(lock, std::chrono::milliseconds(10));
    }
    *out_value = state->value;
    return state->ok;
}

bool G04WaitMsCallback(void *user_data, std::int32_t ms) {
    const auto *ctx = static_cast<const G04InvocationContext *>(user_data);
    if (ctx == nullptr || ms < 0) {
        return false;
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < deadline) {
        if (ctx->epoch != g_world_epoch.load(std::memory_order_acquire)) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return ctx->epoch == g_world_epoch.load(std::memory_order_acquire);
}

void G04LogCallback(void *, const char *msg, std::size_t len) {
    if (msg == nullptr || len == 0) {
        return;
    }
    std::string line = "Skyrim-Wasm: [guest] ";
    line.append(msg, len);
    line.push_back('\n');
    WriteLog(line.c_str());
}

template <typename Fn> class MainThreadLambdaTask final : public SKSETaskInterface::TaskDelegate {
  public:
    MainThreadLambdaTask(std::uint64_t epoch,
                         std::shared_ptr<skyrim_wasm::MainThreadTaskState> state, Fn fn)
        : epoch_(epoch), state_(std::move(state)), fn_(std::move(fn)) {
    }

    void Run() override {
        skyrim_wasm::ExecuteMainThreadTaskState(
            epoch_, state_, fn_, []() { return g_world_epoch.load(std::memory_order_acquire); });
    }

    void Dispose() override {
        delete this;
    }

  private:
    std::uint64_t epoch_;
    std::shared_ptr<skyrim_wasm::MainThreadTaskState> state_;
    Fn fn_;
};

thread_local const G04InvocationContext *t_sync_ctx = nullptr;
thread_local std::uint32_t t_sync_self_form_id = 0;
thread_local const void *t_sync_self_obj = nullptr;
#if defined(SKYRIM_WASM_USE_COMMONLIB)
thread_local std::vector<RE::BSTSmartPointer<RE::BSScript::Array>> t_sync_arrays;
thread_local std::vector<RE::BSTSmartPointer<RE::BSScript::Object>> t_sync_objects;

std::int32_t InternObjectPtr(RE::BSScript::Object *obj) {
    if (obj == nullptr) {
        return 0;
    }
    for (std::size_t i = 0; i < t_sync_objects.size(); ++i) {
        if (t_sync_objects[i].get() == obj) {
            return static_cast<std::int32_t>(i + 1);
        }
    }
    t_sync_objects.emplace_back(obj);
    return static_cast<std::int32_t>(t_sync_objects.size());
}

RE::BSTSmartPointer<RE::BSScript::Object> ResolveObjectPtr(std::int32_t handle) {
    if (handle <= 0) {
        return {};
    }
    const auto idx = static_cast<std::size_t>(handle - 1);
    if (idx < t_sync_objects.size()) {
        return t_sync_objects[idx];
    }
    return {};
}

std::int32_t InternArrayPtr(RE::BSTSmartPointer<RE::BSScript::Array> arr) {
    if (!arr) {
        return 0;
    }
    for (std::size_t i = 0; i < t_sync_arrays.size(); ++i) {
        if (t_sync_arrays[i].get() == arr.get()) {
            return static_cast<std::int32_t>(i + 1);
        }
    }
    t_sync_arrays.push_back(std::move(arr));
    return static_cast<std::int32_t>(t_sync_arrays.size());
}

RE::BSTSmartPointer<RE::BSScript::Array> ResolveArrayPtr(std::int32_t handle);
#endif

const G04InvocationContext *ResolveCtx(void *user_data) noexcept {
    return user_data != nullptr ? static_cast<const G04InvocationContext *>(user_data) : t_sync_ctx;
}

template <typename Fn> bool RunMainThreadTask(const G04InvocationContext *ctx, Fn &&fn) {
    if (ctx == nullptr) {
        return false;
    }
    if (ctx->epoch != g_world_epoch.load(std::memory_order_acquire)) {
        return false;
    }
    if (GetCurrentThreadId() == g_main_thread_id) {
        return fn();
    }
    if (g_task_interface == nullptr || g_task_interface->AddTask == nullptr) {
        return false;
    }
    auto state = std::make_shared<skyrim_wasm::MainThreadTaskState>();
    using TaskType = MainThreadLambdaTask<std::decay_t<Fn>>;
    g_task_interface->AddTask(new TaskType(ctx->epoch, state, std::forward<Fn>(fn)));

    return skyrim_wasm::WaitMainThreadTaskState(
        ctx->epoch, state, []() { return g_world_epoch.load(std::memory_order_acquire); },
        [](std::int64_t elapsed_ms) {
            char msg[160]{};
            std::snprintf(msg, sizeof(msg),
                          "Skyrim-Wasm: RunMainThreadTask waiting %lldms on thread=%lu "
                          "(main=%lu).\n",
                          static_cast<long long>(elapsed_ms),
                          static_cast<unsigned long>(GetCurrentThreadId()),
                          static_cast<unsigned long>(g_main_thread_id));
            WriteLog(msg);
        });
}

template <typename Fn> bool RunDirectTask(const G04InvocationContext *ctx, Fn &&fn) {
    if (ctx == nullptr || ctx->epoch != g_world_epoch.load(std::memory_order_acquire)) {
        return false;
    }
    return fn();
}

bool G04ReadGlobalI32Callback(void *user_data, std::uint32_t form_id, std::int32_t *out_value) {
    const auto *ctx = static_cast<const G04InvocationContext *>(user_data);
    if (out_value == nullptr) {
        return false;
    }
#if !defined(SKYRIM_WASM_USE_COMMONLIB)
    if (g_lookup_form_by_id.load(std::memory_order_acquire) == nullptr) {
        return false;
    }
#endif
    std::int32_t val = 0;
    const bool ok = RunMainThreadTask(ctx, [form_id, &val]() -> bool {
#if defined(SKYRIM_WASM_USE_COMMONLIB)
        if (auto *global = RE::TESForm::LookupByID<RE::TESGlobal>(form_id)) {
            val = static_cast<std::int32_t>(global->value);
            return true;
        }
#else
        const auto lookup = g_lookup_form_by_id.load(std::memory_order_acquire);
        if (lookup != nullptr) {
            const auto *form = static_cast<const std::byte *>(lookup(form_id));
            if (form != nullptr &&
                static_cast<std::uint8_t>(form[skyrim_wasm::kTesFormTypeOffset]) ==
                    skyrim_wasm::kFormTypeGlobal) {
                float fval = 0.0f;
                std::memcpy(&fval, form + skyrim_wasm::kTesGlobalValueOffset, sizeof(fval));
                val = static_cast<std::int32_t>(fval);
                return true;
            }
        }
#endif
        return false;
    });
    *out_value = val;
    char msg[160]{};
    std::snprintf(msg, sizeof(msg), "Skyrim-Wasm: read_global_i32(0x%08x) -> %d (ok=%d).\n",
                  form_id, val, ok ? 1 : 0);
    WriteLog(msg);
    return ok;
}

bool G04GetActorValueCallback(void *user_data, std::uint32_t form_id, std::uint32_t av_index,
                              float *out_value) {
    const auto *ctx = ResolveCtx(user_data);
    if (out_value == nullptr) {
        return false;
    }
    float val = 0.0f;
    const bool ok = RunDirectTask(ctx, [form_id, av_index, &val]() -> bool {
#if defined(SKYRIM_WASM_USE_COMMONLIB)
        if (auto *actor = RE::TESForm::LookupByID<RE::Actor>(form_id)) {
            if (auto *avo = actor->AsActorValueOwner()) {
                val = avo->GetActorValue(static_cast<RE::ActorValue>(av_index));
                return true;
            }
        }
#else
        (void)form_id;
        (void)av_index;
#endif
        return false;
    });
    *out_value = val;
    char msg[160]{};
    std::snprintf(msg, sizeof(msg),
                  "Skyrim-Wasm: get_actor_value(0x%08x, av=%u) -> %.2f (ok=%d).\n", form_id,
                  av_index, val, ok ? 1 : 0);
    WriteLog(msg);
    return ok;
}

bool G04GetRefPosZCallback(void *user_data, std::uint32_t form_id, float *out_value) {
    const auto *ctx = ResolveCtx(user_data);
    if (out_value == nullptr) {
        return false;
    }
    float val = 0.0f;
    const bool ok = RunDirectTask(ctx, [form_id, &val]() -> bool {
#if defined(SKYRIM_WASM_USE_COMMONLIB)
        if (auto *ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(form_id)) {
            val = ref->GetPositionZ();
            return true;
        }
#else
        (void)form_id;
#endif
        return false;
    });
    *out_value = val;
    char msg[160]{};
    std::snprintf(msg, sizeof(msg), "Skyrim-Wasm: get_ref_pos_z(0x%08x) -> %.2f (ok=%d).\n",
                  form_id, val, ok ? 1 : 0);
    WriteLog(msg);
    return ok;
}

void G04NotifyCallback(void *user_data, const char *msg, std::size_t len) {
    if (msg == nullptr || len == 0) {
        return;
    }
    const auto *ctx = static_cast<const G04InvocationContext *>(user_data);
    std::string text(msg, len);
    (void)RunMainThreadTask(ctx, [text]() -> bool {
#if defined(SKYRIM_WASM_USE_COMMONLIB)
        RE::DebugNotification(text.c_str());
        return true;
#else
        return false;
#endif
    });
    char log_msg[256]{};
    std::snprintf(log_msg, sizeof(log_msg), "Skyrim-Wasm: [notify] %s\n", text.c_str());
    WriteLog(log_msg);
}

bool G08GetSelfFormIdCallback(void *, std::uint32_t *out_form_id) {
    if (out_form_id == nullptr || t_sync_self_form_id == 0) {
        return false;
    }
    *out_form_id = t_sync_self_form_id;
    return true;
}

bool G08ReadGlobalF32Callback(void *user_data, std::uint32_t form_id, float *out_value) {
    const auto *ctx = ResolveCtx(user_data);
    if (out_value == nullptr) {
        return false;
    }
    float val = 0.0f;
    const bool ok = RunDirectTask(ctx, [form_id, &val]() -> bool {
#if defined(SKYRIM_WASM_USE_COMMONLIB)
        if (auto *global = RE::TESForm::LookupByID<RE::TESGlobal>(form_id)) {
            val = global->value;
            return true;
        }
#else
        (void)form_id;
#endif
        return false;
    });
    *out_value = val;
    return ok;
}

bool G08GetQuestStageCallback(void *user_data, std::uint32_t form_id, std::int32_t *out_stage) {
    const auto *ctx = ResolveCtx(user_data);
    if (out_stage == nullptr) {
        return false;
    }
    std::int32_t stage = 0;
    const bool ok = RunDirectTask(ctx, [form_id, &stage]() -> bool {
#if defined(SKYRIM_WASM_USE_COMMONLIB)
        if (auto *quest = RE::TESForm::LookupByID<RE::TESQuest>(form_id)) {
            stage = static_cast<std::int32_t>(quest->GetCurrentStageID());
            return true;
        }
#else
        (void)form_id;
#endif
        return false;
    });
    *out_stage = stage;
    return ok;
}

bool G08IsQuestStageDoneCallback(void *user_data, std::uint32_t form_id, std::int32_t stage_id,
                                 bool *out_done) {
    const auto *ctx = ResolveCtx(user_data);
    if (out_done == nullptr || stage_id < 0 || stage_id > 0xFFFF) {
        return false;
    }
    bool done = false;
    const bool ok = RunDirectTask(ctx, [form_id, stage_id, &done]() -> bool {
#if defined(SKYRIM_WASM_USE_COMMONLIB)
        if (auto *quest = RE::TESForm::LookupByID<RE::TESQuest>(form_id)) {
            if (quest->executedStages != nullptr) {
                for (const auto &entry : *quest->executedStages) {
                    if (entry.data.index == static_cast<std::uint16_t>(stage_id) &&
                        static_cast<bool>(entry)) {
                        done = true;
                        break;
                    }
                }
            }
            return true;
        }
#else
        (void)form_id;
#endif
        return false;
    });
    *out_done = done;
    return ok;
}

bool G08GetMemberFormIdCallback(void *, std::uint32_t member_index, std::uint32_t *out_form_id) {
    if (out_form_id == nullptr || t_sync_self_obj == nullptr || member_index < 2) {
        return false;
    }
    const auto *var = reinterpret_cast<const skyrim_wasm::VariableView *>(
        static_cast<const std::byte *>(t_sync_self_obj) + 0x30 +
        static_cast<std::size_t>(member_index - 2) * sizeof(skyrim_wasm::VariableView));
    const bool is_object_type =
        (var->raw_type == 1) || (var->raw_type >= 16 && (var->raw_type & 1ULL) == 0);
    if (!is_object_type || var->raw_value == 0) {
        return false;
    }
    const auto *obj = reinterpret_cast<const skyrim_wasm::ScriptObjectView *>(var->raw_value);
    if (obj->handle == 0 || obj->handle == 0x0000FFFF00000000ULL) {
        return false;
    }
    *out_form_id = static_cast<std::uint32_t>(obj->handle & 0xFFFFFFFFULL);
    return true;
}

bool G08IsQuestCompletedCallback(void *user_data, std::uint32_t form_id, bool *out_completed) {
    const auto *ctx = ResolveCtx(user_data);
    if (out_completed == nullptr) {
        return false;
    }
    bool completed = false;
    const bool ok = RunDirectTask(ctx, [form_id, &completed]() -> bool {
#if defined(SKYRIM_WASM_USE_COMMONLIB)
        if (auto *quest = RE::TESForm::LookupByID<RE::TESQuest>(form_id)) {
            completed = quest->IsCompleted();
            return true;
        }
#else
        (void)form_id;
#endif
        return false;
    });
    *out_completed = completed;
    return ok;
}

bool G08IsActorOnMountCallback(void *user_data, std::uint32_t form_id, bool *out_on_mount) {
    const auto *ctx = ResolveCtx(user_data);
    if (out_on_mount == nullptr) {
        return false;
    }
    bool on_mount = false;
    const bool ok = RunDirectTask(ctx, [form_id, &on_mount]() -> bool {
#if defined(SKYRIM_WASM_USE_COMMONLIB)
        if (auto *actor = RE::TESForm::LookupByID<RE::Actor>(form_id)) {
            on_mount = actor->IsOnMount();
            return true;
        }
#else
        (void)form_id;
#endif
        return false;
    });
    *out_on_mount = on_mount;
    return ok;
}

skyrim_wasm::VariableView *ResolveMemberVar(std::uint32_t member_index) noexcept {
    if (t_sync_self_obj == nullptr || member_index < 2) {
        return nullptr;
    }
    return reinterpret_cast<skyrim_wasm::VariableView *>(
        static_cast<std::byte *>(const_cast<void *>(t_sync_self_obj)) + 0x30 +
        static_cast<std::size_t>(member_index - 2) * sizeof(skyrim_wasm::VariableView));
}

bool G08ReadMemberI32Callback(void *, std::uint32_t member_index, std::int32_t *out_value) {
    const auto *var = ResolveMemberVar(member_index);
    if (var == nullptr || out_value == nullptr) {
        return false;
    }
    if (var->raw_type == 0ULL) {
        *out_value = 0;
        return true;
    }
    if (var->raw_type == skyrim_wasm::kRawTypeBool) {
        *out_value = (var->raw_value & 1ULL) != 0 ? 1 : 0;
        return true;
    }
    if (var->raw_type == skyrim_wasm::kRawTypeInt) {
        *out_value = static_cast<std::int32_t>(var->raw_value);
        return true;
    }
    // Truthiness/handle check for non-scalar member variables (e.g. `if myArray`).
    *out_value = (var->raw_value != 0) ? 1 : 0;
    return true;
}

bool G08ReadMemberF32Callback(void *, std::uint32_t member_index, float *out_value) {
    const auto *var = ResolveMemberVar(member_index);
    if (var == nullptr || out_value == nullptr || var->raw_type != skyrim_wasm::kRawTypeFloat) {
        return false;
    }
    const auto bits = static_cast<std::uint32_t>(var->raw_value);
    std::memcpy(out_value, &bits, sizeof(bits));
    return true;
}

bool G08WriteMemberI32Callback(void *, std::uint32_t member_index, std::int32_t value) {
    auto *var = ResolveMemberVar(member_index);
    if (var == nullptr ||
        (var->raw_type != skyrim_wasm::kRawTypeInt && var->raw_type != skyrim_wasm::kRawTypeBool)) {
        return false;
    }
    var->raw_value = (var->raw_type == skyrim_wasm::kRawTypeBool)
                         ? (value != 0 ? 1ULL : 0ULL)
                         : static_cast<std::uint64_t>(static_cast<std::uint32_t>(value));
    return true;
}

bool G08WriteMemberF32Callback(void *, std::uint32_t member_index, float value) {
    auto *var = ResolveMemberVar(member_index);
    if (var == nullptr || var->raw_type != skyrim_wasm::kRawTypeFloat) {
        return false;
    }
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    var->raw_value = static_cast<std::uint64_t>(bits);
    return true;
}

std::uint32_t HashPropNameLower(const char *s) noexcept {
    std::uint32_t hash = 2166136261U;
    if (s == nullptr) {
        return hash;
    }
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(s); *p != 0; ++p) {
        unsigned char ch = *p;
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<unsigned char>(ch - 'A' + 'a');
        }
        hash ^= ch;
        hash *= 16777619U;
    }
    return hash;
}

bool ResolveAutoPropOrConst(
    std::uint32_t obj_form_id, std::uint32_t prop_hash, const skyrim_wasm::VariableView *&out_var,
    std::optional<skyrim_wasm::runtime::ConstReturnValue> &out_const) noexcept {
    out_var = nullptr;
    out_const = std::nullopt;
#if defined(SKYRIM_WASM_USE_COMMONLIB)
    if (obj_form_id != 0 || t_sync_self_obj == nullptr) {
        return false;
    }
    const auto *obj = static_cast<const skyrim_wasm::ScriptObjectView *>(t_sync_self_obj);
    const auto *type_info = static_cast<const RE::BSScript::ObjectTypeInfo *>(obj->type_info);
    while (type_info != nullptr) {
        const auto count = type_info->GetNumProperties();
        const auto *props = type_info->GetPropertyIter();
        if (props != nullptr) {
            for (std::uint32_t i = 0; i < count; ++i) {
                if (HashPropNameLower(props[i].name.c_str()) == prop_hash) {
                    const std::int32_t auto_idx =
                        static_cast<std::int32_t>(props[i].info.autoVarIndex);
                    if (auto_idx >= 0) {
                        out_var = reinterpret_cast<const skyrim_wasm::VariableView *>(
                            static_cast<const std::byte *>(t_sync_self_obj) + 0x30 +
                            static_cast<std::size_t>(auto_idx) * sizeof(skyrim_wasm::VariableView));
                        return true;
                    }
                    const auto *getter = props[i].info.getFunction.get();
                    if (getter != nullptr && !getter->GetIsNative()) {
                        const auto *fn_view =
                            reinterpret_cast<const skyrim_wasm::ScriptFunctionView *>(getter);
                        if (fn_view->instructions != nullptr && fn_view->num_instruction_bits > 0) {
                            const skyrim_wasm::runtime::PackedFunctionView packed{
                                fn_view->num_instruction_bits,
                                fn_view->jump_target_bit_count,
                                fn_view->local_var_bit_count,
                                fn_view->member_var_bit_count,
                                fn_view->instructions,
                                fn_view->parameter_count,
                                {},
                                fn_view->return_type,
                                {},
                            };
                            out_const = skyrim_wasm::runtime::TryDecodeConstReturn(packed);
                            if (out_const.has_value() && out_const->is_member) {
                                out_var = ResolveMemberVar(out_const->member_index);
                                out_const = std::nullopt;
                                return out_var != nullptr;
                            }
                            return out_const.has_value();
                        }
                    }
                    return false;
                }
            }
        }
        type_info = type_info->GetParent();
    }
#else
    (void)obj_form_id;
    (void)prop_hash;
#endif
    return false;
}

bool G08PropGetI32Callback(void *, std::uint32_t obj_form_id, std::uint32_t prop_hash,
                           std::int32_t *out_value) {
    const skyrim_wasm::VariableView *var = nullptr;
    std::optional<skyrim_wasm::runtime::ConstReturnValue> cval;
    if (out_value == nullptr || !ResolveAutoPropOrConst(obj_form_id, prop_hash, var, cval)) {
        char log_buf[160]{};
        std::snprintf(log_buf, sizeof(log_buf),
                      "Skyrim-Wasm: prop_get_i32 unresolved form_id=0x%08x prop_hash=0x%08x.\n",
                      obj_form_id, prop_hash);
        WriteLog(log_buf);
        return false;
    }
    if (cval.has_value()) {
        if (cval->raw_type == skyrim_wasm::kRawTypeInt) {
            *out_value = cval->int_value;
            return true;
        }
        if (cval->raw_type == skyrim_wasm::kRawTypeBool) {
            *out_value = cval->bool_value ? 1 : 0;
            return true;
        }
        char log_buf[160]{};
        std::snprintf(
            log_buf, sizeof(log_buf),
            "Skyrim-Wasm: prop_get_i32 const type=%llu form_id=0x%08x prop_hash=0x%08x.\n",
            static_cast<unsigned long long>(cval->raw_type), obj_form_id, prop_hash);
        WriteLog(log_buf);
        return false;
    }
    if (var == nullptr ||
        (var->raw_type != skyrim_wasm::kRawTypeInt && var->raw_type != skyrim_wasm::kRawTypeBool)) {
        char log_buf[160]{};
        std::snprintf(log_buf, sizeof(log_buf),
                      "Skyrim-Wasm: prop_get_i32 var type=%llu form_id=0x%08x prop_hash=0x%08x.\n",
                      static_cast<unsigned long long>(var != nullptr ? var->raw_type : 0ULL),
                      obj_form_id, prop_hash);
        WriteLog(log_buf);
        return false;
    }
    *out_value = (var->raw_type == skyrim_wasm::kRawTypeBool)
                     ? ((var->raw_value & 1ULL) != 0 ? 1 : 0)
                     : static_cast<std::int32_t>(var->raw_value);
    return true;
}

bool G08PropGetF32Callback(void *, std::uint32_t obj_form_id, std::uint32_t prop_hash,
                           float *out_value) {
    const skyrim_wasm::VariableView *var = nullptr;
    std::optional<skyrim_wasm::runtime::ConstReturnValue> cval;
    if (out_value == nullptr || !ResolveAutoPropOrConst(obj_form_id, prop_hash, var, cval)) {
        char log_buf[160]{};
        std::snprintf(log_buf, sizeof(log_buf),
                      "Skyrim-Wasm: prop_get_f32 unresolved form_id=0x%08x prop_hash=0x%08x.\n",
                      obj_form_id, prop_hash);
        WriteLog(log_buf);
        return false;
    }
    if (cval.has_value()) {
        if (cval->raw_type != skyrim_wasm::kRawTypeFloat) {
            return false;
        }
        std::memcpy(out_value, &cval->float_bits, sizeof(*out_value));
        return true;
    }
    if (var == nullptr || var->raw_type != skyrim_wasm::kRawTypeFloat) {
        return false;
    }
    const auto bits = static_cast<std::uint32_t>(var->raw_value);
    std::memcpy(out_value, &bits, sizeof(bits));
    return true;
}

bool CopyVariableString(const skyrim_wasm::VariableView *var, char *out_buf, std::size_t out_cap,
                        std::size_t *out_len) {
    if (var == nullptr || out_buf == nullptr || out_len == nullptr) {
        return false;
    }
    if (var->raw_type == 0) {
        *out_len = 0;
        return true;
    }
    if (var->raw_type != 2) {
        return false;
    }
#if defined(SKYRIM_WASM_USE_COMMONLIB)
    const auto *re_var = reinterpret_cast<const RE::BSScript::Variable *>(var);
    if (!re_var->IsString()) {
        return false;
    }
    const std::string_view sv = re_var->GetString();
    if (sv.size() > out_cap) {
        return false;
    }
    if (!sv.empty()) {
        std::memcpy(out_buf, sv.data(), sv.size());
    }
    *out_len = sv.size();
    return true;
#else
    (void)out_cap;
    return false;
#endif
}

bool G08PropGetStrCallback(void *, std::uint32_t obj_form_id, std::uint32_t prop_hash,
                           char *out_buf, std::size_t out_cap, std::size_t *out_len) {
    const skyrim_wasm::VariableView *var = nullptr;
    std::optional<skyrim_wasm::runtime::ConstReturnValue> cval;
    if (out_buf == nullptr || out_len == nullptr ||
        !ResolveAutoPropOrConst(obj_form_id, prop_hash, var, cval)) {
        return false;
    }
    if (cval.has_value()) {
        if (cval->raw_type != 2) {
            return false;
        }
        const std::string_view sv(cval->string_value != nullptr ? cval->string_value : "");
        if (sv.size() > out_cap) {
            return false;
        }
        if (!sv.empty()) {
            std::memcpy(out_buf, sv.data(), sv.size());
        }
        *out_len = sv.size();
        return true;
    }
    return CopyVariableString(var, out_buf, out_cap, out_len);
}

bool G08ReadMemberStrCallback(void *, std::uint32_t member_index, char *out_buf,
                              std::size_t out_cap, std::size_t *out_len) {
    if (out_buf == nullptr || out_len == nullptr) {
        return false;
    }
    if (member_index == 1) {
#if defined(SKYRIM_WASM_USE_COMMONLIB)
        if (t_sync_self_obj == nullptr) {
            return false;
        }
        const auto *self_re = reinterpret_cast<const RE::BSScript::Object *>(t_sync_self_obj);
        const char *state_cstr = self_re->currentState.c_str();
        const std::string_view sv(state_cstr != nullptr ? state_cstr : "");
        if (sv.size() > out_cap) {
            return false;
        }
        if (!sv.empty()) {
            std::memcpy(out_buf, sv.data(), sv.size());
        }
        *out_len = sv.size();
        return true;
#else
        (void)out_cap;
        return false;
#endif
    }
    return CopyVariableString(ResolveMemberVar(member_index), out_buf, out_cap, out_len);
}

bool G08StartQuestCallback(void *user_data, std::uint32_t form_id, bool *out_started) {
    const auto *ctx = ResolveCtx(user_data);
    if (out_started == nullptr) {
        return false;
    }
    bool started = false;
    const bool ok = RunMainThreadTask(ctx, [form_id, &started]() -> bool {
#if defined(SKYRIM_WASM_USE_COMMONLIB)
        if (auto *quest = RE::TESForm::LookupByID<RE::TESQuest>(form_id)) {
            started = quest->Start();
            return true;
        }
#else
        (void)form_id;
#endif
        return false;
    });
    *out_started = started;
    return ok;
}

bool InvokeNativeFunctionSync(const G04InvocationContext *ctx, const void *self_obj_raw,
                              bool is_static, std::string_view class_name,
                              std::int32_t receiver_kind, std::uint32_t member_index,
                              std::string_view fn_name,
                              std::span<const skyrim_wasm::runtime::PreparedGuest::NativeArg> args,
                              skyrim_wasm::runtime::PreparedGuest::ScalarKind ret_kind,
                              std::uint32_t *out_raw_bits, std::string *out_str = nullptr) {
    if (out_raw_bits == nullptr || args.size() > 32) {
        return false;
    }
    *out_raw_bits = 0;
    if (out_str != nullptr) {
        out_str->clear();
    }
#if defined(SKYRIM_WASM_USE_COMMONLIB)
    std::string class_str(class_name);
    std::string fn_str(fn_name);

    struct ArgCopy {
        skyrim_wasm::runtime::PreparedGuest::NativeArg::Kind kind;
        std::uint32_t raw_bits;
        std::string str;
    };

    std::vector<ArgCopy> copied_args;
    copied_args.reserve(args.size());
    for (const auto &arg : args) {
        ArgCopy c{};
        c.kind = arg.kind;
        c.raw_bits = arg.raw_bits;
        if (arg.kind == skyrim_wasm::runtime::PreparedGuest::NativeArg::Kind::String &&
            arg.str_ptr != nullptr && arg.str_len > 0) {
            c.str.assign(arg.str_ptr, arg.str_len);
        }
        copied_args.push_back(std::move(c));
    }

    std::uint32_t result_bits = 0;
    const char *fail_reason = "unknown";
    bool receiver_was_none = false;
    auto resolve_target = [&](RE::BSScript::Internal::VirtualMachine *vm,
                              RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> &type_info,
                              RE::BSScript::Variable &base_val,
                              RE::BSTSmartPointer<RE::BSScript::IFunction> &fn,
                              bool allow_load) -> bool {
        if (vm == nullptr) {
            fail_reason = "no_vm";
            return false;
        }
        if (is_static) {
            const RE::BSFixedString cls(class_str.c_str());
            const bool got = allow_load ? vm->GetScriptObjectType1(cls, type_info)
                                        : vm->GetScriptObjectTypeNoLoad1(cls, type_info);
            if (!got || !type_info) {
                fail_reason = "no_static_type";
                return false;
            }
            base_val.SetNone();
        } else {
            if (self_obj_raw == nullptr) {
                receiver_was_none = true;
                return false;
            }
            auto *self_obj = const_cast<RE::BSScript::Object *>(
                static_cast<const RE::BSScript::Object *>(self_obj_raw));
            if (receiver_kind == 3) {
                auto target_obj = ResolveObjectPtr(static_cast<std::int32_t>(member_index));
                if (!target_obj) {
                    // Calling a method on None in Papyrus is a no-op returning None/0/false.
                    receiver_was_none = true;
                    return false;
                }
                type_info.reset(target_obj->GetTypeInfo());
                base_val.SetObject(target_obj);
            } else if (receiver_kind == 0 || receiver_kind == 2) {
                auto *base_type = self_obj->GetTypeInfo();
                type_info.reset(receiver_kind == 2 && base_type != nullptr ? base_type->GetParent()
                                                                           : base_type);
                if (!type_info) {
                    fail_reason = "no_self_type";
                    return false;
                }
                base_val.SetObject(RE::BSTSmartPointer<RE::BSScript::Object>(self_obj));
            } else {
                if (member_index < 2) {
                    fail_reason = "invalid_member_index";
                    return false;
                }
                const auto *mem_var = reinterpret_cast<const RE::BSScript::Variable *>(
                    reinterpret_cast<const std::byte *>(self_obj) + 0x30 +
                    static_cast<std::size_t>(member_index - 2) * sizeof(RE::BSScript::Variable));
                if (!mem_var->IsObject()) {
                    // Calling a method on a None member in Papyrus is a no-op returning None/0.
                    receiver_was_none = true;
                    return false;
                }
#pragma push_macro("GetObject")
#undef GetObject
                auto target_obj = mem_var->GetObject();
#pragma pop_macro("GetObject")
                if (!target_obj) {
                    receiver_was_none = true;
                    return false;
                }
                type_info.reset(target_obj->GetTypeInfo());
                base_val.SetObject(target_obj);
            }
        }
        fn = FindSyncNativeFunction(type_info.get(), fn_str.c_str(), is_static);
        if (!fn) {
            fail_reason = "fn_not_found";
            return false;
        }
        if (!IsSyncNativeEligible(fn.get())) {
            fail_reason = "fn_not_eligible";
            return false;
        }
        return true;
    };

    auto dispatch_target = [&](RE::BSScript::Internal::VirtualMachine *vm,
                               const RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> &type_info,
                               RE::BSScript::Variable &base_val,
                               const RE::BSTSmartPointer<RE::BSScript::IFunction> &fn) -> bool {
        const auto *native_fn =
            static_cast<const RE::BSScript::NF_util::NativeFunctionBase *>(fn.get());
        if (native_fn->GetParamCount() != copied_args.size()) {
            fail_reason = "param_count_mismatch";
            return false;
        }

        constexpr std::size_t kMaxNativeArgs = 32;
        alignas(16) std::byte page_buf[4 + sizeof(RE::BSScript::StackFrame) +
                                       kMaxNativeArgs * sizeof(RE::BSScript::Variable)]{};
        auto *page = reinterpret_cast<RE::BSScript::MemoryPage *>(page_buf);
        page->pageSize = static_cast<std::uint32_t>(
            sizeof(RE::BSScript::StackFrame) + copied_args.size() * sizeof(RE::BSScript::Variable));
        auto *frame = reinterpret_cast<RE::BSScript::StackFrame *>(page_buf + 4);
        auto *frame_args = reinterpret_cast<RE::BSScript::Variable *>(
            page_buf + 4 + sizeof(RE::BSScript::StackFrame));

        alignas(RE::BSScript::Stack) std::byte stack_buf[sizeof(RE::BSScript::Stack)]{};
        auto *fake_stack = reinterpret_cast<RE::BSScript::Stack *>(stack_buf);
        std::construct_at(&fake_stack->pages);
        fake_stack->pages.resize(1);
        fake_stack->pages[0].page.reset(page);
        fake_stack->pages[0].availableMemoryInBytes = 0;
        fake_stack->top = frame;
        fake_stack->frames = 1;
        fake_stack->stackID = ctx->stack_id;

        frame->parent = fake_stack;
        std::construct_at(&frame->owningFunction, fn);
        std::construct_at(&frame->owningObjectType, type_info);
        frame->self = base_val;
        frame->size = static_cast<std::uint32_t>(copied_args.size());
        frame->instructionsValid = false;

        for (std::size_t i = 0; i < copied_args.size(); ++i) {
            std::construct_at(&frame_args[i]);
            const auto &arg = copied_args[i];
            switch (arg.kind) {
            case skyrim_wasm::runtime::PreparedGuest::NativeArg::Kind::Int: {
                std::int32_t v = 0;
                std::memcpy(&v, &arg.raw_bits, sizeof(v));
                frame_args[i].SetSInt(v);
                break;
            }
            case skyrim_wasm::runtime::PreparedGuest::NativeArg::Kind::Float: {
                float v = 0.0f;
                std::memcpy(&v, &arg.raw_bits, sizeof(v));
                frame_args[i].SetFloat(v);
                break;
            }
            case skyrim_wasm::runtime::PreparedGuest::NativeArg::Kind::Bool:
                frame_args[i].SetBool(arg.raw_bits != 0);
                break;
            case skyrim_wasm::runtime::PreparedGuest::NativeArg::Kind::String:
                frame_args[i].SetString(arg.str);
                break;
            case skyrim_wasm::runtime::PreparedGuest::NativeArg::Kind::Object: {
                auto obj = ResolveObjectPtr(static_cast<std::int32_t>(arg.raw_bits));
                RE::BSFixedString param_name;
                RE::BSScript::TypeInfo param_type;
                native_fn->GetParam(static_cast<std::uint32_t>(i), param_name, param_type);
                SetObjectWithType(vm, frame_args[i], obj, param_type);
                break;
            }
            case skyrim_wasm::runtime::PreparedGuest::NativeArg::Kind::Array: {
                auto arr = ResolveArrayPtr(static_cast<std::int32_t>(arg.raw_bits));
                if (arr) {
                    frame_args[i].SetArray(arr);
                } else {
                    frame_args[i].SetNone();
                }
                break;
            }
            default:
                frame_args[i].SetNone();
                break;
            }
        }

        RE::BSScript::Variable result_val;
        const bool dispatched =
            native_fn->MarshallAndDispatch(base_val, *vm, ctx->stack_id, result_val, *frame);

        for (std::size_t i = 0; i < copied_args.size(); ++i) {
            std::destroy_at(&frame_args[i]);
        }
        std::destroy_at(&frame->self);
        std::destroy_at(&frame->owningObjectType);
        std::destroy_at(&frame->owningFunction);
        std::memset(&fake_stack->pages[0].page, 0, sizeof(fake_stack->pages[0].page));
        std::destroy_at(&fake_stack->pages);

        if (!dispatched) {
            fail_reason = "marshall_dispatch_failed";
            return false;
        }
        switch (ret_kind) {
        case skyrim_wasm::runtime::PreparedGuest::ScalarKind::None:
            result_bits = 0;
            return true;
        case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Int: {
            const std::int32_t v = result_val.IsInt() ? result_val.GetSInt() : 0;
            std::memcpy(&result_bits, &v, sizeof(result_bits));
            return true;
        }
        case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Float: {
            const float v =
                result_val.IsFloat()
                    ? result_val.GetFloat()
                    : (result_val.IsInt() ? static_cast<float>(result_val.GetSInt()) : 0.0f);
            std::memcpy(&result_bits, &v, sizeof(result_bits));
            return true;
        }
        case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Bool: {
            const bool b = result_val.IsBool()
                               ? result_val.GetBool()
                               : (result_val.IsInt() ? (result_val.GetSInt() != 0) : false);
            result_bits = b ? 1U : 0U;
            return true;
        }
        case skyrim_wasm::runtime::PreparedGuest::ScalarKind::String: {
            if (out_str != nullptr && result_val.IsString()) {
                const auto s = result_val.GetString();
                out_str->assign(s.data(), s.size());
            }
            result_bits = 0;
            return true;
        }
        case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Object: {
            if (result_val.IsObject()) {
#pragma push_macro("GetObject")
#undef GetObject
                auto obj = result_val.GetObject();
#pragma pop_macro("GetObject")
                result_bits = static_cast<std::uint32_t>(InternObjectPtr(obj.get()));
            } else {
                result_bits = 0;
            }
            return true;
        }
        case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Array: {
            if (result_val.IsArray()) {
                result_bits = static_cast<std::uint32_t>(InternArrayPtr(result_val.GetArray()));
            } else {
                result_bits = 0;
            }
            return true;
        }
        }
        return false;
    };

    bool ok = false;
    std::string resolved_type_name;
    if (auto *vm = RE::BSScript::Internal::VirtualMachine::GetSingleton()) {
        RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> type_info;
        RE::BSScript::Variable base_val;
        RE::BSTSmartPointer<RE::BSScript::IFunction> fn;
        if (resolve_target(vm, type_info, base_val, fn, false)) {
            if (type_info) {
                resolved_type_name = type_info->GetName();
            }
            ok = RunDirectTask(
                ctx, [&]() -> bool { return dispatch_target(vm, type_info, base_val, fn); });
        } else if (type_info) {
            resolved_type_name = type_info->GetName();
        }
    }
    if (receiver_was_none) {
        *out_raw_bits = 0;
        return true;
    }
    if (!ok && !is_static && std::strcmp(fail_reason, "fn_not_found") == 0) {
        // Calling a method that does not exist on the receiver's runtime type logs and returns
        // None.
        char log_buf[256]{};
        std::snprintf(log_buf, sizeof(log_buf),
                      "Skyrim-Wasm: native_sync missing method (%s.%s, rk=%d, mem=%u, args=%zu) -> "
                      "returning None.\n",
                      resolved_type_name.empty() ? class_str.c_str() : resolved_type_name.c_str(),
                      fn_str.c_str(), receiver_kind, member_index, copied_args.size());
        WriteLog(log_buf);
        *out_raw_bits = 0;
        return true;
    }
    *out_raw_bits = result_bits;
    if (!ok) {
        char log_buf[256]{};
        std::snprintf(log_buf, sizeof(log_buf),
                      "Skyrim-Wasm: native_sync failed (%s.%s, static=%d, rk=%d, mem=%u, "
                      "args=%zu, reason=%s).\n",
                      resolved_type_name.empty() ? class_str.c_str() : resolved_type_name.c_str(),
                      fn_str.c_str(), is_static ? 1 : 0, receiver_kind, member_index,
                      copied_args.size(), fail_reason);
        WriteLog(log_buf);
    }
    return ok;
#else
    (void)ctx;
    (void)self_obj_raw;
    (void)is_static;
    (void)class_name;
    (void)receiver_kind;
    (void)member_index;
    (void)fn_name;
    (void)args;
    (void)ret_kind;
    return false;
#endif
}

bool G08CallNativeStaticCallback(void *user_data, const char *class_name, size_t class_len,
                                 const char *fn_name, size_t fn_len,
                                 const skyrim_wasm::runtime::PreparedGuest::NativeArg *args_ptr,
                                 size_t args_len,
                                 skyrim_wasm::runtime::PreparedGuest::ScalarKind ret_kind,
                                 std::uint32_t *out_raw_bits) {
    const auto *ctx = ResolveCtx(user_data);
    const std::span<const skyrim_wasm::runtime::PreparedGuest::NativeArg> args(args_ptr, args_len);
    return InvokeNativeFunctionSync(ctx, nullptr, true, std::string_view(class_name, class_len), 0,
                                    0, std::string_view(fn_name, fn_len), args, ret_kind,
                                    out_raw_bits);
}

bool G08CallNativeMethodCallback(void *user_data, std::int32_t receiver_kind,
                                 std::uint32_t member_index, const char *fn_name, size_t fn_len,
                                 const skyrim_wasm::runtime::PreparedGuest::NativeArg *args_ptr,
                                 size_t args_len,
                                 skyrim_wasm::runtime::PreparedGuest::ScalarKind ret_kind,
                                 std::uint32_t *out_raw_bits) {
    const auto *ctx = ResolveCtx(user_data);
    const void *self_obj_raw = t_sync_self_obj;
    const std::span<const skyrim_wasm::runtime::PreparedGuest::NativeArg> args(args_ptr, args_len);
    return InvokeNativeFunctionSync(ctx, self_obj_raw, false, {}, receiver_kind, member_index,
                                    std::string_view(fn_name, fn_len), args, ret_kind,
                                    out_raw_bits);
}

#if defined(SKYRIM_WASM_USE_COMMONLIB)
RE::BSTSmartPointer<RE::BSScript::Array> ResolveArrayPtr(std::int32_t handle) {
    if (handle == 0) {
        return {};
    }
    if (handle > 0) {
        const auto idx = static_cast<std::size_t>(handle - 1);
        if (idx < t_sync_arrays.size()) {
            return t_sync_arrays[idx];
        }
        return {};
    }
    const auto *var = ResolveMemberVar(static_cast<std::uint32_t>(-handle));
    if (var == nullptr) {
        return {};
    }
    const auto *re_var = reinterpret_cast<const RE::BSScript::Variable *>(var);
    if (!re_var->IsArray()) {
        return {};
    }
    return re_var->GetArray();
}
#endif

bool G08ArrayCreateCallback(void *user_data, std::uint32_t elem_raw_type, std::int32_t length,
                            std::int32_t *out_handle) {
    const auto *ctx = ResolveCtx(user_data);
    if (out_handle == nullptr || length < 0 || length > 65536) {
        return false;
    }
    *out_handle = 0;
#if defined(SKYRIM_WASM_USE_COMMONLIB)
    RE::BSTSmartPointer<RE::BSScript::Array> created;
    const bool ok = RunDirectTask(ctx, [&]() -> bool {
        auto *vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (vm == nullptr) {
            return false;
        }
        const RE::BSFixedString elem_cls(elem_raw_type == 1 ? "Form" : "");
        return vm->CreateArray2(static_cast<RE::BSScript::TypeInfo::RawType>(elem_raw_type),
                                elem_cls, static_cast<std::uint32_t>(length), created) &&
               created != nullptr;
    });
    if (!ok || !created) {
        char log_buf[160]{};
        std::snprintf(log_buf, sizeof(log_buf),
                      "Skyrim-Wasm: array_create failed elem_raw_type=%u length=%d ok=%d.\n",
                      elem_raw_type, length, ok ? 1 : 0);
        WriteLog(log_buf);
        return false;
    }
    t_sync_arrays.push_back(std::move(created));
    *out_handle = static_cast<std::int32_t>(t_sync_arrays.size());
    return true;
#else
    (void)ctx;
    (void)elem_raw_type;
    return false;
#endif
}

bool G08ArrayLengthCallback(void *, std::int32_t array_handle, std::int32_t *out_length) {
    if (out_length == nullptr) {
        return false;
    }
#if defined(SKYRIM_WASM_USE_COMMONLIB)
    if (array_handle == 0) {
        *out_length = 0;
        return true;
    }
    const auto arr = ResolveArrayPtr(array_handle);
    if (!arr) {
        *out_length = 0;
        return true;
    }
    *out_length = static_cast<std::int32_t>(arr->size());
    return true;
#else
    (void)array_handle;
    return false;
#endif
}

bool G08ArrayGetCallback(void *, std::int32_t array_handle, std::int32_t index,
                         skyrim_wasm::runtime::PreparedGuest::ScalarKind elem_kind,
                         std::uint32_t *out_raw_bits) {
    if (out_raw_bits == nullptr || index < 0) {
        return false;
    }
    *out_raw_bits = 0;
#if defined(SKYRIM_WASM_USE_COMMONLIB)
    const auto arr = ResolveArrayPtr(array_handle);
    if (!arr || static_cast<std::uint32_t>(index) >= arr->size()) {
        return false;
    }
    const auto &elem = (*arr)[static_cast<std::uint32_t>(index)];
    switch (elem_kind) {
    case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Int: {
        const std::int32_t v = elem.IsInt() ? elem.GetSInt() : 0;
        std::memcpy(out_raw_bits, &v, sizeof(v));
        return true;
    }
    case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Float: {
        const float v = elem.IsFloat() ? elem.GetFloat()
                                       : (elem.IsInt() ? static_cast<float>(elem.GetSInt()) : 0.0f);
        std::memcpy(out_raw_bits, &v, sizeof(v));
        return true;
    }
    case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Bool:
        *out_raw_bits =
            (elem.IsBool() ? elem.GetBool() : (elem.IsInt() && elem.GetSInt() != 0)) ? 1U : 0U;
        return true;
    case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Object: {
        if (elem.IsObject()) {
#pragma push_macro("GetObject")
#undef GetObject
            auto obj = elem.GetObject();
#pragma pop_macro("GetObject")
            *out_raw_bits = static_cast<std::uint32_t>(InternObjectPtr(obj.get()));
        } else {
            *out_raw_bits = 0;
        }
        return true;
    }
    default:
        return false;
    }
#else
    (void)array_handle;
    (void)elem_kind;
    return false;
#endif
}

bool G08ArrayGetStrCallback(void *, std::int32_t array_handle, std::int32_t index, char *out_buf,
                            std::size_t out_cap, std::size_t *out_len) {
    if (out_buf == nullptr || out_len == nullptr || index < 0) {
        return false;
    }
#if defined(SKYRIM_WASM_USE_COMMONLIB)
    const auto arr = ResolveArrayPtr(array_handle);
    if (!arr || static_cast<std::uint32_t>(index) >= arr->size()) {
        return false;
    }
    const auto &elem = (*arr)[static_cast<std::uint32_t>(index)];
    const std::string_view sv = elem.IsString() ? elem.GetString() : std::string_view{};
    if (sv.size() > out_cap) {
        return false;
    }
    if (!sv.empty()) {
        std::memcpy(out_buf, sv.data(), sv.size());
    }
    *out_len = sv.size();
    return true;
#else
    (void)array_handle;
    (void)out_cap;
    return false;
#endif
}

bool G08ArraySetCallback(void *, std::int32_t array_handle, std::int32_t index,
                         skyrim_wasm::runtime::PreparedGuest::ScalarKind elem_kind,
                         std::uint32_t raw_bits) {
    if (index < 0) {
        return false;
    }
#if defined(SKYRIM_WASM_USE_COMMONLIB)
    const auto arr = ResolveArrayPtr(array_handle);
    if (!arr || static_cast<std::uint32_t>(index) >= arr->size()) {
        return false;
    }
    auto &elem = (*arr)[static_cast<std::uint32_t>(index)];
    switch (elem_kind) {
    case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Int: {
        std::int32_t v = 0;
        std::memcpy(&v, &raw_bits, sizeof(v));
        elem.SetSInt(v);
        return true;
    }
    case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Float: {
        float v = 0.0f;
        std::memcpy(&v, &raw_bits, sizeof(v));
        elem.SetFloat(v);
        return true;
    }
    case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Bool:
        elem.SetBool(raw_bits != 0);
        return true;
    case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Object: {
        auto obj = ResolveObjectPtr(static_cast<std::int32_t>(raw_bits));
        auto *vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        SetObjectWithType(vm, elem, obj, arr->type_info());
        return true;
    }
    default:
        return false;
    }
#else
    (void)array_handle;
    (void)elem_kind;
    (void)raw_bits;
    return false;
#endif
}

bool G08ArraySetStrCallback(void *, std::int32_t array_handle, std::int32_t index,
                            const char *str_ptr, std::size_t str_len) {
#if defined(SKYRIM_WASM_USE_COMMONLIB)
    const auto arr = ResolveArrayPtr(array_handle);
    if (!arr || index < 0 || static_cast<std::uint32_t>(index) >= arr->size()) {
        // Writing to a None array or out-of-bounds index in Papyrus is a no-op, not a fatal abort.
        char log_buf[160]{};
        std::snprintf(log_buf, sizeof(log_buf),
                      "Skyrim-Wasm: array_set_str ignored handle=%d index=%d size=%zu.\n",
                      array_handle, index, arr ? static_cast<std::size_t>(arr->size()) : 0ULL);
        WriteLog(log_buf);
        return true;
    }
    auto &elem = (*arr)[static_cast<std::uint32_t>(index)];
    elem.SetString(str_ptr != nullptr ? std::string_view(str_ptr, str_len) : std::string_view{});
    return true;
#else
    (void)array_handle;
    (void)index;
    (void)str_ptr;
    (void)str_len;
    return false;
#endif
}

bool G08CallNativeStaticStrCallback(void *user_data, const char *class_name, size_t class_len,
                                    const char *fn_name, size_t fn_len,
                                    const skyrim_wasm::runtime::PreparedGuest::NativeArg *args_ptr,
                                    size_t args_len, char *out_buf, size_t out_cap,
                                    size_t *out_len) {
    if (out_buf == nullptr || out_len == nullptr) {
        return false;
    }
    const auto *ctx = ResolveCtx(user_data);
    const std::span<const skyrim_wasm::runtime::PreparedGuest::NativeArg> args(args_ptr, args_len);
    std::uint32_t dummy_bits = 0;
    std::string result_str;
    if (!InvokeNativeFunctionSync(ctx, nullptr, true, std::string_view(class_name, class_len), 0, 0,
                                  std::string_view(fn_name, fn_len), args,
                                  skyrim_wasm::runtime::PreparedGuest::ScalarKind::String,
                                  &dummy_bits, &result_str)) {
        return false;
    }
    if (result_str.size() > out_cap) {
        return false;
    }
    if (!result_str.empty()) {
        std::memcpy(out_buf, result_str.data(), result_str.size());
    }
    *out_len = result_str.size();
    return true;
}

bool G08CallNativeMethodStrCallback(void *user_data, std::int32_t receiver_kind,
                                    std::uint32_t member_index, const char *fn_name, size_t fn_len,
                                    const skyrim_wasm::runtime::PreparedGuest::NativeArg *args_ptr,
                                    size_t args_len, char *out_buf, size_t out_cap,
                                    size_t *out_len) {
    if (out_buf == nullptr || out_len == nullptr) {
        return false;
    }
    const auto *ctx = ResolveCtx(user_data);
    const std::span<const skyrim_wasm::runtime::PreparedGuest::NativeArg> args(args_ptr, args_len);
    std::uint32_t dummy_bits = 0;
    std::string result_str;
    if (!InvokeNativeFunctionSync(ctx, t_sync_self_obj, false, {}, receiver_kind, member_index,
                                  std::string_view(fn_name, fn_len), args,
                                  skyrim_wasm::runtime::PreparedGuest::ScalarKind::String,
                                  &dummy_bits, &result_str)) {
        return false;
    }
    if (result_str.size() > out_cap) {
        return false;
    }
    if (!result_str.empty()) {
        std::memcpy(out_buf, result_str.data(), result_str.size());
    }
    *out_len = result_str.size();
    return true;
}

bool G08ArrayFindCallback(void *, std::int32_t array_handle,
                          skyrim_wasm::runtime::PreparedGuest::ScalarKind elem_kind,
                          std::uint32_t raw_bits, std::int32_t start_index, bool reverse,
                          std::int32_t *out_index) {
    if (out_index == nullptr) {
        return false;
    }
    *out_index = -1;
#if defined(SKYRIM_WASM_USE_COMMONLIB)
    const auto arr = ResolveArrayPtr(array_handle);
    if (!arr || arr->size() == 0) {
        return true;
    }
    const auto len = static_cast<std::int32_t>(arr->size());
    std::int32_t idx = start_index;
    if (idx < 0) {
        idx = reverse ? (len - 1) : 0;
    }
    if (idx < 0 || idx >= len) {
        return true;
    }
    auto target_obj = (elem_kind == skyrim_wasm::runtime::PreparedGuest::ScalarKind::Object)
                          ? ResolveObjectPtr(static_cast<std::int32_t>(raw_bits))
                          : RE::BSTSmartPointer<RE::BSScript::Object>{};
    auto matches = [&](const RE::BSScript::Variable &elem) -> bool {
        switch (elem_kind) {
        case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Int: {
            std::int32_t v = 0;
            std::memcpy(&v, &raw_bits, sizeof(v));
            return elem.IsInt() && elem.GetSInt() == v;
        }
        case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Float: {
            float v = 0.0f;
            std::memcpy(&v, &raw_bits, sizeof(v));
            return elem.IsFloat() && std::fabs(elem.GetFloat() - v) <= 0.0001f;
        }
        case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Bool:
            return elem.IsBool() && (elem.GetBool() == (raw_bits != 0));
        case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Object: {
            if (!target_obj) {
                if (elem.IsNoneObject()) {
                    return true;
                }
                if (!elem.IsObject()) {
                    return false;
                }
#pragma push_macro("GetObject")
#undef GetObject
                return elem.GetObject().get() == nullptr;
#pragma pop_macro("GetObject")
            }
            if (!elem.IsObject()) {
                return false;
            }
#pragma push_macro("GetObject")
#undef GetObject
            return elem.GetObject().get() == target_obj.get();
#pragma pop_macro("GetObject")
        }
        default:
            return false;
        }
    };
    const std::int32_t step = reverse ? -1 : 1;
    for (std::int32_t i = idx; i >= 0 && i < len; i += step) {
        if (matches((*arr)[static_cast<std::uint32_t>(i)])) {
            *out_index = i;
            return true;
        }
    }
    return true;
#else
    (void)array_handle;
    (void)elem_kind;
    (void)raw_bits;
    (void)start_index;
    (void)reverse;
    return false;
#endif
}

bool G08ArrayFindStrCallback(void *, std::int32_t array_handle, const char *str_ptr, size_t str_len,
                             std::int32_t start_index, bool reverse, std::int32_t *out_index) {
    if (out_index == nullptr) {
        return false;
    }
    *out_index = -1;
#if defined(SKYRIM_WASM_USE_COMMONLIB)
    const auto arr = ResolveArrayPtr(array_handle);
    if (!arr || arr->size() == 0) {
        return true;
    }
    const auto len = static_cast<std::int32_t>(arr->size());
    std::int32_t idx = start_index;
    if (idx < 0) {
        idx = reverse ? (len - 1) : 0;
    }
    if (idx < 0 || idx >= len) {
        return true;
    }
    const std::string_view needle(str_ptr != nullptr ? str_ptr : "", str_len);
    const std::int32_t step = reverse ? -1 : 1;
    for (std::int32_t i = idx; i >= 0 && i < len; i += step) {
        const auto &elem = (*arr)[static_cast<std::uint32_t>(i)];
        if (elem.IsString()) {
            const auto s = elem.GetString();
            const std::string_view sv(s.data(), s.size());
            if (sv.size() == needle.size() &&
                _strnicmp(sv.data(), needle.data(), needle.size()) == 0) {
                *out_index = i;
                return true;
            }
        }
    }
    return true;
#else
    (void)array_handle;
    (void)str_ptr;
    (void)str_len;
    (void)start_index;
    (void)reverse;
    return false;
#endif
}

bool G08ArrayEqCallback(void *, std::int32_t lhs_handle, std::int32_t rhs_handle, bool *out_equal) {
    if (out_equal == nullptr) {
        return false;
    }
    *out_equal = false;
#if defined(SKYRIM_WASM_USE_COMMONLIB)
    const auto lhs = ResolveArrayPtr(lhs_handle);
    const auto rhs = ResolveArrayPtr(rhs_handle);
    // OpenPapyrus CompareVariables: null array equals empty array; null vs non-empty differs.
    if (!lhs) {
        *out_equal = (!rhs || rhs->size() == 0);
        return true;
    }
    if (!rhs) {
        *out_equal = (lhs->size() == 0);
        return true;
    }
    if (lhs.get() == rhs.get()) {
        *out_equal = true;
        return true;
    }
    if (lhs->size() != rhs->size()) {
        *out_equal = false;
        return true;
    }
    constexpr std::uint64_t kEmptyHandle = 0x0000FFFF00000000ULL;
    for (std::uint32_t i = 0; i < lhs->size(); ++i) {
        const auto &a = (*lhs)[i];
        const auto &b = (*rhs)[i];
        if (a.IsInt() && b.IsInt()) {
            if (a.GetSInt() != b.GetSInt()) {
                return true;
            }
        } else if (a.IsFloat() && b.IsFloat()) {
            if (!(std::fabs(a.GetFloat() - b.GetFloat()) <= 0.0001f)) {
                return true;
            }
        } else if (a.IsBool() && b.IsBool()) {
            if (a.GetBool() != b.GetBool()) {
                return true;
            }
        } else if (a.IsString() && b.IsString()) {
            const auto sa = a.GetString();
            const auto sb = b.GetString();
            if (sa.size() != sb.size() || _strnicmp(sa.data(), sb.data(), sa.size()) != 0) {
                return true;
            }
        } else if ((a.IsObject() || a.IsNoneObject()) && (b.IsObject() || b.IsNoneObject())) {
#pragma push_macro("GetObject")
#undef GetObject
            const auto oa =
                a.IsObject() ? a.GetObject() : RE::BSTSmartPointer<RE::BSScript::Object>{};
            const auto ob =
                b.IsObject() ? b.GetObject() : RE::BSTSmartPointer<RE::BSScript::Object>{};
#pragma pop_macro("GetObject")
            if (oa.get() != ob.get()) {
                if (!oa || !ob) {
                    return true;
                }
                const auto ha = oa->GetHandle();
                if (ha == kEmptyHandle || ha != ob->GetHandle()) {
                    return true;
                }
            }
        } else {
            return true;
        }
    }
    *out_equal = true;
    return true;
#else
    *out_equal = (lhs_handle == rhs_handle);
    return true;
#endif
}

bool G08ObjToStrCallback(void *, std::int32_t obj_handle, char *out_buf, size_t out_cap,
                         size_t *out_len) {
    if (out_buf == nullptr || out_len == nullptr) {
        return false;
    }
#if defined(SKYRIM_WASM_USE_COMMONLIB)
    const auto obj = ResolveObjectPtr(obj_handle);
    if (!obj) {
        constexpr std::string_view kNone = "None";
        if (kNone.size() > out_cap) {
            return false;
        }
        std::memcpy(out_buf, kNone.data(), kNone.size());
        *out_len = kNone.size();
        return true;
    }
    const auto *ti = obj->GetTypeInfo();
    const char *type_name = (ti != nullptr && ti->GetName() != nullptr) ? ti->GetName() : "Object";
    char tmp[256]{};
    const int n = std::snprintf(tmp, sizeof(tmp), "[%s <0x%016llx>]", type_name,
                                static_cast<unsigned long long>(obj->GetHandle()));
    const size_t len = n > 0 ? static_cast<size_t>(n) : 0;
    if (len > out_cap) {
        return false;
    }
    std::memcpy(out_buf, tmp, len);
    *out_len = len;
    return true;
#else
    (void)obj_handle;
    return false;
#endif
}

bool G08ObjCastCallback(void *, std::int32_t obj_handle, const char *type_ptr, size_t type_len,
                        std::int32_t *out_handle) {
    if (out_handle == nullptr) {
        return false;
    }
    *out_handle = 0;
#if defined(SKYRIM_WASM_USE_COMMONLIB)
    const auto obj = ResolveObjectPtr(obj_handle);
    if (!obj || type_ptr == nullptr || type_len == 0) {
        return true;
    }
    const std::string target_name(type_ptr, type_len);
    if (auto *vm = RE::BSScript::Internal::VirtualMachine::GetSingleton()) {
        RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> target_type;
        if (vm->GetScriptObjectTypeNoLoad1(RE::BSFixedString(target_name.c_str()), target_type) &&
            target_type) {
            RE::BSTSmartPointer<RE::BSScript::Object> cast_result;
            if (vm->CastObject(obj, target_type, cast_result) && cast_result) {
                *out_handle = InternObjectPtr(cast_result.get());
            }
            return true;
        }
    }
    for (const auto *cur = obj->GetTypeInfo(); cur != nullptr; cur = cur->GetParent()) {
        if (cur->GetName() != nullptr && _stricmp(cur->GetName(), target_name.c_str()) == 0) {
            *out_handle = obj_handle;
            return true;
        }
    }
    return true;
#else
    (void)obj_handle;
    (void)type_ptr;
    (void)type_len;
    return false;
#endif
}

bool G08ReadMemberObjCallback(void *, std::uint32_t member_index, std::int32_t *out_handle) {
    if (out_handle == nullptr) {
        return false;
    }
    *out_handle = 0;
#if defined(SKYRIM_WASM_USE_COMMONLIB)
    if (member_index == 0) {
        *out_handle = InternObjectPtr(
            reinterpret_cast<RE::BSScript::Object *>(const_cast<void *>(t_sync_self_obj)));
        return true;
    }
    const auto *var =
        reinterpret_cast<const RE::BSScript::Variable *>(ResolveMemberVar(member_index));
    if (var == nullptr) {
        return false;
    }
    if (var->IsObject()) {
#pragma push_macro("GetObject")
#undef GetObject
        auto obj = var->GetObject();
#pragma pop_macro("GetObject")
        *out_handle = InternObjectPtr(obj.get());
    }
    return true;
#else
    (void)member_index;
    return false;
#endif
}

bool G08WriteMemberObjCallback(void *, std::uint32_t member_index, std::int32_t obj_handle) {
#if defined(SKYRIM_WASM_USE_COMMONLIB)
    auto *var = reinterpret_cast<RE::BSScript::Variable *>(ResolveMemberVar(member_index));
    if (var == nullptr) {
        return false;
    }
    auto obj = ResolveObjectPtr(obj_handle);
    auto target_type = var->GetType();
    if (!target_type.IsObject() && t_sync_self_obj != nullptr) {
        target_type = ResolveMemberDeclaredType(
            static_cast<const RE::BSScript::Object *>(t_sync_self_obj), member_index);
    }
    auto *vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
    SetObjectWithType(vm, *var, obj, target_type);
    return true;
#else
    (void)member_index;
    (void)obj_handle;
    return false;
#endif
}

bool G08WriteMemberArrCallback(void *, std::uint32_t member_index, std::int32_t arr_handle) {
#if defined(SKYRIM_WASM_USE_COMMONLIB)
    auto *var = reinterpret_cast<RE::BSScript::Variable *>(ResolveMemberVar(member_index));
    if (var == nullptr) {
        return false;
    }
    auto arr = ResolveArrayPtr(arr_handle);
    if (arr) {
        var->SetArray(std::move(arr));
    } else {
        var->SetNone();
    }
    return true;
#else
    (void)member_index;
    (void)arr_handle;
    return false;
#endif
}

bool G08WriteMemberStrCallback(void *, std::uint32_t member_index, const char *str_ptr,
                               size_t str_len) {
#if defined(SKYRIM_WASM_USE_COMMONLIB)
    const std::string_view sv(str_ptr != nullptr ? str_ptr : "", str_len);
    if (member_index == 1) {
        if (t_sync_self_obj == nullptr) {
            return false;
        }
        auto *self_re =
            reinterpret_cast<RE::BSScript::Object *>(const_cast<void *>(t_sync_self_obj));
        self_re->currentState = RE::BSFixedString(std::string(sv).c_str());
        return true;
    }
    auto *var = reinterpret_cast<RE::BSScript::Variable *>(ResolveMemberVar(member_index));
    if (var == nullptr) {
        return false;
    }
    var->SetString(sv);
    return true;
#else
    (void)member_index;
    (void)str_ptr;
    (void)str_len;
    return false;
#endif
}

bool G08PropGetObjCallback(void *, std::uint32_t obj_form_id, std::uint32_t prop_hash,
                           std::int32_t *out_handle) {
    if (out_handle == nullptr) {
        return false;
    }
    *out_handle = 0;
#if defined(SKYRIM_WASM_USE_COMMONLIB)
    const skyrim_wasm::VariableView *var = nullptr;
    std::optional<skyrim_wasm::runtime::ConstReturnValue> cval;
    if (!ResolveAutoPropOrConst(obj_form_id, prop_hash, var, cval) || var == nullptr) {
        return false;
    }
    const auto *re_var = reinterpret_cast<const RE::BSScript::Variable *>(var);
    if (re_var->IsObject()) {
#pragma push_macro("GetObject")
#undef GetObject
        auto obj = re_var->GetObject();
#pragma pop_macro("GetObject")
        *out_handle = InternObjectPtr(obj.get());
    }
    return true;
#else
    (void)obj_form_id;
    (void)prop_hash;
    return false;
#endif
}

bool G08PropSetCallback(void *, std::int32_t obj_handle, const char *prop_ptr, size_t prop_len,
                        skyrim_wasm::runtime::PreparedGuest::ScalarKind val_kind,
                        std::uint32_t raw_bits, const char *str_ptr, size_t str_len) {
#if defined(SKYRIM_WASM_USE_COMMONLIB)
    if (prop_ptr == nullptr || prop_len == 0) {
        return false;
    }
    RE::BSScript::Object *target = nullptr;
    if (obj_handle == -1) {
        target = const_cast<RE::BSScript::Object *>(
            static_cast<const RE::BSScript::Object *>(t_sync_self_obj));
    } else if (obj_handle > 0) {
        target = ResolveObjectPtr(obj_handle).get();
    }
    if (target == nullptr) {
        // Setting a property on None in Papyrus is a no-op, not a fatal abort.
        char log_buf[160]{};
        std::snprintf(log_buf, sizeof(log_buf),
                      "Skyrim-Wasm: prop_set ignored on None obj_handle=%d prop=%.*s.\n",
                      obj_handle, static_cast<int>(prop_len), prop_ptr);
        WriteLog(log_buf);
        return true;
    }
    const std::string prop_name(prop_ptr, prop_len);
    const std::uint32_t prop_hash = HashPropNameLower(prop_name.c_str());
    if (prop_hash == HashPropNameLower("value")) {
        if (auto *global = static_cast<RE::TESGlobal *>(
                target->Resolve(static_cast<RE::VMTypeID>(RE::FormType::Global)))) {
            if (val_kind == skyrim_wasm::runtime::PreparedGuest::ScalarKind::Float) {
                float v = 0.0f;
                std::memcpy(&v, &raw_bits, sizeof(v));
                global->value = v;
                return true;
            }
            if (val_kind == skyrim_wasm::runtime::PreparedGuest::ScalarKind::Int) {
                std::int32_t v = 0;
                std::memcpy(&v, &raw_bits, sizeof(v));
                global->value = static_cast<float>(v);
                return true;
            }
        }
    }
    const RE::BSFixedString prop_bs(prop_name.c_str());
    (void)prop_bs;
    for (const auto *ti = target->GetTypeInfo(); ti != nullptr; ti = ti->GetParent()) {
        const auto count = ti->GetNumProperties();
        const auto *props = ti->GetPropertyIter();
        if (props == nullptr) {
            continue;
        }
        for (std::uint32_t i = 0; i < count; ++i) {
            if (HashPropNameLower(props[i].name.c_str()) == prop_hash) {
                const std::int32_t auto_idx = static_cast<std::int32_t>(props[i].info.autoVarIndex);
                if (auto_idx < 0) {
                    char log_buf[192]{};
                    std::snprintf(log_buf, sizeof(log_buf),
                                  "Skyrim-Wasm: prop_set non-auto %s.%s (handle=%d).\n",
                                  ti->GetName(), prop_name.c_str(), obj_handle);
                    WriteLog(log_buf);
                    return false;
                }
                auto *var = reinterpret_cast<RE::BSScript::Variable *>(
                    reinterpret_cast<std::byte *>(target) + 0x30 +
                    static_cast<std::size_t>(auto_idx) * sizeof(RE::BSScript::Variable));
                switch (val_kind) {
                case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Int: {
                    std::int32_t v = 0;
                    std::memcpy(&v, &raw_bits, sizeof(v));
                    var->SetSInt(v);
                    return true;
                }
                case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Float: {
                    float v = 0.0f;
                    std::memcpy(&v, &raw_bits, sizeof(v));
                    var->SetFloat(v);
                    return true;
                }
                case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Bool:
                    var->SetBool(raw_bits != 0);
                    return true;
                case skyrim_wasm::runtime::PreparedGuest::ScalarKind::String:
                    var->SetString(str_ptr != nullptr ? std::string_view(str_ptr, str_len)
                                                      : std::string_view{});
                    return true;
                case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Object: {
                    auto obj = ResolveObjectPtr(static_cast<std::int32_t>(raw_bits));
                    auto *vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
                    SetObjectWithType(vm, *var, obj, props[i].info.type);
                    return true;
                }
                case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Array: {
                    auto arr = ResolveArrayPtr(static_cast<std::int32_t>(raw_bits));
                    if (arr) {
                        var->SetArray(arr);
                    } else {
                        var->SetNone();
                    }
                    return true;
                }
                case skyrim_wasm::runtime::PreparedGuest::ScalarKind::None:
                    var->SetNone();
                    return true;
                }
                return false;
            }
        }
    }
    {
        const auto *ti = target->GetTypeInfo();
        char log_buf[192]{};
        std::snprintf(log_buf, sizeof(log_buf),
                      "Skyrim-Wasm: prop_set missing %s.%s (handle=%d).\n",
                      ti != nullptr ? ti->GetName() : "<unknown>", prop_name.c_str(), obj_handle);
        WriteLog(log_buf);
    }
    return false;
#else
    (void)obj_handle;
    (void)prop_ptr;
    (void)prop_len;
    (void)val_kind;
    (void)raw_bits;
    (void)str_ptr;
    (void)str_len;
    return false;
#endif
}

skyrim_wasm::runtime::PreparedGuest::HostCallbacks BuildG08HostCallbacks() noexcept {
    skyrim_wasm::runtime::PreparedGuest::HostCallbacks cb{};
    cb.get_self_form_id = &G08GetSelfFormIdCallback;
    cb.read_global_f32 = &G08ReadGlobalF32Callback;
    cb.get_quest_stage = &G08GetQuestStageCallback;
    cb.is_quest_stage_done = &G08IsQuestStageDoneCallback;
    cb.get_actor_value = &G04GetActorValueCallback;
    cb.get_ref_pos_z = &G04GetRefPosZCallback;
    cb.get_member_form_id = &G08GetMemberFormIdCallback;
    cb.is_quest_completed = &G08IsQuestCompletedCallback;
    cb.is_actor_on_mount = &G08IsActorOnMountCallback;
    cb.read_member_i32 = &G08ReadMemberI32Callback;
    cb.read_member_f32 = &G08ReadMemberF32Callback;
    cb.write_member_i32 = &G08WriteMemberI32Callback;
    cb.write_member_f32 = &G08WriteMemberF32Callback;
    cb.prop_get_i32 = &G08PropGetI32Callback;
    cb.prop_get_f32 = &G08PropGetF32Callback;
    cb.prop_get_str = &G08PropGetStrCallback;
    cb.read_member_str = &G08ReadMemberStrCallback;
    cb.start_quest = &G08StartQuestCallback;
    cb.call_native_static = &G08CallNativeStaticCallback;
    cb.call_native_method = &G08CallNativeMethodCallback;
    cb.call_native_static_str = &G08CallNativeStaticStrCallback;
    cb.call_native_method_str = &G08CallNativeMethodStrCallback;
    cb.array_create = &G08ArrayCreateCallback;
    cb.array_length = &G08ArrayLengthCallback;
    cb.array_get = &G08ArrayGetCallback;
    cb.array_get_str = &G08ArrayGetStrCallback;
    cb.array_set = &G08ArraySetCallback;
    cb.array_set_str = &G08ArraySetStrCallback;
    cb.array_find = &G08ArrayFindCallback;
    cb.array_find_str = &G08ArrayFindStrCallback;
    cb.array_eq = &G08ArrayEqCallback;
    cb.obj_to_str = &G08ObjToStrCallback;
    cb.obj_cast = &G08ObjCastCallback;
    cb.read_member_obj = &G08ReadMemberObjCallback;
    cb.write_member_obj = &G08WriteMemberObjCallback;
    cb.write_member_arr = &G08WriteMemberArrCallback;
    cb.write_member_str = &G08WriteMemberStrCallback;
    cb.prop_get_obj = &G08PropGetObjCallback;
    cb.prop_set = &G08PropSetCallback;
    return cb;
}

struct ResumablePendingCall {
    bool active{false};
    bool is_static{false};
    std::int32_t receiver_kind{0};
    std::uint32_t member_or_obj{0};
    std::string class_name;
    std::string fn_name;

    struct ArgVal {
        skyrim_wasm::runtime::PreparedGuest::NativeArg::Kind kind{};
        std::uint32_t raw_bits{0};
        std::string str;
    };

    std::vector<ArgVal> args;
    skyrim_wasm::runtime::PreparedGuest::ScalarKind ret_kind{
        skyrim_wasm::runtime::PreparedGuest::ScalarKind::None};
    std::int32_t dst_local{-1};
};

struct ResumableExecContext {
    std::shared_ptr<const skyrim_wasm::runtime::PreparedGuest> guest;
    std::string script_name;
    std::string fn_name;
    void *vm{nullptr};
    skyrim_wasm::StackView *stack{nullptr};
    std::uint32_t stack_id{0};
    std::uint64_t return_type{0};
    skyrim_wasm::runtime::PreparedGuest::ScalarKind return_kind{
        skyrim_wasm::runtime::PreparedGuest::ScalarKind::None};
    std::uint64_t epoch{0};
    std::uint32_t self_form_id{0};
    const void *self_obj_raw{nullptr};
    std::uint32_t state_ptr{1028};
    std::vector<std::uint8_t> memory_snapshot;
    std::vector<skyrim_wasm::runtime::PreparedGuest::ScalarValue> initial_args;
#if defined(SKYRIM_WASM_USE_COMMONLIB)
    RE::BSTSmartPointer<RE::BSScript::Stack> stack_ref;
    RE::BSTSmartPointer<RE::BSScript::Object> self_obj;
    std::vector<RE::BSTSmartPointer<RE::BSScript::Array>> arrays;
    std::vector<RE::BSTSmartPointer<RE::BSScript::Object>> objects;
#endif
    ResumablePendingCall pending;
    G04InvocationContext sync_ctx;
    std::atomic<bool> completed{false};
    std::atomic<bool> restore_uninitialized{false};
};

thread_local ResumableExecContext *t_sync_resumable_ctx = nullptr;

bool G08SuspendCallCallback(void *, bool is_static, std::int32_t receiver_kind,
                            std::uint32_t member_or_obj, const char *class_ptr, size_t class_len,
                            const char *fn_ptr, size_t fn_len,
                            const skyrim_wasm::runtime::PreparedGuest::NativeArg *args_ptr,
                            size_t args_len,
                            skyrim_wasm::runtime::PreparedGuest::ScalarKind ret_kind,
                            std::int32_t dst_local) {
    if (t_sync_resumable_ctx == nullptr) {
        return false;
    }
    const std::span<const skyrim_wasm::runtime::PreparedGuest::NativeArg> args(args_ptr, args_len);
    auto &p = t_sync_resumable_ctx->pending;
    p.active = true;
    p.is_static = is_static;
    p.receiver_kind = receiver_kind;
    p.member_or_obj = member_or_obj;
    p.class_name.assign(class_ptr != nullptr ? class_ptr : "", class_len);
    p.fn_name.assign(fn_ptr != nullptr ? fn_ptr : "", fn_len);
    p.args.clear();
    p.args.reserve(args.size());
    for (const auto &a : args) {
        ResumablePendingCall::ArgVal av{};
        av.kind = a.kind;
        av.raw_bits = a.raw_bits;
        if (a.kind == skyrim_wasm::runtime::PreparedGuest::NativeArg::Kind::String &&
            a.str_ptr != nullptr && a.str_len > 0) {
            av.str.assign(a.str_ptr, a.str_len);
        }
        p.args.push_back(std::move(av));
    }
    p.ret_kind = ret_kind;
    p.dst_local = dst_local;
    return true;
}

#if defined(SKYRIM_WASM_USE_COMMONLIB)
void FinishResumableStack(ResumableExecContext &rctx,
                          const skyrim_wasm::runtime::PreparedGuest::ScalarValue &out_return) {
    const auto attempt_return = g_attempt_function_return.load(std::memory_order_acquire);
    if (attempt_return == nullptr || rctx.completed.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    RE::BSScript::Variable prepared_obj_ret;
    if (rctx.return_kind == skyrim_wasm::runtime::PreparedGuest::ScalarKind::Object) {
        const std::size_t idx = (out_return.raw_bits > 0)
                                    ? static_cast<std::size_t>(out_return.raw_bits - 1)
                                    : static_cast<std::size_t>(-1);
        RE::BSTSmartPointer<RE::BSScript::Object> obj;
        if (idx < rctx.objects.size()) {
            obj = rctx.objects[idx];
        }
        const RE::BSScript::TypeInfo ret_type(
            static_cast<RE::BSScript::TypeInfo::RawType>(rctx.return_type));
        SetObjectWithType(reinterpret_cast<RE::BSScript::Internal::VirtualMachine *>(rctx.vm),
                          prepared_obj_ret, obj, ret_type);
    }
    BSSpinLockGuard vm_lock(rctx.vm);
    LeaveWaitingOnLatentLocked(rctx.vm, rctx.stack_id);
    rctx.stack->state = 0;
    if (rctx.return_kind == skyrim_wasm::runtime::PreparedGuest::ScalarKind::None) {
        rctx.stack->return_value.raw_type = 0;
        rctx.stack->return_value.raw_value = 0;
    } else if (rctx.return_kind == skyrim_wasm::runtime::PreparedGuest::ScalarKind::String) {
        auto *re_ret = reinterpret_cast<RE::BSScript::Variable *>(&rctx.stack->return_value);
        re_ret->SetString(out_return.str_value);
    } else if (rctx.return_kind == skyrim_wasm::runtime::PreparedGuest::ScalarKind::Object) {
        auto *re_ret = reinterpret_cast<RE::BSScript::Variable *>(&rctx.stack->return_value);
        *re_ret = prepared_obj_ret;
    } else if (rctx.return_kind == skyrim_wasm::runtime::PreparedGuest::ScalarKind::Array) {
        auto *re_ret = reinterpret_cast<RE::BSScript::Variable *>(&rctx.stack->return_value);
        const std::size_t idx = (out_return.raw_bits > 0)
                                    ? static_cast<std::size_t>(out_return.raw_bits - 1)
                                    : static_cast<std::size_t>(-1);
        if (idx < rctx.arrays.size() && rctx.arrays[idx]) {
            re_ret->SetArray(rctx.arrays[idx]);
        } else {
            re_ret->SetNone();
        }
    } else {
        rctx.stack->return_value.raw_type = rctx.return_type;
        rctx.stack->return_value.raw_value =
            (rctx.return_kind == skyrim_wasm::runtime::PreparedGuest::ScalarKind::Bool)
                ? (out_return.raw_bits != 0 ? 1ULL : 0ULL)
                : static_cast<std::uint64_t>(out_return.raw_bits);
    }
    StackSmartPtr smart{rctx.stack};
#ifdef SKYRIM_BATCH_VALIDATION
    BatchLog(rctx.script_name.c_str(), rctx.fn_name.c_str(), "DONE");
#endif
    attempt_return(rctx.vm, &smart, true, false, true);
}

void RestoreSelfUninitializedIfNeeded(ResumableExecContext &rctx) {
    if (!rctx.restore_uninitialized.exchange(false, std::memory_order_acq_rel)) {
        return;
    }

    if (rctx.self_obj != nullptr && rctx.epoch == g_world_epoch.load(std::memory_order_acquire)) {
        rctx.self_obj->initialized = 0;
    }
}

void AbortResumableStack(ResumableExecContext &rctx, const char *reason) {
    RestoreSelfUninitializedIfNeeded(rctx);
    char msg[256]{};
    std::snprintf(msg, sizeof(msg), "Skyrim-Wasm: Resumable %s.%s aborted (stackID=%u): %s\n",
                  rctx.script_name.c_str(), rctx.fn_name.c_str(), rctx.stack_id,
                  reason != nullptr ? reason : "error");
    WriteLog(msg);
    const auto attempt_return = g_attempt_function_return.load(std::memory_order_acquire);
    if (attempt_return == nullptr || rctx.completed.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    BSSpinLockGuard vm_lock(rctx.vm);
    LeaveWaitingOnLatentLocked(rctx.vm, rctx.stack_id);
    rctx.stack->state = 0;
    rctx.stack->return_value.raw_type = 0;
    rctx.stack->return_value.raw_value = 0;
    StackSmartPtr smart{rctx.stack};
    attempt_return(rctx.vm, &smart, false, true, true);
}

class ResumableFunctionArgs final : public RE::BSScript::IFunctionArguments {
  public:
    explicit ResumableFunctionArgs(std::vector<RE::BSScript::Variable> vars)
        : vars_(std::move(vars)) {
    }

    bool operator()(RE::BSScrapArray<RE::BSScript::Variable> &a_dst) const override {
        a_dst.resize(static_cast<std::uint32_t>(vars_.size()));
        for (std::size_t i = 0; i < vars_.size(); ++i) {
            a_dst[static_cast<std::uint32_t>(i)] = vars_[i];
        }
        return true;
    }

  private:
    std::vector<RE::BSScript::Variable> vars_;
};

void EnqueueResumableWork(std::function<void()> job) {
    static auto *queue = new skyrim_wasm::SerialWorkQueue();
    queue->Enqueue(std::move(job));
}

void DispatchResumableCall(const std::shared_ptr<ResumableExecContext> &rctx);

int32_t ExecuteResumableStepSync(const std::shared_ptr<ResumableExecContext> &rctx,
                                 int32_t resume_dst_local,
                                 const skyrim_wasm::runtime::PreparedGuest::ScalarValue *resume_val,
                                 skyrim_wasm::runtime::PreparedGuest::ScalarValue &out_return) {
    struct Scope {
        const G04InvocationContext *prev_ctx;
        std::uint32_t prev_self;
        const void *prev_obj;
        ResumableExecContext *prev_rctx;
        std::vector<RE::BSTSmartPointer<RE::BSScript::Array>> prev_arrays;
        std::vector<RE::BSTSmartPointer<RE::BSScript::Object>> prev_objects;
        ResumableExecContext *cur_rctx;

        ~Scope() {
            t_sync_arrays.swap(cur_rctx->arrays);
            t_sync_objects.swap(cur_rctx->objects);
            t_sync_arrays.swap(prev_arrays);
            t_sync_objects.swap(prev_objects);
            t_sync_ctx = prev_ctx;
            t_sync_self_form_id = prev_self;
            t_sync_self_obj = prev_obj;
            t_sync_resumable_ctx = prev_rctx;
        }
    } scope{
        t_sync_ctx,           t_sync_self_form_id,      t_sync_self_obj,
        t_sync_resumable_ctx, std::move(t_sync_arrays), std::move(t_sync_objects),
        rctx.get(),
    };

    t_sync_arrays.swap(rctx->arrays);
    t_sync_objects.swap(rctx->objects);
    t_sync_ctx = &rctx->sync_ctx;
    t_sync_self_form_id = rctx->self_form_id;
    t_sync_self_obj = rctx->self_obj_raw;
    t_sync_resumable_ctx = rctx.get();
    rctx->pending.active = false;

    auto cb = BuildG08HostCallbacks();
    cb.suspend_call = &G08SuspendCallCallback;
    return rctx->guest->invokeResumableStep(rctx->memory_snapshot, rctx->state_ptr,
                                            rctx->initial_args, resume_dst_local, resume_val,
                                            rctx->return_kind, out_return, &cb);
}

class ResumableCallbackFunctor final : public RE::BSScript::IStackCallbackFunctor {
  public:
    explicit ResumableCallbackFunctor(std::shared_ptr<ResumableExecContext> rctx)
        : rctx_(std::move(rctx)) {
    }

    void operator()(RE::BSScript::Variable a_result) override {
        auto rctx = rctx_;
        if (!rctx) {
            return;
        }

        RestoreSelfUninitializedIfNeeded(*rctx);

        if (rctx->epoch != g_world_epoch.load(std::memory_order_acquire)) {
            return;
        }
        skyrim_wasm::runtime::PreparedGuest::ScalarValue sv{};
        sv.kind = rctx->pending.ret_kind;
        switch (sv.kind) {
        case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Int: {
            const std::int32_t v = a_result.IsInt() ? a_result.GetSInt() : 0;
            std::memcpy(&sv.raw_bits, &v, sizeof(v));
            break;
        }
        case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Float: {
            const float v = a_result.IsFloat() ? a_result.GetFloat() : 0.0f;
            std::memcpy(&sv.raw_bits, &v, sizeof(v));
            break;
        }
        case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Bool:
            sv.raw_bits = (a_result.IsBool() && a_result.GetBool()) ? 1U : 0U;
            break;
        case skyrim_wasm::runtime::PreparedGuest::ScalarKind::String:
            if (a_result.IsString()) {
                const auto s = a_result.GetString();
                sv.str_value.assign(s.data(), s.size());
            }
            break;
        case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Object:
            if (a_result.IsObject()) {
#pragma push_macro("GetObject")
#undef GetObject
                auto obj = a_result.GetObject();
#pragma pop_macro("GetObject")
                if (obj) {
                    rctx->objects.push_back(std::move(obj));
                    sv.raw_bits = static_cast<std::uint32_t>(rctx->objects.size());
                }
            }
            break;
        case skyrim_wasm::runtime::PreparedGuest::ScalarKind::Array:
            if (a_result.IsArray()) {
                auto arr = a_result.GetArray();
                if (arr) {
                    rctx->arrays.push_back(std::move(arr));
                    sv.raw_bits = static_cast<std::uint32_t>(rctx->arrays.size());
                }
            }
            break;
        case skyrim_wasm::runtime::PreparedGuest::ScalarKind::None:
            break;
        }

        const std::int32_t dst_local = rctx->pending.dst_local;
        EnqueueResumableWork([rctx, dst_local, sv = std::move(sv)]() mutable {
            if (rctx->epoch != g_world_epoch.load(std::memory_order_acquire)) {
                return;
            }
            try {
                skyrim_wasm::runtime::PreparedGuest::ScalarValue out_return{};
                const int32_t status = ExecuteResumableStepSync(rctx, dst_local, &sv, out_return);
                if (status == 0) {
                    FinishResumableStack(*rctx, out_return);
                } else if (rctx->pending.active) {
                    DispatchResumableCall(rctx);
                } else {
                    AbortResumableStack(*rctx, "suspended without pending call");
                }
            } catch (const std::exception &err) {
                AbortResumableStack(*rctx, err.what());
            }
        });
    }

    bool CanSave() const override {
        return false;
    }

    void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object> &) override {
    }

  private:
    std::shared_ptr<ResumableExecContext> rctx_;
};

template <typename Fn> class ResumableTaskDelegate final : public SKSETaskInterface::TaskDelegate {
  public:
    explicit ResumableTaskDelegate(Fn fn) : fn_(std::move(fn)) {
    }

    void Run() override {
        fn_();
    }

    void Dispose() override {
        delete this;
    }

  private:
    Fn fn_;
};

void DispatchResumableCall(const std::shared_ptr<ResumableExecContext> &rctx) {
    if (g_task_interface == nullptr ||
        rctx->epoch != g_world_epoch.load(std::memory_order_acquire)) {
        AbortResumableStack(*rctx, "stale epoch or missing task interface");
        return;
    }
    g_task_interface->AddTask(new ResumableTaskDelegate([rctx]() {
        if (rctx->epoch != g_world_epoch.load(std::memory_order_acquire)) {
            return;
        }
        auto *vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (vm == nullptr) {
            AbortResumableStack(*rctx, "missing VirtualMachine");
            return;
        }
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb_ptr(
            new ResumableCallbackFunctor(rctx));
        const RE::BSFixedString fn_bs(rctx->pending.fn_name.c_str());
        const RE::BSFixedString cls_bs(rctx->pending.is_static ? rctx->pending.class_name.c_str()
                                                               : "");
        const int32_t rk = rctx->pending.receiver_kind;
        const bool is_prop_get = (!rctx->pending.is_static && (rk == 4 || rk == 5 || rk == 6));
        RE::BSTSmartPointer<RE::BSScript::Object> target;
        RE::BSTSmartPointer<RE::BSScript::IFunction> target_fn;
        if (rctx->pending.is_static) {
            RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> cls_type;
            if (vm->GetScriptObjectType1(cls_bs, cls_type) && cls_type) {
                target_fn = FindCallableFunction(cls_type.get(), {}, fn_bs, true);
            }
        } else {
            if (rk == 0 || rk == 2 || rk == 4) {
                target = rctx->self_obj;
            } else if (rk == 3 || rk == 6) {
                const std::size_t idx =
                    (rctx->pending.member_or_obj > 0)
                        ? static_cast<std::size_t>(rctx->pending.member_or_obj - 1)
                        : static_cast<std::size_t>(-1);
                if (idx < rctx->objects.size()) {
                    target = rctx->objects[idx];
                }
            } else if ((rk == 1 || rk == 5) && rctx->self_obj && rctx->pending.member_or_obj >= 2) {
                const auto *mem_var = reinterpret_cast<const RE::BSScript::Variable *>(
                    reinterpret_cast<const std::byte *>(rctx->self_obj.get()) + 0x30 +
                    static_cast<std::size_t>(rctx->pending.member_or_obj - 2) *
                        sizeof(RE::BSScript::Variable));
                if (mem_var->IsObject()) {
#pragma push_macro("GetObject")
#undef GetObject
                    target = mem_var->GetObject();
#pragma pop_macro("GetObject")
                }
            }
            if (!target) {
                // Calling a method or reading a property on None in Papyrus returns None/0/false.
                (*cb_ptr)(RE::BSScript::Variable());
                return;
            }
            if (!is_prop_get) {
                target_fn =
                    FindCallableFunction(target->GetTypeInfo(), target->currentState, fn_bs, false);
            }
        }

        std::vector<RE::BSScript::Variable> arg_vars;
        arg_vars.resize(rctx->pending.args.size());
        for (std::size_t i = 0; i < rctx->pending.args.size(); ++i) {
            const auto &a = rctx->pending.args[i];
            RE::BSScript::TypeInfo param_type;
            if (target_fn && i < target_fn->GetParamCount()) {
                RE::BSFixedString param_name;
                target_fn->GetParam(static_cast<std::uint32_t>(i), param_name, param_type);
            }
            switch (a.kind) {
            case skyrim_wasm::runtime::PreparedGuest::NativeArg::Kind::Int: {
                std::int32_t v = 0;
                std::memcpy(&v, &a.raw_bits, sizeof(v));
                arg_vars[i].SetSInt(v);
                break;
            }
            case skyrim_wasm::runtime::PreparedGuest::NativeArg::Kind::Float: {
                float v = 0.0f;
                std::memcpy(&v, &a.raw_bits, sizeof(v));
                arg_vars[i].SetFloat(v);
                break;
            }
            case skyrim_wasm::runtime::PreparedGuest::NativeArg::Kind::Bool:
                arg_vars[i].SetBool(a.raw_bits != 0);
                break;
            case skyrim_wasm::runtime::PreparedGuest::NativeArg::Kind::String:
                arg_vars[i].SetString(a.str);
                break;
            case skyrim_wasm::runtime::PreparedGuest::NativeArg::Kind::Object: {
                const std::size_t idx = (a.raw_bits > 0) ? static_cast<std::size_t>(a.raw_bits - 1)
                                                         : static_cast<std::size_t>(-1);
                RE::BSTSmartPointer<RE::BSScript::Object> obj;
                if (idx < rctx->objects.size()) {
                    obj = rctx->objects[idx];
                }
                SetObjectWithType(vm, arg_vars[i], obj, param_type);
                break;
            }
            case skyrim_wasm::runtime::PreparedGuest::NativeArg::Kind::Array: {
                const auto handle = static_cast<std::int32_t>(a.raw_bits);
                if (handle > 0) {
                    const auto idx = static_cast<std::size_t>(handle - 1);
                    if (idx < rctx->arrays.size() && rctx->arrays[idx]) {
                        arg_vars[i].SetArray(rctx->arrays[idx]);
                    } else {
                        arg_vars[i].SetNone();
                    }
                } else if (handle < 0 && rctx->self_obj &&
                           static_cast<std::uint32_t>(-handle) >= 2) {
                    const auto *mem_var = reinterpret_cast<const RE::BSScript::Variable *>(
                        reinterpret_cast<const std::byte *>(rctx->self_obj.get()) + 0x30 +
                        static_cast<std::size_t>(-handle - 2) * sizeof(RE::BSScript::Variable));
                    if (mem_var->IsArray()) {
                        // Copy directly instead of calling SetArray(mem_var->GetArray()):
                        // CommonLibSSE-NG's Variable::SetArray dereferences the array pointer
                        // unconditionally, which crashes when a member array holds None.
                        arg_vars[i] = *mem_var;
                    } else {
                        arg_vars[i].SetNone();
                    }
                } else {
                    arg_vars[i].SetNone();
                }
                break;
            }
            default:
                if (param_type.IsObject()) {
                    SetObjectWithType(vm, arg_vars[i], {}, param_type);
                } else {
                    arg_vars[i].SetNone();
                }
                break;
            }
        }
        ResumableFunctionArgs fn_args(std::move(arg_vars));
        bool dispatched = false;
        if (rctx->pending.is_static) {
            dispatched = vm->DispatchStaticCall(cls_bs, fn_bs, &fn_args, cb_ptr);
        } else {
            auto dispatch_method_on_target = [&](const RE::BSFixedString &method_name) -> bool {
                // A resumable function invoked inside OnInit executes while self_obj->initialized
                // is still 0. OpenPapyrus stalls child kNormal stacks on kObjectInit unless
                // initialized is set, deadlocking OnInit. Allow this child call through and
                // restore initialized = 0 when the callback or error path completes.
                if (rctx->self_obj != nullptr && target.get() == rctx->self_obj.get() &&
                    target->constructed != 0 && target->initialized == 0) {
                    target->initialized = 1;
                    rctx->restore_uninitialized.store(true, std::memory_order_release);
                }

                const bool ok = vm->DispatchMethodCall1(target, method_name, &fn_args, cb_ptr);
                if (!ok) {
                    RestoreSelfUninitializedIfNeeded(*rctx);
                }

                return ok;
            };
            if (is_prop_get) {
                const std::uint32_t prop_hash = HashPropNameLower(rctx->pending.fn_name.c_str());
                if (prop_hash == HashPropNameLower("value")) {
                    if (auto *global = static_cast<RE::TESGlobal *>(
                            target->Resolve(static_cast<RE::VMTypeID>(RE::FormType::Global)))) {
                        RE::BSScript::Variable gv;
                        gv.SetFloat(global->value);
                        (*cb_ptr)(gv);
                        return;
                    }
                }
                if (const auto *prop_var = target->GetProperty(fn_bs)) {
                    (*cb_ptr)(*prop_var);
                    return;
                }
                const auto *ti = target->GetTypeInfo();
                while (ti != nullptr) {
                    const auto pcount = ti->GetNumProperties();
                    const auto *props = ti->GetPropertyIter();
                    if (props != nullptr) {
                        for (std::uint32_t pi = 0; pi < pcount; ++pi) {
                            if (HashPropNameLower(props[pi].name.c_str()) == prop_hash) {
                                const std::int32_t auto_idx =
                                    static_cast<std::int32_t>(props[pi].info.autoVarIndex);
                                if (auto_idx >= 0) {
                                    const auto *var =
                                        reinterpret_cast<const RE::BSScript::Variable *>(
                                            reinterpret_cast<const std::byte *>(target.get()) +
                                            0x30 +
                                            static_cast<std::size_t>(auto_idx) *
                                                sizeof(RE::BSScript::Variable));
                                    (*cb_ptr)(*var);
                                    return;
                                }
                                if (const auto *getter = props[pi].info.getFunction.get()) {
                                    // CommonLibSSE-NG v3.7.0 declares GetPropertyValue's 3rd
                                    // parameter as Variable&, but Skyrim SE/AE and OpenPapyrus
                                    // 1.1.4 take BSTSmartPointer<IStackCallbackFunctor>& at
                                    // IVirtualMachine vtable slot 0x21 (0x23 on VR).
                                    if (rctx->self_obj != nullptr &&
                                        target.get() == rctx->self_obj.get() &&
                                        target->constructed != 0 && target->initialized == 0) {
                                        target->initialized = 1;
                                        rctx->restore_uninitialized.store(
                                            true, std::memory_order_release);
                                    }
                                    using GetPropertyValueAsyncFn = bool (*)(
                                        RE::BSScript::IVirtualMachine *,
                                        RE::BSTSmartPointer<RE::BSScript::Object> &, const char *,
                                        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> &);
                                    auto *ivm = static_cast<RE::BSScript::IVirtualMachine *>(vm);
                                    auto **vtable = *reinterpret_cast<void ***>(ivm);
                                    const std::size_t vtable_slot =
                                        REL::Module::IsVR() ? 0x23U : 0x21U;
                                    const auto get_prop_async =
                                        reinterpret_cast<GetPropertyValueAsyncFn>(
                                            vtable[vtable_slot]);
                                    dispatched = get_prop_async(
                                        ivm, target, rctx->pending.fn_name.c_str(), cb_ptr);
                                    if (!dispatched) {
                                        RestoreSelfUninitializedIfNeeded(*rctx);
                                        char log_buf[256]{};
                                        std::snprintf(log_buf, sizeof(log_buf),
                                                      "Skyrim-Wasm: prop_get dispatch failed "
                                                      "%s.%s getter=%s native=%d.\n",
                                                      ti->GetName(), rctx->pending.fn_name.c_str(),
                                                      getter->GetName().c_str(),
                                                      getter->GetIsNative() ? 1 : 0);
                                        WriteLog(log_buf);
                                    }
                                    goto prop_get_done;
                                }
                            }
                        }
                    }
                    ti = ti->GetParent();
                }
                // Missing/unreadable property returns None/0/false instead of aborting the stack.
                (*cb_ptr)(RE::BSScript::Variable());
                return;
            prop_get_done:;
            } else {
                dispatched = dispatch_method_on_target(fn_bs);
            }
        }
        if (!dispatched) {
            char err_buf[256]{};
            std::snprintf(err_buf, sizeof(err_buf),
                          "VM DispatchCall failed (%s.%s, static=%d, rk=%d)",
                          rctx->pending.class_name.c_str(), rctx->pending.fn_name.c_str(),
                          rctx->pending.is_static ? 1 : 0, rctx->pending.receiver_kind);
            AbortResumableStack(*rctx, err_buf);
        }
    }));
}
#endif

void RunG04AsyncWorker(std::shared_ptr<G04InvocationContext> ctx) {
    struct ScopeGuard {
        const G04InvocationContext *ctx;

        ~ScopeGuard() {
            UnregisterActiveAsync(ctx);
        }
    } guard{ctx.get()};

    skyrim_wasm::runtime::PreparedGuest::HostCallbacks callbacks{};
    callbacks.user_data = ctx.get();
    callbacks.native_read = &G04NativeReadCallback;
    callbacks.wait_ms = &G04WaitMsCallback;
    callbacks.log_msg = &G04LogCallback;
    callbacks.read_global_i32 = &G04ReadGlobalI32Callback;
    callbacks.get_actor_value = &G04GetActorValueCallback;
    callbacks.get_ref_pos_z = &G04GetRefPosZCallback;
    callbacks.notify = &G04NotifyCallback;

    std::int32_t guest_result = 0;
    try {
        guest_result = ctx->guest->invokeWithHost(ctx->arg0, callbacks);
    } catch (const std::exception &err) {
        char msg[256]{};
        std::snprintf(msg, sizeof(msg),
                      "Skyrim-Wasm: G04/G05 worker stopped (stackID=%u, epoch=%llu): %s\n",
                      ctx->stack_id, static_cast<unsigned long long>(ctx->epoch), err.what());
        WriteLog(msg);
        AbortAsyncContext(*ctx, "worker trap/cancel");
        return;
    } catch (...) {
        WriteLog("Skyrim-Wasm: G04/G05 worker failed with unknown error.\n");
        AbortAsyncContext(*ctx, "worker unknown error");
        return;
    }

    if (ctx->epoch != g_world_epoch.load(std::memory_order_acquire)) {
        char msg[160]{};
        std::snprintf(msg, sizeof(msg),
                      "Skyrim-Wasm: G05 cancelled resume (stackID=%u, stale epoch=%llu).\n",
                      ctx->stack_id, static_cast<unsigned long long>(ctx->epoch));
        WriteLog(msg);
        return;
    }

    const auto attempt_return = g_attempt_function_return.load(std::memory_order_acquire);
    if (attempt_return == nullptr) {
        return;
    }

    if (ctx->vm_completed.exchange(true, std::memory_order_acq_rel)) {
        return;
    }

    {
        BSSpinLockGuard vm_lock(ctx->vm);
        ctx->stack->state = 0;
        ctx->stack->return_value.raw_type = skyrim_wasm::kRawTypeInt;
        ctx->stack->return_value.raw_value =
            static_cast<std::uint64_t>(static_cast<std::uint32_t>(guest_result));
        StackSmartPtr smart{ctx->stack};
        attempt_return(ctx->vm, &smart, true, false, true);
    }

    char msg[256]{};
    std::snprintf(msg, sizeof(msg), "Skyrim-Wasm: %s resumed(%d) -> %d (stackID=%u, thread=%lu).\n",
                  ctx->label, ctx->arg0, guest_result, ctx->stack_id,
                  static_cast<unsigned long>(GetCurrentThreadId()));
    WriteLog(msg);
}

void OnSkseRevert(SKSESerializationInterface *) {
    g_durable_store.Revert();
    WriteLog("Skyrim-Wasm: G06 Revert cleared durable tasks.\n");
}

void OnSkseSave(SKSESerializationInterface *intfc) {
    if (intfc == nullptr || intfc->WriteRecord == nullptr) {
        return;
    }
    const auto bytes = g_durable_store.Serialize();
    const bool ok = intfc->WriteRecord(skyrim_wasm::DurableTaskStore::kRecordType,
                                       skyrim_wasm::DurableTaskStore::kSchemaVersion, bytes.data(),
                                       static_cast<std::uint32_t>(bytes.size()));
    char msg[160]{};
    std::snprintf(msg, sizeof(msg),
                  "Skyrim-Wasm: G06 Save wrote %zu durable tasks (%zu bytes, ok=%d).\n",
                  g_durable_store.Size(), bytes.size(), ok ? 1 : 0);
    WriteLog(msg);
}

void OnSkseLoad(SKSESerializationInterface *intfc) {
    if (intfc == nullptr || intfc->GetNextRecordInfo == nullptr ||
        intfc->ReadRecordData == nullptr) {
        return;
    }
    std::uint32_t type = 0;
    std::uint32_t version = 0;
    std::uint32_t length = 0;
    while (intfc->GetNextRecordInfo(&type, &version, &length)) {
        if (type != skyrim_wasm::DurableTaskStore::kRecordType) {
            continue;
        }
        if (length == 0 || length > 1024 * 64) {
            WriteLog("Skyrim-Wasm: G06 Load rejected out-of-range record length.\n");
            return;
        }
        std::vector<std::uint8_t> buf(length);
        const auto read = intfc->ReadRecordData(buf.data(), length);
        if (read != length) {
            WriteLog("Skyrim-Wasm: G06 Load short read on co-save record.\n");
            return;
        }
        std::string err;
        if (!g_durable_store.Deserialize(buf, &err)) {
            char msg[192]{};
            std::snprintf(msg, sizeof(msg), "Skyrim-Wasm: G06 Load rejected co-save record: %s\n",
                          err.c_str());
            WriteLog(msg);
            return;
        }
        char msg[160]{};
        std::snprintf(msg, sizeof(msg), "Skyrim-Wasm: G06 Load restored %zu durable tasks.\n",
                      g_durable_store.Size());
        WriteLog(msg);
    }
}

std::uint32_t HookedScriptFunctionCall(skyrim_wasm::ScriptFunctionView *self,
                                       StackSmartPtr *stack_ptr, void *error_logger, void *vm,
                                       bool in_script_tasklet) {
    const auto original = g_original_call.load(std::memory_order_acquire);
    skyrim_wasm::StackView *stack = (stack_ptr != nullptr) ? stack_ptr->ptr : nullptr;
    const auto metadata = skyrim_wasm::ExtractCallMetadata(self, stack, in_script_tasklet);

    const bool verified = g_verified_module.load(std::memory_order_acquire);
    const bool enabled = g_observation_enabled.load(std::memory_order_acquire);

#ifdef SKYRIM_BATCH_VALIDATION
    // Bypass even the historical special-case hooks outside the fixture list.
    const bool baseline = skyrim_wasm::EqualsIgnoreAsciiCase(metadata.script, "RustPortProbe") &&
                          skyrim_wasm::EqualsIgnoreAsciiCase(metadata.function, "Run");
    const bool fixture = IsBatchFixture(metadata);
    if (!baseline && !fixture) {
        return original(self, stack_ptr, error_logger, vm, in_script_tasklet);
    }

    if (skyrim_wasm::EqualsIgnoreAsciiCase(metadata.script, "BatchVM")) {
        BatchLog(self->object_name, self->name, "VM");
        return original(self, stack_ptr, error_logger, vm, in_script_tasklet);
    }
#endif

    // G12: trap recovery test (Probe.TrapTest) and memory snapshot (Probe.MemMark).
    if (verified && enabled && metadata.from_tasklet && metadata.has_caller_frame &&
        skyrim_wasm::EqualsIgnoreAsciiCase(metadata.script, "Probe") && metadata.state.empty() &&
        metadata.global && metadata.parameter_count == 1 && metadata.returns_int &&
        g_runtime_ready.load(std::memory_order_acquire) && stack->top->size >= 1) {
        const auto *frame_vars = reinterpret_cast<const skyrim_wasm::VariableView *>(
            reinterpret_cast<const std::byte *>(stack->top) + sizeof(skyrim_wasm::StackFrameView));
        if (frame_vars[0].raw_type == skyrim_wasm::kRawTypeInt) {
            const auto arg0 = static_cast<std::int32_t>(frame_vars[0].raw_value);
            if (skyrim_wasm::EqualsIgnoreAsciiCase(metadata.function, "MemMark")) {
                FlushAllG09Buckets();
                LogMemoryUsage("mark", arg0);
                stack->return_value.raw_type = skyrim_wasm::kRawTypeInt;
                stack->return_value.raw_value =
                    static_cast<std::uint64_t>(static_cast<std::uint32_t>(arg0));
                return skyrim_wasm::kCallResultCompleted;
            }
            if (skyrim_wasm::EqualsIgnoreAsciiCase(metadata.function, "TrapTest") &&
                g_g12_trap_guest != nullptr) {
                try {
                    (void)g_g12_trap_guest->invoke(arg0);
                } catch (const std::exception &err) {
                    char msg[256]{};
                    std::snprintf(msg, sizeof(msg),
                                  "Skyrim-Wasm: G12 TrapTest trapped cleanly (aborting): %s\n",
                                  err.what());
                    WriteLog(msg);
                    return skyrim_wasm::kCallResultFailedAbort;
                }
            }
        }
    }

    // G06: two-stage durable continuation (Probe.DurableStart / DurableIsDone / DurableFinish).
    if (verified && enabled && metadata.from_tasklet && metadata.has_caller_frame &&
        skyrim_wasm::EqualsIgnoreAsciiCase(metadata.script, "Probe") && metadata.state.empty() &&
        metadata.global && metadata.parameter_count == 1 && g_g06_stage1_guest != nullptr &&
        g_g06_stage2_guest != nullptr && stack->top->size >= 1) {
        const auto *frame_vars = reinterpret_cast<const skyrim_wasm::VariableView *>(
            reinterpret_cast<const std::byte *>(stack->top) + sizeof(skyrim_wasm::StackFrameView));
        if (frame_vars[0].raw_type == skyrim_wasm::kRawTypeInt) {
            const auto arg0 = static_cast<std::int32_t>(frame_vars[0].raw_value);
            if (skyrim_wasm::EqualsIgnoreAsciiCase(metadata.function, "DurableStart") &&
                metadata.returns_int) {
                const auto acc = g_g06_stage1_guest->invoke(arg0);
                const auto tid = g_durable_store.StartTask(acc);
                stack->return_value.raw_type = skyrim_wasm::kRawTypeInt;
                stack->return_value.raw_value = tid;
                char msg[160]{};
                std::snprintf(msg, sizeof(msg),
                              "Skyrim-Wasm: G06 DurableStart(%d) -> task_id=%u (acc=%d).\n", arg0,
                              tid, acc);
                WriteLog(msg);
                return skyrim_wasm::kCallResultCompleted;
            }
            if (skyrim_wasm::EqualsIgnoreAsciiCase(metadata.function, "DurableIsDone") &&
                self->return_type == skyrim_wasm::kRawTypeBool) {
                const bool ready = g_durable_store.IsReady(static_cast<std::uint32_t>(arg0));
                stack->return_value.raw_type = skyrim_wasm::kRawTypeBool;
                stack->return_value.raw_value = ready ? 1ULL : 0ULL;
                return skyrim_wasm::kCallResultCompleted;
            }
            if (skyrim_wasm::EqualsIgnoreAsciiCase(metadata.function, "DurableFinish") &&
                metadata.returns_int) {
                std::int32_t acc = 0;
                if (!g_durable_store.TryConsumeForFinish(static_cast<std::uint32_t>(arg0), acc)) {
                    char msg[160]{};
                    std::snprintf(msg, sizeof(msg),
                                  "Skyrim-Wasm: G06 DurableFinish(%d) rejected (missing or already "
                                  "consumed).\n",
                                  arg0);
                    WriteLog(msg);
                    return skyrim_wasm::kCallResultFailedAbort;
                }
                const auto final_val = g_g06_stage2_guest->invoke(acc);
                stack->return_value.raw_type = skyrim_wasm::kRawTypeInt;
                stack->return_value.raw_value =
                    static_cast<std::uint64_t>(static_cast<std::uint32_t>(final_val));
                char msg[160]{};
                std::snprintf(msg, sizeof(msg),
                              "Skyrim-Wasm: G06 DurableFinish(task_id=%d, acc=%d) -> %d.\n", arg0,
                              acc, final_val);
                WriteLog(msg);
                return skyrim_wasm::kCallResultCompleted;
            }
        }
    }

    // G04 / G05 / S8 / G10: non-blocking native read + latent wait for
    // Probe.{LatentRead,LatentCancel,RustGuest} and external G10 registered routes.
    if (verified && enabled && metadata.from_tasklet && metadata.has_caller_frame &&
        metadata.state.empty() && metadata.global && metadata.parameter_count == 1 &&
        metadata.returns_int && g_runtime_ready.load(std::memory_order_acquire) &&
        g_task_interface != nullptr && g_attempt_function_return != nullptr &&
        stack->top->size >= 1) {
        const skyrim_wasm::runtime::PreparedGuest *async_guest = nullptr;
        std::shared_ptr<const skyrim_wasm::runtime::PreparedGuest> external_guest;
        std::string external_label;
        const char *label = nullptr;
        if (skyrim_wasm::EqualsIgnoreAsciiCase(metadata.script, "Probe")) {
            if (skyrim_wasm::EqualsIgnoreAsciiCase(metadata.function, "LatentRead")) {
                async_guest = g_g04_guest.get();
                label = "G04 Probe.LatentRead";
            } else if (skyrim_wasm::EqualsIgnoreAsciiCase(metadata.function, "LatentCancel")) {
                async_guest = g_g05_cancel_guest.get();
                label = "G05 Probe.LatentCancel";
            } else if (skyrim_wasm::EqualsIgnoreAsciiCase(metadata.function, "RustGuest")) {
                async_guest = g_rust_guest.get();
                label = "S8 Probe.RustGuest";
            }
        }
        if (async_guest == nullptr) {
            std::string mod_id;
            external_guest = FindExternalGuest(metadata.script, metadata.function, mod_id);
            if (external_guest != nullptr) {
                async_guest = external_guest.get();
                external_label = "G10 " + mod_id;
                label = external_label.c_str();
            }
        }

        const auto *frame_vars = reinterpret_cast<const skyrim_wasm::VariableView *>(
            reinterpret_cast<const std::byte *>(stack->top) + sizeof(skyrim_wasm::StackFrameView));
        if (async_guest != nullptr && frame_vars[0].raw_type == skyrim_wasm::kRawTypeInt) {
            auto ctx = std::make_shared<G04InvocationContext>();
            ctx->owned_guest = std::move(external_guest);
            ctx->guest = async_guest;
            if (!external_label.empty()) {
                ctx->owned_label = std::move(external_label);
                ctx->label = ctx->owned_label.c_str();
            } else {
                ctx->label = label;
            }
            ctx->vm = vm;
            ctx->stack = stack;
            ctx->stack_id = stack->stack_id;
            ctx->arg0 = static_cast<std::int32_t>(frame_vars[0].raw_value);
            ctx->epoch = g_world_epoch.load(std::memory_order_acquire);
            EnterWaitingOnLatent(vm, stack);
            RegisterActiveAsync(ctx);

            char msg[256]{};
            std::snprintf(msg, sizeof(msg),
                          "Skyrim-Wasm: %s(%d) suspended (stackID=%u, epoch=%llu, "
                          "vm_thread=%lu).\n",
                          label, ctx->arg0, ctx->stack_id,
                          static_cast<unsigned long long>(ctx->epoch),
                          static_cast<unsigned long>(GetCurrentThreadId()));
            WriteLog(msg);

            std::thread(&RunG04AsyncWorker, std::move(ctx)).detach();
            return skyrim_wasm::kCallResultInProgress;
        }
    }

    if (skyrim_wasm::SelectBaselineCall(verified, g_d12_enabled.load(std::memory_order_acquire),
                                        metadata)) {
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
            std::snprintf(message, sizeof(message),
                          "Skyrim-Wasm: D12 guest returned %d for PhaseECaller.Original "
                          "(stackID=%u, frames=%u, thread=%lu).\n",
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

    // G08: general scalar PEX-to-WASM translation (Int/Float/Bool, 0..N args).
    skyrim_wasm::runtime::PreparedGuest::ScalarKind return_kind{};
    if (verified && enabled && metadata.from_tasklet && metadata.has_caller_frame &&
        self->function_type == skyrim_wasm::kFunctionTypeNormal &&
        ToScalarKind(self->return_type, return_kind) &&
        g_runtime_ready.load(std::memory_order_acquire) &&
        stack->top->size >= self->parameter_count &&
#ifdef SKYRIM_BATCH_VALIDATION
        (baseline || fixture)) {
#else
        skyrim_wasm::IsFunctionAllowed(g_selection_config, metadata.script, metadata.function)) {
#endif
        const auto *frame_vars = reinterpret_cast<const skyrim_wasm::VariableView *>(
            reinterpret_cast<const std::byte *>(stack->top) + sizeof(skyrim_wasm::StackFrameView));
        std::vector<skyrim_wasm::runtime::PreparedGuest::ScalarValue> args;
        args.reserve(self->parameter_count);
        bool args_ok = true;
        for (std::uint16_t i = 0; i < self->parameter_count; ++i) {
            skyrim_wasm::runtime::PreparedGuest::ScalarKind arg_kind{};
            if (!ToScalarKind(frame_vars[i].raw_type, arg_kind)) {
                args_ok = false;
                break;
            }
            skyrim_wasm::runtime::PreparedGuest::ScalarValue sv{};
            sv.kind = arg_kind;
            sv.raw_bits = static_cast<std::uint32_t>(frame_vars[i].raw_value);
            if (arg_kind == skyrim_wasm::runtime::PreparedGuest::ScalarKind::String) {
#if defined(SKYRIM_WASM_USE_COMMONLIB)
                const auto *re_var =
                    reinterpret_cast<const RE::BSScript::Variable *>(&frame_vars[i]);
                if (re_var->IsString()) {
                    const auto s = re_var->GetString();
                    sv.str_value.assign(s.data(), s.size());
                }
#endif
                sv.raw_bits = 0;
            }
            args.push_back(std::move(sv));
        }

        if (args_ok) {
            const auto entry = GetOrTranslateEntry(self);
#ifdef SKYRIM_BATCH_VALIDATION
            if (fixture && entry.guest) {
                BatchLog(self->object_name, self->name, entry.is_resumable ? "RESUME" : "SYNC");
            }
#endif
#if defined(SKYRIM_WASM_USE_COMMONLIB)
            if (entry.is_resumable && entry.guest != nullptr &&
                g_attempt_function_return != nullptr && g_task_interface != nullptr) {
                try {
                    auto rctx = std::make_shared<ResumableExecContext>();
                    rctx->guest = entry.guest;
                    rctx->script_name = self->object_name != nullptr ? self->object_name : "?";
                    rctx->fn_name = self->name != nullptr ? self->name : "?";
                    rctx->vm = vm;
                    rctx->stack = stack;
                    rctx->stack_ref.reset(reinterpret_cast<RE::BSScript::Stack *>(stack));
                    rctx->stack_id = stack->stack_id;
                    rctx->return_type = self->return_type;
                    rctx->return_kind = return_kind;
                    rctx->epoch = g_world_epoch.load(std::memory_order_acquire);
                    rctx->state_ptr = entry.resumable_state_ptr;
                    rctx->sync_ctx.vm = vm;
                    rctx->sync_ctx.stack = stack;
                    rctx->sync_ctx.stack_id = stack->stack_id;
                    rctx->sync_ctx.epoch = rctx->epoch;
                    rctx->initial_args = args;

                    if (stack->top != nullptr && stack->top->self.raw_type != 0 &&
                        stack->top->self.raw_value != 0) {
                        const auto *obj = reinterpret_cast<const skyrim_wasm::ScriptObjectView *>(
                            stack->top->self.raw_value);
                        rctx->self_obj_raw = obj;
                        rctx->self_obj.reset(const_cast<RE::BSScript::Object *>(
                            reinterpret_cast<const RE::BSScript::Object *>(obj)));
                        if (obj->handle != 0 && obj->handle != 0x0000FFFF00000000ULL) {
                            rctx->self_form_id =
                                static_cast<std::uint32_t>(obj->handle & 0xFFFFFFFFULL);
                        }
                    }

                    for (std::uint16_t i = 0; i < self->parameter_count; ++i) {
                        if (rctx->initial_args[i].kind ==
                            skyrim_wasm::runtime::PreparedGuest::ScalarKind::Object) {
                            const auto *re_var =
                                reinterpret_cast<const RE::BSScript::Variable *>(&frame_vars[i]);
                            if (re_var->IsObject()) {
#pragma push_macro("GetObject")
#undef GetObject
                                auto obj = re_var->GetObject();
#pragma pop_macro("GetObject")
                                if (obj) {
                                    rctx->objects.push_back(std::move(obj));
                                    rctx->initial_args[i].raw_bits =
                                        static_cast<std::uint32_t>(rctx->objects.size());
                                }
                            } else {
                                rctx->initial_args[i].raw_bits = 0;
                            }
                        } else if (rctx->initial_args[i].kind ==
                                   skyrim_wasm::runtime::PreparedGuest::ScalarKind::Array) {
                            const auto *re_var =
                                reinterpret_cast<const RE::BSScript::Variable *>(&frame_vars[i]);
                            if (re_var->IsArray()) {
                                auto arr = re_var->GetArray();
                                if (arr) {
                                    rctx->arrays.push_back(std::move(arr));
                                    rctx->initial_args[i].raw_bits =
                                        static_cast<std::uint32_t>(rctx->arrays.size());
                                }
                            } else {
                                rctx->initial_args[i].raw_bits = 0;
                            }
                        }
                    }

                    skyrim_wasm::runtime::PreparedGuest::ScalarValue out_return{};
                    const int32_t status = ExecuteResumableStepSync(rctx, -1, nullptr, out_return);
                    if (status == 0) {
                        if (return_kind == skyrim_wasm::runtime::PreparedGuest::ScalarKind::None) {
                            stack->return_value.raw_type = 0;
                            stack->return_value.raw_value = 0;
                        } else if (return_kind ==
                                   skyrim_wasm::runtime::PreparedGuest::ScalarKind::String) {
                            auto *re_ret =
                                reinterpret_cast<RE::BSScript::Variable *>(&stack->return_value);
                            re_ret->SetString(out_return.str_value);
                        } else if (return_kind ==
                                   skyrim_wasm::runtime::PreparedGuest::ScalarKind::Object) {
                            auto *re_ret =
                                reinterpret_cast<RE::BSScript::Variable *>(&stack->return_value);
                            const std::size_t idx =
                                (out_return.raw_bits > 0)
                                    ? static_cast<std::size_t>(out_return.raw_bits - 1)
                                    : static_cast<std::size_t>(-1);
                            RE::BSTSmartPointer<RE::BSScript::Object> obj;
                            if (idx < rctx->objects.size()) {
                                obj = rctx->objects[idx];
                            }
                            const RE::BSScript::TypeInfo ret_type(
                                static_cast<RE::BSScript::TypeInfo::RawType>(self->return_type));
                            SetObjectWithType(
                                reinterpret_cast<RE::BSScript::Internal::VirtualMachine *>(vm),
                                *re_ret, obj, ret_type);
                        } else if (return_kind ==
                                   skyrim_wasm::runtime::PreparedGuest::ScalarKind::Array) {
                            auto *re_ret =
                                reinterpret_cast<RE::BSScript::Variable *>(&stack->return_value);
                            const std::size_t idx =
                                (out_return.raw_bits > 0)
                                    ? static_cast<std::size_t>(out_return.raw_bits - 1)
                                    : static_cast<std::size_t>(-1);
                            if (idx < rctx->arrays.size() && rctx->arrays[idx]) {
                                re_ret->SetArray(rctx->arrays[idx]);
                            } else {
                                re_ret->SetNone();
                            }
                        } else {
                            stack->return_value.raw_type = self->return_type;
                            stack->return_value.raw_value =
                                (return_kind ==
                                 skyrim_wasm::runtime::PreparedGuest::ScalarKind::Bool)
                                    ? (out_return.raw_bits != 0 ? 1ULL : 0ULL)
                                    : static_cast<std::uint64_t>(out_return.raw_bits);
                        }
#ifdef SKYRIM_BATCH_VALIDATION
                        BatchLog(self->object_name, self->name, "DONE");
#endif
                        return skyrim_wasm::kCallResultCompleted;
                    }
                    if (!rctx->pending.active) {
                        return skyrim_wasm::kCallResultFailedAbort;
                    }
                    EnterWaitingOnLatent(vm, stack);
                    DispatchResumableCall(rctx);
                    return skyrim_wasm::kCallResultInProgress;
                } catch (const std::exception &err) {
                    char message[512]{};
                    std::snprintf(message, sizeof(message),
                                  "Skyrim-Wasm: Resumable %s.%s failed: %s\n", self->object_name,
                                  self->name, err.what());
                    WriteLog(message);
                    return skyrim_wasm::kCallResultFailedAbort;
                }
            }
#endif
            const auto guest = entry.guest;
            if (guest != nullptr) {
                try {
                    std::uint32_t self_form_id = 0;
                    const void *self_obj = nullptr;
                    if (stack->top != nullptr && stack->top->self.raw_type != 0 &&
                        stack->top->self.raw_value != 0) {
                        const auto *obj = reinterpret_cast<const skyrim_wasm::ScriptObjectView *>(
                            stack->top->self.raw_value);
                        self_obj = obj;
                        if (obj->handle != 0 && obj->handle != 0x0000FFFF00000000ULL) {
                            self_form_id = static_cast<std::uint32_t>(obj->handle & 0xFFFFFFFFULL);
                        }
                    }

                    G04InvocationContext sync_ctx{};
                    sync_ctx.epoch = g_world_epoch.load(std::memory_order_acquire);

                    struct SyncScope {
                        const G04InvocationContext *prev_ctx;
                        std::uint32_t prev_self;
                        const void *prev_obj;
#if defined(SKYRIM_WASM_USE_COMMONLIB)
                        std::vector<RE::BSTSmartPointer<RE::BSScript::Array>> prev_arrays;
                        std::vector<RE::BSTSmartPointer<RE::BSScript::Object>> prev_objects;
#endif

                        ~SyncScope() {
                            t_sync_ctx = prev_ctx;
                            t_sync_self_form_id = prev_self;
                            t_sync_self_obj = prev_obj;
#if defined(SKYRIM_WASM_USE_COMMONLIB)
                            t_sync_arrays.swap(prev_arrays);
                            t_sync_objects.swap(prev_objects);
#endif
                        }
                    } sync_scope{
                        t_sync_ctx,
                        t_sync_self_form_id,
                        t_sync_self_obj,
#if defined(SKYRIM_WASM_USE_COMMONLIB)
                        std::move(t_sync_arrays),
                        std::move(t_sync_objects),
#endif
                    };

                    t_sync_ctx = &sync_ctx;
                    t_sync_self_form_id = self_form_id;
                    t_sync_self_obj = self_obj;

#if defined(SKYRIM_WASM_USE_COMMONLIB)
                    for (std::uint16_t i = 0; i < self->parameter_count; ++i) {
                        if (args[i].kind ==
                            skyrim_wasm::runtime::PreparedGuest::ScalarKind::Object) {
                            const auto *re_var =
                                reinterpret_cast<const RE::BSScript::Variable *>(&frame_vars[i]);
                            if (re_var->IsObject()) {
#pragma push_macro("GetObject")
#undef GetObject
                                auto obj = re_var->GetObject();
#pragma pop_macro("GetObject")
                                args[i].raw_bits =
                                    static_cast<std::uint32_t>(InternObjectPtr(obj.get()));
                            } else {
                                args[i].raw_bits = 0;
                            }
                        } else if (args[i].kind ==
                                   skyrim_wasm::runtime::PreparedGuest::ScalarKind::Array) {
                            const auto *re_var =
                                reinterpret_cast<const RE::BSScript::Variable *>(&frame_vars[i]);
                            if (re_var->IsArray()) {
                                args[i].raw_bits =
                                    static_cast<std::uint32_t>(InternArrayPtr(re_var->GetArray()));
                            } else {
                                args[i].raw_bits = 0;
                            }
                        }
                    }
#endif

                    const auto g08_callbacks = BuildG08HostCallbacks();
                    const auto t_start = std::chrono::steady_clock::now();
                    const auto timed = guest->invokeScalarTimed(args, return_kind, &g08_callbacks);
                    const auto t_end = std::chrono::steady_clock::now();
                    const auto total_ns = static_cast<std::uint64_t>(
                        std::chrono::duration_cast<std::chrono::nanoseconds>(t_end - t_start)
                            .count());

                    if (return_kind == skyrim_wasm::runtime::PreparedGuest::ScalarKind::None) {
                        stack->return_value.raw_type = 0;
                        stack->return_value.raw_value = 0;
                    } else if (return_kind ==
                               skyrim_wasm::runtime::PreparedGuest::ScalarKind::String) {
#if defined(SKYRIM_WASM_USE_COMMONLIB)
                        auto *re_ret =
                            reinterpret_cast<RE::BSScript::Variable *>(&stack->return_value);
                        re_ret->SetString(timed.value.str_value);
#endif
                    } else if (return_kind ==
                               skyrim_wasm::runtime::PreparedGuest::ScalarKind::Object) {
#if defined(SKYRIM_WASM_USE_COMMONLIB)
                        auto *re_ret =
                            reinterpret_cast<RE::BSScript::Variable *>(&stack->return_value);
                        auto obj =
                            ResolveObjectPtr(static_cast<std::int32_t>(timed.value.raw_bits));
                        const RE::BSScript::TypeInfo ret_type(
                            static_cast<RE::BSScript::TypeInfo::RawType>(self->return_type));
                        SetObjectWithType(
                            reinterpret_cast<RE::BSScript::Internal::VirtualMachine *>(vm), *re_ret,
                            obj, ret_type);
#endif
                    } else if (return_kind ==
                               skyrim_wasm::runtime::PreparedGuest::ScalarKind::Array) {
#if defined(SKYRIM_WASM_USE_COMMONLIB)
                        auto *re_ret =
                            reinterpret_cast<RE::BSScript::Variable *>(&stack->return_value);
                        auto arr = ResolveArrayPtr(static_cast<std::int32_t>(timed.value.raw_bits));
                        if (arr) {
                            re_ret->SetArray(arr);
                        } else {
                            re_ret->SetNone();
                        }
#endif
                    } else {
                        stack->return_value.raw_type = self->return_type;
                        stack->return_value.raw_value =
                            (return_kind == skyrim_wasm::runtime::PreparedGuest::ScalarKind::Bool)
                                ? (timed.value.raw_bits != 0 ? 1ULL : 0ULL)
                                : static_cast<std::uint64_t>(timed.value.raw_bits);
                    }

                    if (entry.rust_probe && args.size() == 1 &&
                        args[0].kind == skyrim_wasm::runtime::PreparedGuest::ScalarKind::Int &&
                        return_kind == skyrim_wasm::runtime::PreparedGuest::ScalarKind::Int) {
                        char message[128]{};
                        std::snprintf(message, sizeof(message), "SWASM_RUST|RETURN|%d|%d\n",
                                      static_cast<std::int32_t>(args[0].raw_bits),
                                      static_cast<std::int32_t>(timed.value.raw_bits));
                        WriteLog(message);
                    }

#ifdef SKYRIM_BATCH_VALIDATION
                    if (fixture) {
                        BatchLog(self->object_name, self->name, "DONE", timed.exec_ns);
                    }
#endif
                    if (IsG09BenchmarkEnabled() && args.size() == 1 &&
                        args[0].kind == skyrim_wasm::runtime::PreparedGuest::ScalarKind::Int) {
                        RecordG09Sample(self->object_name, self->name,
                                        static_cast<std::int32_t>(args[0].raw_bits), timed.store_ns,
                                        timed.exec_ns, total_ns);
                    }
                    return skyrim_wasm::kCallResultCompleted;
                } catch (const std::exception &err) {
                    char message[512]{};
                    std::snprintf(message, sizeof(message),
                                  "Skyrim-Wasm: G08 execution failed for %s.%s (aborting): %s\n",
                                  self->object_name, self->name, err.what());
                    WriteLog(message);
                    return skyrim_wasm::kCallResultFailedAbort;
                } catch (...) {
                    WriteLog("Skyrim-Wasm: G08 execution failed with unknown error (aborting).\n");
                    return skyrim_wasm::kCallResultFailedAbort;
                }
            }
        }
    }

#ifdef SKYRIM_BATCH_VALIDATION
    if (fixture) {
        BatchLog(self->object_name, self->name, "FALLBACK");
    }
#endif
    return original(self, stack_ptr, error_logger, vm, in_script_tasklet);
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

    if (message->type == 2 || message->type == 4 || message->type == 7) {
        FlushAllG09Buckets();
        if (message->type == 2 || message->type == 7) {
            g_world_epoch.fetch_add(1, std::memory_order_acq_rel);
            CancelAllInFlightAsync();
        }
    }

    if (message->type == 1) {
        if (g_runtime_ready.load(std::memory_order_acquire) && g_messaging != nullptr &&
            g_messaging->Dispatch != nullptr) {
            g_messaging->Dispatch(g_plugin_handle, kSkyrimWasmApiMessageType,
                                  const_cast<SkyrimWasmApiV1 *>(&g_skyrim_wasm_api_v1),
                                  sizeof(g_skyrim_wasm_api_v1), nullptr);
        }
        return;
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
        sha256 != skyrim_wasm::kOpenPapyrusAe114Sha256) {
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

#if !defined(SKYRIM_WASM_USE_COMMONLIB)
    InitializeAddressLibrary();
#endif
    if (!InitializeGuestRuntime()) {
        WriteLog("Skyrim-Wasm: guest runtime initialization failed; hooks not installed.\n");
        return;
    }
    g_runtime_ready.store(true, std::memory_order_release);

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

    g_attempt_function_return.store(
        reinterpret_cast<AttemptFunctionReturnFn>(base + skyrim_wasm::kAttemptFunctionReturnRva),
        std::memory_order_release);
    g_object_unlock_from_stack.store(
        reinterpret_cast<ObjectUnlockFromStackFn>(base + skyrim_wasm::kObjectUnlockFromStackRva),
        std::memory_order_release);
    g_set_waiting_for_latent.store(reinterpret_cast<LatentWaitFn>(GetProcAddress(
                                       openpapyrus, "OpenPapyrus_SetWaitingForLatent")),
                                   std::memory_order_release);
    g_leave_waiting_for_latent.store(reinterpret_cast<LatentWaitFn>(GetProcAddress(
                                         openpapyrus, "OpenPapyrus_LeaveWaitingForLatent")),
                                     std::memory_order_release);

    auto *load_slot =
        reinterpret_cast<std::uintptr_t *>(base + skyrim_wasm::kVmVtableLoadGameSlotRva);
    if (*load_slot == base + skyrim_wasm::kLoadGameRva) {
        g_original_load_game.store(reinterpret_cast<LoadGameFn>(*load_slot),
                                   std::memory_order_release);
        DWORD load_old = 0;
        if (VirtualProtect(load_slot, sizeof(*load_slot), PAGE_READWRITE, &load_old) != 0) {
            *load_slot = reinterpret_cast<std::uintptr_t>(&HookedLoadGame);
            VirtualProtect(load_slot, sizeof(*load_slot), load_old, &unused_protect);
        }
    }

    auto *drop_slot =
        reinterpret_cast<std::uintptr_t *>(base + skyrim_wasm::kVmVtableDropAllRunningDataSlotRva);
    if (*drop_slot == base + skyrim_wasm::kDropAllRunningDataRva) {
        g_original_drop_all.store(reinterpret_cast<DropAllRunningDataFn>(*drop_slot),
                                  std::memory_order_release);
        DWORD drop_old = 0;
        if (VirtualProtect(drop_slot, sizeof(*drop_slot), PAGE_READWRITE, &drop_old) != 0) {
            *drop_slot = reinterpret_cast<std::uintptr_t>(&HookedDropAllRunningData);
            VirtualProtect(drop_slot, sizeof(*drop_slot), drop_old, &unused_protect);
        }
    }

    WriteLog("Skyrim-Wasm: D11/D12/G04/G05 hooks installed for OpenPapyrus AE 1.1.4.\n");
}

} // namespace

extern "C" {

#if defined(SKYRIM_WASM_USE_COMMONLIB)
} // extern "C"

SKSEPluginInfo(.Version = {0, 1, 0, 0}, .Name = "Skyrim-Wasm", .Author = "Skyrim-Wasm",
               .RuntimeCompatibility = SKSE::VersionIndependence::AddressLibrary)

    extern "C" {
#else
__declspec(dllexport) constinit SKSEPluginVersionData SKSEPlugin_Version{
    1, 1, "Skyrim-Wasm", "", "", 1, 0, {steam_runtime}, skse_226};
#endif

    __declspec(dllexport) const SkyrimWasmApiV1 *SkyrimWasm_GetApiV1() {
        if (!g_runtime_ready.load(std::memory_order_acquire)) {
            return nullptr;
        }
        return &g_skyrim_wasm_api_v1;
    }

    __declspec(dllexport) bool SKSEPlugin_Load(const SKSEInterface *skse) {
        if (skse == nullptr || skse->isEditor || skse->QueryInterface == nullptr ||
            skse->GetPluginHandle == nullptr) {
            return false;
        }
#if !defined(SKYRIM_WASM_USE_COMMONLIB)
        if (skse->runtimeVersion != steam_runtime || skse->skseVersion != skse_226) {
            return false;
        }
#else
    if (GetModuleHandleW(L"SkyrimSE.exe") != nullptr ||
        GetModuleHandleW(L"SkyrimVR.exe") != nullptr) {
        SKSE::Init(reinterpret_cast<const SKSE::LoadInterface *>(skse));
    }
#endif

        g_main_thread_id = GetCurrentThreadId();
        g_plugin_handle = skse->GetPluginHandle();
        g_task_interface =
            static_cast<const SKSETaskInterface *>(skse->QueryInterface(task_interface));

        const auto *messaging =
            static_cast<const SKSEMessagingInterface *>(skse->QueryInterface(messaging_interface));

        if (messaging == nullptr || messaging->interfaceVersion < 2 ||
            messaging->RegisterListener == nullptr) {
            return false;
        }
        g_messaging = messaging;

        const auto *serialization = static_cast<const SKSESerializationInterface *>(
            skse->QueryInterface(serialization_interface));
        if (serialization != nullptr && serialization->SetUniqueID != nullptr) {
            const auto handle = skse->GetPluginHandle();
            serialization->SetUniqueID(handle, g06_plugin_uid);
            serialization->SetRevertCallback(handle, OnSkseRevert);
            serialization->SetSaveCallback(handle, OnSkseSave);
            serialization->SetLoadCallback(handle, OnSkseLoad);
        }

        OpenLogFile();
        WriteLog("Skyrim-Wasm: SKSEPlugin_Load registered PostLoad listener.\n");

        return messaging->RegisterListener(skse->GetPluginHandle(), "SKSE", OnSkseMessage);
    }

} // extern "C"
