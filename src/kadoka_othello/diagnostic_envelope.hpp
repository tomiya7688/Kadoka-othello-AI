#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/search_budget.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello {

// 共通診断 envelope の形式名。inspect 専用の出力であり、think() の結果や Record の本体には含めない（#387）
inline constexpr const char* kDiagnosticEnvelopeSchemaId = "kadoka.diagnostics.v1";

// envelope の形式の版。この reader が解釈できる最大の版でもある（#387）
inline constexpr std::uint32_t kDiagnosticEnvelopeSchemaVersion = 1;

// component 名と key の最大の長さ。超えたものは不正として拒否する（#387）
inline constexpr std::size_t kDiagnosticNameMaxLength = 64;

/*
{
  "責務": { "DiagnosticSection": "1つの component が出す診断の塊。中身は key/value のまま保持する（#387）" },
  "フィールド": {
    "component": "診断を出した component の名前（例: phase・dan.trace）。小文字・数字・_ を . で区切った形",
    "schema_version": "この section の形式の版。component ごとに上げる。1 以上",
    "entries": "key と value の組。key は section の中で一意"
  },
  "補足": [
    "reader は知らない component の section も、中身を解釈せずそのまま保持する（前方互換）",
    "component ごとの型付きの意味は、その component の設計書で定める"
  ]
}
*/
struct DiagnosticSection {
    std::string component;
    std::uint32_t schema_version{1};
    std::vector<AIDiagnostic> entries;
};

/*
{
  "責務": { "DiagnosticEnvelope": "診断の共通の外枠。判断の同一性と、component ごとの診断の塊をまとめる（#387）" },
  "フィールド": {
    "schema_version": "envelope の形式の版。kDiagnosticEnvelopeSchemaVersion 以下のみ受理する",
    "config_fingerprint": "参加者と設定の fingerprint（fnv1a64:<16桁>）。空は不可",
    "position": "判断の対象となった局面の同一性。省略可",
    "selected_move": "選んだ手。手を返さない判断（Pass など）では省略する",
    "elapsed_ms": "Runtime が外側で測った経過時間（ミリ秒）。省略可",
    "sections": "component ごとの診断の塊。component 名は1つの envelope の中で一意"
  },
  "補足": [
    "think() の最小の結果にはこの envelope を含めない。inspect() だけが作る",
    "ModelRecord・Dataset の本体には混ぜない。必要な時は別の記録として添付する"
  ]
}
*/
struct DiagnosticEnvelope {
    std::uint32_t schema_version{kDiagnosticEnvelopeSchemaVersion};
    std::string config_fingerprint;
    std::optional<PositionIdentity> position;
    std::optional<Position> selected_move;
    std::optional<std::uint64_t> elapsed_ms;
    std::vector<DiagnosticSection> sections;
};

/*
{
  "責務": { "validate_diagnostic_envelope": "envelope が共通の形式に合うかを検査する（#387）" },
  "処理": [
    "schema_version が 1 以上かつ reader の対応版以下かを見る（新しい版は意味が変わりうるため拒否する）",
    "config_fingerprint が fnv1a64 の形式かを見る",
    "position があれば、盤面の大きさと石の文字（. B W）を見る。selected_move があれば、盤面の内側かを見る",
    "各 section の component 名、schema_version、key の形式・一意性・value の改行の無さを見る",
    "component 名は envelope の中で重複させない",
    "知らない component の中身は解釈しない（前方互換）"
  ],
  "引数": { "envelope": "検査する envelope" },
  "戻り値": { "bool": "形式が正しければ true" },
  "補足": [
    "selected_move は position が無い時は範囲を見ない（盤面が分からないため）"
  ]
}
*/
[[nodiscard]] bool validate_diagnostic_envelope(const DiagnosticEnvelope& envelope);

/*
{
  "責務": { "validate_diagnostic_name": "component 名や key の形式を確かめる（#387）" },
  "処理": [
    "空でなく、kDiagnosticNameMaxLength 以下の長さかを見る",
    "小文字・数字・_ の並びを . で区切った形かを見る（先頭・末尾・連続した . は不可）"
  ],
  "引数": { "name": "確かめる名前" },
  "戻り値": { "bool": "形式が正しければ true" }
}
*/
[[nodiscard]] bool validate_diagnostic_name(const std::string& name) noexcept;

