#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <string>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/obake_kadoka_evaluator.hpp"

namespace kadoka::othello {

struct ObakeKadokaConfig {
    ObakeKadokaEvaluatorWeights evaluator_weights{};
    double recent_retry_penalty{0.08};
    double inferred_illegal_retry_penalty{0.005};
    double exploration_floor{0.025};
    double randomizer_temperature{1.65};
    std::size_t memory_depth{2};
};

/*
{
  "責務": { "ObakeKadokaInvalidReason": "不正な試行（推定 reject）の理由の名前を表す（#295）" },
  "値": {
    "SameBoardRepeat": "直前の試行の後に同じ盤面が再び来た。直前の手が reject されたと推定した時"
  },
  "補足": ["理由を増やす時は値を末尾に足し、kObakeKadokaInvalidReasonCount を合わせて増やす"]
}
*/
enum class ObakeKadokaInvalidReason : std::size_t {
    SameBoardRepeat = 0,
};

// 不正な試行の理由の数。ObakeKadokaTelemetry::invalid_by_reason の長さになる
inline constexpr std::size_t kObakeKadokaInvalidReasonCount = 1;

/*
{
  "責務": { "ObakeKadokaTelemetry": "Kadoka の試行・不正な試行・多様性の計測値を保持する。性格の確認と League の記録に使う（#295）" },
  "フィールド": {
    "attempts": "選んだ手の回数（think と inspect の両方を数える）",
    "invalid_attempts": "reject と推定された試行の合計",
    "invalid_by_reason": "理由別の reject 推定数。添字は ObakeKadokaInvalidReason",
    "rejected_square_retries": "reject と推定された直後に、同じマスを選び直した回数",
    "distinct_squares": "これまでに選ばれた異なるマスの数（10x10 までを数える）",
    "diversity": "異なるマスの数を試行回数で割った値。0 から 1 まで。試行が無ければ 0"
  },
  "補足": ["計測は手の選択結果と推定だけから作り、乱数・候補の評価値には影響しない"]
}
*/
struct ObakeKadokaTelemetry {
    std::uint64_t attempts{0};
    std::uint64_t invalid_attempts{0};
    std::array<std::uint64_t, kObakeKadokaInvalidReasonCount> invalid_by_reason{};
    std::uint64_t rejected_square_retries{0};
    std::uint64_t distinct_squares{0};
    double diversity{0.0};
};

/*
{
  "責務": { "ObakeKadokaProfile": "Kadoka の identity（id・版・役割・戦略）を保持する。診断で性格の記録に使う（#295）" },
  "フィールド": {
    "id": "AI の ID（例: kadoka.obake_kadoka）",
    "version": "AI の版（例: 0.1.0）。manifest.json の version と揃える",
    "role": "AI の役割の名前（weak_character）",
    "strategy": "戦略の名前。禁止語（feature・eval・book・search など）を含めない"
  },
  "補足": ["ControlProfile と同じ id・version・strategy の形にそろえる。役割だけを足している"]
}
*/
struct ObakeKadokaProfile {
    std::string id;
    std::string version;
    std::string role;
    std::string strategy;
};

/*
{
  "責務": { "obake_kadoka_profile": "Obake Kadoka の profile を返す（#295）" },
  "処理": ["id・版・役割・戦略を固定値で作る"],
  "戻り値": { "ObakeKadokaProfile": "Obake Kadoka の profile" },
  "副作用": "なし",
  "補足": ["この値を変えたら版を上げ、manifest.json の version も合わせる"]
}
*/
[[nodiscard]] ObakeKadokaProfile obake_kadoka_profile();

class ObakeKadokaAI final : public IAIEngine {
public:
    explicit ObakeKadokaAI(
        std::uint64_t seed = 0,
        ObakeKadokaConfig config = {});

    [[nodiscard]] std::string id() const override;
    [[nodiscard]] AIOutput think(const AIInput& input) override;
    [[nodiscard]] AIInspection inspect(const AIInput& input) override;

    /*
    {
      "責務": { "telemetry": "これまでの試行・不正な試行・多様性の計測値を返す（#295）" },
      "戻り値": { "ObakeKadokaTelemetry": "計測値のコピー" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] ObakeKadokaTelemetry telemetry() const noexcept;

private:
    struct WeightedMove {
        Position move{};
        ObakeKadokaEvaluation evaluation{};
        double weight{};
    };

    struct AttemptMemory {
        Position move{};
        std::uint64_t board_hash{};
        bool inferred_rejected{};
        bool valid{};
    };

    [[nodiscard]] std::size_t collect_candidates(
        const Board& board,
        std::array<WeightedMove, 100>& candidates,
        std::size_t empty_cells) const;
    [[nodiscard]] double score_to_weight(
        double score,
        Position move) const noexcept;
    [[nodiscard]] std::uint64_t hash_board(const Board& board) const noexcept;
    void infer_previous_attempt_result(std::uint64_t current_hash) noexcept;
    [[nodiscard]] const AttemptMemory* find_recent(Position move) const noexcept;
    [[nodiscard]] std::optional<std::size_t> last_attempt_index() const noexcept;
    [[nodiscard]] Position choose_weighted(
        const std::array<WeightedMove, 100>& candidates,
        std::size_t count);
    void remember(Position move, std::uint64_t board_hash) noexcept;
    void record_telemetry(Position move) noexcept;

    ObakeKadokaConfig config_;
    ObakeKadokaEvaluator evaluator_;
    std::mt19937_64 rng_;
    std::array<AttemptMemory, 2> recent_{};
    std::size_t recent_count_{};
    std::size_t recent_cursor_{};
    ObakeKadokaTelemetry telemetry_{};
    // 選ばれたマスの記録。盤面は 10x10 までなので、添字は row * 10 + col
    std::array<bool, 100> chosen_squares_{};
};

// Legacy single-file parameter loader.
[[nodiscard]] ObakeKadokaConfig load_obake_kadoka_config(const std::string& path);

// Standard Kadoka model loader: model.json is a root descriptor that references assets.
[[nodiscard]] ObakeKadokaConfig load_obake_kadoka_model(const std::string& model_root_path);

}  // namespace kadoka::othello
