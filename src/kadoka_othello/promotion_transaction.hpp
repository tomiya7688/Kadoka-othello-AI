#pragma once

#include <string>
#include <vector>

#include "kadoka_othello/artifact_envelope.hpp"

namespace kadoka::othello {

// 昇格の段階。Idle → Prepared → Committed か Aborted の一方向だけに進む（#398）
enum class PromotionPhase {
    Idle,
    Prepared,
    Committed,
    Aborted,
};

/*
{
  "責務": { "PromotionTransaction": "チャンピオンの切り替えを2相で行う。準備の検査を通ったものだけを確定でき、確定の前は現在のチャンピオンを変えない（#398）" },
  "処理": [
    "prepare: 判定の系譜が必要な種類を持ち、昇格対象が評価した候補と一致することを確かめて Prepared にする",
    "commit: Prepared の時だけ、チャンピオンを候補に切り替えて Committed にする",
    "abort: Prepared の時だけ、チャンピオンを変えずに Aborted にする"
  ],
  "補足": ["二重の commit・準備の無い commit・終わった取引の再利用は拒否する。チャンピオンの切り替えは commit の中だけで行う"]
}
*/
class PromotionTransaction {
public:
    /*
    {
      "責務": { "PromotionTransaction 初期化": "現在のチャンピオンの fingerprint を持って Idle で始める" },
      "引数": { "champion": "現在のチャンピオンの fingerprint（空は不可）" },
      "エラー": { "invalid_argument": "チャンピオンが空の時" }
    }
    */
    explicit PromotionTransaction(std::string champion);

    /*
    {
      "責務": { "prepare": "判定の系譜を検査し、候補の昇格を準備する（#398）" },
      "処理": [
        "phase が Idle の時だけ始める（終わった取引や準備済みの取引は拒否する）",
        "envelopes の中の decision から系譜をたどり、required の種類が揃うか確かめる",
        "candidate が判定で評価したモデルであることを check_promotion_target で確かめる"
      ],
      "引数": {
        "envelopes": "判定と系譜の集合",
        "decision_fingerprint": "昇格判定の fingerprint",
        "candidate_fingerprint": "昇格させるモデルの fingerprint",
        "required": "系譜に必要な種類"
      },
      "副作用": "成功すると phase を Prepared にし、候補を保持する",
      "エラー": { "invalid_argument": "phase が Idle でない、系譜が不完全、または候補が判定と一致しない時（phase は変えない）" }
    }
    */
    void prepare(
        const std::vector<ArtifactEnvelope>& envelopes,
        const std::string& decision_fingerprint,
        const std::string& candidate_fingerprint,
        const std::vector<ArtifactType>& required);

    /*
    {
      "責務": { "commit": "準備済みの候補をチャンピオンにする。この関数だけがチャンピオンを変える（#398）" },
      "処理": ["phase が Prepared の時だけ、候補をチャンピオンにし Committed にする"],
      "副作用": "チャンピオンを候補に切り替える",
      "エラー": { "invalid_argument": "phase が Prepared でない時（チャンピオンは変えない）" }
    }
    */
    void commit();

    /*
    {
      "責務": { "abort": "準備済みの昇格を取り消す。チャンピオンは変えない（#398）" },
      "処理": ["phase が Prepared の時だけ Aborted にする"],
      "エラー": { "invalid_argument": "phase が Prepared でない時" }
    }
    */
    void abort();

    /*
    {
      "責務": { "champion": "現在のチャンピオンの fingerprint を返す" },
      "戻り値": { "string": "確定したチャンピオン。取引が確定するまでは変わらない" }
    }
    */
    [[nodiscard]] const std::string& champion() const noexcept { return champion_; }

