#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <wasm3.h>

// wasm3 0.5.0 provides a weak default hook on Linux.
static unsigned int polls;

M3Result m3_Yield(void) {
    ++polls;

    return m3Err_none;
}

static void check(M3Result error) {
    if (error) {
        fprintf(stderr, "%s\n", error);
        exit(1);
    }
}

m3ApiRawFunction(read_value) {
    m3ApiReturnType(int32_t)
    m3ApiGetArg(int32_t, handle)

    if (handle < 1 || handle > 256) {
        m3ApiReturn(-1);
    }

    m3ApiReturn(handle);
}

m3ApiRawFunction(sum_range) {
    m3ApiReturnType(int32_t)
    m3ApiGetArg(int32_t, first)
    m3ApiGetArg(int32_t, count)

    if (first != 1 || count < 0 || count > 256) {
        m3ApiReturn(-1);
    }

    int32_t total = 0;

    for (int32_t value = 1; value <= count; ++value) {
        total += value;
    }

    m3ApiReturn(total);
}

m3ApiRawFunction(unexpected) {
    m3ApiTrap("unexpected callback");
}

static void test_reads(IM3Runtime runtime, const char *name) {
    IM3Function function = NULL;
    check(m3_FindFunction(&function, runtime, name));

    for (int32_t count = -1; count <= 257; ++count) {
        int32_t expected = -1;

        if (count >= 0 && count <= 256) {
            expected = count * (count + 1) / 2;
        }

        int32_t result = 0;
        check(m3_CallV(function, count));
        check(m3_GetResultsV(function, &result));

        if (result != expected) {
            fprintf(stderr, "%s(%d) returned %d\n", name, count, result);
            exit(2);
        }
    }
}

static void test_loop(IM3Runtime runtime, int32_t limit) {
    IM3Function function = NULL;
    check(m3_FindFunction(&function, runtime, "count"));

    polls = 0;
    check(m3_CallV(function, limit));

    int32_t result = 0;
    check(m3_GetResultsV(function, &result));

    if (result != limit) {
        exit(9);
    }

    printf("%d iterations, %u yield calls\n", result, polls);
}

int main(int argc, char **argv) {
    if (argc != 2 && !(argc == 3 && strcmp(argv[2], "loop") == 0)) {
        return 3;
    }

    FILE *file = fopen(argv[1], "rb");

    if (!file) {
        return 4;
    }

    uint8_t bytes[4096];
    size_t size = fread(bytes, 1, sizeof(bytes), file);
    int failed = ferror(file);
    fclose(file);

    if (failed || size == 0 || size == sizeof(bytes)) {
        return 5;
    }

    IM3Environment environment = m3_NewEnvironment();

    if (!environment) {
        return 6;
    }

    IM3Runtime runtime = m3_NewRuntime(environment, 65536, NULL);

    if (!runtime) {
        m3_FreeEnvironment(environment);

        return 7;
    }

    IM3Module module = NULL;
    check(m3_ParseModule(environment, &module, bytes, size));
    check(m3_LoadModule(runtime, module));

    if (argc == 3) {
        test_loop(runtime, 1);
        test_loop(runtime, 1000000);

        m3_FreeRuntime(runtime);
        m3_FreeEnvironment(environment);

        return 0;
    }

    check(m3_LinkRawFunction(module, "probe_v1", "read", "i(i)", read_value));
    check(m3_LinkRawFunction(module, "probe_v1", "sum_range", "i(ii)", sum_range));
    check(m3_LinkRawFunction(module, "probe_v1", "defer", "i(i)", unexpected));
    check(m3_LinkRawFunction(module, "probe_v1", "subscribe", "i(i)", unexpected));

    test_reads(runtime, "scalar");
    test_reads(runtime, "batch");

    IM3Function fault = NULL;
    check(m3_FindFunction(&fault, runtime, "fault"));

    if (m3_CallV(fault) != m3Err_trapUnreachable) {
        return 8;
    }

    m3_FreeRuntime(runtime);
    m3_FreeEnvironment(environment);

    puts("wasm3 reads and trap passed.");

    return 0;
}
