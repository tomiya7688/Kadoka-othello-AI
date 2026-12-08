#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <random>
#include <string>

#include "kadoka_othello/ai.hpp"

namespace kadoka::othello {

struct ObakeMaruConfig {
    double occupied_neighbor_weight{0.7};
    double local_cluster_weight{0.45};
    double mixed_color_weight{0.35};
    double center_bias_weight{0.2};
    double exploration_floor{0.25};
    double randomizer_temperature{4.0};
    double rejected_retry_penalty{0.02};
};

/*
{
  "責務": { "ObakeMaruTelemetry": "Maru の試行と棄却の計測値を保持する。性格の確認と League の記録に使う（#298）" },
  "フィールド": {
    "attempts": "選んだ手の回数（think と inspect の両方を数える）",
    "rejected": "直前の手が reject されたと推定された回数",
    "rejected_retry_count": "reject 推定の後に、直前に避けるべきだった同じマスを選んだ回数",
    "distinct_squares": "これまでに選ばれた異なるマスの数",
    "diversity": "異なるマスの数を試行回数で割った値。0 から 1 まで。試行が無ければ 0"
  },
  "補足": ["計測は手の選択結果だけから作り、盤面の合法性や評価値には依存しない"]
}
*/
struct ObakeMaruTelemetry {
    std::uint64_t attempts{0};
    std::uint64_t rejected{0};
    std::uint64_t rejected_retry_count{0};
    std::uint64_t distinct_squares{0};
    double diversity{0.0};
};

class ObakeMaruAI final : public IAIEngine {
public:
    explicit ObakeMaruAI(
        std::uint64_t seed = 0,
        ObakeMaruConfig config = {});

    [[nodiscard]] std::string id() const override;
    [[nodiscard]] AIOutput think(const AIInput& input) override;
    [[nodiscard]] AIInspection inspect(const AIInput& input) override;

    /*
    {
      "責務": { "telemetry": "これまでの試行と棄却の計測値を返す（#298）" },
      "戻り値": { "ObakeMaruTelemetry": "計測値のコピー" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] ObakeMaruTelemetry telemetry() const noexcept;

private:
    struct Candidate {
        Position move{};
        double score{};
        double weight{};
    };

    [[nodiscard]] std::size_t collect_candidates(
        const Board& board,
        std::array<Candidate, 100>& candidates) const;
    [[nodiscard]] double evaluate_position(const Board& board, Position move) const;
    [[nodiscard]] double to_weight(double score, Position move) const noexcept;
    [[nodiscard]] std::uint64_t hash_board(const Board& board) const noexcept;
    void infer_last_result(std::uint64_t current_hash) noexcept;
    [[nodiscard]] Position choose(
        const std::array<Candidate, 100>& candidates,
        std::size_t count);
    void remember(Position move, std::uint64_t board_hash) noexcept;

    ObakeMaruConfig config_;
    ObakeMaruTelemetry telemetry_{};
    // 一度でも選ばれたマスの印。distinct_squares の数え方に使う（行優先の index）
    std::array<bool, 100> chosen_squares_{};
    std::mt19937_64 rng_;
    Position last_move_{};
    std::uint64_t last_board_hash_{};
    bool has_memory_{};
    bool last_rejected_{};
};

[[nodiscard]] ObakeMaruConfig load_obake_maru_config(const std::string& path);
[[nodiscard]] ObakeMaruConfig load_obake_maru_model(const std::string& model_root_path);

}  // namespace kadoka::othello
