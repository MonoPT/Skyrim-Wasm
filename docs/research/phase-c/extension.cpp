#include <cstdint>

struct Extension {
    uint32_t version;
    uint32_t size;
    int32_t (*begin)(int32_t);
    int32_t (*complete)(int32_t, int32_t);
};

static Extension callbacks{};

extern "C" bool attach(const Extension *provider) {
    if (!provider || provider->version != 1 || provider->size < sizeof(Extension)) {
        return false;
    }

    if (callbacks.begin || !provider->begin || !provider->complete) {
        return false;
    }

    callbacks = *provider;

    return true;
}

extern "C" int32_t request(int32_t handle) {
    if (!callbacks.begin) {
        return -1;
    }

    return callbacks.begin(handle);
}

extern "C" int32_t finish(int32_t generation, int32_t ticket) {
    if (!callbacks.complete) {
        return -1;
    }

    return callbacks.complete(generation, ticket);
}

extern "C" void detach() {
    callbacks = {};
}
