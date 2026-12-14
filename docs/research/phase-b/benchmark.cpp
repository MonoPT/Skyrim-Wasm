#include <wasmtime.h>
#include <array>
#include <cassert>
#include <chrono>
#include <fstream>
#include <iostream>
#include <sstream>
#include <vector>

enum class Operation { Assign, Add, Less, Unless, Jump, Return };

struct Operand {
    bool slot{};
    int value{};
};

struct Instruction {
    Operation operation{};
    std::array<Operand, 3> args{};
};

// Only reads the local, validated five-slot Sum export from prepare.py.
std::vector<Instruction> readLoop() {
    std::ifstream input("sum.txt");
    std::vector<Instruction> code;
    std::string line;

    while (std::getline(input, line)) {
        std::istringstream parser(line);
        std::string name;
        parser >> name;

        Instruction row;
        int count = 0;

        if (name == "assign") {
            row.operation = Operation::Assign;
            count = 2;
        } else if (name == "add") {
            row.operation = Operation::Add;
            count = 3;
        } else if (name == "lt") {
            row.operation = Operation::Less;
            count = 3;
        } else if (name == "unless") {
            row.operation = Operation::Unless;
            count = 2;
        } else if (name == "jump") {
            row.operation = Operation::Jump;
            count = 1;
        } else if (name == "return") {
            row.operation = Operation::Return;
            count = 1;
        } else {
            throw std::runtime_error("unexpected instruction");
        }

        for (int i = 0; i < count; ++i) {
            auto &arg = row.args[i];
            parser >> arg.slot >> arg.value;

            assert(parser && (!arg.slot || (arg.value >= 0 && arg.value < 5)));
        }

        code.push_back(row);
    }

    assert(code.size() == 10);

    return code;
}

[[gnu::noinline]] int interpret(const std::vector<Instruction> &code, int limit) {
    std::array<int, 5> slots{limit};
    int pc = 0;

    auto read = [&](Operand arg) {
        return arg.slot ? slots[arg.value] : arg.value;
    };

    for (;;) {
        const auto &instruction = code.at(pc);
        const auto &[first, second, third] = instruction.args;

        switch (instruction.operation) {
        case Operation::Assign:
            slots[first.value] = read(second);
            break;
        case Operation::Add:
            slots[first.value] = read(second) + read(third);
            break;
        case Operation::Less:
            slots[first.value] = read(second) < read(third);
            break;
        case Operation::Unless:
            pc += read(first) ? 1 : read(second);
            continue;
        case Operation::Jump:
            pc += read(first);
            continue;
        case Operation::Return:
            return read(first);
        }

        ++pc;
    }
}

template <class Run>
double measure(Run run, int limit, int calls) {
    auto start = std::chrono::steady_clock::now();

    for (int i = 0; i < calls; ++i) {
        int result = run(limit);
        assert(result == limit * (limit - 1) / 2);
    }

    auto duration = std::chrono::steady_clock::now() - start;

    return std::chrono::duration<double, std::nano>(duration).count() / calls;
}

int main() {
    auto code = readLoop();
    std::ifstream input("sum.wasm", std::ios::binary);
    std::vector<uint8_t> binary(std::istreambuf_iterator<char>(input), {});

    auto config = wasm_config_new();
    wasmtime_config_consume_fuel_set(config, true);

    auto engine = wasm_engine_new_with_config(config);
    auto store = wasmtime_store_new(engine, nullptr, nullptr);
    auto context = wasmtime_store_context(store);
    wasmtime_module_t *module = nullptr;

    assert(!wasmtime_module_new(engine, binary.data(), binary.size(), &module));
    assert(!wasmtime_context_set_fuel(context, 10000000000ULL));

    wasmtime_instance_t instance;
    wasm_trap_t *trap = nullptr;

    assert(!wasmtime_instance_new(context, module, nullptr, 0, &instance, &trap));
    assert(!trap);

    wasmtime_extern_t item;
    assert(wasmtime_instance_export_get(context, &instance, "run", 3, &item));

    auto guest = [&](int limit) {
        wasmtime_val_t argument{};
        argument.kind = WASMTIME_I32;
        argument.of.i32 = limit;

        wasmtime_val_t result{};
        auto error = wasmtime_func_call(context, &item.of.func, &argument, 1, &result, 1, &trap);

        assert(!error && !trap && result.kind == WASMTIME_I32);

        return result.of.i32;
    };

    auto host = [&](int limit) {
        return interpret(code, limit);
    };

    std::cout << "limit,calls,sample,interpreter_ns,wasm_ns\n";

    for (int limit : {0, 1, 4, 16, 64, 256, 1024, 4096}) {
        int calls = std::max(100, 200000 / (limit + 1));

        measure(host, limit, 20);
        measure(guest, limit, 20);

        for (int sample = 0; sample < 11; ++sample) {
            double nativeTime;
            double wasmTime;

            if (sample % 2 == 0) {
                nativeTime = measure(host, limit, calls);
                wasmTime = measure(guest, limit, calls);
            } else {
                wasmTime = measure(guest, limit, calls);
                nativeTime = measure(host, limit, calls);
            }

            std::cout << limit << ',' << calls << ',' << sample << ',' << nativeTime << ','
                      << wasmTime << '\n';
        }
    }

    wasmtime_store_delete(store);
    wasmtime_module_delete(module);
    wasm_engine_delete(engine);
}
