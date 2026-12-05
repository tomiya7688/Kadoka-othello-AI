#pragma once

#include <optional>
#include <string>
#include <vector>

#include "kadoka_othello/capability.hpp"
#include "kadoka_othello/model_pack_manifest.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "ModelPackRecord": "カタログに登録する model pack 1 件。導入済みかどうかと fingerprint を持つ（#335）" },
  "フィールド": {
    "manifest": "検証済みの宣言",
    "installed": "導入済みなら true（利用可能一覧だけの pack は false）",
    "fingerprint": "宣言の正規の文字列から計算した fingerprint（fnv1a64:<16桁>）。空なら登録時に計算する"
  }
}
*/
struct ModelPackRecord {
    ModelPackManifest manifest;
    bool installed{false};
    std::string fingerprint;
};

// 登録の結果。同じ id と版が再び来た時の扱いを明示する（#335）
enum class CatalogAddResult {
    Added,
    DuplicateIgnored,
    VersionConflict,
};

/*
{
  "責務": { "CatalogFilter": "一覧の絞り込み条件。未指定の項目は絞り込まない（#335）" },
  "フィールド": {
    "model_class": "区分で絞る",
    "installed": "導入済みか（true）・未導入か（false）で絞る",
    "request": "対局の要求。指定時は各項目の互換性を判定して結果に入れる",
    "only_compatible": "true なら request に合わない pack を一覧から外す"
  }
}
*/
struct CatalogFilter {
    std::optional<ModelClass> model_class;
    std::optional<bool> installed;
    std::optional<MatchRequest> request;
    bool only_compatible{false};
};

/*
{
  "責務": { "CatalogEntry": "一覧の 1 件。利用できない理由は構造化された値で返す（#335・#341）" },
  "フィールド": {
    "id": "pack の id",
    "version": "pack の版",
    "fingerprint": "宣言の fingerprint",
    "model_class": "区分",
    "installed": "導入済みか",
    "compatible": "request と照らして対局に使えるか（request 未指定なら true）",
    "capability_error": "互換しない理由。compatible が true の時は None",
    "unavailable_reason": "一覧に出す利用不可の理由（未導入・互換しない理由）。使えるなら空"
  }
}
*/
struct CatalogEntry {
    std::string id;
    std::string version;
    std::string fingerprint;
    ModelClass model_class{ModelClass::Standard};
    bool installed{false};
    bool compatible{true};
    CapabilityError capability_error{CapabilityError::None};
    std::string unavailable_reason;
};

/*
{
  "責務": { "ModelPackCatalog": "導入済みと利用可能な model pack を、id と版で重複なく保持し、絞り込んで一覧にする（#335）" },
  "処理": [
    "同じ id と版で、fingerprint が同じ宣言は重複として無視する（導入済みの印だけ合わせる）",
    "同じ id と版で、fingerprint が違う宣言は衝突として拒否し、先の宣言を残す",
    "一覧は id・版の順に並べる（安定した順序）"
  ],
  "補足": ["登録の時点で宣言を再検証する。カタログは不正な宣言を持たない"]
}
*/
class ModelPackCatalog {
public:
    // pack を登録する。宣言が不正なら invalid_argument を投げる
    CatalogAddResult add(ModelPackRecord record);

    // 条件に合う pack を一覧にする。request があれば互換性も判定する
    [[nodiscard]] std::vector<CatalogEntry> list(const CatalogFilter& filter = {}) const;

    // id と版で pack を探す。無ければ nullptr
    [[nodiscard]] const ModelPackRecord* find(const std::string& id, const std::string& version) const;

    [[nodiscard]] std::size_t size() const noexcept { return records_.size(); }

private:
    std::vector<ModelPackRecord> records_;
};

/*
{
  "責務": { "compute_pack_fingerprint": "宣言の正規の文字列から、pack の fingerprint を作る（#335）" },
  "引数": { "manifest": "検証済みの宣言" },
  "戻り値": { "string": "fnv1a64:<16桁>" }
}
*/
[[nodiscard]] std::string compute_pack_fingerprint(const ModelPackManifest& manifest);

}  // namespace kadoka::othello
