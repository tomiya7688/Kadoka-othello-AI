#include <exception>
#include <iostream>
#include <string>

#include "kadoka_othello/presentation_settings.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::presentation;

namespace {

// 既定値（おばけモード OFF・既定の名前）と同じか
bool is_default(const PresentationSettings& settings) {
    return !settings.obake_mode && settings.black_character == "kadoka" && settings.white_character == "maru";
}

// 保存した設定を読み直すと同じ値になる（保存と読み込みの往復）（#134）
void test_round_trip_keeps_values() {
    PresentationSettings settings;
    settings.obake_mode = true;
    settings.black_character = "kadoka";
    settings.white_character = "maru";
    const std::string json = presentation_settings_to_json(settings);
    const SettingsLoadResult loaded = presentation_settings_from_json(json);
    KADOKA_REQUIRE(!loaded.used_default);
    KADOKA_REQUIRE(loaded.reason.empty());
    KADOKA_REQUIRE(loaded.settings.obake_mode);
    KADOKA_REQUIRE(loaded.settings.black_character == "kadoka");
    KADOKA_REQUIRE(loaded.settings.white_character == "maru");
}

// 壊れた JSON・空の文字列は既定値（OFF）で返り、例外を投げない（#134）
void test_unreadable_text_falls_back_to_default() {
    const SettingsLoadResult empty = presentation_settings_from_json("");
    KADOKA_REQUIRE(empty.used_default);
    KADOKA_REQUIRE(empty.reason == "unreadable_json");
    KADOKA_REQUIRE(is_default(empty.settings));

    const SettingsLoadResult broken = presentation_settings_from_json("{\"obake_mode\": tru");
    KADOKA_REQUIRE(broken.used_default);
    KADOKA_REQUIRE(is_default(broken.settings));
}

// 形式の違う文書（format が無い・別の版）は既定値で返る（#134）
void test_wrong_format_falls_back_to_default() {
    const SettingsLoadResult missing = presentation_settings_from_json("{\"obake_mode\":true}");
    KADOKA_REQUIRE(missing.used_default);
    KADOKA_REQUIRE(missing.reason == "format_mismatch");
    KADOKA_REQUIRE(is_default(missing.settings));

    const SettingsLoadResult other = presentation_settings_from_json(
        "{\"format\":\"other.v9\",\"obake_mode\":true}");
    KADOKA_REQUIRE(other.used_default);
    KADOKA_REQUIRE(is_default(other.settings));
}

// 値が欠けた時の既定は、おばけモード OFF と既定の名前（設定値未定義時の default）（#134）
void test_missing_values_default_to_off_and_default_names() {
    const std::string only_format =
        std::string("{\"format\":\"") + kPresentationSettingsFormat + "\"}";
    const SettingsLoadResult loaded = presentation_settings_from_json(only_format);
    KADOKA_REQUIRE(loaded.used_default);
    KADOKA_REQUIRE(loaded.reason == "obake_mode_default,black_character_default,white_character_default");
    KADOKA_REQUIRE(!loaded.settings.obake_mode);
    KADOKA_REQUIRE(loaded.settings.black_character == "kadoka");
    KADOKA_REQUIRE(loaded.settings.white_character == "maru");
}

// 型の違う値（真偽値でない obake_mode）は既定値で補い、理由を残す（#134）
void test_wrong_type_uses_default_for_that_key() {
    const std::string json = std::string("{\"format\":\"") + kPresentationSettingsFormat +
                             "\",\"obake_mode\":\"yes\",\"black_character\":\"kadoka\",\"white_character\":\"maru\"}";
    const SettingsLoadResult loaded = presentation_settings_from_json(json);
    KADOKA_REQUIRE(loaded.used_default);
    KADOKA_REQUIRE(loaded.reason == "obake_mode_default");
    KADOKA_REQUIRE(!loaded.settings.obake_mode);
}

// 対局中の変更は、演出の途中では反映されず、次の手番の境界（Idle）で反映される（#134）
void test_pending_change_commits_only_at_turn_boundary() {
    SettingsHolder holder{PresentationSettings{}};
    PresentationSettings on;
    on.obake_mode = true;
    holder.request(on);
    KADOKA_REQUIRE(holder.has_pending());
    KADOKA_REQUIRE(!holder.active().obake_mode);

    KADOKA_REQUIRE(!holder.commit_at_turn_boundary(TurnState::PlacingStone));
    KADOKA_REQUIRE(!holder.active().obake_mode);
    KADOKA_REQUIRE(!holder.commit_at_turn_boundary(TurnState::ApplyingBoard));
    KADOKA_REQUIRE(holder.has_pending());

    KADOKA_REQUIRE(holder.commit_at_turn_boundary(TurnState::Idle));
    KADOKA_REQUIRE(holder.active().obake_mode);
    KADOKA_REQUIRE(!holder.has_pending());
    // 保留が無ければ何もしない
    KADOKA_REQUIRE(!holder.commit_at_turn_boundary(TurnState::Idle));
}

}  // namespace

int main() {
    try {
        test_round_trip_keeps_values();
        test_unreadable_text_falls_back_to_default();
        test_wrong_format_falls_back_to_default();
        test_missing_values_default_to_off_and_default_names();
        test_wrong_type_uses_default_for_that_key();
        test_pending_change_commits_only_at_turn_boundary();
        std::cout << "presentation settings tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
