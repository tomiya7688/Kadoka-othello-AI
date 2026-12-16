#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

#include "kadoka_othello/search_budget.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "TimeControlMode": "対局の時間制御の方式を表す" },
  "処理": [
    "Unlimited は無制限、PerMove は一手時間制、Bank は持ち時間制を表す"
  ]
}
*/
enum class TimeControlMode : std::uint8_t {
    Unlimited,
    PerMove,
    Bank,
};

/*
{
  "責務": { "TimeoutPolicy": "時間を超過した時の扱いを表す" },
  "処理": [
    "Loss は超過した側を時間切れ負けにする",
    "AutoMove は Core が決めた合法手で打ち切って対局を続ける"
  ],
  "補足": ["この単位では扱いの種別を返すだけで、対局の進行への組み込みは行わない"]
}
*/
enum class TimeoutPolicy : std::uint8_t {
    Loss,
    AutoMove,
};

/*
{
  "責務": { "TimeControl": "対局の時間制御の設定（方式・上限・超過時の扱い）を保持する" },
  "フィールド": {
    "mode": "方式。無制限なら上限は使わない",
    "move_limit_ms": "一手時間制の1手の上限（ミリ秒）。PerMove の時だけ意味を持つ",
    "bank_ms": "持ち時間制の対局者ごとの持ち時間（ミリ秒）。Bank の時だけ意味を持つ",
    "on_timeout": "超過時の扱い。既定は Loss"
  },
  "補足": [
    "make_time_control で作ると不正な組み合わせを拒否できる。直接組み立てた値は validate_time_control で検査する"
  ]
}
*/
struct TimeControl {
    TimeControlMode mode{TimeControlMode::Unlimited};
    std::uint64_t move_limit_ms{0};
    std::uint64_t bank_ms{0};
    TimeoutPolicy on_timeout{TimeoutPolicy::Loss};
};

/*
{
  "責務": { "validate_time_control": "TimeControl の設定が契約を満たすかを検査する" },
  "処理": [
    "PerMove は move_limit_ms が 1 以上、かつ bank_ms が 0 であることを求める",
    "Bank は bank_ms が 1 以上、かつ move_limit_ms が 0 であることを求める",
    "Unlimited は両方とも 0 であることを求める（2つの方式は同時に使えない）"
  ],
  "引数": { "control": "検査する設定" },
  "戻り値": "契約を満たせば空。違反があれば理由の文字列",
  "副作用": "なし"
}
*/
std::optional<std::string_view> validate_time_control(const TimeControl& control) noexcept;

/*
{
  "責務": { "make_time_control": "方式の指定から TimeControl を作る。不正な組み合わせは拒否する" },
  "処理": [
    "0 と未指定は同じ『指定なし』として扱う（既存の time_budget = 0 の規約）",
    "両方とも指定なしなら無制限にする",
    "move_limit_ms だけが指定されたら一手時間制、bank_ms だけなら持ち時間制にする",
    "両方が指定されたら拒否する"
  ],
  "引数": { "move_limit_ms": "1手の上限", "bank_ms": "持ち時間", "on_timeout": "超過時の扱い" },
  "戻り値": "作った TimeControl",
  "エラー": "std::invalid_argument（両方が指定された時）",
  "副作用": "なし"
}
*/
TimeControl make_time_control(
    std::optional<std::uint64_t> move_limit_ms,
    std::optional<std::uint64_t> bank_ms,
    TimeoutPolicy on_timeout = TimeoutPolicy::Loss);

/*
{
  "責務": { "parse_time_control_spec": "CLI の時間制御の指定文字列（key=value のカンマ区切り）を TimeControl に変換する純粋関数" },
  "処理": [
    "キーは move（一手時間制の上限、ミリ秒）、bank（持ち時間、ミリ秒）、policy（loss か auto_move、既定は loss）",
    "値は 0 以上の10進数字だけを受ける（符号・空白・小数を拒否）",
    "make_time_control に渡すので、0 は『指定なし』として扱う",
    "move と bank の同時指定は、値が 0 でも拒否する"
  ],
  "引数": { "spec": "指定文字列。例: move=500,policy=auto_move。無制限の表記 '-' や省略は呼び出し側（CLI）で扱う" },
  "戻り値": "作った TimeControl",
  "エラー": "std::invalid_argument（空文字、空キー、未知のキー、重複キー、数値でない値、負の値、桁あふれ、不明な policy、move と bank の同時指定）",
  "副作用": "なし"
}
*/
TimeControl parse_time_control_spec(std::string_view spec);

