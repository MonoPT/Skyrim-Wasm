set_xmakever("3.0.0")
set_project("skyrim-wasm")
set_languages("c++20")
add_rules("mode.release", "mode.debug")

if is_plat("windows") then
    add_requires("commonlibsse-ng")
end

option("rust_probe")
    set_default(false)
    set_showmenu(true)
option_end()

target("rust-compiler")
    set_kind("phony")
    on_build(function ()
        os.vrunv("cargo", {"build", "--locked", "--release", "-p", "skyrim-ffi"})
    end)

local function use_rust_compiler()
    add_deps("rust-compiler")
    add_defines("SKYRIM_RUST_COMPILER")
    add_linkdirs("target/release")
    add_links("skyrim_ffi")
    if is_plat("windows") then
        add_syslinks("ws2_32", "userenv", "bcrypt", "ntdll", "advapi32", "dbghelp", "synchronization")
    else
        add_syslinks("dl", "pthread", "m")
    end
end

target("replay")
    set_kind("binary")
    set_targetdir("build/bin")
    add_files("tools/replay.cpp", "src/runtime/guest_call.cpp")
    add_includedirs("src/runtime")
    add_sysincludedirs(".tools/wasmtime-$(plat)/include")
    add_linkdirs(".tools/wasmtime-$(plat)/lib")
    add_tests("smoke")

    if is_plat("windows") then
        add_links("wasmtime.dll")

        after_build(function (target)
            os.cp(".tools/wasmtime-windows/lib/wasmtime.dll", target:targetdir())
        end)
    else
        add_links("wasmtime")
        add_rpathdirs(path.absolute(".tools/wasmtime-linux/lib"))
    end

target("windows-replay")
    set_kind("phony")
    set_default(false)

    on_build(function ()
        local sdk = ".tools/wasmtime-windows"
        os.mkdir("build/windows")

        os.vrunv("zig", {
            "c++", "-target", "x86_64-windows-gnu", "-O2", "-std=c++20",
            "-I" .. sdk .. "/include", "-Isrc/runtime", "tools/replay.cpp",
            "src/runtime/guest_call.cpp",
            sdk .. "/lib/wasmtime.dll.lib", "-o", "build/windows/replay.exe"
        })

        os.cp(sdk .. "/lib/wasmtime.dll", "build/windows")
    end)

target("translator-tests")
    use_rust_compiler()
    set_kind("binary")
    set_targetdir("build/bin")
    add_files("tests/translator.cpp", "src/runtime/pex_translator.cpp", "src/runtime/guest_call.cpp")
    add_includedirs("src/runtime")
    add_sysincludedirs(".tools/wasmtime-$(plat)/include")
    add_linkdirs(".tools/wasmtime-$(plat)/lib")
    add_tests("translator")

    if is_plat("windows") then
        add_links("wasmtime.dll")
    else
        add_links("wasmtime")
        add_rpathdirs(path.absolute(".tools/wasmtime-linux/lib"))
    end

target("selection-tests")
    set_kind("binary")
    set_targetdir("build/bin")
    add_files("tests/selection.cpp")
    add_tests("selector")

target("concurrency-tests")
    set_kind("binary")
    set_targetdir("build/bin")
    add_files("tests/concurrency.cpp")
    add_tests("concurrency")

