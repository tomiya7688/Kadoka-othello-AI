#pragma once

// 校正済み Multi-ProbCut（MPC 型 selective pruning, Issue #162）の設定と統計の型。
// 探索（strong_search）と校正・実験（multi_probcut）の両方が使うため、依存の無い型だけをここに置く。
// 既定の設定は無効（enabled が偽）で、探索の結果は従来と完全に同じになる。

#include <cstddef>
#include <cstdint>
#include <vector>

namespace kadoka::othello::probcut {

/*
{
  "責務": { "ProbCutEntry": "1組の (浅い深さ, 深い深さ) について校正した回帰と誤差の尺度" },
  "処理": [
    "deep ≈ slope * shallow + intercept + error を、訓練データの最小二乗で求める",
    "sigma は検証データでの残差の標準偏差（error の尺度）",
    "valid は、訓練データ数が足り、slope が正で、校正が有効な時だけ真"
  ],
  "フィールド": {
    "shallow_depth": "浅い探索の深さ（残り深さ）",
    "deep_depth": "深い探索の深さ（残り深さ）。この深さのノードだけに MPC を適用する",
    "slope": "回帰の傾き a",
    "intercept": "回帰の切片 b",
    "sigma": "検証データの残差の標準偏差",
    "train_samples": "回帰に使った訓練データ数",
    "validation_samples": "sigma の推定に使った検証データ数",
    "valid": "この組の校正が使えるか"
  }
}
*/
struct ProbCutEntry {
    std::size_t shallow_depth{0};
    std::size_t deep_depth{0};
    double slope{0.0};
    double intercept{0.0};
    double sigma{0.0};
    std::size_t train_samples{0};
    std::size_t validation_samples{0};
    bool valid{false};
};

/*
{
  "責務": { "ProbCutConfig": "MPC の有効・無効と、切り捨ての強さ・安全条件・監査の設定を保持する" },
  "処理": [
    "enabled が偽なら、探索は MPC を一切しない（既定）",
    "entries に無い深さのノードは MPC を適用しない（校正外は切らない）",
    "min_empties 以下の空きマス数の局面（終盤）は適用しない",
    "窓の境界の絶対値が value_limit を超える時は適用しない（終局の評価付近は切らない）",
    "audit_stride が 0 なら監査しない。正なら採用候補の、その数に1回を深い探索で検証する"
  ],
  "フィールド": {
    "enabled": "MPC を使うか。既定は偽",
    "confidence": "残差の標準偏差に掛ける係数 t。大きいほど切りにくい",
    "min_empties": "この空きマス数以下の局面では MPC を適用しない（exact 領域の保護）",
    "value_limit": "窓の境界の絶対値の上限。これを超える窓では切らない",
    "audit_stride": "監査の間隔。0 なら監査しない",
    "entries": "校正済みの (浅い, 深い) の組。深さごとに1つ"
  },
  "戻り値": { "find の ProbCutEntry": "deep_depth が一致し valid な最初の組。無ければ null" },
  "補足": ["entries が空なら enabled でも適用は無い（校正の無い探索は切らない）"]
}
*/
struct ProbCutConfig {
    bool enabled{false};
    double confidence{2.0};
    std::size_t min_empties{14};
    int value_limit{2000};
    std::uint64_t audit_stride{0};
    std::vector<ProbCutEntry> entries;

    // 残り深さ deep に対応する有効な校正の組を返す。無ければ空
    [[nodiscard]] const ProbCutEntry* find(std::size_t deep) const noexcept {
        for (const ProbCutEntry& entry : entries) {
            if (entry.valid && entry.deep_depth == deep) return &entry;
        }
        return nullptr;
    }
};

/*
{
  "責務": { "ProbCutStats": "MPC の試行・採用・監査の件数を数える" },
  "フィールド": {
    "attempted": "切り捨ての判定を行った回数（校正の組があり、条件を満たした節）",
    "accepted": "切り捨てを採用した回数（監査で止めた分も含む）",
    "verified": "監査で深い探索と照合した回数",
    "false_cut": "監査で、採用しようとした切り捨てが深い探索と合わなかった回数（その切り捨ては採用しない）"
  }
}
*/
struct ProbCutStats {
    std::uint64_t attempted{0};
    std::uint64_t accepted{0};
    std::uint64_t verified{0};
    std::uint64_t false_cut{0};
};

}  // namespace kadoka::othello::probcut
