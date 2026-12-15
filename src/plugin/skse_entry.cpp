#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "skse_abi.h"

namespace {

constexpr std::uint32_t steam_runtime = 0x01064920;
constexpr std::uint32_t skse_226 = 0x02020060;
constexpr std::uint32_t messaging_interface = 5;
constexpr std::uint32_t post_load = 0;

void OnSkseMessage(SKSEMessagingInterface::Message *message) {
    if (message == nullptr || message->type != post_load) {
        return;
    }

    // Lookup borrows the handle. SKSE owns the loaded plugin.
    if (GetModuleHandleW(L"OpenPapyrus.dll") == nullptr) {
        OutputDebugStringA("Skyrim-Wasm: OpenPapyrus.dll was not loaded at SKSE PostLoad.\n");
        return;
    }

    OutputDebugStringA("Skyrim-Wasm: OpenPapyrus.dll is present. Hook verification pending.\n");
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

    return messaging->RegisterListener(skse->GetPluginHandle(), "SKSE", OnSkseMessage);
}

} // extern "C"
