#pragma once

#include <cstddef>
#include <cstdint>

// SKSE 2.2.6 PluginAPI.h at 9398d04592a7eb9d754f2997701116df1022f1b4.
struct PluginInfo;

struct SKSEInterface {
    std::uint32_t skseVersion;
    std::uint32_t runtimeVersion;
    std::uint32_t editorVersion;
    std::uint32_t isEditor;
    void *(*QueryInterface)(std::uint32_t);
    std::uint32_t (*GetPluginHandle)();
    std::uint32_t (*GetReleaseIndex)();
    const PluginInfo *(*GetPluginInfo)(const char *);
};

struct SKSEMessagingInterface {
    struct Message {
        const char *sender;
        std::uint32_t type;
        std::uint32_t dataLen;
        void *data;
    };

    using EventCallback = void (*)(Message *);

    std::uint32_t interfaceVersion;
    bool (*RegisterListener)(std::uint32_t, const char *, EventCallback);
    bool (*Dispatch)(std::uint32_t, std::uint32_t, void *, std::uint32_t, const char *);
    void *(*GetEventDispatcher)(std::uint32_t);
};

struct SKSESerializationInterface {
    using EventCallback = void (*)(SKSESerializationInterface *intfc);
    using FormDeleteCallback = void (*)(std::uint64_t handle);

    std::uint32_t version;
    void (*SetUniqueID)(std::uint32_t plugin, std::uint32_t uid);
    void (*SetRevertCallback)(std::uint32_t plugin, EventCallback callback);
    void (*SetSaveCallback)(std::uint32_t plugin, EventCallback callback);
    void (*SetLoadCallback)(std::uint32_t plugin, EventCallback callback);
    void (*SetFormDeleteCallback)(std::uint32_t plugin, FormDeleteCallback callback);
    bool (*WriteRecord)(std::uint32_t type, std::uint32_t version, const void *buf,
                        std::uint32_t length);
    bool (*OpenRecord)(std::uint32_t type, std::uint32_t version);
    bool (*WriteRecordData)(const void *buf, std::uint32_t length);
    bool (*GetNextRecordInfo)(std::uint32_t *type, std::uint32_t *version, std::uint32_t *length);
    std::uint32_t (*ReadRecordData)(void *buf, std::uint32_t length);
    bool (*ResolveHandle)(std::uint64_t handle, std::uint64_t *newHandle);
    bool (*ResolveFormId)(std::uint32_t formId, std::uint32_t *newFormId);
};

struct SKSETaskInterface {
    struct TaskDelegate {
        virtual void Run() = 0;
        virtual void Dispose() = 0;
    };

    std::uint32_t interfaceVersion;
    void (*AddTask)(TaskDelegate *task);
    void (*AddUITask)(TaskDelegate *task);
};

struct SKSEPluginVersionData {
    std::uint32_t dataVersion;
    std::uint32_t pluginVersion;
    char name[256];
    char author[256];
    char supportEmail[252];
    std::uint32_t versionIndependenceEx;
    std::uint32_t versionIndependence;
    std::uint32_t compatibleVersions[16];
    std::uint32_t seVersionRequired;
};

static_assert(sizeof(SKSEPluginVersionData) == 848);

static_assert(offsetof(SKSEInterface, QueryInterface) == 16);
static_assert(offsetof(SKSEMessagingInterface, RegisterListener) == 8);
static_assert(sizeof(SKSEMessagingInterface::Message) == 24);