    /*
    {
      "責務": { "phase": "取引の現在の段階を返す" },
      "戻り値": { "PromotionPhase": "Idle・Prepared・Committed・Aborted のいずれか" }
    }
    */
    [[nodiscard]] PromotionPhase phase() const noexcept { return phase_; }

private:
    std::string champion_;
    std::string candidate_;
    PromotionPhase phase_{PromotionPhase::Idle};
};

/*
{
  "責務": { "store_champion_atomically": "チャンピオンの fingerprint を、一時ファイルへ書いてから置き換える（#398）" },
  "処理": [
    "{format: kadoka.champion.v1, champion: ...} を <path>.tmp へ書き、閉じてから <path> へ名前を変える",
    "途中で止まっても、<path> は古い内容か新しい内容のどちらかになる（書きかけの内容は見えない）"
  ],
  "引数": {
    "path": "保存先のファイル",
    "champion": "保存する fingerprint（fnv1a64:<16桁>）"
  },
  "副作用": "<path> を置き換える",
  "エラー": { "invalid_argument": "fingerprint の形式が正しくない時（書き換えない）", "runtime_error": "書き込みや名前の変更に失敗した時" }
}
*/
void store_champion_atomically(const std::string& path, const std::string& champion);

/*
{
  "責務": { "load_champion": "store_champion_atomically が書いたチャンピオンを読み、形式を確かめる（#398）" },
  "引数": { "path": "読み込むファイル" },
  "戻り値": { "string": "チャンピオンの fingerprint" },
  "エラー": { "runtime_error": "ファイルが無い・形式が違う・fingerprint が不正な時" }
}
*/
[[nodiscard]] std::string load_champion(const std::string& path);

/*
{
  "責務": { "recover_champion_store": "保存が途中で止まった後の残りを片付け、確定しているチャンピオンを返す（#398）" },
  "処理": [
    "<path>.tmp が残っていれば、名前の変更（確定）が行われなかったと見て削除する。古い内容が有効のまま残る",
    "<path> を load_champion で読み、その fingerprint を返す"
  ],
  "引数": { "path": "チャンピオンの保存先" },
  "戻り値": { "string": "確定しているチャンピオンの fingerprint" },
  "副作用": "残った一時ファイルを削除する",
  "エラー": { "runtime_error": "保存先が無い・形式が違う時（一時ファイルは削除しない）" }
}
*/
[[nodiscard]] std::string recover_champion_store(const std::string& path);

/*
{
  "責務": { "compare_and_swap_champion": "保存されているチャンピオンが expected と同じ時だけ、next へ置き換える（楽観的な排他・#410）" },
  "処理": [
    "保存されている値を load_champion で読む",
    "expected と違えば、何も書かずに拒否する（古い読み取りに基づく上書きを防ぐ）",
    "一致した時は store_champion_atomically で next を保存する"
  ],
  "引数": {
    "path": "保存先",
    "expected": "読んだ時点のチャンピオン",
    "next": "置き換える新しいチャンピオン"
  },
  "副作用": "一致した時だけ保存先を置き換える",
  "エラー": { "runtime_error": "保存されている値が expected と違う時（何も書かない）" }
}
*/
void compare_and_swap_champion(const std::string& path, const std::string& expected, const std::string& next);

/*
{
  "責務": { "ChampionLock": "チャンピオンの保存先に対する排他の鍵。保持している間、別の昇格は始められない（#398・複数プロセス）" },
  "処理": [
    "取得は <path>.lock を新規に作ることで行う（既にあれば取得できない）",
    "破棄の時に鍵のファイルを消す。取得できなかった時は例外にする"
  ],
  "補足": ["鍵のファイルが残った時（プロセスが落ちた時）は、人が確認して消す。自動では奪わない"]
}
*/
class ChampionLock {
public:
    /*
    {
      "責務": { "ChampionLock 取得": "保存先の鍵を取る" },
      "引数": { "path": "チャンピオンの保存先（鍵は path.lock になる）" },
      "エラー": { "runtime_error": "既に別の保持者が鍵を持つ時" }
    }
    */
    explicit ChampionLock(const std::string& path);
    ~ChampionLock();
    ChampionLock(const ChampionLock&) = delete;
    ChampionLock& operator=(const ChampionLock&) = delete;

private:
    std::string lock_path_;
};

}  // namespace kadoka::othello
