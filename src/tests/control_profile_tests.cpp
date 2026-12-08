#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/control_profile.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 呼び出しが std::invalid_argument を投げるかを返す
template <typename Callable>
bool throws_invalid_argument(const Callable& callable) {
    try {
        callable();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

// Random control の正準な文字列と fingerprint が版をまたいで変わらないことを固定する（#293）
void test_random_control_identity_is_fixed() {
    const ControlProfile profile = random_control_profile();
    const std::string canonical = canonical_control_profile(profile);
    KADOKA_REQUIRE(canonical ==
        "kadoka.control.v1|id=kadoka.random|version=0.1.0|"
        "strategy=uniform_legal_sample|legal=1|inputs=board,side_to_move,legal_moves");

    // 値を変えると fingerprint も変わる（同じ fingerprint の別 profile を作らない）
    const std::string fingerprint = control_profile_fingerprint(profile);
    // 版 0.1.0 の identity を固定する。値が変わるなら版を上げ、League の登録を作り直す
    KADOKA_REQUIRE(fingerprint == "fnv1a64:a2c2b188e7685651");
    KADOKA_REQUIRE(control_profile_fingerprint(profile) == fingerprint);

    ControlProfile changed = profile;
    changed.version = "0.1.1";
    KADOKA_REQUIRE(control_profile_fingerprint(changed) != fingerprint);
}

// Random control は強化の監査を通る（禁止語・合法手の前提・既定外の入力が無い）
void test_random_control_passes_audit() {
    const std::vector<std::string> violations = audit_no_strengthening(random_control_profile());
    KADOKA_REQUIRE(violations.empty());
}

// 強化を示す戦略名と、既定外の入力を宣言した profile は監査で拒否される
void test_strengthened_profile_is_rejected() {
    ControlProfile strengthened = random_control_profile();
    strengthened.strategy = "uniform_legal_sample_with_eval";
    KADOKA_REQUIRE(!audit_no_strengthening(strengthened).empty());

    ControlProfile with_feature = random_control_profile();
    with_feature.declared_inputs.push_back("occupied_neighbor_count");
    KADOKA_REQUIRE(!audit_no_strengthening(with_feature).empty());

    ControlProfile no_legal = random_control_profile();
    no_legal.uses_legal_moves = false;
    KADOKA_REQUIRE(!audit_no_strengthening(no_legal).empty());
}

// 実行時に観測した入力が宣言に無ければ、意図しない特徴量への依存として検出する（#293）
void test_accidental_feature_dependency_is_detected() {
    const ControlProfile profile = random_control_profile();
    KADOKA_REQUIRE(audit_observed_inputs(profile, {"board", "legal_moves"}).empty());

    const std::vector<std::string> violations =
        audit_observed_inputs(profile, {"board", "legal_moves", "center_bias"});
    KADOKA_REQUIRE(violations.size() == 1);
}

// 区切り文字を含む値や空の値は、書式が曖昧になるので拒否する
void test_invalid_profiles_are_rejected() {
    ControlProfile separator = random_control_profile();
    separator.version = "0.1|0";
    KADOKA_REQUIRE(throws_invalid_argument([&]() { canonical_control_profile(separator); }));

    ControlProfile empty = random_control_profile();
    empty.id.clear();
    KADOKA_REQUIRE(throws_invalid_argument([&]() { control_profile_fingerprint(empty); }));
}

}  // namespace

int main() {
    try {
        test_random_control_identity_is_fixed();
        test_random_control_passes_audit();
        test_strengthened_profile_is_rejected();
        test_accidental_feature_dependency_is_detected();
        test_invalid_profiles_are_rejected();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "control profile tests passed\n";
    return 0;
}
