set_xmakever("3.0.0")
set_project("skyrim-wasm")
set_languages("c++20")
add_rules("mode.release", "mode.debug")

if is_plat("windows") then
    add_requires("commonlibsse-ng")
end

target("rust-runtime")
    set_kind("phony")
    on_build(function ()
        os.vrunv("cargo", {"build", "--locked", "--release", "-p", "skyrim-ffi", "--features", "runtime"})
    end)

local function use_rust_runtime()
    add_deps("rust-runtime")
    add_linkdirs("target/release")
    add_links("skyrim_ffi")
    before_build(function (target)
        local lib = is_plat("windows") and "target/release/skyrim_ffi.lib" or "target/release/libskyrim_ffi.a"
        local out = target:targetfile()
        if os.isfile(lib) and os.isfile(out) and os.mtime(lib) > os.mtime(out) then
            os.rm(out)
        end
    end)
    if is_plat("windows") then
        add_syslinks("ws2_32", "userenv", "bcrypt", "ntdll", "advapi32", "dbghelp", "synchronization")
    else
        add_syslinks("dl", "pthread", "m")
    end
end

target("replay")
    set_kind("binary")
    set_targetdir("build/bin")
    use_rust_runtime()
    add_files("tools/replay.cpp", "src/runtime/guest_call.cpp")
    add_includedirs("src/runtime")
    add_tests("smoke")

target("windows-replay")
    set_kind("phony")
    set_default(false)

    on_build(function ()
        os.vrunv("cargo", {
            "build", "--locked", "--release", "-p", "skyrim-ffi",
            "--features", "runtime", "--target", "x86_64-pc-windows-gnu"
        })
        os.mkdir("build/windows")

        local args = {
            "c++", "-target", "x86_64-windows-gnu", "-O2", "-std=c++20",
            "-Isrc/runtime", "tools/replay.cpp", "src/runtime/guest_call.cpp",
            "target/x86_64-pc-windows-gnu/release/libskyrim_ffi.a",
            "-lws2_32", "-luserenv", "-lbcrypt", "-lntdll", "-ladvapi32", "-ldbghelp",
        }
        if os.isfile("/usr/x86_64-w64-mingw32/lib/libsynchronization.a") then
            table.insert(args, "/usr/x86_64-w64-mingw32/lib/libsynchronization.a")
        end
        table.insert(args, "-o")
        table.insert(args, "build/windows/replay.exe")
        os.vrunv("zig", args)
    end)

target("translator-tests")
    use_rust_runtime()
    set_kind("binary")
    set_targetdir("build/bin")
    add_files("tests/translator.cpp", "src/runtime/pex_translator.cpp", "src/runtime/guest_call.cpp")
    add_includedirs("src/runtime")
    add_tests("translator")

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
    local function define_plugin(name, output)
        target(name)
        set_kind("shared")
        set_basename("Skyrim-Wasm")
        use_rust_runtime()
        set_targetdir(output)
        set_default(false)
        set_languages("c++23")
        add_defines("SKYRIM_WASM_USE_COMMONLIB", "NOMINMAX")
        add_packages("commonlibsse-ng")
        add_files("src/plugin/skse_entry.cpp", "src/runtime/guest_call.cpp", "src/runtime/pex_translator.cpp")
        add_includedirs("src/runtime")
        add_syslinks("kernel32", "bcrypt", "shell32", "ole32")

        on_install(function (target)
            local plugins_dir = path.join(target:installdir(), "SKSE", "Plugins")
            os.mkdir(plugins_dir)
            os.cp(target:targetfile(), plugins_dir)
        end)
        target_end()
    end

    define_plugin("skyrim-wasm-plugin", "build/bin")
    define_plugin("rust-probe-plugin", "build/probe-bin")
    define_plugin("rust-validation-plugin", "build/validation-bin")
    target("rust-validation-plugin")
        add_defines("SKYRIM_BATCH_VALIDATION")
    target_end()
end

target("windows-plugin")
    set_kind("phony")
    set_default(false)

    on_build(function ()
        os.vrunv("cargo", {
            "build", "--locked", "--release", "-p", "skyrim-ffi",
            "--features", "runtime", "--target", "x86_64-pc-windows-gnu"
        })
        os.mkdir("build/windows")
        local args = {
            "c++", "-target", "x86_64-windows-gnu", "-O2", "-std=c++20",
            "-Isrc/runtime", "-shared", "src/plugin/skse_entry.cpp",
            "src/runtime/guest_call.cpp", "src/runtime/pex_translator.cpp",
            "target/x86_64-pc-windows-gnu/release/libskyrim_ffi.a",
            "-lws2_32", "-luserenv", "-lbcrypt", "-lntdll", "-ladvapi32",
            "-ldbghelp", "-lshell32", "-lole32",
        }
        if os.isfile("/usr/x86_64-w64-mingw32/lib/libsynchronization.a") then
            table.insert(args, "/usr/x86_64-w64-mingw32/lib/libsynchronization.a")
        end
        table.insert(args, "-o")
        table.insert(args, "build/windows/Skyrim-Wasm.dll")
        os.vrunv("zig", args)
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
    use_rust_runtime()
    add_files("tests/rust_bridge.cpp", "src/runtime/pex_translator.cpp", "src/runtime/guest_call.cpp")
    add_tests("rust-bridge")

target("rust-runtime-tests")
    set_kind("binary")
    set_targetdir("build/bin")
    use_rust_runtime()
    add_files("tests/rust_runtime.cpp")
    add_tests("rust-runtime")
