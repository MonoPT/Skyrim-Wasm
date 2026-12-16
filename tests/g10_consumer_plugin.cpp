#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <shlobj.h>

#include <array>
#include <cstdint>
#include <cstdio>

#include "../src/plugin/skse_abi.h"
#include "../src/plugin/skyrim_wasm_api.h"

namespace {

constexpr std::uint32_t steam_runtime = 0x01064920;
constexpr std::uint32_t skse_226 = 0x02020060;
constexpr std::uint32_t messaging_interface = 5;

// Guest module: host_wait_ms(150); return arg0 + 200;
constexpr std::array<std::uint8_t, 69> kG10GuestWasm = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x06, 0x01, 0x60, 0x01, 0x7f,
    0x01, 0x7f, 0x02, 0x14, 0x01, 0x03, 0x65, 0x6e, 0x76, 0x0c, 0x68, 0x6f, 0x73, 0x74,
    0x5f, 0x77, 0x61, 0x69, 0x74, 0x5f, 0x6d, 0x73, 0x00, 0x00, 0x03, 0x02, 0x01, 0x00,
    0x07, 0x07, 0x01, 0x03, 0x72, 0x75, 0x6e, 0x00, 0x01, 0x0a, 0x10, 0x01, 0x0e, 0x00,
    0x41, 0x96, 0x01, 0x10, 0x00, 0x1a, 0x20, 0x00, 0x41, 0xc8, 0x01, 0x6a, 0x0b};

FILE *g_log = nullptr;
const SkyrimWasmApiV1 *g_api = nullptr;
bool g_received_provider_msg = false;
bool g_registered = false;

void WriteLog(const char *line) {
    OutputDebugStringA(line);
    if (g_log != nullptr) {
        std::fputs(line, g_log);
        std::fflush(g_log);
    }
}

void OpenLogFile() {
    if (g_log != nullptr) {
        return;
    }
    PWSTR docs = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &docs)) || docs == nullptr) {
        return;
    }
    wchar_t path[MAX_PATH]{};
    std::swprintf(path, MAX_PATH,
                  L"%s\\My Games\\Skyrim Special Edition\\SKSE\\skyrimwasm_g10_consumer.log", docs);
    CoTaskMemFree(docs);
    _wfopen_s(&g_log, path, L"w");
}

void OnProviderMessage(SKSEMessagingInterface::Message *message) {
    if (message == nullptr || message->type != kSkyrimWasmApiMessageType) {
        return;
    }
    g_received_provider_msg = true;

    if (message->data == nullptr || message->dataLen < sizeof(SkyrimWasmApiV1)) {
        WriteLog("G10 Consumer: incompatible provider message size.\n");
        return;
    }

    const auto *api = static_cast<const SkyrimWasmApiV1 *>(message->data);
    if (api->api_version != kSkyrimWasmApiVersion || api->struct_size < sizeof(SkyrimWasmApiV1) ||
        api->register_guest == nullptr) {
        char msg[160]{};
        std::snprintf(msg, sizeof(msg),
                      "G10 Consumer: incompatible provider api_version=%u struct_size=%u.\n",
                      api->api_version, api->struct_size);
        WriteLog(msg);
        return;
    }

    char err[256]{};
    const bool ok = api->register_guest("g10-consumer", kG10GuestWasm.data(), kG10GuestWasm.size(),
                                        "Probe", "G10External", err, sizeof(err));
    if (!ok) {
        char msg[320]{};
        std::snprintf(msg, sizeof(msg), "G10 Consumer: register_guest failed: %s\n", err);
        WriteLog(msg);
        return;
    }

    g_api = api;
    g_registered = true;
    const std::uint32_t count =
        api->registered_guest_count != nullptr ? api->registered_guest_count() : 0;
    char msg[160]{};
    std::snprintf(msg, sizeof(msg), "G10 Consumer: registered Probe.G10External (count=%u).\n",
                  count);
    WriteLog(msg);
}

void OnSkseMessage(SKSEMessagingInterface::Message *message) {
    if (message == nullptr) {
        return;
    }
    if (message->type == 1 && !g_received_provider_msg) {
        WriteLog("G10 Consumer: provider missing at PostPostLoad; continuing without WASM.\n");
    }
}

} // namespace

BOOL APIENTRY DllMain(HMODULE, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_DETACH && reserved == nullptr) {
        if (g_registered && g_api != nullptr && g_api->unregister_guest != nullptr) {
            g_api->unregister_guest("g10-consumer");
            g_registered = false;
        }
        if (g_log != nullptr) {
            std::fclose(g_log);
            g_log = nullptr;
        }
    }
    return TRUE;
}

extern "C" {

__declspec(dllexport) constinit SKSEPluginVersionData SKSEPlugin_Version{
    1, 1, "Skyrim-Wasm-G10-Consumer", "", "", 1, 0, {steam_runtime}, skse_226};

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
    WriteLog("G10 Consumer: SKSEPlugin_Load registered Skyrim-Wasm and SKSE listeners.\n");

    const auto handle = skse->GetPluginHandle();
    const bool skse_ok = messaging->RegisterListener(handle, "SKSE", OnSkseMessage);
    const bool wasm_ok = messaging->RegisterListener(handle, "Skyrim-Wasm", OnProviderMessage);
    return skse_ok && wasm_ok;
}

} // extern "C"
