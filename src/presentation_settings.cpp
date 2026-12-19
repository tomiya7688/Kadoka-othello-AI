#include "kadoka_othello/presentation_settings.hpp"

#include <exception>
#include <utility>

#include "kadoka_othello/json_reader.hpp"

namespace kadoka::othello::presentation {

namespace {

// 既定値で補った理由を、カンマで区切って1つの文字列に足す
void append_reason(std::string& reason, const char* name) {
    if (!reason.empty()) {
        reason += ",";
    }
    reason += name;
}

// 欠けた・壊れた値の既定の名前（既存の Kadoka・Maru の名前と揃える）
constexpr const char* kDefaultBlack = "kadoka";
constexpr const char* kDefaultWhite = "maru";

}  // namespace

std::string presentation_settings_to_json(const PresentationSettings& settings) {
    std::string json = "{";
    json += "\"format\":" + json_quote(kPresentationSettingsFormat) + ",";
    json += "\"obake_mode\":" + std::string(settings.obake_mode ? "true" : "false") + ",";
    json += "\"black_character\":" + json_quote(settings.black_character) + ",";
    json += "\"white_character\":" + json_quote(settings.white_character);
    json += "}";
    return json;
}

SettingsLoadResult presentation_settings_from_json(std::string_view text) {
    SettingsLoadResult result;
    // 既定値（OFF・既定の名前）から始め、読めた値だけで上書きする
    result.settings = PresentationSettings{};
    result.settings.black_character = kDefaultBlack;
    result.settings.white_character = kDefaultWhite;

    JsonValue root;
    try {
        root = parse_json_strict(text);
    } catch (const std::exception&) {
        result.used_default = true;
        append_reason(result.reason, "unreadable_json");
        return result;
    }
    if (root.kind != JsonValue::Kind::Object) {
        result.used_default = true;
        append_reason(result.reason, "not_object");
        return result;
    }
    const JsonValue* format = root.find("format");
    if (format == nullptr || format->kind != JsonValue::Kind::String || format->string != kPresentationSettingsFormat) {
        result.used_default = true;
        append_reason(result.reason, "format_mismatch");
        return result;
    }

    const JsonValue* obake = root.find("obake_mode");
    if (obake != nullptr && obake->kind == JsonValue::Kind::Bool) {
        result.settings.obake_mode = obake->boolean;
    } else {
        // 欠けた・真偽値でない時は OFF（標準の挙動を壊さない）
        result.used_default = true;
        append_reason(result.reason, "obake_mode_default");
    }

    const JsonValue* black = root.find("black_character");
    if (black != nullptr && black->kind == JsonValue::Kind::String) {
        result.settings.black_character = black->string;
    } else {
        result.used_default = true;
        append_reason(result.reason, "black_character_default");
    }

    const JsonValue* white = root.find("white_character");
    if (white != nullptr && white->kind == JsonValue::Kind::String) {
        result.settings.white_character = white->string;
    } else {
        result.used_default = true;
        append_reason(result.reason, "white_character_default");
    }
    return result;
}

SettingsHolder::SettingsHolder(PresentationSettings initial)
    : active_(std::move(initial)), pending_(active_) {}

const PresentationSettings& SettingsHolder::active() const noexcept {
    return active_;
}

bool SettingsHolder::has_pending() const noexcept {
    return has_pending_;
}

void SettingsHolder::request(PresentationSettings next) {
    pending_ = std::move(next);
    has_pending_ = true;
}

bool SettingsHolder::commit_at_turn_boundary(TurnState state) {
    // 演出の途中（石を置く前後）で変えると、動きと盤面がずれるので次の手番まで待つ
    if (state != TurnState::Idle || !has_pending_) {
        return false;
    }
    active_ = pending_;
    has_pending_ = false;
    return true;
}

}  // namespace kadoka::othello::presentation
