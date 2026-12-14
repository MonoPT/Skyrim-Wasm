# OpenPapyrus cross-compilation from Linux

Skyrim-Wasm uses Xmake. These CMake commands apply only to upstream OpenPapyrus.

14 December 2026 · [Source map and dependency revisions](../upstream/README.md)

**Export VCPKG_ROOT before invoking CMake.** The [preset](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/CMakePresets.json#L60-L69) expands the environment variable before the project reads local-env.cmake. Setting it only in the [local settings file](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/local-env-TEMPLATE.cmake#L9-L20) leaves the toolchain path incomplete.

## Observations

Tested OpenPapyrus 15511129 on Linux x86-64 with CMake 4.5.1 and Ninja 1.13.2. Used a separate copy for settings experiments. No upstream source edits.

| Test | Result |
| --- | --- |
| cmake --list-presets | SE debug, flatrim and VR release-with-debug-info presets found |
| SE debug with no local settings | Stopped at CMakeLists.txt line 6 |
| Template copied to local-env.cmake, VCPKG_ROOT unset | Looked for /scripts/buildsystems/vcpkg.cmake |
| Same settings with VCPKG_ROOT=/example/vcpkg | Looked for /example/vcpkg/scripts/buildsystems/vcpkg.cmake |
| cmake -P linux-cross-compile/toolchain-linux-clangcl.cmake | Stopped at line 18 looking for clang-cl |

The example path deliberately isolates variable expansion. Neither run loaded vcpkg. No compiler, linker, plugin load or game compatibility result follows from these tests.

## Next build attempt

Prepare the matching SDK and CRT, clang-cl, lld-link, llvm-rc, llvm-mt, LLVM MinGW, vcpkg and the alandtse checkout from the source map. The [toolchain](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/linux-cross-compile/toolchain-linux-clangcl.cmake#L13-L37) expects xwin output with both --use-winsysroot-style and --preserve-ms-arch-notation. Set the same absolute vcpkg path in the shell and local settings. In the upstream checkout, replace the example path before running these commands. Use a disposable build directory because --fresh resets the CMake cache.

```sh
export VCPKG_ROOT=/absolute/path/to/vcpkg
test -f "$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" || exit 1
cmake --fresh --preset build-debug-linux-se
cmake --build build/debug-linux-flatrim
```

Record the generated DLL architecture and imports before testing it with SKSE. Keep this upstream experiment separate from Skyrim-Wasm packaging. The upstream CMakeLists.txt declares a library but contains no explicit install rule for a complete mod. A successful compile alone cannot verify the distribution layout.