/*
{
  "責務": { "find_diagnostic_section": "component の名前から、その section を探す（#387）" },
  "処理": ["sections を先頭から順に探し、component が一致する最初の section を返す"],
  "引数": { "envelope": "探す envelope", "component": "探す component 名" },
  "戻り値": { "DiagnosticSection*": "見つかった section。無ければ nullptr" },
  "補足": ["envelope が検査済みであれば component は一意なので、結果は1つに決まる"]
}
*/
[[nodiscard]] const DiagnosticSection* find_diagnostic_section(
    const DiagnosticEnvelope& envelope,
    const std::string& component) noexcept;

/*
{
  "責務": { "attach_diagnostic_envelope": "inspect の結果の diagnostics を1つの section に写し、共通 envelope として結果へ付ける（#387）" },
  "処理": [
    "diagnostics を、欠落も並べ替えもなく component 名 inspect の1つの section へ写す",
    "判断結果が Move なら selected_move に入れる",
    "validate_diagnostic_envelope に通らない時（key の形式・重複・改行など、無損失で写せない時）は付けない"
  ],
  "引数": {
    "inspection": "付け先。diagnostics・candidates・output は変えない",
    "config_fingerprint": "参加者と設定の fingerprint（fnv1a64:<16桁>）",
    "position": "判断の対象の局面。省略可",
    "elapsed_ms": "Runtime が測った経過時間。省略可"
  },
  "戻り値": { "bool": "付けたら true。写せない時は false で inspection.envelope は変えない" },
  "副作用": ["inspection.envelope を書き換える（成功時のみ）"],
  "補足": [
    "既存の diagnostics は読み手のために残す。envelope は追加の写しである",
    "知らない key を持つ診断は、形式に合えばそのまま写し、合わなければ envelope だけ付けない"
  ]
}
*/
bool attach_diagnostic_envelope(
    AIInspection& inspection,
    const std::string& config_fingerprint,
    const std::optional<PositionIdentity>& position = std::nullopt,
    const std::optional<std::uint64_t>& elapsed_ms = std::nullopt);

/*
{
  "責務": { "make_feature_diagnostic_section": "feature component の型付きの例の section を作る（#387）" },
  "処理": ["component 名 feature、版 1 の section に、feature_set（特徴量の組の名前）と feature_count（特徴量の数）を順に入れる"],
  "引数": { "feature_set": "特徴量の組の名前。改行を含めない", "feature_count": "特徴量の数。0 も可" },
  "戻り値": { "DiagnosticSection": "key は feature_set・feature_count" },
  "補足": ["value に改行があれば validate_diagnostic_envelope が拒否する。この関数は検査しない"]
}
*/
[[nodiscard]] DiagnosticSection make_feature_diagnostic_section(
    const std::string& feature_set,
    std::uint64_t feature_count);

/*
{
  "責務": { "make_search_diagnostic_section": "search component の型付きの例の section を作る（#387）" },
  "処理": ["component 名 search、版 1 の section に、SearchOutcome と同じ名前の status・completed_depth と、SearchWorkCounts と同じ名前の nodes・simulations を順に入れる"],
  "引数": { "outcome": "探索の完了状態と作業量" },
  "戻り値": { "DiagnosticSection": "status は to_string(CompletionStatus) の英字、他は10進数" },
  "補足": ["key の名前は search_budget.hpp のフィールド名と一致させる"]
}
*/
[[nodiscard]] DiagnosticSection make_search_diagnostic_section(const SearchOutcome& outcome);

/*
{
  "責務": { "make_mc_diagnostic_section": "モンテカルロ component の型付きの例の section を作る（#387）" },
  "処理": ["component 名 mc、版 1 の section に、simulations（SearchWorkCounts と同じ名前）と status（CompletionStatus）を順に入れる"],
  "引数": { "simulations": "実行したシミュレーション数。0 も可", "status": "停止理由" },
  "戻り値": { "DiagnosticSection": "key は simulations・status" }
}
*/
[[nodiscard]] DiagnosticSection make_mc_diagnostic_section(
    std::uint64_t simulations,
    CompletionStatus status);

}  // namespace kadoka::othello
