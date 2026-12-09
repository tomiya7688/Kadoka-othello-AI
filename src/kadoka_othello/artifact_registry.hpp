#pragma once

#include <map>
#include <set>
#include <utility>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/artifact_envelope.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "ArtifactRegistry": "不変の成果物を fingerprint で保持し、役割（champion・candidate など）を fingerprint への別名として切り替える（#397）" },
  "処理": [
    "成果物は一度登録したら変えない。同じ fingerprint の再登録は何もしない",
    "親は登録済みでなければ拒否する（欠けた由来を受けない）",
    "役割（alias）は登録済みの fingerprint だけを指す。切り替えは1回の呼び出しで行い、履歴を残す",
    "rollback は役割を1つ前の fingerprint へ戻す"
  ],
  "補足": ["成果物の内容は fingerprint で決まる。役割は成果物の属性ではなく、登録簿の参照である"]
}
*/
class ArtifactRegistry {
public:
    /*
    {
      "責務": { "add": "成果物を登録する。既に同じ fingerprint があれば何もしない（不変）" },
      "処理": [
        "validate_envelope で形式と fingerprint を確かめる",
        "親の fingerprint が全て登録済みであることを確かめる"
      ],
      "引数": { "envelope": "登録する成果物" },
      "副作用": "未登録なら登録する",
      "エラー": { "invalid_argument": "形式が不正、または親が未登録の時（登録しない）" }
    }
    */
    void add(const ArtifactEnvelope& envelope);

    /*
    {
      "責務": { "get": "fingerprint から登録済みの成果物を返す（履歴の解決に使う）" },
      "エラー": { "invalid_argument": "未登録の fingerprint の時" }
    }
    */
    [[nodiscard]] const ArtifactEnvelope& get(const std::string& fingerprint) const;

    [[nodiscard]] bool contains(const std::string& fingerprint) const noexcept;

    /*
    {
      "責務": { "set_alias": "役割（例: champion）を、登録済みの fingerprint へ切り替える（#397）" },
      "処理": [
        "fingerprint が登録済みであることを確かめる",
        "現在の指す先を履歴に残してから、新しい指す先に変える"
      ],
      "引数": {
        "role": "役割の名前（空は不可）",
        "fingerprint": "切り替え先の fingerprint"
      },
      "副作用": "役割の指す先と履歴を変える",
      "エラー": { "invalid_argument": "役割が空、または fingerprint が未登録の時（変えない）" }
    }
    */
    void set_alias(const std::string& role, const std::string& fingerprint);

    /*
    {
      "責務": { "set_aliases": "複数の役割（例: モデルと定石）を、1回の呼び出しで全部切り替える。一部だけの切り替えはしない（#398・バンドル昇格）" },
      "処理": [
        "全ての役割の名前と fingerprint を、先に検査する（どれか1つでも不正なら、何も変えない）",
        "検査を通ったら、全ての役割を切り替え、それぞれの履歴に残す"
      ],
      "引数": { "changes": "役割と切り替え先 fingerprint の組。同じ役割は1回だけ" },
      "副作用": "全部が通った時だけ、全ての役割を切り替える",
      "エラー": { "invalid_argument": "役割が空、fingerprint が未登録、役割が重複する時（何も変えない）" }
    }
    */
    void set_aliases(const std::vector<std::pair<std::string, std::string>>& changes);

    /*
    {
      "責務": { "alias": "役割が今指す fingerprint を返す" },
      "エラー": { "invalid_argument": "役割が未設定の時" }
    }
    */
    [[nodiscard]] const std::string& alias(const std::string& role) const;

    /*
    {
      "責務": { "rollback_alias": "役割を1つ前に指していた fingerprint へ戻す（#397）" },
      "処理": ["履歴から直前の指す先を取り出して戻す。戻した分は履歴から消す"],
      "エラー": { "invalid_argument": "戻す先の履歴が無い時（変えない）" }
    }
    */
    void rollback_alias(const std::string& role);

    /*
    {
      "責務": { "retained_fingerprints": "役割が指す成果物と、その系譜の全て（保持すべき fingerprint）を返す（#431 の保持方針）" },
      "戻り値": { "vector<string>": "保持する fingerprint。役割の指す先が無い時は空" }
    }
    */
    /*
    {
      "責務": { "pin": "成果物を保持対象として固定する（保持の種類・#431）。登録済みの fingerprint だけ" },
      "エラー": { "invalid_argument": "未登録の fingerprint の時" }
    }
    */
    void pin(const std::string& fingerprint);

