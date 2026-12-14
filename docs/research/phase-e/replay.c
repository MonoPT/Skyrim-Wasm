#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <windows.h>
#include <wasmtime.h>

struct Extension {
    uint32_t version;
    uint32_t size;
    int32_t (*begin)(int32_t);
    int32_t (*complete)(int32_t, int32_t);
};

__declspec(dllimport) bool attach(const struct Extension *);
__declspec(dllimport) int32_t request(int32_t);
__declspec(dllimport) int32_t finish(int32_t, int32_t);
__declspec(dllimport) void detach(void);

struct Guest {
    wasmtime_store_t *store;
    wasmtime_context_t *context;
    wasmtime_extern_t entry;
};

struct Job {
    wasm_engine_t *engine;
    const char *binary;
    const char *cases;
};

static void require(bool valid, const char *message) {
    if (!valid) {
        fprintf(stderr, "%s\n", message);
        exit(1);
    }
}

static void check(wasmtime_error_t *error) {
    if (!error) {
        return;
    }

    wasm_name_t message;
    wasmtime_error_message(error, &message);
    fprintf(stderr, "%.*s\n", (int)message.size, message.data);

    wasm_name_delete(&message);
    wasmtime_error_delete(error);
    exit(2);
}

static struct Guest open_guest(wasm_engine_t *engine, const char *path) {
    FILE *file = fopen(path, "rb");
    require(file != NULL, "missing guest");

    uint8_t bytes[4096];
    size_t size = fread(bytes, 1, sizeof(bytes), file);
    require(!ferror(file) && size > 0 && size < sizeof(bytes), "invalid fixture size");
    fclose(file);

    wasmtime_module_t *module = NULL;
    check(wasmtime_module_new(engine, bytes, size, &module));

    struct Guest guest = {0};
    guest.store = wasmtime_store_new(engine, NULL, NULL);
    guest.context = wasmtime_store_context(guest.store);

    wasmtime_instance_t instance;
    wasm_trap_t *trap = NULL;
    check(wasmtime_instance_new(guest.context, module, NULL, 0, &instance, &trap));
    require(!trap, "unexpected instantiation trap");
    wasmtime_module_delete(module);

    bool found = wasmtime_instance_export_get(guest.context, &instance, "run", 3, &guest.entry);
    require(found && guest.entry.kind == WASMTIME_EXTERN_FUNC, "missing function");

    return guest;
}

static void close_guest(struct Guest *guest) {
    wasmtime_extern_delete(&guest->entry);
    wasmtime_store_delete(guest->store);
}

static bool invoke(struct Guest *guest, int32_t input, uint64_t fuel, int32_t *output) {
    check(wasmtime_context_set_fuel(guest->context, fuel));

    wasmtime_val_t argument = {0};
    argument.kind = WASMTIME_I32;
    argument.of.i32 = input;

    wasmtime_val_t result = {0};
    wasm_trap_t *trap = NULL;
    check(wasmtime_func_call(guest->context, &guest->entry.of.func, &argument, 1, &result, 1, &trap));

    if (trap) {
        wasmtime_trap_code_t code;
        require(wasmtime_trap_code(trap, &code), "missing trap code");
        require(code == WASMTIME_TRAP_CODE_OUT_OF_FUEL, "unexpected trap");
        wasm_trap_delete(trap);

        return false;
    }

    require(result.kind == WASMTIME_I32, "unexpected return type");
    *output = result.of.i32;

    return true;
}

static DWORD WINAPI replay(void *data) {
    const struct Job *job = data;
    struct Guest guest = open_guest(job->engine, job->binary);
    FILE *cases = fopen(job->cases, "r");
    require(cases != NULL, "missing reference values");

    int input;
    int expected;
    unsigned count = 0;

    while (fscanf(cases, "%d %d", &input, &expected) == 2) {
        for (int repeat = 0; repeat < 1000; ++repeat) {
            int32_t actual;
            require(invoke(&guest, input, 1000000, &actual), "unexpected fuel exhaustion");
            require(actual == expected, "reference mismatch");
            ++count;
        }
    }

    require(feof(cases) && count == 7000, "incomplete reference set");
    fclose(cases);
    close_guest(&guest);

    return count;
}

// Only the main thread touches this one-slot queue and its guest.
static struct Guest deferred;
static bool pending;
static int32_t argument;
static int32_t ticket;

static int32_t enqueue(int32_t value) {
    if (pending) {
        return -1;
    }

    argument = value;
    pending = true;
    ++ticket;

    return ticket;
}

