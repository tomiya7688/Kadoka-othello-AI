#pragma once

#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace kadoka::othello {

// AI の1つの実体の段階。Created → Ready ⇄ InMatch → Released の順だけに進む（#409）
enum class AIInstancePhase : std::uint8_t {
    Created,
    Ready,
    InMatch,
    Released,
};

/*
{
  "責務": { "AIStateToken": "対局の1回分（epoch）に限って有効な、AI の状態への参照（#409）" },
  "フィールド": {
    "instance_id": "AI の実体の識別名",
    "epoch": "対局の番号。前の対局の token は、次の対局では無効になる"
  }
}
*/
struct AIStateToken {
    std::string instance_id;
    std::uint64_t epoch{0};
};

/*
{
  "責務": { "AIInstanceLifecycle": "AI の実体を対局の単位で管理し、対局をまたいで状態が漏れないようにする（#409）" },
  "処理": [
    "start_match で対局を始め、epoch を進める。対局の seed を記録する",
    "end_match で対局を終える。対局中に出した token は、以後すべて無効になる",
    "release で実体を解放する。対局中の解放は拒否する（先に end_match する）"
  ],
  "補足": ["状態の再利用は対局の境界でだけ許す。同じ実体を次の対局で使っても、前の対局の token は使えない"]
}
*/
class AIInstanceLifecycle {
public:
    /*
    {
      "責務": { "AIInstanceLifecycle 初期化": "識別名を持つ実体を Created で作る" },
      "引数": { "instance_id": "AI の実体の識別名（空は不可）" },
      "エラー": { "invalid_argument": "識別名が空の時" }
    }
    */
    explicit AIInstanceLifecycle(std::string instance_id);

    /*
    {
      "責務": { "start_match": "対局を始める（Created か Ready の時だけ）（#409）" },
      "処理": ["epoch を 1 進め、対局の seed を記録して InMatch にする"],
      "引数": { "match_seed": "この対局の seed（対局の再現に使う）" },
      "エラー": { "invalid_argument": "対局中・解放済みの時" }
    }
    */
    void start_match(std::uint64_t match_seed);

    /*
    {
      "責務": { "end_match": "対局を終え、状態を対局の外へ戻す（InMatch の時だけ）（#409）" },
      "処理": ["seed を消して Ready にする。以後、この対局の token は使えない"],
      "エラー": { "invalid_argument": "対局中でない時" }
    }
    */
    void end_match();

    /*
    {
      "責務": { "release": "実体を解放する。対局中は拒否する（#409）" },
      "エラー": { "invalid_argument": "対局中、または既に解放されている時" }
    }
    */
    void release();

    /*
    {
      "責務": { "issue_token": "今の対局の状態の token を作る（InMatch の時だけ）（#409）" },
      "戻り値": { "AIStateToken": "今の対局の token" },
      "エラー": { "invalid_argument": "対局中でない時" }
    }
    */
    [[nodiscard]] AIStateToken issue_token() const;

    /*
    {
      "責務": { "require_current": "token が今の対局のものかを確かめる（#409）" },
      "処理": ["対局中で、token の実体と epoch が今の対局と一致する時だけ通す"],
      "引数": { "token": "確かめる token" },
      "エラー": { "invalid_argument": "前の対局の token・別の実体の token・対局中でない時" }
    }
    */
    void require_current(const AIStateToken& token) const;

    [[nodiscard]] AIInstancePhase phase() const noexcept { return phase_; }
    [[nodiscard]] std::uint64_t epoch() const noexcept { return epoch_; }
    [[nodiscard]] const std::string& instance_id() const noexcept { return instance_id_; }
    [[nodiscard]] std::optional<std::uint64_t> match_seed() const noexcept { return match_seed_; }

private:
    std::string instance_id_;
    AIInstancePhase phase_{AIInstancePhase::Created};
    std::uint64_t epoch_{0};
    std::optional<std::uint64_t> match_seed_;
};

/*
{
  "責務": { "check_batch_isolation": "リーグのバッチの中で、AI の実体が1つずつ別々であることを確かめる（#409）" },
  "処理": [
    "識別名が空の実体が無いこと",
    "同じ識別名の実体が2つ無いこと（同じ実体を2つの対局で共有すると、状態が漏れるため）"
  ],
  "引数": { "instances": "バッチに入れる AI の実体の並び" },
  "エラー": { "invalid_argument": "識別名が重複する、または空の実体がある時" }
}
*/
void check_batch_isolation(const std::vector<AIInstanceLifecycle>& instances);

/*
{
  "責務": { "match_rng": "対局の中で使う乱数の流れを、対局の seed と実体・epoch から作る。同じ対局は同じ流れ、別の対局は別の流れになる（#409・match-local RNG）" },
  "処理": [
    "lifecycle が対局中であることを確かめる（対局の外では作らない）",
    "seed_context の導出（対局の seed・実体の識別名・epoch）から seed を作り、その seed で乱数を作る"
  ],
  "引数": { "lifecycle": "対局中の AI の実体" },
  "戻り値": { "mt19937_64": "この対局の乱数の流れ" },
  "エラー": { "invalid_argument": "対局中でない時" }
}
*/
[[nodiscard]] std::mt19937_64 match_rng(const AIInstanceLifecycle& lifecycle);

}  // namespace kadoka::othello