if is_plat("windows") then
    local function define_plugin(name, output, probe)
        target(name)
        set_kind("shared")
        set_basename("Skyrim-Wasm")
        if probe then
            use_rust_compiler()
        end
        set_targetdir(output)
        set_default(false)
        set_languages("c++23")
        add_defines("SKYRIM_WASM_USE_COMMONLIB", "NOMINMAX")
        add_packages("commonlibsse-ng")
        add_files("src/plugin/skse_entry.cpp", "src/runtime/guest_call.cpp", "src/runtime/pex_translator.cpp")
        add_includedirs("src/runtime")
        add_sysincludedirs(".tools/wasmtime-windows/include")
        add_linkdirs(".tools/wasmtime-windows/lib")
        add_links("wasmtime.dll", "delayimp")
        add_shflags("/DELAYLOAD:wasmtime.dll", {force = true})
        add_syslinks("kernel32", "bcrypt", "shell32", "ole32")

        on_install(function (target)
            local plugins_dir = path.join(target:installdir(), "SKSE", "Plugins")
            os.mkdir(plugins_dir)
            os.cp(target:targetfile(), plugins_dir)
            os.cp(".tools/wasmtime-windows/lib/wasmtime.dll", plugins_dir)
        end)
        target_end()
    end

    define_plugin("skyrim-wasm-plugin", "build/bin", has_config("rust_probe"))
    define_plugin("rust-probe-plugin", "build/probe-bin", true)
    define_plugin("rust-validation-plugin", "build/validation-bin", true)
    target("rust-validation-plugin")
        add_defines("SKYRIM_BATCH_VALIDATION")
    target_end()
end

target("windows-plugin")
    set_kind("phony")
    set_default(false)

    on_build(function ()
        local sdk = ".tools/wasmtime-windows"
        os.mkdir("build/windows")
        os.vrunv("zig", {
            "c++", "-target", "x86_64-windows-gnu", "-O2", "-std=c++20",
            "-I" .. sdk .. "/include", "-Isrc/runtime",
            "-shared", "src/plugin/skse_entry.cpp", "src/runtime/guest_call.cpp",
            "src/runtime/pex_translator.cpp", sdk .. "/lib/wasmtime.dll.lib",
            "-lbcrypt", "-lshell32", "-lole32",
            "-o", "build/windows/Skyrim-Wasm.dll"
        })
        os.cp(sdk .. "/lib/wasmtime.dll", "build/windows")
    end)

if is_plat("windows") then
    target("g10-consumer-plugin")
        set_kind("shared")
        set_basename("Skyrim-Wasm-G10-Consumer")
        set_targetdir("build/bin")
        set_default(false)
        add_files("tests/g10_consumer_plugin.cpp")
        add_syslinks("shell32", "ole32")

    target("skse-loader-test")
        set_kind("binary")
        set_targetdir("build/bin")
        set_default(false)
        add_files("tests/skse_loader.cpp")
        add_deps("skyrim-wasm-plugin")
        add_syslinks("kernel32")
end

target("windows-loader-test")
    set_kind("phony")
    set_default(false)
    add_deps("windows-plugin")

    on_build(function ()
        os.vrunv("zig", {
            "c++", "-target", "x86_64-windows-gnu", "-O2", "-std=c++20",
            "tests/skse_loader.cpp", "-o", "build/windows/skse-loader-test.exe"
        })
    end)

target("rust-bridge-tests")
    set_kind("binary")
    set_targetdir("build/bin")
    use_rust_compiler()
    add_files("tests/rust_bridge.cpp", "src/runtime/pex_translator.cpp", "src/runtime/guest_call.cpp")
    add_sysincludedirs(".tools/wasmtime-$(plat)/include")
    add_linkdirs(".tools/wasmtime-$(plat)/lib")
    add_tests("rust-bridge")
    if is_plat("windows") then
        add_links("wasmtime.dll")
    else
        add_links("wasmtime")
        add_rpathdirs(path.absolute(".tools/wasmtime-linux/lib"))
    end

-- Keep the Rust-owned Wasmtime test isolated from the C API and plugin builds.
target("rust-runtime")
    set_kind("phony")
    on_build(function ()
        os.vrunv("cargo", {"build", "--locked", "-p", "skyrim-ffi", "--features", "runtime"})
    end)

target("rust-runtime-tests")
    set_kind("binary")
    set_targetdir("build/bin")
    add_deps("rust-runtime")
    add_files("tests/rust_runtime.cpp")
    add_linkdirs("target/debug")
    add_links("skyrim_ffi")
    add_tests("rust-runtime")
    if is_plat("windows") then
        add_syslinks("ws2_32", "userenv", "bcrypt", "ntdll", "advapi32", "dbghelp", "synchronization")
    else
        add_syslinks("dl", "pthread", "m")
    end
