#pragma once

#include <map>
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
    [[nodiscard]] std::vector<std::string> retained_fingerprints() const;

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
    std::map<std::string, std::string> aliases_;
    std::map<std::string, std::vector<std::string>> history_;
};

}  // namespace kadoka::othello