    /*
    {
      "責務": { "retained_fingerprints": "保持すべき fingerprint を返す。役割の現在の先、役割の巻き戻し先（履歴）、固定（pin）と、その系譜" },
      "補足": ["巻き戻し先を保持するのは、rollback_alias が必ず成功するため"]
    }
    */
    [[nodiscard]] std::vector<std::string> retained_fingerprints() const;

    // 保存用の読み出し。役割は名前順、成果物は登録の順（親が先）で返す
    [[nodiscard]] std::vector<std::pair<std::string, std::string>> aliases_for_snapshot() const;
    [[nodiscard]] std::vector<ArtifactEnvelope> envelopes_in_order() const;

    /*
    {
      "責務": { "collect": "保持されていない成果物だけを登録簿から消す（削除方針・#397・#431）" },
      "処理": [
        "役割が指す成果物と、その系譜は消さない",
        "候補のうち、保持されないものだけを消す。候補でない成果物は消さない",
        "消した fingerprint を返す。消した成果物を親に持つ成果物は無い（系譜は保持の中にある）"
      ],
      "引数": { "candidates": "消してよいかを判断する fingerprint の並び" },
      "副作用": "保持されない候補を登録簿から消す",
      "戻り値": { "vector<string>": "実際に消した fingerprint" },
      "エラー": { "invalid_argument": "候補が登録されていない時（何も消さない）" }
    }
    */
    std::vector<std::string> collect(const std::vector<std::string>& candidates);

private:
    std::map<std::string, ArtifactEnvelope> artifacts_;
    std::vector<std::string> order_;
    std::set<std::string> pinned_;
    std::map<std::string, std::string> aliases_;
    std::map<std::string, std::vector<std::string>> history_;
};

/*
{
  "責務": { "registry_snapshot_text": "登録簿の成果物と役割を、1行ずつの記録（JSON）にする。読み直しで照合できる（#397・永続化）" },
  "処理": [
    "1 行目は役割（alias）の一覧、以降は成果物の記録（artifact_metadata_json）を、登録の順（親が先）に書く",
    "役割の指す先は fingerprint で書く。履歴は書かない（現在の参照だけを保存する）"
  ],
  "引数": { "registry": "保存する登録簿" },
  "戻り値": { "string": "行で区切った記録" }
}
*/
/*
{
  "責務": { "deletion_audit_json": "削除した成果物の記録（監査ログの1行）を作る（#431・deletion audit log）" },
  "処理": [
    "削除の時刻は呼び出し側が渡す（この関数は時計を読まない）。validate_provenance と同じ形（UTC の RFC3339）であることを確かめる",
    "削除した fingerprint と理由を、1行の JSON にする"
  ],
  "引数": {
    "removed": "削除した fingerprint の並び（空は不可）",
    "reason": "削除の理由（空は不可）",
    "at": "削除の時刻（YYYY-MM-DDTHH:MM:SSZ）"
  },
  "戻り値": { "string": "1行の JSON オブジェクト" },
  "エラー": { "invalid_argument": "削除の一覧が空、理由が空、または時刻の形式が違う時" }
}
*/
[[nodiscard]] std::string deletion_audit_json(
    const std::vector<std::string>& removed,
    const std::string& reason,
    const std::string& at);

[[nodiscard]] std::string registry_snapshot_text(const ArtifactRegistry& registry);

/*
{
  "責務": { "load_registry_snapshot": "registry_snapshot_text の記録から登録簿を作り直す。各成果物の内容と親を照合する（#397）" },
  "処理": [
    "各成果物の記録を parse_artifact_record_json で読み、fingerprint の照合を通す",
    "親が先に現れることを確かめて、add で登録する",
    "役割の記録は、登録済みの fingerprint を指す時だけ設定する"
  ],
  "引数": { "text": "registry_snapshot_text が書いた記録" },
  "戻り値": { "ArtifactRegistry": "読み直した登録簿" },
  "エラー": { "invalid_argument": "記録の形式、fingerprint の不一致、親の欠落、未登録の役割の指す先がある時" }
}
*/
[[nodiscard]] ArtifactRegistry load_registry_snapshot(const std::string& text);


}  // namespace kadoka::othello
