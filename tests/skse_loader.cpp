#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "../src/plugin/skse_abi.h"
#include "../src/plugin/skyrim_wasm_api.h"

#include <cstdio>
#include <cstring>

namespace {

using LoadPlugin = bool (*)(const SKSEInterface *);

constexpr std::uint32_t plugin_handle = 42;
constexpr std::uint32_t steam_runtime = 0x01064920;
constexpr std::uint32_t skse_226 = 0x02020060;
constexpr std::uint32_t messaging_id = 5;

SKSEMessagingInterface::EventCallback listener = nullptr;
bool listen_succeeds = false;
std::uint32_t registrations = 0;

bool RegisterListener(std::uint32_t handle, const char *sender,
                      SKSEMessagingInterface::EventCallback callback) {
    ++registrations;

    if (!listen_succeeds || handle != plugin_handle || std::strcmp(sender, "SKSE") != 0 ||
        callback == nullptr) {
        return false;
    }

    listener = callback;

    return true;
}

SKSEMessagingInterface messaging{2, RegisterListener, nullptr, nullptr};

void *QueryInterface(std::uint32_t id) {
    if (id == messaging_id) {
        return &messaging;
    }

    return nullptr;
}

std::uint32_t GetPluginHandle() {
    return plugin_handle;
}

bool Check(bool condition, const char *failure) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", failure);
    }

    return condition;
}

bool TestLoader(HMODULE module, char **argv) {
    const auto *version = reinterpret_cast<const SKSEPluginVersionData *>(
        GetProcAddress(module, "SKSEPlugin_Version"));
    const auto load = reinterpret_cast<LoadPlugin>(GetProcAddress(module, "SKSEPlugin_Load"));

    if (!Check(version != nullptr && load != nullptr, "Missing SKSE export")) {
        return false;
    }

    const bool addr_lib_independent = ((version->versionIndependence & 1U) == 1U);
    const bool pinned_ae =
        (version->compatibleVersions[0] == steam_runtime && version->compatibleVersions[1] == 0 &&
         version->seVersionRequired == skse_226);
    if (!Check(version->dataVersion == 1 && (addr_lib_independent || pinned_ae),
               "Unexpected SKSE version metadata")) {
        std::fprintf(stderr, "  dataVersion=%u ex=%u indep=%u compat0=0x%x\n", version->dataVersion,
                     version->versionIndependenceEx, version->versionIndependence,
                     version->compatibleVersions[0]);
        return false;
    }

    const SKSEInterface supported{skse_226,       steam_runtime,   0,       0,
                                  QueryInterface, GetPluginHandle, nullptr, nullptr};
    auto unsupported = supported;
    unsupported.isEditor = 1;

    if (!Check(!load(nullptr) && !load(&unsupported), "Editor or null SKSE accepted")) {
        return false;
    }

    unsupported = supported;
    unsupported.QueryInterface = nullptr;
    messaging.interfaceVersion = 1;

    if (!Check(!load(&unsupported) && !load(&supported) && registrations == 0,
               "Invalid messaging interface accepted")) {
        return false;
    }

    messaging.interfaceVersion = 2;

    if (!Check(!load(&supported) && registrations == 1, "Listener failure was not propagated")) {
        return false;
    }

    listen_succeeds = true;

    if (!Check(load(&supported) && registrations == 2 && listener != nullptr,
               "SKSE listener was not registered")) {
        return false;
    }

    SKSEMessagingInterface::Message message{"SKSE", 0, 0, nullptr};
    listener(&message);

    // Also exercise the SHA-256 mismatch path using a temporary OpenPapyrus.dll copy.
    char temp_dir[MAX_PATH]{};
    const DWORD dir_len = GetTempPathA(MAX_PATH, temp_dir);
    if (dir_len > 0 && dir_len < MAX_PATH) {
        char dummy_path[MAX_PATH]{};
        std::snprintf(dummy_path, sizeof(dummy_path), "%sOpenPapyrus.dll", temp_dir);
        if (CopyFileA(argv[1], dummy_path, FALSE) != 0) {
            const HMODULE dummy = LoadLibraryA(dummy_path);
            if (dummy != nullptr) {
                listener(&message);
                FreeLibrary(dummy);
            }
            DeleteFileA(dummy_path);
        }
    }

    const auto get_api =
        reinterpret_cast<SkyrimWasmGetApiV1Fn>(GetProcAddress(module, "SkyrimWasm_GetApiV1"));
    if (!Check(get_api != nullptr && get_api() == nullptr,
               "SkyrimWasm_GetApiV1 should be exported and return nullptr before runtime init")) {
        return false;
    }

    return true;
}

} // namespace

int main(int argc, char **argv) {
    if (argc != 2) {
        std::fprintf(stderr, "Usage: skse-loader-test.exe PATH_TO_DLL\n");
        return 1;
    }

    const auto module = LoadLibraryA(argv[1]);

    if (!Check(module != nullptr, "Failed to load Skyrim-Wasm DLL")) {
        return 1;
    }

    const bool passed = TestLoader(module, argv);
    FreeLibrary(module);

    if (passed) {
        std::puts("SKSE loader checks passed");
    }

    return passed ? 0 : 1;
}
