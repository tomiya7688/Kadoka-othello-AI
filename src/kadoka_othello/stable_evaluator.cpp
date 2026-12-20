#include "kadoka_othello/stable_evaluator.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::othello::stable {

namespace {

// 4 本の線（横・縦・斜め 2 本）の方向。各線の両側を見て盤外・確定石の隣を判定する
constexpr std::array<std::pair<int, int>, 4> kLineDirections{{
    {0, 1},
    {1, 0},
    {1, 1},
    {1, -1},
}};

// 8 近傍の方向
constexpr std::array<std::pair<int, int>, 8> kNeighborDirections{{
    {-1, -1},
    {-1, 0},
    {-1, 1},
    {0, -1},
    {0, 1},
    {1, -1},
    {1, 0},
    {1, 1},
}};

/*
{
  "責務": { "to_cell_of": "手番のプレイヤーを盤面の石の色に変換する" },
  "引数": { "player": "変換するプレイヤー" },
  "戻り値": { "Cell": "そのプレイヤーの石の色" },
  "副作用": "なし"
}
*/
Cell to_cell_of(Player player) {
    return player == Player::Black ? Cell::Black : Cell::White;
}

/*
{
  "責務": { "load_cells": "盤面を行優先の配列にして、反復中の参照を速くする" },
  "引数": { "board": "読む盤面" },
  "戻り値": { "vector<Cell>": "行優先のマスの色（マス数と同じ長さ）" },
  "副作用": "なし"
}
*/
std::vector<Cell> load_cells(const Board& board) {
    const std::size_t n = board.size();
    std::vector<Cell> cells(n * n, Cell::Empty);
    for (std::size_t row = 0; row < n; ++row) {
        for (std::size_t col = 0; col < n; ++col) {
            cells[row * n + col] = board.at(Position{row, col});
        }
    }
    return cells;
}

/*
{
  "責務": { "is_inside": "座標が盤面の内側かを判定する" },
  "引数": {
    "row": "行（負の値を含みうる）",
    "col": "列（負の値を含みうる）",
    "n": "盤面の一辺"
  },
  "戻り値": { "bool": "盤面の内側なら true" },
  "副作用": "なし"
}
*/
bool is_inside(long long row, long long col, long long n) {
    return row >= 0 && col >= 0 && row < n && col < n;
}

}  // namespace

/*
{
  "責務": { "validate_stable_config": "安定石評価の設定を検査し、不正なら例外にする（fail closed）" },
  "処理": [
    "profile_id が空でなく、英数字と _ . - だけからなることを確認する",
    "profile_version が 1 以上であることを確認する",
    "全 weight が有限で 0 以上であることを確認する"
  ],
  "引数": { "config": "検査する設定" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "上の条件のどれかに反する時" }
}
*/
void validate_stable_config(const StableConfig& config) {
    if (config.profile_id.empty()) {
        throw std::invalid_argument("stable profile_id は空にできない");
    }
    for (char ch : config.profile_id) {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                        (ch >= '0' && ch <= '9') || ch == '_' || ch == '.' || ch == '-';
        if (!ok) {
            throw std::invalid_argument("stable profile_id に使えない文字がある");
        }
    }
    if (config.profile_version < 1) {
        throw std::invalid_argument("stable profile_version は 1 以上");
    }
    const double weights[] = {config.weights.proven, config.weights.estimated};
    for (double weight : weights) {
        if (!std::isfinite(weight) || weight < 0.0) {
            throw std::invalid_argument("stable weight は有限で 0 以上");
        }
    }
}

