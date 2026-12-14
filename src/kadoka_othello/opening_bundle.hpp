#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace kadoka::othello::opening_bundle {

// bundle manifest の書式の識別子（#289）
inline constexpr const char* kOpeningBundleManifestFormat = "kadoka.specialized_opening_bundle.v1";

// champion の pointer の書式の識別子（#289）
inline constexpr const char* kBundlePointerFormat = "kadoka.bundle_pointer.v1";

/*
{
  "責務": { "BundleAsset": "bundle に含む 1 つの成果物（book または model）の参照と checksum を保持する（#289）" },
  "フィールド": {
    "file": "bundle ディレクトリ内の相対ファイル名（パス区切りや .. は不可）",
    "checksum": "ファイル内容の sha256（sha256:<64桁>）"
  }
}
*/
struct BundleAsset {
    std::string file;
    std::string checksum;
};

/*
{
  "責務": { "BundleManifest": "Book と fallback model の組を 1 つの配布単位として記述する（#289）" },
  "フィールド": {
    "bundle_id": "bundle の識別子",
    "version": "bundle の版（bundle_id と合わせて不変の単位になる）",
    "code_version": "作ったコードの版",
    "seed_checksum": "seed の定石の checksum（無ければ空）",
    "compatibility_policy": "互換性の方針。初期は exact_book_checksum のみ",
    "book": "Book の成果物",
    "fallback_model": "fallback model の成果物",
    "fallback_book_checksum": "fallback model が学習された時の book の checksum。book の checksum と一致する必要がある"
  }
}
*/
struct BundleManifest {
    std::string bundle_id;
    std::uint64_t version{0};
    std::string code_version;
    std::string seed_checksum;
    std::string compatibility_policy{"exact_book_checksum"};
    BundleAsset book;
    BundleAsset fallback_model;
    std::string fallback_book_checksum;
};

/*
{
  "責務": { "LoadedBundle": "検査を通って読み込めた bundle の内容を保持する（#289）" },
  "フィールド": {
    "manifest": "検査済みの manifest",
    "manifest_fingerprint": "manifest の sha256（champion の pointer と照合する）",
    "book_bytes": "Book の内容（checksum を検査済み）",
    "model_bytes": "fallback model の内容（checksum を検査済み）"
  }
}
*/
struct LoadedBundle {
    BundleManifest manifest;
    std::string manifest_fingerprint;
    std::string book_bytes;
    std::string model_bytes;
};

/*
{
  "責務": { "manifest_to_json": "manifest を kadoka.specialized_opening_bundle.v1 の JSON 文字列にする（#289）" },
  "引数": { "manifest": "manifest" },
  "戻り値": { "string": "JSON 文字列（キーの順序は固定）" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string manifest_to_json(const BundleManifest& manifest);

/*
{
  "責務": { "manifest_fingerprint": "manifest の内容の sha256 を返す。版の文字列ではなく内容で同一性を決める（#289）" },
  "引数": { "manifest": "manifest" },
  "戻り値": { "string": "sha256:<64桁>" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string manifest_fingerprint(const BundleManifest& manifest);

/*
{
  "責務": { "parse_manifest": "manifest の JSON を厳密に読み、形式と値を検査する（#289）" },
  "処理": [
    "format が kadoka.specialized_opening_bundle.v1 であることを確認する",
    "必須の項目と型を確認する。ファイル名にパス区切りや .. が無いことを確かめる",
    "compatibility_policy が exact_book_checksum であることを確認する"
  ],
  "引数": { "text": "JSON 文字列" },
  "戻り値": { "BundleManifest": "検査済みの manifest" },
  "エラー": { "std::invalid_argument": "形式・型・値の不正、未知の版、未知の互換性方針のいずれか" }
}
*/
[[nodiscard]] BundleManifest parse_manifest(std::string_view text);

