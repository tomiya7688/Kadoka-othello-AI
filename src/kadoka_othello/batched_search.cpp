#include "kadoka_othello/batched_search.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

#include "kadoka_othello/rules.hpp"

namespace kadoka::othello::batched_search {

namespace {

// posterior policy の温度（exp(β · Q) の β）。Issue #167 の仕様で固定した値
constexpr double kPosteriorBeta = 4.0;

// 合成推論器の版の識別子
constexpr const char* kSyntheticFingerprint = "synthetic-policy-value:v1";

/*
{
  "責務": { "splitmix64": "64 ビットの値を混ぜ、合成推論器の決定的な乱数の元にする" },
  "引数": { "x": "入力の値" },
  "戻り値": { "uint64": "混ぜた値" }
}
*/
std::uint64_t splitmix64(std::uint64_t x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

/*
{
  "責務": { "unit_interval": "64 ビットの値を 0 以上 1 未満の実数にする" },
  "引数": { "x": "入力の値" },
  "戻り値": { "double": "0 以上 1 未満" }
}
*/
double unit_interval(std::uint64_t x) {
    return static_cast<double>(x >> 11) * (1.0 / 9007199254740992.0);
}

/*
{
  "責務": { "hash_request": "盤面・手番を FNV-1a でハッシュする（合成推論器の入力の同一性）" },
  "引数": { "request": "局面の入力" },
  "戻り値": { "uint64": "ハッシュ値" }
}
*/
std::uint64_t hash_request(const NetworkRequest& request) {
    std::uint64_t hash = 1469598103934665603ULL;
    const auto mix = [&hash](std::uint64_t value) {
        hash ^= value;
        hash *= 1099511628211ULL;
    };
    const std::size_t size = request.board.size();
    mix(size);
    mix(static_cast<std::uint64_t>(request.side));
    for (std::size_t row = 0; row < size; ++row) {
        for (std::size_t col = 0; col < size; ++col) {
            mix(static_cast<std::uint64_t>(request.board.at(Position{row, col})));
        }
    }
    return hash;
}

/*
{
  "責務": { "normalize_policy": "推論器の policy を合法手の数に合わせ、非負にして合計 1 にする" },
  "処理": [
    "長さが合法手の数と違えば例外",
    "負の値は 0 として扱う",
    "合計が 0 なら一様分布にする"
  ],
  "引数": {
    "raw": "推論器が返した policy",
    "count": "合法手の数"
  },
  "戻り値": { "vector<double>": "合計 1 の prior" },
  "エラー": { "invalid_argument": "policy の長さが合法手の数と一致しない" }
}
*/
std::vector<double> normalize_policy(const std::vector<double>& raw, std::size_t count) {
    if (raw.size() != count) {
        throw std::invalid_argument("policy の長さが合法手の数と一致しない");
    }
    std::vector<double> out(count, 0.0);
    double sum = 0.0;
    for (std::size_t i = 0; i < count; ++i) {
        out[i] = std::max(0.0, raw[i]);
        sum += out[i];
    }
    if (count == 0) {
        return out;
    }
    if (sum <= 0.0) {
        std::fill(out.begin(), out.end(), 1.0 / static_cast<double>(count));
        return out;
    }
    for (double& value : out) {
        value /= sum;
    }
    return out;
}

/*
{
  "責務": { "terminal_value": "終局の局面の価値を、石差から手番側の価値（0・0.5・1）にする" },
  "引数": {
    "board": "終局の盤面",
    "side": "価値を見る側"
  },
  "戻り値": { "double": "勝ちなら 1、引き分けなら 0.5、負けなら 0" }
}
*/
double terminal_value(const Board& board, Player side) {
    const std::int64_t black = static_cast<std::int64_t>(board.count(Cell::Black));
    const std::int64_t white = static_cast<std::int64_t>(board.count(Cell::White));
    const std::int64_t diff = side == Player::Black ? black - white : white - black;
    if (diff > 0) {
        return 1.0;
    }
    return diff < 0 ? 0.0 : 0.5;
}

/*
{
  "責務": { "Node": "木の 1 ノード。局面・手番・根からの辺の手・統計（仮想訪問を含む）を持つ" },
  "フィールド": {
    "board": "局面（コピーして持つ）",
    "side": "この局面の手番（パスで相手に移る時は相手）",
    "move": "親から見てこのノードへ続く手（根は空）",
    "first_child": "子の先頭のノード番号。子は連続して格納する（contiguous node storage）",
    "child_count": "子の数。0 なら未展開（終局を含む）",
    "depth": "根からの深さ",
    "terminal": "両者が打てない終局か",
    "queued": "この波で既に葉として推論に回したか（同じ葉の重複を防ぐ）",
    "visits": "逆伝播で戻った試行数",
    "pending": "この波の中の仮想訪問数（推論の結果が戻るまでの負けの扱い）",
    "value_sum": "この手番側から見た価値の和",
    "prior": "親の policy の値（合法手の中で正規化したもの）"
  }
}
*/
struct Node {
    Board board;
    Player side{Player::Black};
    Position move{};
    std::uint32_t first_child{0};
    std::uint32_t child_count{0};
    std::uint32_t depth{0};
    bool terminal{false};
    bool queued{false};
    std::uint64_t visits{0};
    std::uint64_t pending{0};
    double value_sum{0.0};
    double prior{0.0};
};

/*
{
  "責務": { "WaveItem": "1 波の中で選んだ 1 つの葉。経路・葉の合法手・終局かどうかを持つ" },
  "フィールド": {
    "path": "根から葉までのノード番号（根を含む）",
    "legal": "葉の合法手（推論の入力に使う）",
    "terminal": "終局の葉か（推論せず石差で評価する）"
  }
}
*/
struct WaveItem {
    std::vector<std::uint32_t> path;
    std::vector<Position> legal;
    bool terminal{false};
};

/*
{
  "責務": { "Searcher": "breadth-first batched 探索の実行器。木・推論器・設定を持ち、波を繰り返して結果を作る" },
  "処理": [
    "根を 1 回推論して展開し、以後は波（wave_size 個の葉の選択・推論・展開・逆伝播）を試行上限まで繰り返す",
    "推論器の batch 上限を超える波は chunk に分けて推論する"
  ],
  "補足": ["木の記憶は連続した vector に置き、子は連続したノード番号で持つ"]
}
*/
class Searcher {
public:
    /*
    {
      "責務": { "Searcher": "実行器を作る。設定と推論器を借りる" },
      "引数": {
        "config": "探索の設定（呼び出し前に検証済み）",
        "network": "推論器（借用）"
      }
    }
    */
    Searcher(const BatchedSearchConfig& config, PolicyValueNetwork& network)
        : config_(config), network_(network) {}

    /*
    {
      "責務": { "run": "根から探索を行い、結果を作る" },
      "引数": {
        "root_board": "根の盤面",
        "root_side": "根の手番"
      },
      "戻り値": { "BatchedSearchResult": "探索の結果" }
    }
    */
    [[nodiscard]] BatchedSearchResult run(const Board& root_board, Player root_side);

private:
    /*
    {
      "責務": { "infer": "推論要求を上限ごとの chunk に分けて推論器を呼び、出力を同じ順で返す" },
      "引数": { "requests": "推論要求の列" },
      "戻り値": { "vector<NetworkOutput>": "requests と同じ長さ・同じ順" },
      "副作用": "推論の呼び出し回数と局面数を計測に加える"
    }
    */
    std::vector<NetworkOutput> infer(const std::vector<NetworkRequest>& requests);

    /*
    {
      "責務": { "expand": "葉を展開し、合法手ごとの子を連続して作る。メモリ上限を超えるなら作らない" },
      "処理": [
        "上限（max_nodes）を超えるなら false を返し、何もしない",
        "子の手番は、相手に合法手があれば相手、無ければ同じ側（パス）",
        "子の両者が打てないなら終局の葉にする"
      ],
      "引数": {
        "index": "展開する葉のノード番号",
        "legal": "葉の合法手",
        "output": "葉の推論結果"
      },
      "戻り値": { "bool": "展開したら真。メモリ上限で展開しなかったら偽" }
    }
    */
    bool expand(std::uint32_t index, const std::vector<Position>& legal, const NetworkOutput& output);

    /*
    {
      "責務": { "select_path": "根から PUCT 形の式で子を選び、葉までの経路を返す" },
      "処理": [
        "子がある間は、score が最大の子へ降りる（同点は先に並んだ子）",
        "score = Q + c · P · √(N_親) / (1 + N_子)。N は仮想訪問を含む",
        "仮想訪問は Q の分母だけに入り、価値の和には入らない（同じ波で同じ手を選びにくくする）"
      ],
      "戻り値": { "vector<uint32_t>": "根から葉までのノード番号（根を含む）" }
    }
    */
    [[nodiscard]] std::vector<std::uint32_t> select_path() const;

    /*
    {
      "責務": { "backup": "葉の価値を経路の全ノードへ逆伝播し、仮想訪問を戻す" },
      "引数": {
        "path": "根から葉までのノード番号",
        "leaf_value": "葉の手番側から見た価値（0 から 1）",
        "leaf_side": "葉の手番"
      },
      "副作用": "各ノードの訪問数・価値の和・仮想訪問数を変える"
    }
    */
    void backup(const std::vector<std::uint32_t>& path, double leaf_value, Player leaf_side);

    /*
    {
      "責務": { "score_child": "親の手番から見た子の選択点数を返す" },
      "引数": {
        "child": "子ノード",
        "parent": "親ノード"
      },
      "戻り値": { "double": "大きいほど選ばれやすい" }
    }
    */
    [[nodiscard]] double score_child(const Node& child, const Node& parent) const;

    /*
    {
      "責務": { "should_stop": "キャンセルや deadline の要求があるかを、波の境界で確かめる" },
      "戻り値": { "optional<StopReason>": "止めるなら理由、続けるなら空" }
    }
    */
    [[nodiscard]] std::optional<StopReason> should_stop() const;

    const BatchedSearchConfig& config_;
    PolicyValueNetwork& network_;
    std::vector<Node> nodes_;
    BatchedSearchMetrics metrics_;
    double root_value_{0.5};
};

std::vector<NetworkOutput> Searcher::infer(const std::vector<NetworkRequest>& requests) {
    std::vector<NetworkOutput> outputs;
    if (requests.empty()) {
        return outputs;
    }
    const std::size_t chunk_size = std::max<std::size_t>(1, network_.max_batch_size());
    outputs.reserve(requests.size());
    for (std::size_t start = 0; start < requests.size(); start += chunk_size) {
        const std::size_t end = std::min(requests.size(), start + chunk_size);
        const std::vector<NetworkRequest> chunk(requests.begin() + static_cast<std::ptrdiff_t>(start),
                                                requests.begin() + static_cast<std::ptrdiff_t>(end));
        std::vector<NetworkOutput> part = network_.evaluate_batch(chunk);
        if (part.size() != chunk.size()) {
            throw std::runtime_error("推論器の出力の数が入力と一致しない");
        }
        for (NetworkOutput& output : part) {
            outputs.push_back(std::move(output));
        }
        ++metrics_.inference_calls;
        metrics_.inference_positions += chunk.size();
    }
    return outputs;
}

bool Searcher::expand(std::uint32_t index, const std::vector<Position>& legal, const NetworkOutput& output) {
    if (legal.size() > config_.max_nodes - std::min(config_.max_nodes, nodes_.size())) {
        return false;
    }
    const std::vector<double> priors = normalize_policy(output.policy, legal.size());
    // 参照が無効にならないように、親の情報を先に複製する
    const Board parent_board = nodes_[index].board;
    const Player parent_side = nodes_[index].side;
    const std::uint32_t parent_depth = nodes_[index].depth;
    const auto first_child = static_cast<std::uint32_t>(nodes_.size());

    for (std::size_t i = 0; i < legal.size(); ++i) {
        Node child;
        child.board = parent_board;
        rules::apply_move(child.board, legal[i], parent_side);
        const Player opponent_side = opponent(parent_side);
        child.side = rules::has_legal_move(child.board, opponent_side) ? opponent_side : parent_side;
        child.terminal = !rules::has_legal_move(child.board, child.side);
        child.move = legal[i];
        child.depth = parent_depth + 1;
        child.prior = priors[i];
        nodes_.push_back(std::move(child));
    }
    nodes_[index].first_child = first_child;
    nodes_[index].child_count = static_cast<std::uint32_t>(legal.size());
    return true;
}

std::vector<std::uint32_t> Searcher::select_path() const {
    std::vector<std::uint32_t> path{0};
    std::uint32_t current = 0;
    while (nodes_[current].child_count > 0) {
        const Node& parent = nodes_[current];
        double best_score = -std::numeric_limits<double>::infinity();
        std::uint32_t best_child = parent.first_child;
        for (std::uint32_t k = 0; k < parent.child_count; ++k) {
            const std::uint32_t candidate = parent.first_child + k;
            const double score = score_child(nodes_[candidate], parent);
            if (score > best_score) {
                best_score = score;
                best_child = candidate;
            }
        }
        path.push_back(best_child);
        current = best_child;
    }
    return path;
}

double Searcher::score_child(const Node& child, const Node& parent) const {
    const double visits_with_pending = static_cast<double>(child.visits + child.pending);
    double q = 0.5;
    if (visits_with_pending > 0.0) {
        // 親の手番側から見た価値の和（仮想訪問は 0 として数える＝親にとって不利）
        const double real_visits = static_cast<double>(child.visits);
        const double parent_sum = child.side == parent.side ? child.value_sum : real_visits - child.value_sum;
        q = parent_sum / visits_with_pending;
    }
    const double parent_total = static_cast<double>(parent.visits + parent.pending);
    const double exploration =
        config_.exploration_c * child.prior * std::sqrt(std::max(1.0, parent_total)) / (1.0 + visits_with_pending);
    return q + exploration;
}

void Searcher::backup(const std::vector<std::uint32_t>& path, double leaf_value, Player leaf_side) {
    for (std::size_t k = 0; k < path.size(); ++k) {
        Node& node = nodes_[path[k]];
        ++node.visits;
        node.value_sum += node.side == leaf_side ? leaf_value : 1.0 - leaf_value;
        if (k > 0) {
            --node.pending;
        }
    }
}

std::optional<StopReason> Searcher::should_stop() const {
    if (config_.cancel != nullptr && config_.cancel->load()) {
        return StopReason::Cancelled;
    }
    if (config_.deadline.has_value() && std::chrono::steady_clock::now() >= *config_.deadline) {
        return StopReason::Deadline;
    }
    return std::nullopt;
}

BatchedSearchResult Searcher::run(const Board& root_board, Player root_side) {
    BatchedSearchResult result;
    result.network_fingerprint = network_.fingerprint();

    const std::vector<Position> root_legal = rules::legal_moves(root_board, root_side);
    if (root_legal.empty()) {
        result.stop_reason = StopReason::NoLegalMove;
        result.metrics.node_count = 1;
        return result;
    }

    Node root;
    root.board = root_board;
    root.side = root_side;
    nodes_.push_back(std::move(root));

    // 根を 1 回推論して展開する（この推論も推論回数に数える）
    const std::vector<NetworkOutput> root_outputs = infer({NetworkRequest{root_board, root_side, root_legal}});
    root_value_ = std::clamp(root_outputs.front().value, 0.0, 1.0);
    if (!expand(0, root_legal, root_outputs.front())) {
        result.stop_reason = StopReason::MemoryCap;
        metrics_.node_count = nodes_.size();
        result.metrics = metrics_;
        return result;
    }

    StopReason reason = StopReason::BudgetExhausted;
    std::uint64_t attempts = 0;
    const std::size_t wave_limit = std::max<std::size_t>(1, config_.wave_size);

    while (attempts < config_.simulation_budget) {
        if (const std::optional<StopReason> stop = should_stop(); stop.has_value()) {
            reason = *stop;
            break;
        }

        // 1. 選択：同じ波の中で、経路に仮想訪問を入れながら葉を集める
        std::vector<WaveItem> wave;
        const std::uint64_t remaining = config_.simulation_budget - attempts;
        const std::size_t slots = static_cast<std::size_t>(std::min<std::uint64_t>(wave_limit, remaining));
        for (std::size_t slot = 0; slot < slots; ++slot) {
            ++attempts;
            std::vector<std::uint32_t> path = select_path();
            const std::uint32_t leaf = path.back();
            if (nodes_[leaf].queued) {
                ++metrics_.collisions;
                continue;
            }
            nodes_[leaf].queued = true;
            for (std::size_t k = 1; k < path.size(); ++k) {
                ++nodes_[path[k]].pending;
            }
            metrics_.max_depth = std::max<std::uint64_t>(metrics_.max_depth, nodes_[leaf].depth);
            WaveItem item;
            item.path = std::move(path);
            item.terminal = nodes_[leaf].terminal;
            if (!item.terminal) {
                item.legal = rules::legal_moves(nodes_[leaf].board, nodes_[leaf].side);
            }
            wave.push_back(std::move(item));
        }
        ++metrics_.waves;

        // 2. 推論：終局以外の葉をまとめて 1 回（上限を超えたら chunk に分ける）
        std::vector<NetworkRequest> requests;
        for (const WaveItem& item : wave) {
            if (!item.terminal) {
                const Node& leaf = nodes_[item.path.back()];
                requests.push_back(NetworkRequest{leaf.board, leaf.side, item.legal});
            } else {
                ++metrics_.terminal_leaves;
            }
        }
        const std::vector<NetworkOutput> outputs = infer(requests);

        // 3. 展開と逆伝播
        bool capped = false;
        std::size_t next_output = 0;
        for (const WaveItem& item : wave) {
            const std::uint32_t leaf_index = item.path.back();
            const Player leaf_side = nodes_[leaf_index].side;
            double value = 0.5;
            if (item.terminal) {
                value = terminal_value(nodes_[leaf_index].board, leaf_side);
            } else {
                const NetworkOutput& output = outputs[next_output++];
                value = std::clamp(output.value, 0.0, 1.0);
                if (!expand(leaf_index, item.legal, output)) {
                    capped = true;
                }
            }
            backup(item.path, value, leaf_side);
        }
        for (const WaveItem& item : wave) {
            nodes_[item.path.back()].queued = false;
        }

        if (capped) {
            reason = StopReason::MemoryCap;
            break;
        }
    }

    // 結果：根の合法手ごとの成績・posterior・選ぶ手
    const Node& root_node = nodes_[0];
    metrics_.simulations = root_node.visits;
    metrics_.node_count = nodes_.size();
    result.stop_reason = reason;

    result.root_moves.reserve(root_node.child_count);
    std::vector<double> qs;
    for (std::uint32_t k = 0; k < root_node.child_count; ++k) {
        const Node& child = nodes_[root_node.first_child + k];
        BatchedRootMove entry;
        entry.move = child.move;
        entry.visits = child.visits;
        entry.prior = child.prior;
        if (child.visits == 0) {
            entry.value = root_value_;
        } else {
            const double sum = child.side == root_node.side ? child.value_sum
                                                            : static_cast<double>(child.visits) - child.value_sum;
            entry.value = sum / static_cast<double>(child.visits);
        }
        qs.push_back(entry.value);
        result.root_moves.push_back(entry);
    }

    // posterior policy：prior × exp(β · Q) を正規化する（最大値を引いて溢れを防ぐ）
    if (!result.root_moves.empty()) {
        double max_q = -std::numeric_limits<double>::infinity();
        for (const double q : qs) {
            max_q = std::max(max_q, q);
        }
        double total = 0.0;
        for (std::size_t k = 0; k < result.root_moves.size(); ++k) {
            const double weight = result.root_moves[k].prior * std::exp(kPosteriorBeta * (qs[k] - max_q));
            result.root_moves[k].posterior = weight;
            total += weight;
        }
        for (BatchedRootMove& entry : result.root_moves) {
            entry.posterior = total > 0.0 ? entry.posterior / total : 1.0 / static_cast<double>(result.root_moves.size());
        }

        // 選ぶ手：訪問数が最大（同数なら平均価値、それも同じなら先に並んだ手）
        std::size_t best = 0;
        for (std::size_t k = 1; k < result.root_moves.size(); ++k) {
            const BatchedRootMove& candidate = result.root_moves[k];
            const BatchedRootMove& current = result.root_moves[best];
            if (candidate.visits > current.visits || (candidate.visits == current.visits && candidate.value > current.value)) {
                best = k;
            }
        }
        result.best_move = result.root_moves[best].move;
    }

    result.metrics = metrics_;
    return result;
}

}  // namespace

double BatchedSearchMetrics::average_batch_size() const noexcept {
    if (inference_calls == 0) {
        return 0.0;
    }
    return static_cast<double>(inference_positions) / static_cast<double>(inference_calls);
}

SyntheticPolicyValueNetwork::SyntheticPolicyValueNetwork(std::size_t max_batch)
    : max_batch_(std::max<std::size_t>(1, max_batch)) {}

std::vector<NetworkOutput> SyntheticPolicyValueNetwork::evaluate_batch(const std::vector<NetworkRequest>& requests) {
    ++calls_;
    positions_ += requests.size();
    std::vector<NetworkOutput> outputs;
    outputs.reserve(requests.size());
    for (const NetworkRequest& request : requests) {
        const std::uint64_t hash = hash_request(request);
        NetworkOutput output;
        output.policy.reserve(request.legal.size());
        for (const Position move : request.legal) {
            const std::uint64_t key = splitmix64(hash ^ (move.row * 1000003ULL + move.col));
            output.policy.push_back(0.5 + unit_interval(key));
        }
        output.value = 0.25 + 0.5 * unit_interval(splitmix64(hash ^ 0x5bd1e995ULL));
        outputs.push_back(std::move(output));
    }
    return outputs;
}

std::size_t SyntheticPolicyValueNetwork::max_batch_size() const noexcept {
    return max_batch_;
}

std::string SyntheticPolicyValueNetwork::fingerprint() const {
    return kSyntheticFingerprint;
}

std::uint64_t SyntheticPolicyValueNetwork::inference_calls() const noexcept {
    return calls_;
}

std::uint64_t SyntheticPolicyValueNetwork::inference_positions() const noexcept {
    return positions_;
}

BatchedSearchResult run_batched_search(
    const Board& root_board,
    Player root_side,
    PolicyValueNetwork& network,
    const BatchedSearchConfig& config) {
    if (config.simulation_budget == 0) {
        throw std::invalid_argument("simulation_budget は 1 以上が必要");
    }
    if (config.wave_size == 0) {
        throw std::invalid_argument("wave_size は 1 以上が必要");
    }
    if (config.max_nodes == 0) {
        throw std::invalid_argument("max_nodes は 1 以上が必要");
    }
    Searcher searcher(config, network);
    return searcher.run(root_board, root_side);
}

}  // namespace kadoka::othello::batched_search
