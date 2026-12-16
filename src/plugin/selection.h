#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace skyrim_wasm {

struct CallMetadata {
    std::string_view script;
    std::string_view state;
    std::string_view function;
    std::uint32_t parameter_count;
    bool global;
    bool returns_int;
    bool from_tasklet;
    bool has_caller_frame;
};

constexpr char ToLowerAscii(char ch) noexcept {
    if (ch >= 'A' && ch <= 'Z') {
        return static_cast<char>(ch - 'A' + 'a');
    }

    return ch;
}

constexpr bool EqualsIgnoreAsciiCase(std::string_view lhs, std::string_view rhs) noexcept {
    if (lhs.size() != rhs.size()) {
        return false;
    }

    for (std::size_t i = 0; i < lhs.size(); ++i) {
        if (ToLowerAscii(lhs[i]) != ToLowerAscii(rhs[i])) {
            return false;
        }
    }

    return true;
}

// The caller must resolve these fields from the actual callee and its stack.
// Papyrus identifiers in BSFixedString are interned case-insensitively.
constexpr bool SelectBaselineCall(bool verified_module, bool observation_enabled,
                                  const CallMetadata &call) noexcept {
    return verified_module && observation_enabled && call.from_tasklet && call.has_caller_frame &&
           EqualsIgnoreAsciiCase(call.script, "PhaseECaller") && call.state.empty() &&
           EqualsIgnoreAsciiCase(call.function, "Original") && call.global &&
           call.parameter_count == 0 && call.returns_int;
}

inline std::string ToLowerAsciiString(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char ch : text) {
        out.push_back(ToLowerAscii(ch));
    }
    return out;
}

inline std::string_view TrimAscii(std::string_view text) noexcept {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t' || text.front() == '\r')) {
        text.remove_prefix(1);
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r')) {
        text.remove_suffix(1);
    }
    return text;
}

struct SelectionConfig {
    bool enabled{true};
    bool log_skips{false};
    std::vector<std::string> allow;
    std::vector<std::string> deny;
};

inline SelectionConfig ParseSelectionConfig(std::string_view ini_text) {
    SelectionConfig cfg;
    enum class Section { None, General, Allow, Deny };
    Section section = Section::None;

    std::size_t pos = 0;
    while (pos <= ini_text.size()) {
        const std::size_t nl = ini_text.find('\n', pos);
        std::string_view line =
            (nl == std::string_view::npos) ? ini_text.substr(pos) : ini_text.substr(pos, nl - pos);
        pos = (nl == std::string_view::npos) ? ini_text.size() + 1 : nl + 1;

        const std::size_t comment = line.find_first_of(";#");
        if (comment != std::string_view::npos) {
            line = line.substr(0, comment);
        }
        line = TrimAscii(line);
        if (line.empty()) {
            continue;
        }

        if (line.front() == '[' && line.back() == ']') {
            const auto name = TrimAscii(line.substr(1, line.size() - 2));
            if (EqualsIgnoreAsciiCase(name, "General")) {
                section = Section::General;
            } else if (EqualsIgnoreAsciiCase(name, "Allow")) {
                section = Section::Allow;
            } else if (EqualsIgnoreAsciiCase(name, "Deny")) {
                section = Section::Deny;
            } else {
                section = Section::None;
            }
            continue;
        }

        if (section == Section::General) {
            const std::size_t eq = line.find('=');
            if (eq == std::string_view::npos) {
                continue;
            }
            const auto key = TrimAscii(line.substr(0, eq));
            const auto val = TrimAscii(line.substr(eq + 1));
            if (EqualsIgnoreAsciiCase(key, "bEnabled")) {
                cfg.enabled = !(val == "0" || EqualsIgnoreAsciiCase(val, "false"));
            } else if (EqualsIgnoreAsciiCase(key, "bLogSkips")) {
                cfg.log_skips = (val == "1" || EqualsIgnoreAsciiCase(val, "true"));
            }
        } else if (section == Section::Allow || section == Section::Deny) {
            std::size_t item_pos = 0;
            while (item_pos <= line.size()) {
                const std::size_t comma = line.find(',', item_pos);
                const auto item = TrimAscii((comma == std::string_view::npos)
                                                ? line.substr(item_pos)
                                                : line.substr(item_pos, comma - item_pos));
                item_pos = (comma == std::string_view::npos) ? line.size() + 1 : comma + 1;
                if (!item.empty()) {
                    if (section == Section::Allow) {
                        cfg.allow.push_back(ToLowerAsciiString(item));
                    } else {
                        cfg.deny.push_back(ToLowerAsciiString(item));
                    }
                }
            }
        }
    }

    return cfg;
}