/*
{
  "責務": { "TimeControlSnapshot": "ある手番の時間制御の状態（AIInput に載せる）を保持する" },
  "フィールド": {
    "mode": "方式",
    "remaining_ms": "その手番が使える時間（ミリ秒）。一手時間制は1手の上限、持ち時間制は残りの持ち時間。無制限は空",
    "decision_deadline": "決定期限（monotonic clock 上の時刻）。無制限は空",
    "on_timeout": "超過時の扱い"
  },
  "補足": ["wall-clock は持たない。期限は実行プロセスの monotonic clock でのみ比較する（#454）"]
}
*/
struct TimeControlSnapshot {
    TimeControlMode mode{TimeControlMode::Unlimited};
    std::optional<std::uint64_t> remaining_ms;
    std::optional<SearchDeadline::Clock::time_point> decision_deadline;
    TimeoutPolicy on_timeout{TimeoutPolicy::Loss};
};

/*
{
  "責務": { "make_time_snapshot": "手番の開始時点の TimeControlSnapshot を作る" },
  "処理": [
    "無制限は期限なし",
    "一手時間制は now + move_limit_ms を期限にする",
    "持ち時間制は now + bank_remaining_ms を期限にする（残り 0 なら期限は now で、すぐ期限切れ）"
  ],
  "引数": { "control": "検査済みの設定", "bank_remaining_ms": "この手番側の残りの持ち時間。持ち時間制以外では使わない", "now": "手番開始時点の monotonic clock の時刻" },
  "戻り値": "スナップショット",
  "副作用": "なし"
}
*/
TimeControlSnapshot make_time_snapshot(
    const TimeControl& control,
    std::uint64_t bank_remaining_ms,
    SearchDeadline::Clock::time_point now) noexcept;

/*
{
  "責務": { "search_deadline_from_snapshot": "スナップショットを探索・外部 AI へ渡す SearchDeadline に変換する" },
  "引数": { "snapshot": "手番の時間制御" },
  "戻り値": "決定期限を持つ SearchDeadline。無制限は期限なし",
  "副作用": "なし"
}
*/
SearchDeadline search_deadline_from_snapshot(const TimeControlSnapshot& snapshot) noexcept;

/*
{
  "責務": { "TimeoutVerdict": "1手の決定時間の判定結果を保持する" },
  "フィールド": {
    "exceeded": "超過したか",
    "policy": "超過した時の扱い。超過していなくても設定の値を入れる",
    "elapsed_ms": "決定にかかった時間（ミリ秒、切り捨て）",
    "bank_remaining_ms": "この手の後の残りの持ち時間。持ち時間制以外は空。超過時と使い切りは 0"
  }
}
*/
struct TimeoutVerdict {
    bool exceeded{false};
    TimeoutPolicy policy{TimeoutPolicy::Loss};
    std::uint64_t elapsed_ms{0};
    std::optional<std::uint64_t> bank_remaining_ms;
};

/*
{
  "責務": { "judge_decision_time": "1手の決定時間が時間制御を超過したかを判定する純粋関数" },
  "処理": [
    "上限（一手時間制は move_limit_ms、持ち時間制は bank_remaining_ms）から期限 started + 上限 を作る",
    "SearchDeadline::is_expired と同じ規約で、now が期限ちょうど以降なら超過とする（>=）",
    "持ち時間制で残りが 0 なら、経過が 0 でも超過とする",
    "無制限は常に超過しない",
    "持ち時間制の残りは、超過しなければ bank_remaining_ms から経過を引く（0 未満にしない）"
  ],
  "引数": { "control": "検査済みの設定", "bank_remaining_ms": "手番開始時の残りの持ち時間", "started": "手番開始時刻", "now": "判定時点の時刻（fake clock を渡せる）" },
  "戻り値": "判定結果",
  "副作用": "なし"
}
*/
TimeoutVerdict judge_decision_time(
    const TimeControl& control,
    std::uint64_t bank_remaining_ms,
    SearchDeadline::Clock::time_point started,
    SearchDeadline::Clock::time_point now) noexcept;

/*
{
  "責務": { "to_string": "時間制御の方式と超過時の扱いを境界用の文字列へ変換する" },
  "戻り値": "unlimited / per_move / bank、loss / auto_move",
  "副作用": "なし"
}
*/
std::string_view to_string(TimeControlMode mode) noexcept;
std::string_view to_string(TimeoutPolicy policy) noexcept;

}  // namespace kadoka::othello
