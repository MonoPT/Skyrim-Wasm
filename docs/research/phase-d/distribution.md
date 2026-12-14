# Distribution review

14 December 2026 · [Phase D](README.md) · [Upstream pins](../upstream/README.md)

**Resolve the project license and corresponding source plan before distributing a plugin.** The checkout reviewed here has no project-level license file. These are engineering findings for release review. They do not establish legal clearance.

## Source and binary inventory

| Component reviewed | Evidence | Release implications |
| --- | --- | --- |
| OpenPapyrus 15511129 | [GPL version 3 text](https://github.com/Nightfallstorm/OpenPapyrus/blob/15511129e1ee5c9f5b69fd88bc7057d2b25ba6e2/LICENSE) | Keep notices and identify modifications. Plan to provide complete corresponding source, including patches and build scripts, with distributed modified binaries. Do not infer a later-version grant or a modding exception from another repository. |
| alandtse CommonLibSSE-NG ea5d53a6 | [License statement](https://github.com/alandtse/CommonLibSSE-NG/blob/ea5d53a6422ac604d8dbfaf245c09775ea8a9445/README.md#license), [exceptions](https://github.com/alandtse/CommonLibSSE-NG/blob/ea5d53a6422ac604d8dbfaf245c09775ea8a9445/EXCEPTIONS.md), [historical MIT notice](https://github.com/alandtse/CommonLibSSE-NG/blob/ea5d53a6422ac604d8dbfaf245c09775ea8a9445/licenses/README.md) | GPL-3.0-or-later with a Modding Exception and a Linking Exception with Corresponding Source. The authors explicitly require a GPL-compatible license for statically linked plugins. The linking exception includes source for the portions of Modding Libraries used. Check how that condition is satisfied for every linked part. |
| libxse commonlib-shared def5f6c9 | [GPL text](https://github.com/libxse/commonlib-shared/blob/def5f6c93db28d20307d8e55a62118fc1c4f0b6c/LICENSE), [exceptions](https://github.com/libxse/commonlib-shared/blob/def5f6c93db28d20307d8e55a62118fc1c4f0b6c/EXCEPTIONS) | Retain its own terms and the exact source used by the package recipe, including edits to the installed header set. |
| CharmedBaryon CommonLibSSE-NG b93280e8 | [MIT](https://github.com/CharmedBaryon/CommonLibSSE-NG/blob/b93280e832f263dbef44e44cbe2936622a02f91a/LICENSE) | Comparison only. This license cannot be used for the pinned alandtse fork. |
| SKSE 25b72352 | [Source notice](https://github.com/ianpatt/skse64/blob/25b72352adb6543fa6d0bd3795780672b2e238e0/skse64_license.txt) | Contains a specific use restriction. The notice alone does not establish a general redistribution grant. Keep SKSE separately installed and review any copied or linked portions before release. |
| Wasmtime 48.0.11 | [Apache 2.0 with LLVM exceptions](https://github.com/bytecodealliance/wasmtime/blob/v48.0.11/LICENSE) | If shipped, include the license, applicable notices and required attribution. Inventory bundled dependencies of the selected build. Check static and dynamic variants separately. |
| wasm3 0.5.0 | [MIT](https://github.com/wasm3/wasm3/blob/v0.5.0/LICENSE) | Test-only dependency. Retain the copyright and permission notice if redistributed. |
| Caprica e4dee086 and Champollion bc961a0b | [MIT](https://github.com/Orvid/Caprica/blob/e4dee0860914d75e770d3f9ab374f7aba474b701/LICENSE) and [LGPL version 3](https://github.com/Orvid/Champollion/blob/bc961a0bdfb4831f8240e6dacee0818b4bf81e00/LICENSE) | Use as separate research tools. Review the LGPL requirements before incorporating any implementation or distributing a linked library. |

## Release decision

A GPLv3-compatible project license is the practical starting point for the tightly integrated design. The user must decide the license. A separate DLL alone does not determine whether an extension and VM are one combined work. Review distribution of the actual linked combination, especially the scope of each exception, before publishing it.

For each release candidate, record exact revisions, build flags, modifications and hashes. Inventory static code as well as shipped files. Include commonlib-shared, [HDE64](https://github.com/alandtse/CommonLibSSE-NG/blob/ea5d53a6422ac604d8dbfaf245c09775ea8a9445/licenses/LICENSE-hde64.txt), enabled CommonLib features, Rust crates, runtime libraries and any generated bindings. The complete transitive review depends on an actual Windows link and staging manifest.

Stage the required licenses and notices, provide matching source and reproducible build instructions, and verify a clean rebuild. Keep proprietary game files, third-party PEX, save data, SDKs and tools without redistribution permission out of the archive. Use only self-authored fixtures for public checks.
