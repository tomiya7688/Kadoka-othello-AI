#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/batched_search.hpp"
#include "kadoka_othello/board.hpp"
#include "kadoka_othello/rules.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::batched_search;

namespace {

// 盤面の大きさごとの開始局面（合成データ）
Board start_board(std::size_t size) {
    Board board(size);
    board.reset();
    return board;
}

// 探索の設定（合成データだけを使う）
BatchedSearchConfig make_config(std::uint64_t budget, std::size_t wave) {
    BatchedSearchConfig config;
    config.simulation_budget = budget;
    config.wave_size = wave;
    return config;
}

// 推論器を 1 局面ずつ呼ぶ薄い包み。batch の結果と逐次の結果を比べるための基準にする
class SingleItemNetwork final : public PolicyValueNetwork {
public:
    explicit SingleItemNetwork(PolicyValueNetwork& inner) : inner_(inner) {}

    std::vector<NetworkOutput> evaluate_batch(const std::vector<NetworkRequest>& requests) override {
        std::vector<NetworkOutput> outputs;
        for (const NetworkRequest& request : requests) {
            outputs.push_back(inner_.evaluate_batch({request}).front());
        }
        return outputs;
    }

    std::size_t max_batch_size() const noexcept override { return 1; }

    std::string fingerprint() const override { return inner_.fingerprint(); }

private:
    PolicyValueNetwork& inner_;
};

// 同じ合成推論器での batch と 1 件ずつの推論は、出力が完全に一致する（batch の正しさ）
void test_batch_equals_sequential_outputs() {
    SyntheticPolicyValueNetwork batched(64);
    SyntheticPolicyValueNetwork single(1);

    std::vector<NetworkRequest> requests;
    for (const std::size_t size : {6u, 8u, 10u}) {
        const Board board = start_board(size);
        requests.push_back(NetworkRequest{board, Player::Black, rules::legal_moves(board, Player::Black)});
        requests.push_back(NetworkRequest{board, Player::White, rules::legal_moves(board, Player::White)});
    }

    const std::vector<NetworkOutput> together = batched.evaluate_batch(requests);
    KADOKA_REQUIRE(together.size() == requests.size());
    KADOKA_REQUIRE(batched.inference_calls() == 1);
    KADOKA_REQUIRE(batched.inference_positions() == requests.size());

    for (std::size_t i = 0; i < requests.size(); ++i) {
        const NetworkOutput alone = single.evaluate_batch({requests[i]}).front();
        KADOKA_REQUIRE(alone.policy == together[i].policy);
        KADOKA_REQUIRE(alone.value == together[i].value);
    }
    KADOKA_REQUIRE(single.inference_calls() == requests.size());
}

// 推論器の出力は、同じ入力なら常に同じ（合成の固定関数で、学習はしない）
void test_synthetic_network_is_pure() {
    SyntheticPolicyValueNetwork network(8);
    const Board board = start_board(8);
    const NetworkRequest request{board, Player::Black, rules::legal_moves(board, Player::Black)};
    const NetworkOutput first = network.evaluate_batch({request}).front();
    const NetworkOutput second = network.evaluate_batch({request}).front();
    KADOKA_REQUIRE(first.policy == second.policy);
    KADOKA_REQUIRE(first.value == second.value);
    KADOKA_REQUIRE(first.value >= 0.25 && first.value <= 0.75);
    KADOKA_REQUIRE(!network.fingerprint().empty());
}

// batch で推論しても、1 件ずつ推論しても、探索の結果（手・木の大きさ・統計）が一致する
void test_search_batch_matches_sequential_inference() {
    for (const std::size_t size : {6u, 8u, 10u}) {
        SyntheticPolicyValueNetwork batched(8);
        SyntheticPolicyValueNetwork inner(1);
        SingleItemNetwork sequential(inner);

        const BatchedSearchConfig config = make_config(160, 8);
        const BatchedSearchResult with_batch =
            run_batched_search(start_board(size), Player::Black, batched, config);
        const BatchedSearchResult with_single =
            run_batched_search(start_board(size), Player::Black, sequential, config);

        KADOKA_REQUIRE(with_batch.best_move == with_single.best_move);
        KADOKA_REQUIRE(with_batch.root_moves.size() == with_single.root_moves.size());
        for (std::size_t k = 0; k < with_batch.root_moves.size(); ++k) {
            KADOKA_REQUIRE(with_batch.root_moves[k].visits == with_single.root_moves[k].visits);
            KADOKA_REQUIRE(with_batch.root_moves[k].value == with_single.root_moves[k].value);
            KADOKA_REQUIRE(with_batch.root_moves[k].posterior == with_single.root_moves[k].posterior);
        }
        KADOKA_REQUIRE(with_batch.metrics.node_count == with_single.metrics.node_count);
        KADOKA_REQUIRE(with_batch.metrics.simulations == with_single.metrics.simulations);
        KADOKA_REQUIRE(with_batch.metrics.collisions == with_single.metrics.collisions);
        KADOKA_REQUIRE(with_batch.metrics.waves == with_single.metrics.waves);
        // 同じ仕事を、batch は少ない呼び出し回数でこなす
        KADOKA_REQUIRE(with_batch.metrics.inference_positions == with_single.metrics.inference_positions);
        KADOKA_REQUIRE(with_batch.metrics.inference_calls < with_single.metrics.inference_calls);
    }
}

// 波の幅を広げると、推論の呼び出し回数が減り、平均の batch が大きくなる（PUCT 相当の wave = 1 と比べる）
void test_inference_call_count_drops_with_wave() {
    SyntheticPolicyValueNetwork network(64);
    const Board board = start_board(8);

    const BatchedSearchResult sequential = run_batched_search(board, Player::Black, network, make_config(128, 1));
    const std::uint64_t sequential_calls = network.inference_calls();
    const BatchedSearchResult wide = run_batched_search(board, Player::Black, network, make_config(128, 16));
    const std::uint64_t wide_calls = network.inference_calls() - sequential_calls;

    KADOKA_REQUIRE(sequential.metrics.average_batch_size() == 1.0);
    KADOKA_REQUIRE(wide.metrics.average_batch_size() > 1.0);
    KADOKA_REQUIRE(wide_calls < sequential_calls);
    KADOKA_REQUIRE(wide.metrics.inference_calls == wide_calls);
}

// 試行の数が合う：根の訪問数 = 逆伝播した試行、衝突を足すと予算と一致する
void test_budget_accounting() {
    SyntheticPolicyValueNetwork network(16);
    const std::uint64_t budget = 200;
    const BatchedSearchResult result = run_batched_search(start_board(8), Player::Black, network, make_config(budget, 8));

    KADOKA_REQUIRE(result.stop_reason == StopReason::BudgetExhausted);
    KADOKA_REQUIRE(result.metrics.simulations + result.metrics.collisions == budget);

    std::uint64_t child_visits = 0;
    for (const BatchedRootMove& entry : result.root_moves) {
        child_visits += entry.visits;
    }
    KADOKA_REQUIRE(child_visits == result.metrics.simulations);
    KADOKA_REQUIRE(result.metrics.node_count > 1);
    KADOKA_REQUIRE(result.metrics.max_depth >= 1);
}

// 根の posterior と prior は合計 1、選ぶ手は訪問数が最大で、合法手の中にある
void test_posterior_and_best_move() {
    SyntheticPolicyValueNetwork network(16);
    const Board board = start_board(6);
    const std::vector<Position> legal = rules::legal_moves(board, Player::Black);
    const BatchedSearchResult result = run_batched_search(board, Player::Black, network, make_config(120, 4));

    KADOKA_REQUIRE(result.root_moves.size() == legal.size());
    double prior_sum = 0.0;
    double posterior_sum = 0.0;
    std::uint64_t most = 0;
    for (const BatchedRootMove& entry : result.root_moves) {
        prior_sum += entry.prior;
        posterior_sum += entry.posterior;
        most = std::max(most, entry.visits);
        KADOKA_REQUIRE(entry.value >= 0.0 && entry.value <= 1.0);
    }
    KADOKA_REQUIRE(std::abs(prior_sum - 1.0) < 1e-9);
    KADOKA_REQUIRE(std::abs(posterior_sum - 1.0) < 1e-9);
    KADOKA_REQUIRE(result.best_move.has_value());
    bool found = false;
    for (const BatchedRootMove& entry : result.root_moves) {
        if (entry.move == *result.best_move) {
            found = true;
            KADOKA_REQUIRE(entry.visits == most);
        }
    }
    KADOKA_REQUIRE(found);
}

// deadline が過ぎていると、根の推論だけして次の波へ進まずに止まる
void test_deadline_stops_at_wave_boundary() {
    SyntheticPolicyValueNetwork network(16);
    BatchedSearchConfig config = make_config(500, 8);
    config.deadline = std::chrono::steady_clock::now() - std::chrono::seconds(1);
    const BatchedSearchResult result = run_batched_search(start_board(8), Player::Black, network, config);

    KADOKA_REQUIRE(result.stop_reason == StopReason::Deadline);
    KADOKA_REQUIRE(result.metrics.simulations == 0);
    KADOKA_REQUIRE(result.metrics.inference_calls == 1);
    KADOKA_REQUIRE(!result.root_moves.empty());
}

// キャンセルの要求が立っていれば、次の波の前に止まる
void test_cancel_stops_search() {
    SyntheticPolicyValueNetwork network(16);
    std::atomic<bool> cancel{true};
    BatchedSearchConfig config = make_config(500, 8);
    config.cancel = &cancel;
    const BatchedSearchResult result = run_batched_search(start_board(8), Player::Black, network, config);

    KADOKA_REQUIRE(result.stop_reason == StopReason::Cancelled);
    KADOKA_REQUIRE(result.metrics.simulations == 0);
}

// メモリ上限：根の展開だけで上限に届くと、次の展開の前に MemoryCap で止まり、ノード数は上限を超えない
void test_memory_cap_limits_nodes() {
    SyntheticPolicyValueNetwork network(16);
    const Board board = start_board(6);
    const std::size_t root_moves = rules::legal_moves(board, Player::Black).size();
    BatchedSearchConfig config = make_config(500, 4);
    config.max_nodes = 1 + root_moves;
    const BatchedSearchResult result = run_batched_search(board, Player::Black, network, config);

    KADOKA_REQUIRE(result.stop_reason == StopReason::MemoryCap);
    KADOKA_REQUIRE(result.metrics.node_count <= config.max_nodes);
    KADOKA_REQUIRE(result.best_move.has_value());
}

// 上限が根の展開より小さい時は、根を展開せず MemoryCap にする
void test_memory_cap_below_root_expansion() {
    SyntheticPolicyValueNetwork network(16);
    BatchedSearchConfig config = make_config(10, 2);
    config.max_nodes = 1;
    const BatchedSearchResult result = run_batched_search(start_board(6), Player::Black, network, config);

    KADOKA_REQUIRE(result.stop_reason == StopReason::MemoryCap);
    KADOKA_REQUIRE(!result.best_move.has_value());
    KADOKA_REQUIRE(result.metrics.node_count == 1);
}

// 合法手が無い根は探索せず、推論も行わない
void test_no_legal_move_root() {
    SyntheticPolicyValueNetwork network(16);
    Board full(6);
    for (std::size_t row = 0; row < 6; ++row) {
        for (std::size_t col = 0; col < 6; ++col) {
            full.set(Position{row, col}, Cell::Black);
        }
    }
    const BatchedSearchResult result = run_batched_search(full, Player::Black, network, make_config(50, 4));

    KADOKA_REQUIRE(result.stop_reason == StopReason::NoLegalMove);
    KADOKA_REQUIRE(!result.best_move.has_value());
    KADOKA_REQUIRE(network.inference_calls() == 0);
}

// 不正な設定（試行 0・波 0・ノード上限 0）は invalid_argument で拒否する
void test_rejects_invalid_config() {
    SyntheticPolicyValueNetwork network(4);
    const Board board = start_board(6);
    bool rejected = false;

    rejected = false;
    try {
        static_cast<void>(run_batched_search(board, Player::Black, network, make_config(0, 4)));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);

    rejected = false;
    try {
        static_cast<void>(run_batched_search(board, Player::Black, network, make_config(10, 0)));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);

    rejected = false;
    BatchedSearchConfig no_nodes = make_config(10, 2);
    no_nodes.max_nodes = 0;
    try {
        static_cast<void>(run_batched_search(board, Player::Black, network, no_nodes));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 同じ入力・同じ設定なら、結果と計測が完全に一致する（決定性）
void test_deterministic() {
    for (const std::size_t size : {6u, 8u, 10u}) {
        SyntheticPolicyValueNetwork first_network(8);
        SyntheticPolicyValueNetwork second_network(8);
        const BatchedSearchConfig config = make_config(150, 8);
        const BatchedSearchResult first = run_batched_search(start_board(size), Player::Black, first_network, config);
        const BatchedSearchResult second = run_batched_search(start_board(size), Player::Black, second_network, config);

        KADOKA_REQUIRE(first.best_move == second.best_move);
        KADOKA_REQUIRE(first.metrics.node_count == second.metrics.node_count);
        KADOKA_REQUIRE(first.metrics.inference_calls == second.metrics.inference_calls);
        KADOKA_REQUIRE(first.network_fingerprint == second.network_fingerprint);
    }
}

}  // namespace

int main() {
    try {
        test_batch_equals_sequential_outputs();
        test_synthetic_network_is_pure();
        test_search_batch_matches_sequential_inference();
        test_inference_call_count_drops_with_wave();
        test_budget_accounting();
        test_posterior_and_best_move();
        test_deadline_stops_at_wave_boundary();
        test_cancel_stops_search();
        test_memory_cap_limits_nodes();
        test_memory_cap_below_root_expansion();
        test_no_legal_move_root();
        test_rejects_invalid_config();
        test_deterministic();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "batched search tests: OK\n";
    return 0;
}