/*
{
  "責務": { "publish_bundle": "bundle を staging で完全に検査し、合格したものだけ不変の bundle ディレクトリにする（#289）" },
  "処理": [
    "book と model の内容の sha256 を作り、manifest の checksum と一致することを確認する",
    "fallback_book_checksum が book の checksum と一致することを確認する（互換性）",
    "staging ディレクトリに書き出し、load_bundle_dir で読み直して検査する",
    "検査に通ったら bundles/<id>@<version> へ rename する。同じ id@version が既にあれば拒否する（不変）"
  ],
  "引数": {
    "root": "bundle の保存先のルート",
    "manifest": "manifest（checksum は内容から検査する）",
    "book_bytes": "Book の内容",
    "model_bytes": "fallback model の内容"
  },
  "戻り値": { "string": "公開したディレクトリの名前（id@version）" },
  "副作用": "root の下に staging と bundles を作る。champion の pointer は変えない",
  "エラー": { "std::invalid_argument": "検査に失敗（checksum 不一致・非互換・同名の既存）" },
  "補足": ["検査に失敗した時は bundles に何も残らない（partial update の禁止）"]
}
*/
[[nodiscard]] std::string publish_bundle(const std::filesystem::path& root,
                                         const BundleManifest& manifest,
                                         const std::string& book_bytes,
                                         const std::string& model_bytes);

/*
{
  "責務": { "load_bundle_dir": "bundle ディレクトリを読み、manifest・checksum・互換性を全て検査する（fail closed）（#289）" },
  "処理": [
    "manifest を読み、形式を検査する",
    "book と model のファイルを読み、manifest の checksum と一致することを確認する（欠落・改ざんは拒否）",
    "fallback_book_checksum が book の checksum と一致することを確認する（別の book に紐づく model は使わない）"
  ],
  "引数": { "dir": "bundle ディレクトリ" },
  "戻り値": { "LoadedBundle": "検査済みの bundle" },
  "エラー": { "std::invalid_argument": "欠落・checksum 不一致・非互換・形式不正のいずれか" }
}
*/
[[nodiscard]] LoadedBundle load_bundle_dir(const std::filesystem::path& dir);

/*
{
  "責務": { "promote_champion": "検査済みの bundle を champion にする。pointer を atomic に切り替え、旧 pointer を履歴に残す（#289）" },
  "処理": [
    "bundles/<id>@<version> を load_bundle_dir で検査する。失敗なら pointer を変えない",
    "現在の pointer があれば履歴に追加する（履歴も atomic に書く）",
    "champion.json を一時ファイルに書き、rename で差し替える"
  ],
  "引数": { "root": "保存先のルート", "bundle_name": "id@version" },
  "戻り値": { "なし": "" },
  "副作用": "champion.json と history.json を更新する",
  "エラー": { "std::invalid_argument": "bundle が存在しない・検査に失敗する時" }
}
*/
void promote_champion(const std::filesystem::path& root, const std::string& bundle_name);

/*
{
  "責務": { "load_champion": "champion の pointer を読み、対応する bundle を検査して返す。silent fallback はしない（#289）" },
  "処理": [
    "champion.json を読む。無ければ例外",
    "pointer の bundle を load_bundle_dir で検査する",
    "manifest の fingerprint が pointer と一致することを確認する（入れ替えの検出）"
  ],
  "引数": { "root": "保存先のルート" },
  "戻り値": { "LoadedBundle": "champion の bundle" },
  "エラー": { "std::invalid_argument": "pointer が無い・bundle が壊れている・fingerprint が違う時" }
}
*/
[[nodiscard]] LoadedBundle load_champion(const std::filesystem::path& root);

/*
{
  "責務": { "rollback_champion": "履歴の直前の champion に戻す（pointer を atomic に戻す）（#289）" },
  "処理": [
    "履歴の最後の pointer を取り、その bundle を検査する。失敗なら何も変えない",
    "現在の pointer を捨て、champion.json を差し替える。履歴から取り除いたものを反映する"
  ],
  "引数": { "root": "保存先のルート" },
  "戻り値": { "なし": "" },
  "副作用": "champion.json と history.json を更新する",
  "エラー": { "std::invalid_argument": "履歴が空、または戻し先の bundle が検査に通らない時" }
}
*/
void rollback_champion(const std::filesystem::path& root);

}  // namespace kadoka::othello::opening_bundle
