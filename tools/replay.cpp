#include <cstdint>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include <wasmtime.h>

namespace {

void check(wasmtime_error_t *error) {
    if (!error) {
        return;
    }

    wasm_name_t message;
    wasmtime_error_message(error, &message);
    std::string detail(message.data, message.size);

    wasm_name_delete(&message);
    wasmtime_error_delete(error);

    throw std::runtime_error(detail);
}

void checkTrap(wasm_trap_t *trap) {
    if (!trap) {
        return;
    }

    wasm_name_t message;
    wasm_trap_message(trap, &message);
    std::string detail(message.data, message.size);

    wasm_name_delete(&message);
    wasm_trap_delete(trap);

    throw std::runtime_error(detail);
}

std::vector<uint8_t> readModule(const char *path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();

    if (size <= 0 || size > 65536) {
        throw std::runtime_error("Expected a readable module of 1 to 65536 bytes");
    }

    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    input.seekg(0);

    if (!input.read(reinterpret_cast<char *>(bytes.data()), size)) {
        throw std::runtime_error("Incomplete module");
    }

    return bytes;
}

std::vector<uint8_t> smokeModule() {
    const std::string source = R"(
        (module
            (func (export "run") (param i32) (result i32)
                local.get 0
                i32.const 1
                i32.add
            )
        )
    )";

    wasm_byte_vec_t binary;
    check(wasmtime_wat2wasm(source.data(), source.size(), &binary));

    std::vector<uint8_t> bytes(binary.data, binary.data + binary.size);
    wasm_byte_vec_delete(&binary);

    return bytes;
}

int32_t invoke(wasmtime_context_t *context, const wasmtime_func_t &function, int32_t value) {
    check(wasmtime_context_set_fuel(context, 5000000));

    wasmtime_val_t argument{};
    argument.kind = WASMTIME_I32;
    argument.of.i32 = value;

    wasmtime_val_t result{};
    wasm_trap_t *trap = nullptr;
    check(wasmtime_func_call(context, &function, &argument, 1, &result, 1, &trap));
    checkTrap(trap);

    if (result.kind != WASMTIME_I32) {
        wasmtime_val_unroot(&result);
        throw std::runtime_error("Expected an i32 result");
    }

    return result.of.i32;
}

void replay(const std::vector<uint8_t> &bytes, std::istream &cases) {
    auto *config = wasm_config_new();
    wasmtime_config_consume_fuel_set(config, true);

    std::unique_ptr<wasm_engine_t, decltype(&wasm_engine_delete)> engine(
        wasm_engine_new_with_config(config), wasm_engine_delete);

    wasmtime_module_t *compiled = nullptr;
    check(wasmtime_module_new(engine.get(), bytes.data(), bytes.size(), &compiled));

    std::unique_ptr<wasmtime_module_t, decltype(&wasmtime_module_delete)> module(
        compiled, wasmtime_module_delete);
    std::unique_ptr<wasmtime_store_t, decltype(&wasmtime_store_delete)> store(
        wasmtime_store_new(engine.get(), nullptr, nullptr), wasmtime_store_delete);

    wasmtime_store_limiter(store.get(), 4194304, 1024, 1, 1, 1);
    auto *context = wasmtime_store_context(store.get());
    check(wasmtime_context_set_fuel(context, 5000000));

    wasmtime_instance_t instance{};
    wasm_trap_t *trap = nullptr;
    check(wasmtime_instance_new(context, module.get(), nullptr, 0, &instance, &trap));
    checkTrap(trap);

    wasmtime_extern_t entry{};
    if (!wasmtime_instance_export_get(context, &instance, "run", 3, &entry)) {
        throw std::runtime_error("Missing export run");
    }

    if (entry.kind != WASMTIME_EXTERN_FUNC) {
        wasmtime_extern_delete(&entry);
        throw std::runtime_error("Expected run to be a function");
    }

    const auto function = entry.of.func;
    wasmtime_extern_delete(&entry);

    size_t count = 0;
    std::string line;

    while (std::getline(cases, line)) {
        std::istringstream row(line);
        int32_t input;
        int32_t expected;
        std::string extra;

        if (!(row >> input >> expected) || row >> extra) {
            throw std::runtime_error("Expected two signed integers per case");
        }

        const auto actual = invoke(context, function, input);

        if (actual != expected) {
            std::cerr << "Input " << input << " expected " << expected << " received " << actual
                      << '\n';
            throw std::runtime_error("Result mismatch");
        }

        ++count;
    }

    if (!cases.eof() || count == 0) {
        throw std::runtime_error("Missing or unreadable cases");
    }

    std::cout << count << " native comparisons passed\n";
}

} // namespace

int main(int argc, char **argv) {
    try {
        if (argc == 1) {
            std::istringstream smoke("41 42");
            replay(smokeModule(), smoke);
        } else if (argc == 3) {
            std::ifstream cases(argv[2]);
            replay(readModule(argv[1]), cases);
        } else {
            throw std::runtime_error("Usage: replay [module.wasm cases.txt]");
        }

        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