/*
{
  "責務": { "compute_proven_mask": "証明できる確定石（反転しない石）を、盤面全体について求める" },
  "処理": [
    "空きでない石のうち、4 本の線の各々で「片側が盤外」か「同色の確定石が隣にある」ものを確定石に加える",
    "増えなくなるまで繰り返す（最小不動点）。角は盤外の側があるため自動的に確定石になる"
  ],
  "引数": { "board": "判定する盤面" },
  "戻り値": { "vector<bool>": "行優先で、確定石なら true（マス数と同じ長さ）" },
  "副作用": "なし",
  "補足": [
    "証明は保守的。隣の確定石は反転しないので、同じ線上の石も反転しない（帰納）",
    "全線が埋まっている場合の判定は含めない（late evaluator と同じ規則を保つため。false negative になりうる）"
  ]
}
*/
std::vector<bool> compute_proven_mask(const Board& board) {
    const std::size_t n = board.size();
    const auto cells = load_cells(board);
    std::vector<bool> stable(n * n, false);

    // 増えなくなるまで全マスを走査する（最小不動点）
    bool changed = true;
    while (changed) {
        changed = false;
        for (std::size_t index = 0; index < n * n; ++index) {
            if (cells[index] == Cell::Empty || stable[index]) {
                continue;
            }
            const long long row = static_cast<long long>(index / n);
            const long long col = static_cast<long long>(index % n);
            const long long size = static_cast<long long>(n);

            // 4 本の線の全てで、どちらかの側が盤外か同色の確定石なら blocked
            bool all_blocked = true;
            for (const auto& [dr, dc] : kLineDirections) {
                bool blocked = false;
                for (int sign : {-1, 1}) {
                    const long long nr = row + sign * dr;
                    const long long nc = col + sign * dc;
                    if (!is_inside(nr, nc, size)) {
                        blocked = true;
                        break;
                    }
                    const auto neighbor = static_cast<std::size_t>(nr * size + nc);
                    if (stable[neighbor] && cells[neighbor] == cells[index]) {
                        blocked = true;
                        break;
                    }
                }
                if (!blocked) {
                    all_blocked = false;
                    break;
                }
            }
            if (all_blocked) {
                stable[index] = true;
                changed = true;
            }
        }
    }
    return stable;
}

/*
{
  "責務": { "compute_corner_edge_mask": "角から同色で連なる辺の石（角を含む）を求める" },
  "処理": [
    "各角について、空きでなければ角を加える",
    "角から辺に沿って、角と同色の石が続く限り加える（両方向）"
  ],
  "引数": { "board": "判定する盤面" },
  "戻り値": { "vector<bool>": "行優先で、角から連なる辺（角を含む）なら true" },
  "副作用": "なし",
  "補足": ["辺の石は辺に沿う方向にしか反転しないため、角から同色で連なる部分は証明できる。compute_proven_mask の部分集合になる"]
}
*/
std::vector<bool> compute_corner_edge_mask(const Board& board) {
    const std::size_t n = board.size();
    const auto cells = load_cells(board);
    std::vector<bool> mask(n * n, false);
    if (n < 2) {
        return mask;
    }
    const std::size_t last = n - 1;
    const std::array<std::pair<std::size_t, std::size_t>, 4> corners{{
        {0, 0},
        {0, last},
        {last, 0},
        {last, last},
    }};

    for (const auto& [r0, c0] : corners) {
        const Cell corner = cells[r0 * n + c0];
        if (corner == Cell::Empty) {
            continue;
        }
        mask[r0 * n + c0] = true;
        // 角から盤の内側へ向かう 2 本の辺の向き
        const long long dr = (r0 == 0) ? 1 : -1;
        const long long dc = (c0 == 0) ? 1 : -1;
        const long long size = static_cast<long long>(n);
        const std::array<std::pair<long long, long long>, 2> steps{{{0, dc}, {dr, 0}}};
        for (const auto& [sr, sc] : steps) {
            // 角と同色が続く限り、辺の石を確定石として加える
            for (long long k = 1;; ++k) {
                const long long row = static_cast<long long>(r0) + k * sr;
                const long long col = static_cast<long long>(c0) + k * sc;
                if (!is_inside(row, col, size)) {
                    break;
                }
                const auto index = static_cast<std::size_t>(row * size + col);
                if (cells[index] != corner) {
                    break;
                }
                mask[index] = true;
            }
        }
    }
    return mask;
}

