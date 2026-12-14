#include "kadoka_othello/control_profile.hpp"

#include <array>
#include <stdexcept>

#include "kadoka_othello/artifact_fingerprint.hpp"

namespace kadoka::othello {

namespace {

// 強化とみなす戦略の禁止語。control は特徴量・評価・定石・探索を持たない
constexpr std::array<std::string_view, 7> kForbiddenStrategyWords{
    "feature", "eval", "book", "search", "minimax", "mcts", "rollout"};

// 既定で許す入力の名前
constexpr std::array<std::string_view, 3> kDefaultInputs{
    "board", "side_to_move", "legal_moves"};

// 値に書式の区切り文字が含まれるかを返す
bool has_separator(const std::string& text) {
    return text.find_first_of("|=,\n\r") != std::string::npos;
}

// 必須の値（id・version・strategy）を検査する
void validate_profile(const ControlProfile& profile) {
    if (profile.id.empty() || profile.version.empty() || profile.strategy.empty()) {
        throw std::invalid_argument("control profile の id・version・strategy は空にできません");
    }
    if (has_separator(profile.id) || has_separator(profile.version) ||
        has_separator(profile.strategy)) {
        throw std::invalid_argument("control profile の値に区切り文字を含めることはできません");
    }
    for (const std::string& input : profile.declared_inputs) {
        if (input.empty() || has_separator(input)) {
            throw std::invalid_argument("control profile の入力名が不正です");
        }
    }
}

}  // namespace

ControlProfile random_control_profile() {
    ControlProfile profile;
    profile.id = "kadoka.random";
    profile.version = "0.1.0";
    profile.strategy = "uniform_legal_sample";
    profile.uses_legal_moves = true;
    return profile;
}

std::string canonical_control_profile(const ControlProfile& profile) {
    validate_profile(profile);

    std::string inputs;
    for (std::size_t i = 0; i < profile.declared_inputs.size(); ++i) {
        if (i > 0) inputs += ',';
        inputs += profile.declared_inputs[i];
    }

    std::string out(kControlProfileFormat);
    out += "|id=" + profile.id;
    out += "|version=" + profile.version;
    out += "|strategy=" + profile.strategy;
    out += profile.uses_legal_moves ? "|legal=1" : "|legal=0";
    out += "|inputs=" + inputs;
    return out;
}

std::string control_profile_fingerprint(const ControlProfile& profile) {
    return fingerprint_bytes(canonical_control_profile(profile));
}

std::vector<std::string> audit_no_strengthening(const ControlProfile& profile) {
    std::vector<std::string> violations;

    for (const std::string_view word : kForbiddenStrategyWords) {
        if (profile.strategy.find(word) != std::string::npos) {
            violations.push_back("strategy に強化を示す語が含まれます: " + std::string(word));
        }
    }

    if (!profile.uses_legal_moves) {
        violations.push_back("control は合法手の一覧を使う前提です（uses_legal_moves が false）");
    }

    for (const std::string& input : profile.declared_inputs) {
        bool is_default = false;
        for (const std::string_view allowed : kDefaultInputs) {
            if (input == allowed) {
                is_default = true;
                break;
            }
        }
        if (!is_default) {
            violations.push_back("既定以外の入力を宣言しています: " + input);
        }
    }
    return violations;
}

std::vector<std::string> audit_observed_inputs(
    const ControlProfile& profile,
    const std::vector<std::string>& observed) {
    std::vector<std::string> violations;
    for (const std::string& name : observed) {
        bool declared = false;
        for (const std::string& input : profile.declared_inputs) {
            if (input == name) {
                declared = true;
                break;
            }
        }
        if (!declared) {
            violations.push_back("宣言されていない入力に依存しています: " + name);
        }
    }
    return violations;
}

}  // namespace kadoka::othello
