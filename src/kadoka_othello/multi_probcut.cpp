#include "kadoka_othello/multi_probcut.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>

#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/strong_search.hpp"

namespace kadoka::othello::multi_probcut {

namespace {

// 全窓の境界（strong_search の既定と同じ範囲）
constexpr int kFullLow = std::numeric_limits<int>::min() / 2;
constexpr int kFullHigh = std::numeric_limits<int>::max() / 2;

// 校正の局面数と種。検証データは 3 個に 1 個（index % 3 == 2）
constexpr std::size_t kCalibrationPositions = 60;
constexpr std::uint64_t kCalibrationSeed = 0x162;
// 訓練データがこれ未満の組は使わない
constexpr std::size_t kMinTrainSamples = 16;
// 校正の対象の (浅い, 深い) の組。深さの差は 2 で固定
constexpr std::size_t kCalibrationPairs[][2] = {{2, 4}, {3, 5}};

/*
{
  "責務": { "next_random": "splitmix64 で次の乱数を作る（処理系に依らず決定的）" },
  "引数": { "state": "乱数の状態。呼ぶたびに進む" },
  "戻り値": { "uint64_t": "次の乱数" }
}
*/
std::uint64_t next_random(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/*
{
  "責務": { "initial_position": "8x8 の標準の初期局面を作る" },
  "戻り値": { "Board": "中央4マスに石を置いた盤面" }
}
*/
Board initial_position() {
    Board board(8);
    board.set(Position{3, 3}, Cell::White);
    board.set(Position{3, 4}, Cell::Black);
    board.set(Position{4, 3}, Cell::Black);
    board.set(Position{4, 4}, Cell::White);
    return board;
}

/*
{
  "責務": { "reference_value": "局面の値を、全窓の固定深さ alpha-beta（PVS）で求める（校正の参照値）" },
  "引数": { "position": "局面", "depth": "読む深さ" },
  "戻り値": { "int": "手番側視点の値" }
}
*/
int reference_value(const SyntheticPosition& position, std::size_t depth) {
    strong_search::SearchCounter counter;
    const auto value = strong_search::negamax_pvs_fixed_depth(
        position.board, position.side, depth, kFullLow, kFullHigh, false, counter, nullptr, nullptr);
    if (!value) throw std::logic_error("calibration search was exhausted without a node limit");
    return *value;
}

/*
{
  "責務": { "fit_pair": "1組の (浅い, 深い) について、訓練データで回帰し、検証データで sigma を求める" },
  "処理": [
    "訓練データの最小二乗で傾き a と切片 b を求める（分散が0なら valid を偽）",
    "検証データの残差 deep - (a*shallow + b) の二乗平均の平方根を sigma にする"
  ],
  "引数": {
    "shallow_values": "全局面の浅い値",
    "deep_values": "全局面の深い値（shallow_values と同じ並び）",
    "shallow_depth": "浅い深さ",
    "deep_depth": "深い深さ"
  },
  "戻り値": { "ProbCutEntry": "校正の結果" }
}
*/
probcut::ProbCutEntry fit_pair(
    const std::vector<int>& shallow_values,
    const std::vector<int>& deep_values,
    std::size_t shallow_depth,
    std::size_t deep_depth) {
    probcut::ProbCutEntry entry;
    entry.shallow_depth = shallow_depth;
    entry.deep_depth = deep_depth;

    // 訓練（index % 3 != 2）の平均と共分散
    double sum_s = 0.0;
    double sum_d = 0.0;
    std::size_t train = 0;
    for (std::size_t i = 0; i < shallow_values.size(); ++i) {
        if (i % 3 == 2) continue;
        sum_s += shallow_values[i];
        sum_d += deep_values[i];
        ++train;
    }
    if (train < kMinTrainSamples) return entry;
    const double mean_s = sum_s / static_cast<double>(train);
    const double mean_d = sum_d / static_cast<double>(train);
    double cov = 0.0;
    double var = 0.0;
    for (std::size_t i = 0; i < shallow_values.size(); ++i) {
        if (i % 3 == 2) continue;
        const double ds = shallow_values[i] - mean_s;
        const double dd = deep_values[i] - mean_d;
        cov += ds * dd;
        var += ds * ds;
    }
    if (var <= 0.0) return entry;
    entry.slope = cov / var;
    entry.intercept = mean_d - entry.slope * mean_s;
    entry.train_samples = train;

    // 検証（index % 3 == 2）の残差の二乗平均の平方根を sigma にする
    double squared = 0.0;
    std::size_t validation = 0;
    for (std::size_t i = 0; i < shallow_values.size(); ++i) {
        if (i % 3 != 2) continue;
        const double residual = deep_values[i] - (entry.slope * shallow_values[i] + entry.intercept);
        squared += residual * residual;
        ++validation;
    }
    if (validation == 0) return entry;
    entry.validation_samples = validation;
    entry.sigma = std::sqrt(squared / static_cast<double>(validation));
    entry.valid = entry.slope > 0.0;
    return entry;
}

}  // namespace

/*
{
  "責務": { "make_synthetic_positions": "初期局面から決定的な乱数で合法手を選び、中盤の局面を count 個作る" },
  "処理": [
    "splitmix64 を seed から作り、各局面の手数を 8〜30 手の範囲で決める",
    "手番側に合法手が無ければパスし、両者とも無ければその局面は捨てる",
    "同じ seed と count なら、常に同じ局面の並びを返す"
  ],
  "引数": {
    "count": "作る局面の数",
    "seed": "乱数の種。校正と実験で別の種を使い、保留データを分ける"
  },
  "戻り値": { "vector<SyntheticPosition>": "count 個の局面（終局の局面は含まない）" },
  "副作用": "なし"
}
*/
std::vector<SyntheticPosition> make_synthetic_positions(std::size_t count, std::uint64_t seed) {
    std::vector<SyntheticPosition> positions;
    positions.reserve(count);
    std::uint64_t state = seed;
    // 終局ばかりで進まない時の安全装置（生成の試行回数の上限）
    const std::size_t max_attempts = count * 20 + 100;
    for (std::size_t attempt = 0; attempt < max_attempts && positions.size() < count; ++attempt) {
        Board board = initial_position();
        Player side = Player::Black;
        const std::size_t plies = 8 + static_cast<std::size_t>(next_random(state) % 23);
        bool ended = false;
        for (std::size_t ply = 0; ply < plies; ++ply) {
            const auto legal = rules::legal_moves(board, side);
            if (legal.empty()) {
                if (!rules::has_legal_move(board, opponent(side))) {
                    ended = true;
                    break;
                }
                side = opponent(side);
                continue;
            }
            const Position move = legal[static_cast<std::size_t>(next_random(state) % legal.size())];
            rules::apply_move(board, move, side);
            side = opponent(side);
        }
        if (ended) continue;
        // 手番側に合法手が無ければ、パスして相手番にする（両者無しなら捨てる）
        if (rules::legal_moves(board, side).empty()) {
            if (!rules::has_legal_move(board, opponent(side))) continue;
            side = opponent(side);
        }
        positions.push_back(SyntheticPosition{board, side});
    }
    return positions;
}

/*
{
  "責務": { "default_calibration": "既定の校正（(浅い,深い) = (2,4)・(3,5)）を合成局面から求め、一度だけ計算して返す" },
  "処理": [
    "校正用の局面（seed 0x162・60 局面）を作る。3個に1個を検証データ、残りを訓練データにする",
    "各組について、浅い値と深い値を negamax_pvs_fixed_depth で全窓に読む（PVS の値は全窓の厳密値と一致する）",
    "訓練データで deep ≈ slope*shallow + intercept を最小二乗で求め、検証データの残差の RMS を sigma にする",
    "訓練データが 16 未満、または slope が正でない組は valid を偽にする"
  ],
  "戻り値": { "const vector<ProbCutEntry>&": "浅い深さの順に並んだ校正の組" },
  "副作用": "初回の呼び出しで探索を行う（静的な変数に保存し、以後は再計算しない）",
  "補足": ["実際の係数と sigma は doc/multi-probcut.md に記録している"]
}
*/
const std::vector<probcut::ProbCutEntry>& default_calibration() {
    static const std::vector<probcut::ProbCutEntry> entries = [] {
        const auto positions = make_synthetic_positions(kCalibrationPositions, kCalibrationSeed);
        std::vector<probcut::ProbCutEntry> result;
        for (const auto& pair : kCalibrationPairs) {
            std::vector<int> shallow_values;
            std::vector<int> deep_values;
            shallow_values.reserve(positions.size());
            deep_values.reserve(positions.size());
            for (const auto& position : positions) {
                shallow_values.push_back(reference_value(position, pair[0]));
                deep_values.push_back(reference_value(position, pair[1]));
            }
            result.push_back(fit_pair(shallow_values, deep_values, pair[0], pair[1]));
        }
        return result;
    }();
    return entries;
}

/*
{
  "責務": { "enabled_default_config": "既定の校正を使う、有効な MPC の設定を作る" },
  "戻り値": { "ProbCutConfig": "enabled が真で、entries に default_calibration() を入れた設定（confidence・min_empties・value_limit は既定値）" }
}
*/
probcut::ProbCutConfig enabled_default_config() {
    probcut::ProbCutConfig config;
    config.enabled = true;
    config.entries = default_calibration();
    return config;
}

/*
{
  "責務": { "search_root_probcut": "根の全合法手を alpha-beta（根の窓を狭めながら）で読み、MPC の設定の有無で比べられる結果を返す" },
  "処理": [
    "根の各手を、これまでの最良値を alpha として読む。最良値より大きい手だけが最善の候補になる（最善手と最善値は窓の外の境界に影響されない）",
    "子の節は strong_search::negamax_fixed_depth で読み、config が有効なら MPC が子孫の節で働く",
    "根の節では MPC を適用しない（根は常に厳密に読む）"
  ],
  "引数": {
    "board": "根の盤面",
    "side": "根の手番",
    "depth": "根の手を含む読みの深さ（1 以上）",
    "config": "MPC の設定。null なら MPC を使わない",
    "stats": "MPC の統計の書き出し先。null なら書かない"
  },
  "戻り値": { "RootProbCutResult": "合法手が無ければ has_move が偽" },
  "副作用": "stats の件数を増やす"
}
*/
RootProbCutResult search_root_probcut(
    const Board& board,
    Player side,
    std::size_t depth,
    const probcut::ProbCutConfig* config,
    probcut::ProbCutStats* stats) {
    if (depth == 0) throw std::invalid_argument("search_root_probcut requires depth >= 1");
    RootProbCutResult result;
    const auto legal = rules::legal_moves(board, side);
    if (legal.empty()) return result;

    strong_search::SearchCounter counter;
    counter.probcut = config;
    counter.probcut_stats = stats;
    int alpha = kFullLow;
    for (const Position move : legal) {
        Board child = board;
        if (!rules::apply_move(child, move, side)) {
            throw std::logic_error("search_root_probcut received an illegal generated move");
        }
        // 根の窓は alpha から全窓の上端まで。子は -(根の最良値) を上限にして読む
        const auto child_value = strong_search::negamax_fixed_depth(
            child, opponent(side), depth - 1, -kFullHigh, -alpha, false, counter, nullptr, nullptr);
        if (!child_value) throw std::logic_error("search_root_probcut was exhausted without a node limit");
        const int value = -*child_value;
        // 同点は先に出た手を残す（決定的）。最良値より大きい時だけ更新する
        if (!result.has_move || value > result.value) {
            result.has_move = true;
            result.best_move = move;
            result.value = value;
            alpha = value;
        }
    }
    result.nodes = counter.nodes;
    return result;
}

/*
{
  "責務": { "run_probcut_experiment": "同じ局面の集合で、MPC 無効と有効の根の探索を行い、局面ごとの差を返す" },
  "処理": [
    "各局面について search_root_probcut を config なし（無効）と config あり（有効）で1回ずつ読む",
    "最善手・値・ノード数を並べ、一致の有無を記録する"
  ],
  "引数": {
    "positions": "局面の集合（make_synthetic_positions の結果など）",
    "depth": "根の読みの深さ",
    "config": "有効にする MPC の設定（enabled は真で渡す）"
  },
  "戻り値": { "vector<ProbCutExperimentRow>": "局面の順の行" },
  "副作用": "なし（統計は行の中に入れる）"
}
*/
std::vector<ProbCutExperimentRow> run_probcut_experiment(
    const std::vector<SyntheticPosition>& positions,
    std::size_t depth,
    const probcut::ProbCutConfig& config) {
    std::vector<ProbCutExperimentRow> rows;
    rows.reserve(positions.size());
    for (std::size_t index = 0; index < positions.size(); ++index) {
        const auto& position = positions[index];
        const RootProbCutResult off = search_root_probcut(position.board, position.side, depth, nullptr, nullptr);
        ProbCutExperimentRow row;
        row.index = index;
        row.off_move = off.best_move;
        row.off_value = off.value;
        row.off_nodes = off.nodes;
        const RootProbCutResult on = search_root_probcut(position.board, position.side, depth, &config, &row.stats);
        row.on_move = on.best_move;
        row.on_value = on.value;
        row.on_nodes = on.nodes;
        row.same_move = off.has_move && on.has_move && off.best_move == on.best_move;
        row.same_value = off.value == on.value;
        rows.push_back(row);
    }
    return rows;
}

/*
{
  "責務": { "summarize_probcut_experiment": "実験の行を集計する" },
  "引数": { "rows": "run_probcut_experiment の行" },
  "戻り値": { "ProbCutExperimentSummary": "一致率・平均の差・ノード数の比・統計の合計" }
}
*/
ProbCutExperimentSummary summarize_probcut_experiment(const std::vector<ProbCutExperimentRow>& rows) {
    ProbCutExperimentSummary summary;
    summary.positions = rows.size();
    double diff_sum = 0.0;
    for (const auto& row : rows) {
        if (row.same_move) ++summary.same_move_count;
        if (row.same_value) ++summary.same_value_count;
        diff_sum += std::abs(static_cast<double>(row.on_value) - static_cast<double>(row.off_value));
        summary.off_nodes_total += row.off_nodes;
        summary.on_nodes_total += row.on_nodes;
        summary.stats_total.attempted += row.stats.attempted;
        summary.stats_total.accepted += row.stats.accepted;
        summary.stats_total.verified += row.stats.verified;
        summary.stats_total.false_cut += row.stats.false_cut;
    }
    if (!rows.empty()) summary.mean_abs_value_diff = diff_sum / static_cast<double>(rows.size());
    if (summary.off_nodes_total > 0) {
        summary.node_ratio = static_cast<double>(summary.on_nodes_total) / static_cast<double>(summary.off_nodes_total);
    }
    return summary;
}

}  // namespace kadoka::othello::multi_probcut
