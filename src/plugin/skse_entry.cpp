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
#include <exception>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "address_library.h"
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
                                         bool in_script_tasklet);
using LoadGameFn = bool (*)(void *vm, void *a2, void *a3, void *a4, void *a5);
using DropAllRunningDataFn = void (*)(void *vm);
using LookupFormByIdFn = void *(*)(std::uint32_t form_id);

std::atomic<ScriptFunctionCallFn> g_original_call{nullptr};
std::atomic<AttemptFunctionReturnFn> g_attempt_function_return{nullptr};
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
HMODULE g_wasmtime_dll = nullptr;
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
    bool is_latent{false};
    std::shared_ptr<const skyrim_wasm::runtime::PreparedGuest> guest;
    std::shared_ptr<const skyrim_wasm::runtime::PreparedGuest> stage2_guest;
    skyrim_wasm::runtime::PreparedGuest::ScalarKind retained_kind{
        skyrim_wasm::runtime::PreparedGuest::ScalarKind::Int};
    float wait_seconds{0.0f};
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
    switch (raw_type) {
    case 0:
        out = skyrim_wasm::runtime::PreparedGuest::ScalarKind::None;
        return true;
    case skyrim_wasm::kRawTypeInt:
        out = skyrim_wasm::runtime::PreparedGuest::ScalarKind::Int;
        return true;
    case skyrim_wasm::kRawTypeFloat:
        out = skyrim_wasm::runtime::PreparedGuest::ScalarKind::Float;
        return true;
    case skyrim_wasm::kRawTypeBool:
        out = skyrim_wasm::runtime::PreparedGuest::ScalarKind::Bool;
        return true;
    default:
        return false;
    }
}

TranslatedEntry GetOrTranslateEntry(const skyrim_wasm::ScriptFunctionView *self) {
    if (self->desc_entries == nullptr || self->total_entries < self->parameter_count ||
        self->total_entries > 256) {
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
            return it->second;
        }
    }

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
    };

    std::string reject_reason;
    const auto wasm = skyrim_wasm::runtime::TranslatePackedFunction(packed, &reject_reason);
    if (!wasm.has_value()) {
        std::string latent_reason;
        const auto latent = skyrim_wasm::runtime::TranslateLatentFunction(packed, &latent_reason);
        if (latent.has_value()) {
            skyrim_wasm::runtime::PreparedGuest::ScalarKind ret_kind{};
            if (ToScalarKind(latent->retained_raw_type, ret_kind)) {
                try {
                    auto s1 =
                        std::make_shared<skyrim_wasm::runtime::PreparedGuest>(latent->stage1_wasm);
                    auto s2 =
                        std::make_shared<skyrim_wasm::runtime::PreparedGuest>(latent->stage2_wasm);
                    TranslatedEntry entry{true, true, s1, s2, ret_kind, latent->wait_seconds};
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
                                  "Skyrim-Wasm: S6 lowered latent %s.%s (wait=%.2fs, "
                                  "hash=%016llx).\n",
                                  self->object_name != nullptr ? self->object_name : "?",
                                  self->name != nullptr ? self->name : "?", latent->wait_seconds,
                                  static_cast<unsigned long long>(key.bytecode_hash));
                    WriteLog(msg);
                    return entry;
                } catch (const std::exception &err) {
                    char msg[384]{};
                    std::snprintf(msg, sizeof(msg),
                                  "Skyrim-Wasm: S6 compile failed for %s.%s: %s\n",
                                  self->object_name != nullptr ? self->object_name : "?",
                                  self->name != nullptr ? self->name : "?", err.what());
                    WriteLog(msg);
                }
            }
        }

        std::lock_guard<std::mutex> lock(g_cache_mutex);
        g_translated_cache[key] = TranslatedEntry{true, false, nullptr, nullptr};
        if (g_selection_config.log_skips ||
            skyrim_wasm::EqualsIgnoreAsciiCase(skyrim_wasm::FixedStringView(self->object_name),
                                               "Probe")) {
            char msg[256]{};
            std::snprintf(msg, sizeof(msg), "Skyrim-Wasm: G08/S6 skipped %s.%s (%s; latent=%s).\n",
                          self->object_name != nullptr ? self->object_name : "?",
                          self->name != nullptr ? self->name : "?", reject_reason.c_str(),
                          latent_reason.c_str());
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
        g_translated_cache[key] = TranslatedEntry{true, false, nullptr, nullptr};
        return {};
    }

    TranslatedEntry result{true, false, compiled, nullptr};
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

