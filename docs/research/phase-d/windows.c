#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <windows.h>
#include <wasmtime.h>

struct Extension {
    uint32_t version;
    uint32_t size;
    int32_t (*begin)(int32_t);
    int32_t (*complete)(int32_t, int32_t);
};

typedef bool (*Attach)(const struct Extension *);
typedef int32_t (*Request)(int32_t);
typedef int32_t (*Finish)(int32_t, int32_t);
typedef void (*Detach)(void);

static int32_t begin(int32_t handle) {
    return handle == 2 ? 17 : -1;
}

static int32_t complete(int32_t generation, int32_t ticket) {
    if (generation != 1 || ticket != 17) {
        return -1;
    }

    return 42;
}

static bool check_table(HMODULE library) {
    Attach attach = (Attach)GetProcAddress(library, "attach");
    Request request = (Request)GetProcAddress(library, "request");
    Finish finish = (Finish)GetProcAddress(library, "finish");
    Detach detach = (Detach)GetProcAddress(library, "detach");

    if (!attach || !request || !finish || !detach) {
        return false;
    }

    struct Extension table = {2, sizeof(struct Extension), begin, complete};

    if (attach(&table) || request(2) != -1) {
        return false;
    }

    table.version = 1;

    if (!attach(&table)) {
        return false;
    }

    int32_t ticket = request(2);
    int32_t result = finish(1, ticket);

    detach();

    return ticket == 17 && result == 42 && request(2) == -1;
}

int main(void) {
    HMODULE library = LoadLibraryA("extension.dll");

    if (!library) {
        return 1;
    }

    bool valid = check_table(library);
    FreeLibrary(library);

    if (!valid) {
        return 2;
    }

    puts("Windows callback table passed.");

    HMODULE runtime = LoadLibraryA("wasmtime.dll");

    if (!runtime) {
        printf("Wasmtime loader error %lu\n", GetLastError());

        return 3;
    }

    typedef wasm_engine_t *(*CreateEngine)(void);
    typedef void (*DeleteEngine)(wasm_engine_t *);

    CreateEngine create_engine = (CreateEngine)GetProcAddress(runtime, "wasm_engine_new");
    DeleteEngine delete_engine = (DeleteEngine)GetProcAddress(runtime, "wasm_engine_delete");

    if (!create_engine || !delete_engine) {
        return 4;
    }

    wasm_engine_t *engine = create_engine();

    if (!engine) {
        return 5;
    }

    delete_engine(engine);
    FreeLibrary(runtime);

    puts("Windows engine creation passed.");

    return 0;
}