inline bool MatchesRuleList(const std::vector<std::string> &rules, std::string_view script,
                            std::string_view function) {
    for (const auto &rule : rules) {
        const std::size_t dot = rule.find('.');
        if (dot == std::string::npos) {
            if (EqualsIgnoreAsciiCase(rule, script)) {
                return true;
            }
        } else {
            const std::string_view rule_script(rule.data(), dot);
            const std::string_view rule_func(rule.data() + dot + 1, rule.size() - dot - 1);
            if (EqualsIgnoreAsciiCase(rule_script, script) &&
                EqualsIgnoreAsciiCase(rule_func, function)) {
                return true;
            }
        }
    }
    return false;
}

inline bool IsFunctionAllowed(const SelectionConfig &cfg, std::string_view script,
                              std::string_view function) {
    if (!cfg.enabled) {
        return false;
    }
    if (MatchesRuleList(cfg.deny, script, function)) {
        return false;
    }
    if (!cfg.allow.empty() && !MatchesRuleList(cfg.allow, script, function)) {
        return false;
    }
    return true;
}

struct FunctionCacheKey {
    std::string script_lower;
    std::string state_lower;
    std::string function_lower;
    std::uint64_t return_type{0};
    std::uint16_t param_count{0};
    std::uint16_t function_type{0};
    std::uint8_t is_static{0};
    std::uint64_t bytecode_hash{0};

    bool operator==(const FunctionCacheKey &other) const noexcept = default;
};

struct FunctionCacheKeyHash {
    std::size_t operator()(const FunctionCacheKey &k) const noexcept {
        std::size_t h = std::hash<std::string>{}(k.script_lower);
        h ^= std::hash<std::string>{}(k.state_lower) + 0x9e3779b9 + (h << 6) + (h >> 2);
        h ^= std::hash<std::string>{}(k.function_lower) + 0x9e3779b9 + (h << 6) + (h >> 2);
        h ^= static_cast<std::size_t>(k.bytecode_hash) + 0x9e3779b9 + (h << 6) + (h >> 2);
        h ^= static_cast<std::size_t>(k.return_type) ^
             (static_cast<std::size_t>(k.param_count) << 16);
        return h;
    }
};

inline std::uint64_t
ComputePackedBytecodeHash(std::uint32_t num_instruction_bits, std::uint16_t jump_target_bit_count,
                          std::uint8_t local_var_bit_count, std::uint8_t member_var_bit_count,
                          const std::uint64_t *instructions,
                          std::span<const std::uint64_t> var_raw_types) noexcept {
    std::uint64_t h = 14695981039346656037ULL;
    auto mix = [&](std::uint64_t v) noexcept {
        for (int i = 0; i < 8; ++i) {
            h ^= (v >> (i * 8)) & 0xffULL;
            h *= 1099511628211ULL;
        }
    };
    mix(num_instruction_bits);
    mix(jump_target_bit_count);
    mix(local_var_bit_count);
    mix(member_var_bit_count);
    for (const auto t : var_raw_types) {
        mix(t);
    }
    if (instructions != nullptr && num_instruction_bits > 0) {
        const std::size_t word_count = (static_cast<std::size_t>(num_instruction_bits) + 63) / 64;
        for (std::size_t i = 0; i < word_count; ++i) {
            mix(instructions[i]);
        }
    }
    return h;
}

} // namespace skyrim_wasm