struct BSSpinLockView {
    volatile LONG owning_thread;
    volatile LONG lock_count;
};

class BSSpinLockGuard {
  public:
    explicit BSSpinLockGuard(void *vm)
        : lock_(reinterpret_cast<BSSpinLockView *>(static_cast<std::byte *>(vm) +
                                                   skyrim_wasm::kVmRunningStacksLockOffset)) {
        const LONG tid = static_cast<LONG>(GetCurrentThreadId());
        if (lock_->owning_thread == tid) {
            InterlockedIncrement(&lock_->lock_count);
            return;
        }
        std::uint32_t spins = 0;
        while (InterlockedCompareExchange(&lock_->lock_count, 1, 0) != 0) {
            YieldProcessor();
            if (++spins >= 10000) {
                Sleep(0);
            }
        }
        lock_->owning_thread = tid;
        MemoryBarrier();
    }

    ~BSSpinLockGuard() {
        if (InterlockedDecrement(&lock_->lock_count) == 0) {
            lock_->owning_thread = 0;
            MemoryBarrier();
        }
    }

    BSSpinLockGuard(const BSSpinLockGuard &) = delete;
    BSSpinLockGuard &operator=(const BSSpinLockGuard &) = delete;

  private:
    BSSpinLockView *lock_;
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
    if (!g_runtime_ready.load(std::memory_order_acquire) || g_wasmtime_dll == nullptr) {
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
        ctx.stack->state = 0;
        StackSmartPtr smart{ctx.stack};
        attempt_return(ctx.vm, &smart, false, false);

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

class G04NativeReadTask final : public SKSETaskInterface::TaskDelegate {
  public:
    G04NativeReadTask(std::uint64_t epoch, std::mutex &mtx, std::condition_variable &cv, bool &done,
                      std::int32_t &value, bool &ok)
        : epoch_(epoch), mtx_(mtx), cv_(cv), done_(done), value_(value), ok_(ok) {
    }

    void Run() override {
        const DWORD tid = GetCurrentThreadId();
        const bool epoch_ok = (epoch_ == g_world_epoch.load(std::memory_order_acquire));
        {
            std::lock_guard<std::mutex> lock(mtx_);
            ok_ = epoch_ok;
            value_ = 100;
            done_ = true;
        }
        char msg[160]{};
        std::snprintf(msg, sizeof(msg),
                      "Skyrim-Wasm: G04 native_read on SKSE task thread=%lu (ok=%d).\n",
                      static_cast<unsigned long>(tid), ok_ ? 1 : 0);
        WriteLog(msg);
        cv_.notify_one();
    }

    void Dispose() override {
        delete this;
    }

  private:
    std::uint64_t epoch_;
    std::mutex &mtx_;
    std::condition_variable &cv_;
    bool &done_;
    std::int32_t &value_;
    bool &ok_;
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

    std::mutex mtx;
    std::condition_variable cv;
    bool done = false;
    std::int32_t value = 0;
    bool ok = false;

    g_task_interface->AddTask(new G04NativeReadTask(ctx->epoch, mtx, cv, done, value, ok));

    std::unique_lock<std::mutex> lock(mtx);
    while (!done) {
        if (ctx->epoch != g_world_epoch.load(std::memory_order_acquire)) {
            return false;
        }
        cv.wait_for(lock, std::chrono::milliseconds(10));
    }
    *out_value = value;
    return ok;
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
    MainThreadLambdaTask(std::uint64_t epoch, std::mutex &mtx, std::condition_variable &cv,
                         bool &done, bool &ok, Fn fn)
        : epoch_(epoch), mtx_(mtx), cv_(cv), done_(done), ok_(ok), fn_(std::move(fn)) {
    }

    void Run() override {
        const bool epoch_ok = (epoch_ == g_world_epoch.load(std::memory_order_acquire));
        const bool ok = epoch_ok && fn_();
        {
            std::lock_guard<std::mutex> lock(mtx_);
            ok_ = ok;
            done_ = true;
        }
        cv_.notify_one();
    }

    void Dispose() override {
        delete this;
    }

  private:
    std::uint64_t epoch_;
    std::mutex &mtx_;
    std::condition_variable &cv_;
    bool &done_;
    bool &ok_;
    Fn fn_;
};

thread_local const G04InvocationContext *t_sync_ctx = nullptr;
thread_local std::uint32_t t_sync_self_form_id = 0;
thread_local const void *t_sync_self_obj = nullptr;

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
    std::mutex mtx;
    std::condition_variable cv;
    bool done = false;
    bool ok = false;
    using TaskType = MainThreadLambdaTask<std::decay_t<Fn>>;
    g_task_interface->AddTask(new TaskType(ctx->epoch, mtx, cv, done, ok, std::forward<Fn>(fn)));

    std::unique_lock<std::mutex> lock(mtx);
    while (!done) {
        if (ctx->epoch != g_world_epoch.load(std::memory_order_acquire)) {
            return false;
        }
        cv.wait_for(lock, std::chrono::milliseconds(10));
    }
    return ok;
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
    const bool ok = RunMainThreadTask(ctx, [form_id, av_index, &val]() -> bool {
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
    const bool ok = RunMainThreadTask(ctx, [form_id, &val]() -> bool {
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
    const bool ok = RunMainThreadTask(ctx, [form_id, &val]() -> bool {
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
    const bool ok = RunMainThreadTask(ctx, [form_id, &stage]() -> bool {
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
    const bool ok = RunMainThreadTask(ctx, [form_id, stage_id, &done]() -> bool {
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
    const bool ok = RunMainThreadTask(ctx, [form_id, &completed]() -> bool {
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
    const bool ok = RunMainThreadTask(ctx, [form_id, &on_mount]() -> bool {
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
    if (var == nullptr || out_value == nullptr ||
        (var->raw_type != skyrim_wasm::kRawTypeInt && var->raw_type != skyrim_wasm::kRawTypeBool)) {
        return false;
    }
    *out_value = (var->raw_type == skyrim_wasm::kRawTypeBool)
                     ? ((var->raw_value & 1ULL) != 0 ? 1 : 0)
                     : static_cast<std::int32_t>(var->raw_value);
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

const skyrim_wasm::VariableView *ResolveAutoPropVar(std::uint32_t obj_form_id,
                                                    std::uint32_t prop_hash) noexcept {
#if defined(SKYRIM_WASM_USE_COMMONLIB)
    if (obj_form_id != 0 || t_sync_self_obj == nullptr) {
        return nullptr;
    }
    const auto *obj = static_cast<const skyrim_wasm::ScriptObjectView *>(t_sync_self_obj);
    const auto *type_info = static_cast<const RE::BSScript::ObjectTypeInfo *>(obj->type_info);
    while (type_info != nullptr) {
        const auto count = type_info->GetNumProperties();
        const auto *props = type_info->GetPropertyIter();
        if (props != nullptr) {
            for (std::uint32_t i = 0; i < count; ++i) {
                if (HashPropNameLower(props[i].name.c_str()) == prop_hash) {
                    const std::int32_t auto_idx = props[i].info.autoVarIndex;
                    if (auto_idx < 0) {
                        return nullptr;
                    }
                    return reinterpret_cast<const skyrim_wasm::VariableView *>(
                        static_cast<const std::byte *>(t_sync_self_obj) + 0x30 +
                        static_cast<std::size_t>(auto_idx) * sizeof(skyrim_wasm::VariableView));
                }
            }
        }
        type_info = type_info->GetParent();
    }
#else
    (void)obj_form_id;
    (void)prop_hash;
#endif
    return nullptr;
}

bool G08PropGetI32Callback(void *, std::uint32_t obj_form_id, std::uint32_t prop_hash,
                           std::int32_t *out_value) {
    const auto *var = ResolveAutoPropVar(obj_form_id, prop_hash);
    if (var == nullptr || out_value == nullptr ||
        (var->raw_type != skyrim_wasm::kRawTypeInt && var->raw_type != skyrim_wasm::kRawTypeBool)) {
        return false;
    }
    *out_value = (var->raw_type == skyrim_wasm::kRawTypeBool)
                     ? ((var->raw_value & 1ULL) != 0 ? 1 : 0)
                     : static_cast<std::int32_t>(var->raw_value);
    return true;
}

bool G08PropGetF32Callback(void *, std::uint32_t obj_form_id, std::uint32_t prop_hash,
                           float *out_value) {
    const auto *var = ResolveAutoPropVar(obj_form_id, prop_hash);
    if (var == nullptr || out_value == nullptr || var->raw_type != skyrim_wasm::kRawTypeFloat) {
        return false;
    }
    const auto bits = static_cast<std::uint32_t>(var->raw_value);
    std::memcpy(out_value, &bits, sizeof(bits));
    return true;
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
    cb.start_quest = &G08StartQuestCallback;
    return cb;
}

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
        attempt_return(ctx->vm, &smart, true, false);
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

    // G12: trap recovery test (Probe.TrapTest) and memory snapshot (Probe.MemMark).
    if (verified && enabled && metadata.from_tasklet && metadata.has_caller_frame &&
        skyrim_wasm::EqualsIgnoreAsciiCase(metadata.script, "Probe") && metadata.state.empty() &&
        metadata.global && metadata.parameter_count == 1 && metadata.returns_int &&
        g_wasmtime_dll != nullptr && stack->top->size >= 1) {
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
        metadata.returns_int && g_wasmtime_dll != nullptr && g_task_interface != nullptr &&
        g_attempt_function_return != nullptr && stack->top->size >= 1) {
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
            stack->state = 2; // kWaitingOnLatent for Freeze quiescence (Part 2).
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
        ToScalarKind(self->return_type, return_kind) && g_wasmtime_dll != nullptr &&
        stack->top->size >= self->parameter_count &&
        skyrim_wasm::IsFunctionAllowed(g_selection_config, metadata.script, metadata.function)) {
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
            args.push_back({arg_kind, static_cast<std::uint32_t>(frame_vars[i].raw_value)});
        }

        if (args_ok) {
            const auto entry = GetOrTranslateEntry(self);
            if (entry.is_latent && entry.guest != nullptr && entry.stage2_guest != nullptr &&
                g_attempt_function_return != nullptr) {
                try {
                    const auto s1 = entry.guest->invokeScalarTimed(args, entry.retained_kind);
                    const auto tid =
                        g_durable_store.StartTask(static_cast<std::int32_t>(s1.value.raw_bits));
                    const auto wait_ms = static_cast<std::int32_t>(entry.wait_seconds * 1000.0f);

                    auto ctx = std::make_shared<G04InvocationContext>();
                    ctx->guest = entry.stage2_guest.get();
                    ctx->label = "S6 CompiledLatent";
                    ctx->vm = vm;
                    ctx->stack = stack;
                    ctx->stack_id = stack->stack_id;
                    ctx->arg0 = static_cast<std::int32_t>(s1.value.raw_bits);
                    ctx->epoch = g_world_epoch.load(std::memory_order_acquire);
                    stack->state = 2;
                    RegisterActiveAsync(ctx);

                    char msg[256]{};
                    std::snprintf(msg, sizeof(msg),
                                  "Skyrim-Wasm: S6 %s.%s stage1 acc=%d tid=%u wait_ms=%d "
                                  "(stackID=%u).\n",
                                  self->object_name, self->name, ctx->arg0, tid, wait_ms,
                                  ctx->stack_id);
                    WriteLog(msg);

                    const auto s2_guest = entry.stage2_guest;
                    const auto ret_type = self->return_type;
                    std::thread([ctx, s2_guest, return_kind, ret_type, tid, wait_ms]() {
                        struct Guard {
                            const G04InvocationContext *c;
                            ~Guard() {
                                UnregisterActiveAsync(c);
                            }
                        } guard{ctx.get()};
                        if (!G04WaitMsCallback(ctx.get(), wait_ms)) {
                            AbortAsyncContext(*ctx, "S6 wait cancelled");
                            return;
                        }
                        std::int32_t acc = 0;
                        if (!g_durable_store.TryConsumeForFinish(tid, acc)) {
                            AbortAsyncContext(*ctx, "S6 task already consumed");
                            return;
                        }
                        try {
                            const skyrim_wasm::runtime::PreparedGuest::ScalarValue s2_arg{
                                skyrim_wasm::runtime::PreparedGuest::ScalarKind::Int,
                                static_cast<std::uint32_t>(acc)};
                            const auto s2 = s2_guest->invokeScalarTimed(
                                std::span<const skyrim_wasm::runtime::PreparedGuest::ScalarValue>{
                                    &s2_arg, 1},
                                return_kind);
                            const auto attempt_return =
                                g_attempt_function_return.load(std::memory_order_acquire);
                            if (attempt_return != nullptr &&
                                !ctx->vm_completed.exchange(true, std::memory_order_acq_rel)) {
                                BSSpinLockGuard vm_lock(ctx->vm);
                                ctx->stack->state = 0;
                                ctx->stack->return_value.raw_type = ret_type;
                                ctx->stack->return_value.raw_value =
                                    static_cast<std::uint64_t>(s2.value.raw_bits);
                                StackSmartPtr smart{ctx->stack};
                                attempt_return(ctx->vm, &smart, true, false);
                                char done_msg[256]{};
                                std::snprintf(done_msg, sizeof(done_msg),
                                              "Skyrim-Wasm: S6 stage2(tid=%u, acc=%d) -> %u "
                                              "(stackID=%u).\n",
                                              tid, acc, s2.value.raw_bits, ctx->stack_id);
                                WriteLog(done_msg);
                            }
                        } catch (const std::exception &err) {
                            AbortAsyncContext(*ctx, err.what());
                        }
                    }).detach();
                    return skyrim_wasm::kCallResultInProgress;
                } catch (const std::exception &err) {
                    char message[512]{};
                    std::snprintf(message, sizeof(message),
                                  "Skyrim-Wasm: S6 stage1 failed for %s.%s: %s\n",
                                  self->object_name, self->name, err.what());
                    WriteLog(message);
                    return skyrim_wasm::kCallResultFailedAbort;
                }
            }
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

                        ~SyncScope() {
                            t_sync_ctx = prev_ctx;
                            t_sync_self_form_id = prev_self;
                            t_sync_self_obj = prev_obj;
                        }
                    } sync_scope{t_sync_ctx, t_sync_self_form_id, t_sync_self_obj};

                    t_sync_ctx = &sync_ctx;
                    t_sync_self_form_id = self_form_id;
                    t_sync_self_obj = self_obj;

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
                    } else {
                        stack->return_value.raw_type = self->return_type;
                        stack->return_value.raw_value =
                            (return_kind == skyrim_wasm::runtime::PreparedGuest::ScalarKind::Bool)
                                ? (timed.value.raw_bits != 0 ? 1ULL : 0ULL)
                                : static_cast<std::uint64_t>(timed.value.raw_bits);
                    }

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

    WriteLog("Skyrim-Wasm: D11/D12/G04/G05 hooks installed for OpenPapyrus AE 1.1.0.\n");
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
