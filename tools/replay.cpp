#include "guest_call.h"

#include <cstdint>
#include <fstream>
#include <iostream>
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

void replay(const std::vector<uint8_t> &bytes, std::istream &cases) {
    skyrim_wasm::runtime::GuestCall guest(bytes);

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

        const auto actual = guest.invoke(input);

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
