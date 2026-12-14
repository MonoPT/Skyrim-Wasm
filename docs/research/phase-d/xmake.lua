set_project("phase-d")
set_version("0.1.0")

local runtime = os.getenv("WASMTIME_ROOT")
local interpreter = path.join(os.getenv("WASM3_ROOT"), "source")

target("benchmark")
    set_kind("binary")
    set_languages("c++20")
    set_optimize("fast")
    add_undefines("NDEBUG")
    add_files("../phase-c/benchmark.cpp")
    add_includedirs(path.join(runtime, "include"))
    add_linkdirs(path.join(runtime, "lib"))
    add_rpathdirs(path.join(runtime, "lib"))
    add_links("wasmtime")

target("interpreter")
    set_kind("binary")
    set_languages("gnu11")
    set_optimize("fast")
    add_files("interpreter.c")
    add_includedirs(interpreter)
    add_syslinks("m")

    for _, unit in ipairs({"bind", "code", "compile", "core", "emit", "env",
                           "exec", "function", "info", "module", "parse"}) do
        add_files(path.join(interpreter, "m3_" .. unit .. ".c"))
    end

target("windows")
    set_kind("phony")
    set_default(false)

    on_build(function ()
        local sdk = assert(os.getenv("WIN_ROOT"), "Set WIN_ROOT")
        local output = "build/windows"
        os.mkdir(output)

        os.vrunv("zig", {
            "c++", "-target", "x86_64-windows-gnu", "-O2", "-std=c++20",
            "-shared", "../phase-c/extension.cpp", "-o", output .. "/extension.dll"
        })

        os.vrunv("zig", {
            "cc", "-target", "x86_64-windows-gnu", "-O2", "-I" .. sdk .. "/include",
            "windows.c", "-o", output .. "/probe.exe"
        })

        os.cp(path.join(sdk, "lib", "wasmtime.dll"), output)
    end)
