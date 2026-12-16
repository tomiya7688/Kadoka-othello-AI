#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string_view>

namespace kadoka::othello {

/*
{
  "責務": { "SearchBudget": "探索・モンテカルロが使ってよい作業量の上限を表す" },
  "フィールド": {
    "max_nodes": "探索ノード数の上限。未指定は無制限",
    "max_simulations": "モンテカルロのシミュレーション数の上限。未指定は無制限",
    "max_time_ms": "経過時間の上限（ミリ秒）。未指定は無制限。外部境界では残り時間として渡す"
  },
  "補足": [
    "0 は『その作業を一切行わない』上限を表す。探索側は合法手のfallbackを返す責務を持つ（#454）",
    "壁時計の時刻は保持しない。時刻の判定は SearchDeadline と monotonic clock で行う"
  ]
}
*/
struct SearchBudget {
    std::optional<std::uint64_t> max_nodes;
    std::optional<std::uint64_t> max_simulations;
    std::optional<std::uint64_t> max_time_ms;

    // 全ての上限が未指定（無制限）かどうかを返す
    bool is_unbounded() const noexcept;
};

/*
{
  "責務": { "SearchDeadline": "探索の停止期限と協調的キャンセルの有無を表す" },
  "フィールド": {
    "deadline": "monotonic clock 上の停止時刻。未指定は期限なし",
    "cancelled": "外部から要求されたキャンセルの有無"
  },
  "補足": [
    "時刻は実行プロセスの monotonic clock でのみ比較する。Runtime へ wall-clock を直列化しない",
    "期限の判定は now を引数で受け取る純粋関数で行い、テストでは fake clock を渡す"
  ]
}
*/
struct SearchDeadline {
    using Clock = std::chrono::steady_clock;

    std::optional<Clock::time_point> deadline;
    bool cancelled = false;

    // 期限が now 時点で到達しているかを返す（期限未指定は常に false）
    bool is_expired(Clock::time_point now) const noexcept;
};

/*
{
  "責務": { "CompletionStatus": "探索・モンテカルロが停止した理由を表す" },
  "処理": [
    "Complete は上限に達せず探索が自然に終わったことを表す",
    "それ以外は途中で止まったことを表し、結果を exact/complete として扱ってはならない"
  ]
}
*/
enum class CompletionStatus {
    Complete,
    Deadline,
    NodeLimit,
    SimulationLimit,
    Cancelled,
    Error,
};

/*
{
  "責務": { "SearchWorkCounts": "実際に消費した作業量を表す" },
  "フィールド": {
    "nodes": "探索ノード数",
    "simulations": "モンテカルロのシミュレーション数"
  }
}
*/
struct SearchWorkCounts {
    std::uint64_t nodes = 0;
    std::uint64_t simulations = 0;
};

/*
{
  "責務": { "SearchOutcome": "探索結果の完了状態と作業量をまとめて保持する" },
  "フィールド": {
    "status": "停止理由",
    "completed_depth": "完了した反復の深さ（反復を持たない探索は 0）",
    "work": "消費した作業量"
  },
  "補足": [
    "partial result は status が Complete 以外で表し、is_exact() で exact として扱わない"
  ]
}
*/
struct SearchOutcome {
    CompletionStatus status = CompletionStatus::Complete;
    std::uint32_t completed_depth = 0;
    SearchWorkCounts work;

    // 探索が上限・期限・キャンセルに邪魔されず完了したかを返す
    bool is_exact() const noexcept;
};

/*
{
  "責務": { "decide_completion": "上限・期限・キャンセルと消費量から停止理由を決める" },
  "処理": [
    "優先順位は Cancelled > Deadline > NodeLimit > SimulationLimit > Complete とする",
    "消費量が上限に達した時点で、その上限に対応する停止理由を返す"
  ],
  "引数": {
    "budget": "作業量の上限",
    "deadline": "期限とキャンセルの状態",
    "work": "消費した作業量",
    "now": "判定時点の monotonic clock の時刻"
  },
  "戻り値": "停止理由。上限に達していなければ Complete",
  "副作用": "なし"
}
*/
CompletionStatus decide_completion(
    const SearchBudget& budget,
    const SearchDeadline& deadline,
    const SearchWorkCounts& work,
    SearchDeadline::Clock::time_point now) noexcept;

/*
{
  "責務": { "remaining_time_ms": "期限までの残り時間をミリ秒で返す（外部境界用）" },
  "引数": {
    "deadline": "期限。未指定なら nullopt を返す",
    "now": "判定時点の時刻"
  },
  "戻り値": "残り時間（ミリ秒、切り捨て）。期限を過ぎていれば 0。期限なしは nullopt",
  "副作用": "なし"
}
*/
std::optional<std::uint64_t> remaining_time_ms(
    const std::optional<SearchDeadline::Clock::time_point>& deadline,
    SearchDeadline::Clock::time_point now) noexcept;

/*
{
  "責務": { "remaining_time_for_deadline": "SearchDeadline から外部境界へ渡す残り時間をミリ秒で返す" },
  "処理": ["キャンセル済みは 0", "それ以外は期限つき版と同じ（期限ちょうど・期限後は 0、期限なしは nullopt）"],
  "引数": { "deadline": "期限とキャンセルの状態", "now": "判定時点の時刻" },
  "戻り値": "残り時間（ミリ秒）。無制限は nullopt",
  "副作用": "なし"
}
*/
std::optional<std::uint64_t> remaining_time_for_deadline(
    const SearchDeadline& deadline,
    SearchDeadline::Clock::time_point now) noexcept;

/*
{
  "責務": { "deadline_from_remaining_ms": "外部から受けた残り時間を、この過程の期限に変換する" },
  "引数": {
    "remaining_ms": "残り時間（ミリ秒）",
    "now": "受信時点の monotonic clock の時刻"
  },
  "戻り値": "now + remaining_ms の期限",
  "副作用": "なし",
  "補足": [
    "受信側で必ず自分の monotonic clock に変換する。送信側の時刻は使わない"
  ]
}
*/
SearchDeadline::Clock::time_point deadline_from_remaining_ms(
    std::uint64_t remaining_ms,
    SearchDeadline::Clock::time_point now) noexcept;

/*
{
  "責務": { "to_string": "停止理由を境界用の文字列へ変換する" },
  "引数": { "status": "停止理由" },
  "戻り値": "英字の識別子（例: Complete, Deadline）",
  "副作用": "なし"
}
*/
std::string_view to_string(CompletionStatus status) noexcept;

}  // namespace kadoka::othello