static int32_t deliver(int32_t generation, int32_t id) {
    if (!pending || generation != 1 || id != ticket) {
        return -1;
    }

    pending = false;
    int32_t result;
    require(invoke(&deferred, argument, 1000000, &result), "deferred call trapped");

    return result;
}

static void test_completion(wasm_engine_t *engine) {
    deferred = open_guest(engine, "Sum.wasm");

    int32_t result = 123;
    require(!invoke(&deferred, 4096, 1, &result), "expected fuel trap");
    require(result == 123, "trap changed output");

    struct Extension table = {1, sizeof(struct Extension), enqueue, deliver};
    require(attach(&table), "registration failed");

    for (int index = 0; index < 1000; ++index) {
        int32_t id = request(10);
        require(id > 0, "request failed");
        require(request(2) == -1, "queue overwrote pending work");
        require(finish(0, id) == -1, "accepted stale generation");
        require(finish(1, id) == 45, "wrong completion");
        require(finish(1, id) == -1, "duplicate completion");
    }

    int32_t cancelled = request(10);
    require(cancelled > 0, "missing cancellation candidate");
    pending = false;

    require(finish(1, cancelled) == -1, "cancelled request completed");
    detach();
    require(request(10) == -1, "request after detach");
    close_guest(&deferred);
}

// This fixture can replay one pure call. It does not serialize a VM stack.
static void save_request(wasm_engine_t *engine) {
    deferred = open_guest(engine, "Affine.wasm");
    struct Extension table = {1, sizeof(struct Extension), enqueue, deliver};
    require(attach(&table), "registration failed");
    require(request(16) > 0 && pending, "request was not queued");

    FILE *file = fopen("pending.txt", "w");
    require(file != NULL, "checkpoint open failed");
    require(fprintf(file, "1 Affine %d\n", argument) > 0, "checkpoint write failed");
    require(fclose(file) == 0, "checkpoint close failed");

    pending = false;
    detach();
    close_guest(&deferred);
}

static void restore_request(wasm_engine_t *engine) {
    FILE *file = fopen("pending.txt", "r");
    require(file != NULL, "checkpoint missing");

    int value;
    char terminator;
    int fields = fscanf(file, "1 Affine %2d%c", &value, &terminator);
    require(fields == 2 && terminator == '\n', "unexpected checkpoint");
    require(value >= 0 && value <= 99, "argument outside fixture range");
    require(fgetc(file) == EOF && !ferror(file), "unexpected checkpoint length");
    fclose(file);

    deferred = open_guest(engine, "Affine.wasm");
    struct Extension table = {1, sizeof(struct Extension), enqueue, deliver};
    require(attach(&table), "registration failed");

    int32_t id = request(value);
    require(id > 0, "could not reissue pure call");

    int32_t callee = finish(1, id);
    require(callee == value * 3 - 7, "unexpected callee result");
    require(finish(1, id) == -1, "duplicate after restore");

    // Model only the verified caller's final addition.
    printf("Affine(%d) returned %d. Simulated caller returned %d.\n", value, callee, callee + 1);

    detach();
    close_guest(&deferred);
}

static void stress(wasm_engine_t *engine) {
    struct Job jobs[] = {
        {engine, "Sum.wasm", "Sum.txt"},
        {engine, "Affine.wasm", "Affine.txt"},
    };

    HANDLE workers[2];

    for (int index = 0; index < 2; ++index) {
        workers[index] = CreateThread(NULL, 0, replay, &jobs[index], 0, NULL);
        require(workers[index] != NULL, "thread creation failed");
    }

    DWORD status = WaitForMultipleObjects(2, workers, TRUE, 30000);
    require(status == WAIT_OBJECT_0, "worker wait failed or timed out");

    for (int index = 0; index < 2; ++index) {
        DWORD count;
        require(GetExitCodeThread(workers[index], &count) && count == 7000, "worker failed");
        CloseHandle(workers[index]);
    }

    puts("14000 reference comparisons passed.");
    test_completion(engine);
    puts("Fuel trap, recovery, 1000 completions, cancellation and detach passed.");
}

int main(int argc, char **argv) {
    wasm_config_t *config = wasm_config_new();
    wasmtime_config_consume_fuel_set(config, true);

    wasm_engine_t *engine = wasm_engine_new_with_config(config);
    require(engine != NULL, "engine creation failed");

    if (argc == 1) {
        stress(engine);
    } else if (argc == 2 && strcmp(argv[1], "save") == 0) {
        save_request(engine);
    } else if (argc == 2 && strcmp(argv[1], "restore") == 0) {
        restore_request(engine);
    } else {
        require(false, "unknown test");
    }

    wasm_engine_delete(engine);

    return 0;
}
