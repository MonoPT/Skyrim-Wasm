set_xmakever("3.0.0")
set_project("skyrim-wasm")
set_languages("c++20")
add_rules("mode.release", "mode.debug")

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

target("selection-tests")
    set_kind("binary")
    set_targetdir("build/bin")
    add_files("tests/selection.cpp")
    add_tests("selector")

if is_plat("windows") then
    target("skyrim-wasm-plugin")
        set_kind("shared")
        set_basename("Skyrim-Wasm")
        set_targetdir("build/bin")
        set_default(false)
        add_files("src/plugin/skse_entry.cpp")
        add_syslinks("kernel32")
end

target("windows-plugin")
    set_kind("phony")
    set_default(false)

    on_build(function ()
        os.mkdir("build/windows")
        os.vrunv("zig", {
            "c++", "-target", "x86_64-windows-gnu", "-O2", "-std=c++20",
            "-shared", "src/plugin/skse_entry.cpp", "-o", "build/windows/Skyrim-Wasm.dll"
        })
    end)

if is_plat("windows") then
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
