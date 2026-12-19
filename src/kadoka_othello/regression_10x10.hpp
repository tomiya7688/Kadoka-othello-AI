#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/league.hpp"
#include "kadoka_othello/league_metrics.hpp"
#include "kadoka_othello/opening_set.hpp"
#include "kadoka_othello/package.hpp"

// 10x10 の 4 family（Evaluate Learning・Simple Learning・Obake Kadoka・Obake Maru）の
// character・strength・performance の regression suite（Issue #317）。
// 対局は League の仕組み（run_league_schedule・Glicko-2・summarize）で行い、開始局面だけを加える。

namespace kadoka::othello {

// 結果 artifact の schema 名
inline constexpr std::string_view kRegressionSchema = "kadoka.10x10_regression.v1";
// suite 自体の版。判定の規則を変えたら上げ、過去の結果と混ぜない
inline constexpr std::size_t kRegressionSuiteVersion = 1;
// benchmark profile の id
inline constexpr std::string_view kProfileSimpleLightweight = "10x10.simple.lightweight.v1";
inline constexpr std::string_view kProfileEvaluateStandard = "10x10.evaluate.standard.v1";
inline constexpr std::string_view kProfileObakeCharacter = "10x10.obake.character.v1";

/*
{
  "責務": { "RegressionFamily": "10x10 の suite が扱う 4 family を表す（#317）" },
  "値": {
    "EvaluateLearning": "Evaluate Learning。10x10 版の package が無いため未対応",
    "SimpleLearning": "Simple Learning（#313〜#316）",
    "ObakeKadoka": "Obake Kadoka",
    "ObakeMaru": "Obake Maru"
  }
}
*/
enum class RegressionFamily { EvaluateLearning, SimpleLearning, ObakeKadoka, ObakeMaru };

/*
{
  "責務": { "regression_family_id": "family の識別名を返す（#317）" },
  "引数": { "family": "family" },
  "戻り値": { "string_view": "kadoka.evaluate_learning など、package の id と同じ綴り" }
}
*/
[[nodiscard]] std::string_view regression_family_id(RegressionFamily family) noexcept;

/*
{
  "責務": { "regression_family_supported": "この環境で suite が評価できる family かを返す（#317）" },
  "引数": { "family": "family" },
  "戻り値": { "bool": "Evaluate Learning だけ false（10x10 版の package が無い）" }
}
*/
[[nodiscard]] bool regression_family_supported(RegressionFamily family) noexcept;

/*
{
  "責務": { "require_regression_family_supported": "未対応の family を評価に使おうとした時に拒否する（#317）" },
  "引数": { "family": "family" },
  "エラー": { "invalid_argument": "family が未対応の時（理由を含める）" },
  "補足": ["Random fallback や推測の代替 AI で埋めない"]
}
*/
void require_regression_family_supported(RegressionFamily family);

/*
{
  "責務": { "GateVerdict": "gate の判定結果を表す（#317）" },
  "値": {
    "Pass": "合格",
    "Fail": "不合格（基準を満たさないことが確かな時）",
    "Undetermined": "未判定（証拠が足りない・入力が無い）。合格として扱わない",
    "Unsupported": "未対応（評価対象が存在しない）。合格として扱わない",
    "NotApplicable": "その検査は今回対象外（check の単位でだけ使い、全体の判定へ影響しない）"
  }
}
*/
enum class GateVerdict { Pass, Fail, Undetermined, Unsupported, NotApplicable };

// 判定結果の名前（pass・fail・undetermined・unsupported・not_applicable）
[[nodiscard]] std::string_view gate_verdict_name(GateVerdict verdict) noexcept;

/*
{
  "責務": { "GateCheck": "gate の 1 つの検査とその結果を表す（#317）" },
  "フィールド": { "name": "検査の名前", "verdict": "判定", "detail": "理由・実測値の短い説明" }
}
*/
struct GateCheck {
    std::string name;
    GateVerdict verdict{GateVerdict::Undetermined};
    std::string detail;
};

/*
{
  "責務": { "GateResult": "gate 全体の判定と検査の一覧を表す（#317）" },
  "フィールド": {
    "verdict": "全体の判定。Unsupported があれば Unsupported、Fail があれば Fail、Undetermined があれば Undetermined、それ以外は Pass",
    "checks": "検査の一覧（実行した順）",
    "reasons": "Pass 以外の検査の名前と詳細（機械可読な理由）"
  }
}
*/
struct GateResult {
    GateVerdict verdict{GateVerdict::Undetermined};
    std::vector<GateCheck> checks;
    std::vector<std::string> reasons;
};

/*
{
  "責務": { "combine_gate_checks": "検査の一覧から全体の判定と理由を作る（#317）" },
  "処理": ["Unsupported > Fail > Undetermined > Pass の順で全体を決め、NotApplicable は無視する", "検査が 1 つも無い時は Undetermined"],
  "引数": { "checks": "検査の一覧" },
  "戻り値": { "GateResult": "全体の判定" }
}
*/
[[nodiscard]] GateResult combine_gate_checks(std::vector<GateCheck> checks);

/*
{
  "責務": { "RegressionProfile": "benchmark profile の固定値を保持する（#317）" },
  "フィールド": {
    "id・version": "profile の識別子と版。値を変えたら版を上げる",
    "min_pairs・max_pairs": "証拠の下限と標準の上限（対 = 同じ開始局面・同じ seed で色を入れ替えた 2 局）",
    "pairs_per_seed": "1 つの seed 集合が持つ対の数（開始局面の数）",
    "z_one_sided": "片側の信頼限界に使う z（1.645 = 片側 95%）",
    "max_rd": "合格に必要な Glicko の RD の上限",
    "holdout_margin": "holdout の score が主評価の score より下がってよい幅",
    "max_model_bytes": "モデルの大きさの上限（Simple Learning は 1 MiB 未満）",
    "max_latency_p95_us": "1 手の思考時間の p95 の絶対上限（マイクロ秒）",
    "max_latency_regression_ratio": "現 Champion の p95 に対する比の上限",
    "max_allocations_per_think": "1 手の動的確保の回数の上限"
  }
}
*/
struct RegressionProfile {
    std::string id;
    std::size_t version{1};
    std::size_t min_pairs{256};
    std::size_t max_pairs{2048};
    std::size_t pairs_per_seed{64};
    double z_one_sided{1.645};
    double max_rd{120.0};
    double holdout_margin{0.10};
    std::uint64_t max_model_bytes{1024 * 1024};
    double max_latency_p95_us{5000.0};
    double max_latency_regression_ratio{1.5};
    std::uint64_t max_allocations_per_think{0};
    // Obake character の帯（Random の rating を基準にした差）。実測から決めた暫定値
    double maru_random_radius{120.0};
    double kadoka_max_above_random{400.0};
    // character の診断の下限・範囲
    double diversity_floor{0.0};
    double kadoka_invalid_per_call_min{0.0};
    double kadoka_invalid_per_call_max{0.0};
    double maru_invalid_per_call_min{0.0};
    double maru_invalid_per_call_max{0.0};
    // character 自身の投了（再試行の上限）の割合の上限
    double character_failure_rate_max{0.0};
};

/*
{
  "責務": { "regression_profile": "profile の id から固定値を返す（#317）" },
  "引数": { "id": "profile の id（10x10.simple.lightweight.v1 など）" },
  "戻り値": { "RegressionProfile": "固定値のコピー" },
  "エラー": { "invalid_argument": "未知の id の時" }
}
*/
[[nodiscard]] RegressionProfile regression_profile(std::string_view id);

/*
{
  "責務": { "OpeningArtifact": "10x10_opening_set_v1 の immutable な成果物を表す（#317）" },
  "フィールド": {
    "set": "開始手順の集合（名前・版・手順）",
    "source_seed": "生成に使った seed",
    "generator": "生成器の識別名と規則",
    "source_model_fingerprints": "生成に使ったモデルの fingerprint。強い側は盤面の位置の重みだけで、モデルは使わないため空",
    "set_fingerprint": "opening_set_fingerprint（fnv1a64）。League の記録の突き合わせに使う",
    "fingerprint": "出所も含めた成果物全体の fingerprint（sha256:<64桁>）。変更したら v2 として別 fingerprint にする"
  }
}
*/
struct OpeningArtifact {
    OpeningSet set;
    std::uint64_t source_seed{};
    std::string generator;
    std::vector<std::string> source_model_fingerprints;
    std::string set_fingerprint;
    std::string fingerprint;
};

/*
{
  "責務": { "generate_opening_artifact_10x10_v1": "10x10_opening_set_v1（64 局面）を固定の seed から決定的に作る（#317）" },
  "処理": [
    "強い側（盤面の位置の重みで選ぶ）とランダムな側を混ぜた手で、ply 4〜12 の局面を作る",
    "パスが必要・終局・合法手が 1 手以下の局面は除く",
    "対称変換（8 通り）で同じになる局面は重複として除く",
    "64 局面になるまで続ける"
  ],
  "戻り値": { "OpeningArtifact": "成果物。同じ実装なら常に同じ内容と fingerprint" },
  "エラー": { "runtime_error": "試行の上限内に 64 局面を集められなかった時" }
}
*/
[[nodiscard]] OpeningArtifact generate_opening_artifact_10x10_v1();

/*
{
  "責務": { "opening_artifact_json": "開始局面の成果物を固定の書式の JSON にする（#317）" },
  "引数": { "artifact": "成果物" },
  "戻り値": { "string": "JSON（末尾に改行）。同じ成果物からは同じバイト列" }
}
*/
[[nodiscard]] std::string opening_artifact_json(const OpeningArtifact& artifact);

/*
{
  "責務": { "regression_seed_set": "段階的な評価に使う seed の列を決定的に作る（#317）" },
  "引数": { "count": "seed の数" },
  "戻り値": { "vector<uint64_t>": "先頭から count 個。count を増やしても先頭の値は変わらない" }
}
*/
[[nodiscard]] std::vector<std::uint64_t> regression_seed_set(std::size_t count);

/*
{
  "責務": { "ScoreInterval": "対ごとの得点の平均と片側の信頼区間を保持する（#317）" },
  "フィールド": {
    "pairs": "対の数",
    "mean": "対の得点（0・0.25・0.5・0.75・1）の平均",
    "standard_error": "平均の標準誤差",
    "lower・upper": "mean ∓ z × standard_error を 0〜1 に収めた値"
  }
}
*/
struct ScoreInterval {
    std::size_t pairs{};
    double mean{};
    double standard_error{};
    double lower{};
    double upper{};
};

/*
{
  "責務": { "score_interval": "対ごとの得点から平均と信頼限界を計算する（#317）" },
  "処理": [
    "対の得点は、同じ開始局面・同じ seed で色を入れ替えた 2 局の得点の平均。対を 1 標本として扱う（色の偏りを打ち消す）",
    "標準誤差は不偏分散から求め、下限・上限は z 倍して 0〜1 に収める",
    "標本が 0 の時は区間を 0〜1 の全体にする"
  ],
  "引数": { "pair_scores": "対ごとの得点（0〜1）", "z": "片側の z" },
  "戻り値": { "ScoreInterval": "区間" },
  "エラー": { "invalid_argument": "得点が 0〜1 の外・非有限、または z が負・非有限の時" }
}
*/
[[nodiscard]] ScoreInterval score_interval(const std::vector<double>& pair_scores, double z);

/*
{
  "責務": { "RegressionParticipantSpec": "suite に参加する AI の宣言を表す（#317）" },
  "フィールド": {
    "label": "報告用の名前",
    "manifest_path": "AI package の manifest",
    "seed": "参加者の seed",
    "config_hash": "設定を表す不透明な文字列"
  }
}
*/
struct RegressionParticipantSpec {
    std::string label;
    std::string manifest_path;
    std::uint64_t seed{1};
    std::string config_hash;
};

/*
{
  "責務": { "RegressionPoolState": "段階的に対局を足していく pool の状態を保持する（#317）" },
  "フィールド": {
    "participants": "League に読み込んだ参加者",
    "labels": "参加者ごとの報告用の名前",
    "pairings": "対戦の組",
    "ratings": "参加者ごとの現在の Glicko-2",
    "games": "全対局の記録（League の記録）",
    "pair_scores": "組ごとの、先に書いた参加者の対の得点",
    "seeds_used": "これまでに使った seed"
  }
}
*/
struct RegressionPoolState {
    std::vector<LeagueParticipant> participants;
    std::vector<std::string> labels;
    std::vector<LeaguePairing> pairings;
    std::vector<LeagueRating> ratings;
    std::vector<LeagueGameRecord> games;
    std::vector<std::vector<double>> pair_scores;
    std::vector<std::uint64_t> seeds_used;
    std::string opening_set_fingerprint;
    std::string execution_environment;
    std::string time_profile{"unlimited"};
};

/*
{
  "責務": { "make_regression_pool": "参加者と組から、対局の前の pool を作る（#317）" },
  "処理": ["各参加者を 10x10 で読み込み、互換性を検査する", "Rating は既定値から始める"],
  "引数": { "specs": "参加者の宣言", "pairings": "対戦の組（specs の添字）", "opening": "開始局面", "execution_environment": "実行環境を表す文字列（必須・空は拒否）" },
  "戻り値": { "RegressionPoolState": "空の pool" },
  "エラー": { "invalid_argument": "実行環境が空・組が不正・互換性が無い時" }
}
*/
[[nodiscard]] RegressionPoolState make_regression_pool(
    const std::vector<RegressionParticipantSpec>& specs,
    const std::vector<LeaguePairing>& pairings,
    const OpeningArtifact& opening,
    const std::string& execution_environment);

/*
{
  "責務": { "play_regression_seeds": "seed ごと・開始局面ごと・組ごとに、色を入れ替えた 2 局を打って pool に足す（#317）" },
  "処理": [
    "seed と開始局面から League の seed を決め、run_league_schedule で対局する（開始手順は開始局面）",
    "Glicko-2 は対局の順に更新する。対ごとの得点を組別に記録する"
  ],
  "引数": { "state": "更新する pool", "opening": "開始局面", "seeds": "足す seed" },
  "副作用": "state に対局・Rating・得点を足す",
  "エラー": { "invalid_argument": "League が拒否した時" }
}
*/
void play_regression_seeds(
    RegressionPoolState& state, const OpeningArtifact& opening, const std::vector<std::uint64_t>& seeds);

/*
{
  "責務": { "RegressionMatchup": "1 組の対戦の集計を表す（#317）" },
  "フィールド": {
    "first・second": "参加者の報告用の名前と participant_id",
    "pairs・games": "対の数・対局数",
    "first_wins・first_losses・draws": "first から見た勝敗",
    "score": "first の対の得点の区間",
    "mean_disc_difference": "first から見た石差の平均",
    "first_rating・second_rating": "pool での最終 Glicko-2",
    "glicko_delta": "first の rating − second の rating"
  }
}
*/
struct RegressionMatchup {
    std::string first_label;
    std::string second_label;
    std::string first_participant_id;
    std::string second_participant_id;
    std::size_t pairs{};
    std::size_t games{};
    std::size_t first_wins{};
    std::size_t first_losses{};
    std::size_t draws{};
    ScoreInterval score;
    double mean_disc_difference{};
    LeagueRating first_rating;
    LeagueRating second_rating;
    double glicko_delta{};
};

/*
{
  "責務": { "summarize_regression_matchup": "pool の組の対局を集計し、信頼区間と Glicko の差を作る（#317）" },
  "引数": { "state": "pool", "pairing_index": "組の添字", "z": "片側の z" },
  "戻り値": { "RegressionMatchup": "集計" },
  "エラー": { "invalid_argument": "添字が範囲外の時" }
}
*/
[[nodiscard]] RegressionMatchup summarize_regression_matchup(
    const RegressionPoolState& state, std::size_t pairing_index, double z);

/*
{
  "責務": { "RegressionParticipantRecord": "結果 artifact に残す参加者の同一性・資源・実測を表す（#317）" },
  "フィールド": {
    "label・family": "報告用の名前と family（参照用 AI は空）",
    "participant_id・package_fingerprint・effective_config_fingerprint・participant_fingerprint": "League の同一性の内訳",
    "model_bytes": "モデルの大きさ（バイト）。測れなければ未設定",
    "games・failure_rate": "参加した対局数と、時間切れ・AI の失敗・投了の割合",
    "invalid_attempts・invalid_per_call": "不正な提案の数と、AI 呼び出し 1 回あたりの数",
    "latency_p50_us・latency_p95_us": "1 手の思考時間の中央値と p95（実測。fingerprint の対象外）",
    "score・disc_difference": "参加者から見た平均の得点と石差の平均",
    "rating": "pool での最終 Glicko-2"
  }
}
*/
struct RegressionParticipantRecord {
    std::string label;
    std::string family;
    std::string participant_id;
    std::string package_fingerprint;
    std::string effective_config_fingerprint;
    std::string participant_fingerprint;
    std::optional<std::uint64_t> model_bytes;
    std::size_t games{};
    double failure_rate{};
    std::size_t invalid_attempts{};
    std::optional<double> invalid_per_call;
    std::optional<double> latency_p50_us;
    std::optional<double> latency_p95_us;
    double score{};
    double mean_disc_difference{};
    LeagueRating rating;
};

/*
{
  "責務": { "regression_participant_records": "pool の全参加者の記録を作る（#317）" },
  "処理": ["League の集計（summarize_league_games）から勝敗・失敗率・latency を読む", "モデルの大きさは regression_model_bytes で測る"],
  "引数": { "state": "pool", "families": "参加者ごとの family 名（添字は参加者と同じ。参照用は空文字）" },
  "戻り値": { "vector<RegressionParticipantRecord>": "参加者の順の記録" }
}
*/
[[nodiscard]] std::vector<RegressionParticipantRecord> regression_participant_records(
    const RegressionPoolState& state, const std::vector<std::string>& families);

/*
{
  "責務": { "regression_model_bytes": "package のモデルの大きさ（バイト）を測る（#317）" },
  "処理": ["Simple Learning は f32 の parameter 数 × 4 バイト（正準の重みの大きさ）", "それ以外は manifest が指す model ファイルの大きさ"],
  "引数": { "manifest": "宣言" },
  "戻り値": { "optional<uint64_t>": "測れた時の大きさ。ファイルが無ければ未設定" }
}
*/
[[nodiscard]] std::optional<std::uint64_t> regression_model_bytes(const AIPackageManifest& manifest);

/*
{
  "責務": { "BehaviorTrace": "同じ盤面へ固定 seed で繰り返し呼んだ時の手と、reject 推定の列を表す（#317）" },
  "フィールド": {
    "family": "family 名",
    "seed": "engine の seed",
    "calls_per_position": "1 局面あたりの呼び出し回数",
    "positions": "呼び出した局面の数",
    "moves": "全呼び出しの手（局面の順・呼び出しの順）",
    "rejected_flags": "各呼び出しで『直前の手が reject された』と推定したか",
    "distinct_squares": "異なるマスの数",
    "attempts": "呼び出しの総数",
    "diversity": "distinct_squares ÷ attempts（局面ごとの集計の平均）",
    "reject_memory_ok": "各局面で、初回は推定なし・2 回目以降は推定ありだった時 true"
  }
}
*/
struct BehaviorTrace {
    std::string family;
    std::uint64_t seed{};
    std::size_t calls_per_position{};
    std::size_t positions{};
    std::vector<Position> moves;
    std::vector<bool> rejected_flags;
    std::size_t distinct_squares{};
    std::size_t attempts{};
    double diversity{};
    bool reject_memory_ok{false};
};

/*
{
  "責務": { "trace_obake_behavior": "Obake の package から、開始局面ごとに同じ盤面へ繰り返し呼び、振る舞いを記録する（#317）" },
  "処理": [
    "manifest を読み込み、seed を固定した実体を 1 つ作る",
    "開始局面ごとに、盤面と手番を固定して inspect を calls 回呼ぶ",
    "Kadoka は inferred_rejected_attempts、Maru は last_rejected の診断から reject 推定を読む"
  ],
  "引数": { "manifest_path": "Obake の manifest", "family": "ObakeKadoka か ObakeMaru", "opening": "局面の元になる開始手順", "positions": "使う開始局面の数（先頭から）", "calls": "1 局面あたりの回数", "seed": "固定 seed" },
  "戻り値": { "BehaviorTrace": "記録" },
  "エラー": { "invalid_argument": "family が Obake でない・診断が読めない時" }
}
*/
[[nodiscard]] BehaviorTrace trace_obake_behavior(
    const std::string& manifest_path, RegressionFamily family, const OpeningArtifact& opening,
    std::size_t positions, std::size_t calls, std::uint64_t seed);

/*
{
  "責務": { "behavior_trace_json": "振る舞いの記録を fixture の形式（固定の書式）の JSON にする（#317）" },
  "引数": { "trace": "記録" },
  "戻り値": { "string": "JSON（末尾に改行）。同じ記録からは同じバイト列" }
}
*/
[[nodiscard]] std::string behavior_trace_json(const BehaviorTrace& trace);

/*
{
  "責務": { "ResourceMeasurements": "資源の実測を保持する（#317）" },
  "フィールド": {
    "allocations_per_think": "1 手あたりの動的確保の回数（実測。未実測は未設定）",
    "baseline_latency_p95_us": "現 Champion の p95（同じ run・同じ環境で測った値）。無ければ未設定",
    "baseline_environment_fingerprint": "その値を測った環境。candidate と違えば比較しない"
  }
}
*/
struct ResourceMeasurements {
    std::optional<std::uint64_t> allocations_per_think;
    std::optional<double> baseline_latency_p95_us;
    std::string baseline_environment_fingerprint;
};

/*
{
  "責務": { "SimpleGateInput": "Simple Learning の gate の入力を保持する（#317）" },
  "フィールド": {
    "matchup": "Simple Learning（first）対 Obake Kadoka（second）の主評価",
    "reached_limit": "標準の上限（max_pairs）まで対局したか",
    "holdout": "主評価と別の seed 集合（holdout）での区間。無ければ未設定",
    "candidate": "Simple Learning の参加者の記録",
    "resources": "資源の実測",
    "environment_fingerprint": "実行環境の fingerprint（空は未判定）"
  }
}
*/
struct SimpleGateInput {
    RegressionMatchup matchup;
    bool reached_limit{false};
    std::optional<ScoreInterval> holdout;
    RegressionParticipantRecord candidate;
    ResourceMeasurements resources;
    std::string environment_fingerprint;
};

/*
{
  "責務": { "evaluate_simple_gate": "Simple Learning Candidate の昇格 gate を判定する（#317）" },
  "処理": [
    "証拠の下限（min_pairs）・score の片側下限 > 0.5・Glicko の差 > 0・RD の上限・不正な提案 0・失敗 0・holdout・モデルの大きさ・latency・確保・環境を順に検査する",
    "score の信頼区間が 0.5 をまたぐ時は Undetermined、上限が 0.5 以下なら Fail",
    "Champion の baseline があり環境が同じ時だけ、相対 latency を検査する"
  ],
  "引数": { "input": "入力", "profile": "profile" },
  "戻り値": { "GateResult": "判定と検査の一覧" },
  "補足": ["単純な rating の優劣だけで合格にしない。全ての検査を満たす必要がある"]
}
*/
[[nodiscard]] GateResult evaluate_simple_gate(const SimpleGateInput& input, const RegressionProfile& profile);

/*
{
  "責務": { "ObakeGateInput": "Obake の character gate の入力を保持する（#317）" },
  "フィールド": {
    "kadoka_vs_maru": "Kadoka（first）対 Maru（second）の対戦",
    "random_rating・maru_rating・kadoka_rating": "同じ pool での参照 AI の rating",
    "learned_reference_rating": "通常の学習 AI（Simple Learning）の rating。無ければ未設定",
    "kadoka・maru": "参加者の記録（不正な提案・latency など）",
    "kadoka_trace・maru_trace": "固定 seed の振る舞いの記録",
    "kadoka_fixture_matches・maru_fixture_matches": "記録が fixture と一字一句一致したか（未確認なら未設定）",
    "environment_fingerprint": "実行環境の fingerprint"
  }
}
*/
struct ObakeGateInput {
    RegressionMatchup kadoka_vs_maru;
    double random_rating{};
    double maru_rating{};
    double kadoka_rating{};
    std::optional<double> learned_reference_rating;
    RegressionParticipantRecord kadoka;
    RegressionParticipantRecord maru;
    BehaviorTrace kadoka_trace;
    BehaviorTrace maru_trace;
    std::optional<bool> kadoka_fixture_matches;
    std::optional<bool> maru_fixture_matches;
    std::string environment_fingerprint;
};

/*
{
  "責務": { "evaluate_obake_gate": "Obake Kadoka・Maru の character gate を判定する（#317）" },
  "処理": [
    "Maru < Kadoka の順序（直接対戦の下側信頼限界と Glicko の順序）を検査する",
    "Maru が Random 近傍かつ Kadoka 未満・Kadoka が Maru より上かつ通常の学習 AI の帯より下・Random + 上限を超えたら reject を検査する（強くなりすぎも不合格）",
    "fixed-seed の fixture 一致・diversity の下限・不正な提案の分布の範囲・reject-memory を検査する"
  ],
  "引数": { "input": "入力", "profile": "profile" },
  "戻り値": { "GateResult": "判定と検査の一覧" },
  "補足": ["単純な優勢では合格にしない。強さは帯の中に収まっている必要がある"]
}
*/
[[nodiscard]] GateResult evaluate_obake_gate(const ObakeGateInput& input, const RegressionProfile& profile);

/*
{
  "責務": { "evaluate_evaluate_gate": "Evaluate Learning の gate。10x10 版が無いため常に Unsupported を返す（#317）" },
  "戻り値": { "GateResult": "Unsupported と理由 evaluate_learning_10x10_package_missing" },
  "補足": ["推測で合格・不合格を作らない"]
}
*/
[[nodiscard]] GateResult evaluate_evaluate_gate();

/*
{
  "責務": { "RegressionReport": "結果 artifact（kadoka.10x10_regression.v1）の内容を保持する（#317）" },
  "フィールド": {
    "profile_id・profile_version": "benchmark profile",
    "participants": "参加者の記録（fingerprint・資源・実測・Rating）",
    "rating_pool": "RatingPoolKey の文字列",
    "opening_set_fingerprint・opening_artifact_fingerprint": "開始局面の fingerprint",
    "seeds": "使った seed の集合",
    "seed_set_fingerprint": "seed の集合の fingerprint",
    "execution_environment・execution_environment_fingerprint": "実行環境と fingerprint",
    "time_profile・time_config_fingerprint・effective_config_fingerprint": "時間設定・実効設定の fingerprint",
    "matchups": "組ごとの集計",
    "pair_limits": "証拠の下限・上限（対）",
    "behavior": "Obake の振る舞いの記録（Obake profile のみ）",
    "character": "character の指標と band の rating（Obake profile のみ）",
    "resources": "資源の実測",
    "gate": "gate の結果と理由",
    "result_fingerprint": "決定的な内容（latency と gate を除く）の fingerprint",
    "report_fingerprint": "全体（gate・実測を含む）の fingerprint"
  },
  "補足": ["同じ入力からは同じ result_fingerprint になる。latency は実測なので result_fingerprint に含めない"]
}
*/
struct RegressionReport {
    std::string profile_id;
    std::size_t profile_version{};
    std::vector<RegressionParticipantRecord> participants;
    std::string rating_pool;
    std::string opening_set_fingerprint;
    std::string opening_artifact_fingerprint;
    std::vector<std::uint64_t> seeds;
    std::string seed_set_fingerprint;
    std::string execution_environment;
    std::string execution_environment_fingerprint;
    std::string time_profile;
    std::string time_config_fingerprint;
    std::string effective_config_fingerprint;
    std::vector<RegressionMatchup> matchups;
    std::size_t min_pairs{};
    std::size_t max_pairs{};
    std::vector<BehaviorTrace> behavior;
    std::map<std::string, double> character;
    ResourceMeasurements resources;
    GateResult gate;
    std::string result_fingerprint;
    std::string report_fingerprint;
};

/*
{
  "責務": { "finalize_regression_report": "報告の fingerprint（seed 集合・環境・時間設定・実効設定・結果・全体）を計算して埋める（#317）" },
  "引数": { "report": "埋める報告" },
  "副作用": "report の各 fingerprint を書き換える",
  "補足": ["内容は fingerprint の入力になるため、埋めた後に内容を変えたら再度呼ぶ"]
}
*/
void finalize_regression_report(RegressionReport& report);

/*
{
  "責務": { "regression_report_json": "結果 artifact を固定の書式の JSON にする（#317）" },
  "処理": ["キーの順・数値の桁数を固定する。同じ報告からは同じバイト列", "未設定の値は null にする"],
  "引数": { "report": "報告", "include_measurements": "false の時は latency・資源の実測・gate を除く（result_fingerprint の入力）" },
  "戻り値": { "string": "JSON（末尾に改行）" }
}
*/
[[nodiscard]] std::string regression_report_json(const RegressionReport& report, bool include_measurements = true);

/*
{
  "責務": { "write_regression_report_immutable": "結果 artifact を、既存のファイルを上書きせずに保存する（#317）" },
  "処理": ["排他的に新規作成（既存なら失敗）して書き、読み取り専用にする"],
  "引数": { "path": "保存先", "report": "報告" },
  "副作用": "ファイルを作る",
  "エラー": { "runtime_error": "既に存在する・書けない時" }
}
*/
void write_regression_report_immutable(const std::string& path, const RegressionReport& report);

/*
{
  "責務": { "regression_execution_environment": "この実行ファイルの環境を表す文字列を作る（#317・#402）" },
  "戻り値": { "string": "コンパイラ・OS・アーキテクチャ・最適化の有無を固定の書式で並べた文字列" }
}
*/
[[nodiscard]] std::string regression_execution_environment();

/*
{
  "責務": { "RegressionSuiteOptions": "suite の実行設定を保持する（#317）" },
  "フィールド": {
    "packages_dir": "official/packages のフォルダ",
    "max_pairs": "この実行で打つ対の上限。標準の上限（2048）以下にして、時間内に収める",
    "execution_environment": "実行環境を表す文字列。空なら regression_execution_environment()",
    "resources": "資源の実測",
    "holdout_seeds": "holdout に使う seed の数（Simple profile）",
    "behavior_positions・behavior_calls": "振る舞いの記録の局面数と回数（Obake profile）"
  }
}
*/
struct RegressionSuiteOptions {
    std::string packages_dir;
    std::size_t max_pairs{2048};
    std::string execution_environment;
    ResourceMeasurements resources;
    std::size_t holdout_seeds{2};
    std::size_t behavior_positions{16};
    std::size_t behavior_calls{12};
};

/*
{
  "責務": { "run_simple_lightweight_suite": "profile 10x10.simple.lightweight.v1 を実行する（#317）" },
  "処理": [
    "Simple Learning と Obake Kadoka の組を、最小の証拠（256 対）から段階的に増やして打つ",
    "score の信頼区間が 0.5 から外れた時、または max_pairs に達した時に止める",
    "別の seed 集合（holdout）でも打ち、gate を判定する"
  ],
  "引数": { "options": "実行設定", "opening": "開始局面" },
  "戻り値": { "RegressionReport": "gate を含む報告（fingerprint 済み）" }
}
*/
[[nodiscard]] RegressionReport run_simple_lightweight_suite(
    const RegressionSuiteOptions& options, const OpeningArtifact& opening);

/*
{
  "責務": { "run_obake_character_suite": "profile 10x10.obake.character.v1 を実行する（#317）" },
  "処理": [
    "Random・Maru・Kadoka・Simple Learning の総当たりを同じ pool で打ち、rating を作る",
    "固定 seed の振る舞いの記録・diversity・不正な提案の分布・reject-memory を集める",
    "gate を判定する（fixture との一致は呼び出し側が結果へ入れる）"
  ],
  "引数": { "options": "実行設定", "opening": "開始局面" },
  "戻り値": { "RegressionReport": "gate を含む報告（fingerprint 済み）" }
}
*/
[[nodiscard]] RegressionReport run_obake_character_suite(
    const RegressionSuiteOptions& options, const OpeningArtifact& opening,
    std::optional<bool> kadoka_fixture_matches, std::optional<bool> maru_fixture_matches);

/*
{
  "責務": { "run_evaluate_standard_suite": "profile 10x10.evaluate.standard.v1 を処理する。10x10 版の package が無いため、未対応として記録する（#317）" },
  "戻り値": { "RegressionReport": "gate が Unsupported の報告。対局は行わない" },
  "補足": ["Evaluate Learning の 10x10 版が package 化されたら、この関数を実装する"]
}
*/
[[nodiscard]] RegressionReport run_evaluate_standard_suite(const RegressionSuiteOptions& options);

}  // namespace kadoka::othello
