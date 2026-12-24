#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <ostream>
#include <string>
#include <vector>

#include "kadoka_othello/slime_memory.hpp"
#include "kadoka_othello/slime_recall.hpp"

namespace kadoka::othello::slime {

// スライムの記憶の専用 benchmark と調整 gate（#146）。学習 loss ではなく、記憶の命中・想起遅延・忘却・設定の保持で判定する。

/*
{
  "責務": { "MemoryProbeConfig": "記憶の probe suite の設定。同じ設定からは同じ報告になる（再現性の入力であり、報告の metadata になる）" },
  "フィールド": {
    "node_count": "魔素ノードの総数（usable_mana_ratio を掛けた後の値を渡す）",
    "seed": "記憶表の配置用の乱数の種",
    "probes": "観測の件数。0 なら観測が空の報告になる",
    "timing": "想起の定数（基礎の遅れ・信号の遅れ・1手あたり想起時間の上限）。ablation の対象"
  }
}
*/
struct MemoryProbeConfig {
    std::size_t node_count{128};
    std::uint64_t seed{17};
    std::size_t probes{20};
    RecallTiming timing{};
};

/*
{
  "責務": { "MemoryProbeSample": "1局面の想起の観測結果。benchmark の入力1件" },
  "フィールド": {
    "hit": "同じ局面の記憶が期限内に想起できたか",
    "exact_hit": "想起した記憶が、局面と指し手の両方とも一致したか",
    "teacher_move_first": "最初に届いた記憶の指し手が教師の指し手と一致したか",
    "recall_ticks": "想起に要した仮想時間（想起できた時だけ意味を持つ）",
    "timeout": "記憶はあるが期限内に届かなかったか"
  }
}
*/
struct MemoryProbeSample {
    bool hit{false};
    bool exact_hit{false};
    bool teacher_move_first{false};
    std::uint64_t recall_ticks{0};
    bool timeout{false};
};

/*
{
  "責務": { "MemoryBenchmarkReport": "記憶の benchmark の集計結果。割合は件数0のとき 0" },
  "フィールド": {
    "probes": "観測件数",
    "memory_hit_rate": "想起の命中率",
    "exact_pattern_hit_rate": "局面と指し手が完全一致した想起の割合",
    "first_arrival_teacher_rate": "最初に届いた指し手が教師と一致した割合",
    "latency_mean": "想起時間の平均（tick）",
    "latency_p50": "想起時間の中央値（tick）",
    "latency_p95": "想起時間の95パーセンタイル（tick、最近傍順位）",
    "timeout_miss_rate": "期限切れで想起できなかった割合",
    "path_length_histogram": "経路長ごとの記憶件数（store の検査結果）",
    "collisions": "衝突の累計",
    "forgets": "忘却の累計",
    "live_memory_count": "残っている記憶の件数",
    "usable_mana_ratio": "総魔素量に対して使用中の魔素の割合"
  }
}
*/
struct MemoryBenchmarkReport {
    std::size_t probes{0};
    double memory_hit_rate{0.0};
    double exact_pattern_hit_rate{0.0};
    double first_arrival_teacher_rate{0.0};
    double latency_mean{0.0};
    std::uint64_t latency_p50{0};
    std::uint64_t latency_p95{0};
    double timeout_miss_rate{0.0};
    std::map<std::size_t, std::size_t> path_length_histogram;
    std::uint64_t collisions{0};
    std::uint64_t forgets{0};
    std::size_t live_memory_count{0};
    double usable_mana_ratio{0.0};
};

/*
{
  "責務": { "summarize_memory_benchmark": "観測結果と記憶表の検査結果から、benchmark の報告を作る" },
  "処理": [
    "命中・完全一致・教師一致・期限切れの割合を件数で割る",
    "想起時間の平均と、最近傍順位による中央値・95パーセンタイルを求める",
    "記憶表の検査結果（経路長・衝突・忘却・使用率）を写す"
  ],
  "引数": {
    "samples": "観測結果の一覧",
    "metrics": "記憶表の検査結果（inspect_slime_memory の戻り値）"
  },
  "戻り値": { "MemoryBenchmarkReport": "集計結果" },
  "補足": ["同じ入力からは必ず同じ報告になる（乱数や時計を読まない）"]
}
*/
[[nodiscard]] MemoryBenchmarkReport summarize_memory_benchmark(
    const std::vector<MemoryProbeSample>& samples,
    const SlimeMemoryMetrics& metrics);

/*
{
  "責務": { "run_memory_probe_suite": "固定の合成局面で記憶表を作り、既知局面と未知局面の想起を観測して報告を作る（学習データは使わない）" },
  "処理": [
    "8x8 の固定局面の合法手を、教師の記憶として config.node_count の記憶表に入れる",
    "4回に1回は記憶の無い未知局面を問い合わせ、残りは既知局面を問い合わせる",
    "各問い合わせの結果を観測にし、記憶表の検査結果と合わせて集計する"
  ],
  "引数": { "config": "probe suite の設定" },
  "戻り値": { "MemoryBenchmarkReport": "集計結果" },
  "エラー": { "std::invalid_argument": "node_count が0（記憶表の作成に失敗した時）" },
  "補足": ["同じ config からは必ず同じ報告になる（乱数は seed から作る記憶表だけが使う）"]
}
*/
[[nodiscard]] MemoryBenchmarkReport run_memory_probe_suite(const MemoryProbeConfig& config);

/*
{
  "責務": { "write_memory_benchmark_json": "probe suite の設定と報告を、決定的な書式の JSON で書く（metadata の保存）" },
  "処理": [
    "schema の版、設定（node_count・seed・probes・想起の定数）、報告の順に書く",
    "小数は固定の桁数（6桁）にし、同じ入力なら同じバイト列にする",
    "経路長の分布は経路長の昇順のキーにする"
  ],
  "引数": {
    "out": "書き出し先",
    "config": "probe suite の設定（metadata）",
    "report": "集計結果"
  },
  "副作用": { "out": "書き込む。出力の書式フラグは呼び出し前の値に戻す" }
}
*/
void write_memory_benchmark_json(
    std::ostream& out,
    const MemoryProbeConfig& config,
    const MemoryBenchmarkReport& report);

/*
{
  "責務": { "TuningCandidate":"調整候補の設定と、設定保持 gate に必要な観測。Candidate の審査の入力" },
  "フィールド": {
    "parameters": "変えたパラメータ名の一覧（許可された名前だけ認める）",
    "uses_deeper_search": "深い探索を追加したか",
    "adds_value_or_policy_model": "value / policy の評価モデルを Runtime へ追加したか",
    "runtime_infers_symmetry": "Runtime が対称性を推論しているか",
    "used_mana": "使用中の魔素の数",
    "node_count": "総魔素量",
    "forgetting_observed": "容量が小さい時に忘却が起き、古い記憶の経路が伸びる（忘却が機能している）か",
    "unknown_position_weak": "未知局面で弱いフォールバックに落ちる割合が、設定された下限以上か",
    "unknown_position_fallback_rate": "未知局面での弱いフォールバックの割合（0 から 1）"
  }
}
*/
struct TuningCandidate {
    std::vector<std::string> parameters;
    bool uses_deeper_search{false};
    bool adds_value_or_policy_model{false};
    bool runtime_infers_symmetry{false};
    std::size_t used_mana{0};
    std::size_t node_count{0};
    bool forgetting_observed{true};
    double unknown_position_fallback_rate{1.0};
};

/*
{
  "責務": { "SettingGateVerdict": "設定保持 gate の判定結果。違反の理由を全て持つ" },
  "フィールド": {
    "passed": "全ての条件を満たしたか",
    "violations": "満たさなかった条件の説明の一覧"
  }
}
*/
struct SettingGateVerdict {
    bool passed{false};
    std::vector<std::string> violations;
};

/*
{
  "責務": { "evaluate_setting_gate": "調整候補がスライムの設定（世界観）を保っているか判定する" },
  "処理": [
    "深い探索・value/policy モデル・Runtime の対称性推論が無いことを確かめる",
    "使用中の魔素が総魔素量を超えないことを確かめる",
    "忘却が機能していることを確かめる",
    "未知局面での弱さを保つ（弱いフォールバックの割合が 0.5 以上）ことを確かめる",
    "変えたパラメータが許可された名前だけであることを確かめる"
  ],
  "引数": { "candidate": "調整候補" },
  "戻り値": { "SettingGateVerdict": "判定結果と違反の一覧" }
}
*/
[[nodiscard]] SettingGateVerdict evaluate_setting_gate(const TuningCandidate& candidate);

/*
{
  "責務": { "is_allowed_tuning_parameter": "変えてよいパラメータ名か調べる" },
  "引数": { "name": "パラメータ名" },
  "戻り値": { "bool": "世界設定で可変と認める名前なら true（usable_mana_ratio, initial_path_length, signal_delay, thinking_budget, replay_schedule, teacher_self_ratio, symmetry_multiplier）" }
}
*/
[[nodiscard]] bool is_allowed_tuning_parameter(const std::string& name);

/*
{
  "責務": { "StrengthVerdict": "同条件の baseline との比較の判定。勝率と教師の想起率の改善を見る" },
  "フィールド": {
    "wins_significant": "勝率が baseline より有意に高いか（符号検定の z が閾値以上）",
    "recall_significant": "教師の想起率が baseline より有意に高いか（2比率の z が閾値以上）",
    "z_win": "符号検定の z（勝ち負けの決着局のみ）",
    "z_recall": "2比率の z"
  }
}
*/
struct StrengthVerdict {
    bool wins_significant{false};
    bool recall_significant{false};
    double z_win{0.0};
    double z_recall{0.0};
};

/*
{
  "責務": { "evaluate_against_baseline": "候補と baseline の勝敗と教師の想起の差を、有意かどうか判定する" },
  "処理": [
    "候補の勝ち負けの決着局で符号検定の z を求める（(勝-負)/√(勝+負)）",
    "教師の想起の件数から2比率の z を求める",
    "閾値（既定 2）以上なら有意とする"
  ],
  "引数": {
    "candidate_wins": "候補の勝ち数（baseline と対局した集計）",
    "candidate_losses": "候補の負け数（引き分けは含めない）",
    "candidate_recall_hits": "候補の教師手の想起の成功数",
    "baseline_recall_hits": "baseline の教師手の想起の成功数",
    "recall_trials": "想起の試行数（両者とも同じ）"
  },
  "戻り値": { "StrengthVerdict": "判定結果" },
  "エラー": { "std::invalid_argument": "試行数が0" }
}
*/
[[nodiscard]] StrengthVerdict evaluate_against_baseline(
    std::size_t candidate_wins,
    std::size_t candidate_losses,
    std::size_t candidate_recall_hits,
    std::size_t baseline_recall_hits,
    std::size_t recall_trials);

}  // namespace kadoka::othello::slime