/*
{
  "責務": { "analyze_stable": "手番側から見た安定石の数・差・正規化 score を求める" },
  "処理": [
    "設定を検査する",
    "証明済みの mask と角から連なる辺の mask を求める",
    "証明済みでない空きでない石のうち、8 近傍がすべて埋まっている石を、estimate_enabled の時だけ Estimated とする（盤外は埋まっているとみなす）",
    "マスごとに数え、証明済み・推定の差を取る",
    "正規化 score = (proven * proven_diff + estimated * estimated_diff) / マス数 を [-1, 1] に収める"
  ],
  "引数": {
    "board": "評価する盤面",
    "side": "手番のプレイヤー（own の色）",
    "config": "安定石評価の設定"
  },
  "戻り値": { "StableEvaluation": "マスごとの確からしさ・石数・差・score" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "設定が不正な時" }
}
*/
StableEvaluation analyze_stable(const Board& board, Player side, const StableConfig& config) {
    validate_stable_config(config);

    const std::size_t n = board.size();
    const auto cells = load_cells(board);
    const auto proven = compute_proven_mask(board);
    const auto corner_edge = compute_corner_edge_mask(board);
    const Cell own = to_cell_of(side);
    const long long size = static_cast<long long>(n);

    StableEvaluation result;
    result.marks.assign(n * n, StableCertainty::None);

    for (std::size_t index = 0; index < n * n; ++index) {
        const Cell cell = cells[index];
        if (cell == Cell::Empty) {
            continue;
        }
        const bool is_own = cell == own;
        const long long row = static_cast<long long>(index / n);
        const long long col = static_cast<long long>(index % n);
        const bool is_corner =
            (row == 0 || row == size - 1) && (col == 0 || col == size - 1);

        if (proven[index]) {
            result.marks[index] = StableCertainty::Proven;
            (is_own ? result.counts.proven_own : result.counts.proven_opponent) += 1;
            if (is_corner) {
                (is_own ? result.counts.corner_own : result.counts.corner_opponent) += 1;
            } else if (corner_edge[index]) {
                (is_own ? result.counts.edge_own : result.counts.edge_opponent) += 1;
            }
            continue;
        }

        if (!config.estimate_enabled) {
            continue;
        }
        // 8 近傍がすべて埋まっている石は、証明はできないが安定の見込みが高い（heuristic）
        bool surrounded = true;
        for (const auto& [dr, dc] : kNeighborDirections) {
            const long long nr = row + dr;
            const long long nc = col + dc;
            if (is_inside(nr, nc, size) &&
                cells[static_cast<std::size_t>(nr * size + nc)] == Cell::Empty) {
                surrounded = false;
                break;
            }
        }
        if (surrounded) {
            result.marks[index] = StableCertainty::Estimated;
            (is_own ? result.counts.estimated_own : result.counts.estimated_opponent) += 1;
        }
    }

    const auto& c = result.counts;
    result.proven_diff = static_cast<int>(c.proven_own) - static_cast<int>(c.proven_opponent);
    result.estimated_diff = static_cast<int>(c.estimated_own) - static_cast<int>(c.estimated_opponent);
    result.corner_diff = static_cast<int>(c.corner_own) - static_cast<int>(c.corner_opponent);
    result.edge_diff = static_cast<int>(c.edge_own) - static_cast<int>(c.edge_opponent);

    // マス数で割って [-1, 1] に収める。証明済みと推定は重みを分けて足す
    const double raw = config.weights.proven * result.proven_diff +
                       config.weights.estimated * result.estimated_diff;
    const double normalized = raw / static_cast<double>(n * n);
    result.normalized_score = std::clamp(normalized, -1.0, 1.0);
    return result;
}

/*
{
  "責務": { "stable_diagnostics": "安定石評価の診断を、inspect 用のキーと文字列の組にする（stable.* の名前）" },
  "処理": [
    "proven_diff・estimated_diff・corner_diff・edge_diff を stable.* の名前で並べる",
    "stable.components に、各項目の確からしさ（proven は証明、estimated は heuristic）を書く",
    "最後に normalized_score を付ける",
    "数値は小数点以下 6 桁の固定書式にする（score のみ）"
  ],
  "引数": { "evaluation": "診断する評価結果" },
  "戻り値": { "vector<AIDiagnostic>": "キーと値の組（キーの順は上の順）" },
  "副作用": "なし"
}
*/
std::vector<AIDiagnostic> stable_diagnostics(const StableEvaluation& evaluation) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.6f", evaluation.normalized_score);
    return {
        {"stable.proven_diff", std::to_string(evaluation.proven_diff)},
        {"stable.estimated_diff", std::to_string(evaluation.estimated_diff)},
        {"stable.corner_diff", std::to_string(evaluation.corner_diff)},
        {"stable.edge_diff", std::to_string(evaluation.edge_diff)},
        {"stable.components", "proven:exact_proof,estimated:heuristic"},
        {"stable.normalized_score", buffer},
    };
}

}  // namespace kadoka::othello::stable
