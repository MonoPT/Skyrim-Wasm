// Included only by the dedicated validation target, inside the plugin namespace.
bool EqualsAnyIgnoreCase(std::string_view value, std::span<const std::string_view> candidates) {
    for (const auto candidate : candidates) {
        if (skyrim_wasm::EqualsIgnoreAsciiCase(value, candidate)) {
            return true;
        }
    }

    return false;
}

bool IsBatchFixture(const skyrim_wasm::CallMetadata &call) {
    if (!call.state.empty()) {
        return false;
    }

    // Caprica lowercases the first letter of static script identifiers, and Skyrim's
    // BSFixedString table preserves the first casing loaded. Match names case-insensitively.
    if (skyrim_wasm::EqualsIgnoreAsciiCase(call.script, "PhaseEBaselineQuest")) {
        constexpr std::string_view quest_names[] = {
            "BatchProperty", "BatchState", "BatchMembers", "BatchReceiver", "BatchParentCall",
        };

        return EqualsAnyIgnoreCase(call.function, quest_names);
    }

    constexpr std::string_view batch_scripts[] = {"BatchVM", "BatchCpp", "BatchRust"};
    if (!call.global || !EqualsAnyIgnoreCase(call.script, batch_scripts)) {
        return false;
    }

    constexpr std::string_view names[] = {
        "Arithmetic",  "Branch",    "Mixed",      "Wrap",        "Ordering", "JoinText", "Numbers",
        "OtherArrays", "PassArray", "ObjectList", "ConvertText", "Nested",   "WaitLoop", "Guard",
    };

    return EqualsAnyIgnoreCase(call.function, names);
}

void BatchLog(const char *script, const char *function, const char *event,
              std::uint64_t elapsed_ns = 0, const char *reason = "") {
    char line[768]{};
    std::snprintf(line, sizeof(line), "B25|%s|%s|%s|%llu|%.512s\n", script, function, event,
                  static_cast<unsigned long long>(elapsed_ns), reason);
    WriteLog(line);
}

TranslatedEntry CompileBatchFixture(const skyrim_wasm::ScriptFunctionView *self,
                                    const skyrim_wasm::runtime::PackedFunctionView &packed,
                                    const skyrim_wasm::FunctionCacheKey &key) {
    using namespace skyrim_wasm::runtime;
    const bool rust = !skyrim_wasm::EqualsIgnoreAsciiCase(packed.object_name, "BatchCpp");
    const std::string_view name = self->name;
    constexpr std::string_view suspend_names[] = {
        "WaitLoop",     "Nested",          "BatchState",    "ObjectList",
        "BatchMembers", "BatchParentCall", "BatchReceiver",
    };
    const bool suspend = EqualsAnyIgnoreCase(name, suspend_names);
    const auto start = std::chrono::steady_clock::now();
    TranslatedEntry entry{};
    std::string reason;

    try {
        if (suspend) {
            // Both hosts dispatch generic calls through the VM. Never lower
            // Utility.Wait to a synchronous native call.
            auto plan =
                rust ? TranslateRustResumable(packed) : TranslateResumableFunction(packed, &reason);

            if (plan) {
                entry.guest = std::make_shared<PreparedGuest>(plan->wasm);
                entry.is_resumable = true;
                entry.resumable_state_ptr = plan->state_ptr;
            }
        } else {
            auto bytes =
                rust ? TranslateRustScalar(packed) : TranslatePackedFunction(packed, &reason);

            if (bytes) {
                entry.guest = std::make_shared<PreparedGuest>(*bytes);
            }
        }
    } catch (const std::exception &error) {
        reason = error.what();
    }

    const auto elapsed = std::chrono::steady_clock::now() - start;
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();
    if (!entry.guest) {
        if (reason.empty()) {
            reason = "compiler rejected packed function";
        }

        BatchLog(self->object_name, self->name, "REJECT", ns, reason.c_str());
        return {};
    }

    BatchLog(self->object_name, self->name, rust ? "RUST" : "CPP", ns);
    LogMemoryUsage(self->object_name, static_cast<std::int32_t>(self->parameter_count));

    entry.checked = true;
    std::lock_guard<std::mutex> lock(g_cache_mutex);
    return g_translated_cache.try_emplace(key, entry).first->second;
}
