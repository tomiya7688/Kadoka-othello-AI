#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/model_pack_catalog.hpp"
#include "kadoka_othello/model_pack_manifest.hpp"
#include "kadoka_othello/model_pack_verify.hpp"

namespace kadoka::othello {

// Advanced の候補の種類。#343〜#347 の 5 件に対応する（#343〜#347）
enum class AdvancedCandidateKind : std::uint8_t {
    DeepEvaluate,
    LargePolicyValue,
    LargeHistoryPath,
    HeavyEndgame,
    HighBudgetMc,
};

/*
{
  "責務": { "AdvancedCandidateDefinition": "Advanced の候補 1 件の定義。資源の目安・比較対象・未完了の完了条件を持つ（#343〜#347）" },
  "フィールド": {
    "kind": "候補の種類",
    "issue": "対応する Issue 番号",
    "id": "pack の id（宣言の id 規則に従う）",
    "title": "表示名",
    "model_type": "モデルの種類（MC の profile は空）",
    "resources": "資源の目安。全項目を宣言する（未計測の設計値であり、実測値ではない）",
    "standard_control": "比較対象の Standard 側の説明",
    "pending_checks": "まだ満たしていない完了条件と理由。ここに残る項目はチェックしない"
  }
}
*/
struct AdvancedCandidateDefinition {
    AdvancedCandidateKind kind{AdvancedCandidateKind::DeepEvaluate};
    std::uint32_t issue{0};
    std::string id;
    std::string title;
    std::string model_type;
    ModelResourceRequirements resources;
    std::string standard_control;
    std::vector<std::string> pending_checks;
};

/*
{
  "責務": { "HighBudgetMcProfile": "高予算の並列 MC の profile（#347）。モデルではなく探索の設定であり、標準 MC の core を再利用する" },
  "フィールド": {
    "id": "profile の id。標準 MC の profile とは別の識別名にする",
    "standard_core_id": "再利用する標準 MC の core の識別名。空なら拒否する（アルゴリズムの重複を防ぐ）",
    "time_ms": "1 手あたりの想定時間（ミリ秒、1 以上）",
    "playouts": "1 手あたりの playout 数（1 以上）",
    "threads": "並列数（1 以上）"
  }
}
*/
struct HighBudgetMcProfile {
    std::string id;
    std::string standard_core_id;
    std::uint32_t time_ms{0};
    std::uint64_t playouts{0};
    std::uint32_t threads{0};
};

/*
{
  "責務": { "CandidateRegistration": "Advanced pack の登録の結果。拒否の理由を文で返す（#343〜#347）" },
  "フィールド": {
    "ok": "登録できたら true",
    "reason": "拒否の理由（日本語）。ok のときは空",
    "verify_error": "成果物の検証の失敗理由。資源・区分の失敗では None"
  }
}
*/
struct CandidateRegistration {
    bool ok{false};
    std::string reason;
    PackVerifyError verify_error{PackVerifyError::None};
};

// 5 件の候補の定義を返す。順序は Issue 番号の順（#343〜#347）
[[nodiscard]] const std::vector<AdvancedCandidateDefinition>& advanced_candidate_definitions();

/*
{
  "責務": { "find_advanced_candidate": "候補の種類から定義を探す（#343〜#347）" },
  "引数": { "kind": "候補の種類" },
  "戻り値": { "AdvancedCandidateDefinition": "見つかった定義。種類は全て定義されているので必ず見つかる" }
}
*/
[[nodiscard]] const AdvancedCandidateDefinition& find_advanced_candidate(AdvancedCandidateKind kind);

/*
{
  "責務": { "undeclared_resource_names": "資源の宣言のうち、未宣言の項目の名前を返す（#343〜#347）" },
  "処理": ["ram_mb・vram_mb・gpu・threads・expected_move_ms のうち、省略されている項目を列挙する"],
  "引数": { "resources": "確かめる資源の宣言" },
  "戻り値": { "vector<string>": "未宣言の項目名。空なら全て宣言済み" }
}
*/
[[nodiscard]] std::vector<std::string> undeclared_resource_names(const ModelResourceRequirements& resources);

/*
{
  "責務": { "validate_high_budget_mc_profile": "MC profile の値が規則を満たすかを確かめる（#347）" },
  "処理": [
    "id が空でなく、標準 MC の profile の id（standard_profile_id）と同じでないことを確かめる",
    "standard_core_id が空でなく、標準 MC の core を指すことを確かめる",
    "time_ms・playouts・threads が 1 以上であることを確かめる"
  ],
  "引数": { "profile": "確かめる profile", "standard_profile_id": "標準 MC の profile の id" },
  "エラー": { "invalid_argument": "どれかの規則に違反した時（理由の文を付ける）" }
}
*/
void validate_high_budget_mc_profile(const HighBudgetMcProfile& profile, const std::string& standard_profile_id);

/*
{
  "責務": { "register_advanced_pack": "導入済みの Advanced pack を、重みの検証を通した時だけカタログに登録する（#343〜#347）",
    "補足": "重みが無い・ハッシュが違う・資源が未宣言・区分が Standard の時は登録しない。偽の重みを本物として登録させないための門" },
  "処理": [
    "区分が Advanced であることを確かめる",
    "資源（ram_mb・vram_mb・gpu・threads・expected_move_ms）が全て宣言されていることを確かめる",
    "verify_model_pack で成果物の存在・サイズ・sha256 を確かめる（失敗したら登録しない）",
    "全て通った時だけ installed=true で catalog に追加する"
  ],
  "引数": {
    "catalog": "登録先のカタログ",
    "manifest": "登録する宣言",
    "pack_dir": "成果物を置いたフォルダ",
    "signature": "署名の検証 hook（省略可能）"
  },
  "戻り値": { "CandidateRegistration": "登録の結果" },
  "副作用": "成功時のみ catalog に 1 件追加する",
  "エラー": "宣言が不正な時は catalog::add が invalid_argument を投げる（呼び出し側へそのまま伝える）"
}
*/
[[nodiscard]] CandidateRegistration register_advanced_pack(
    ModelPackCatalog& catalog,
    const ModelPackManifest& manifest,
    const std::string& pack_dir,
    const SignatureVerifier& signature = {});

}  // namespace kadoka::othello
