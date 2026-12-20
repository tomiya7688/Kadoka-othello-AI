// スライムAI の自己対局で、記憶の経路長と想起時間の分布を集計するツール（#309）
// 使い方: kadoka_slime_selfplay <games> <board-size> <seed> <node-count> <summary.json|->
// 外部データは使わず、同じ記憶表を複数局で共有して学習量を増やしながら計測する

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/slime_ai.hpp"
#include "kadoka_othello/slime_memory.hpp"
#include "kadoka_othello/slime_recall.hpp"
#include "kadoka_othello/types.hpp"
#include "kadoka_othello/board_size.hpp"

namespace {

using kadoka::othello::Board;
using kadoka::othello::Player;
using kadoka::othello::RulesetIdentity;
using kadoka::othello::SlimeTurn;

/*
{
  "責務": { "Distribution": "1つの量の分布の要約（件数・平均・分位・最大）" },
  "フィールド": {
    "count": "件数",
    "mean": "平均",
    "p50": "中央値（最近傍順位）",
    "p90": "90分位",
    "p99": "99分位",
    "max": "最大値"
  }
}
*/
struct Distribution {
    std::size_t count{0};
    double mean{0.0};
    double p50{0.0};
    double p90{0.0};
    double p99{0.0};
    double max{0.0};
};

/*
{
  "責務": { "summarize": "値の列から分布を求める" },
  "処理": ["昇順に並べ、最近傍順位で分位を取る", "空なら全て 0 の分布を返す"],
  "引数": { "values": "集計する値（並べ替えの副作用で順序が変わる）" },
  "戻り値": { "Distribution": "要約" },
  "補足": ["浮動小数の演算順は固定なので、同じ入力なら同じ出力になる"]
}
*/
Distribution summarize(std::vector<double>& values) {
    Distribution out;
    out.count = values.size();
    if (values.empty()) {
        return out;
    }
    std::sort(values.begin(), values.end());
    double total = 0.0;
    for (const double value : values) {
        total += value;
    }
    const auto rank = [&values](double fraction) {
        // 最近傍順位: ceil(p * n) 番目（1始まり）
        const double scaled = fraction * static_cast<double>(values.size());
        std::size_t index = static_cast<std::size_t>(scaled);
        if (static_cast<double>(index) < scaled) {
            ++index;
        }
        if (index == 0) {
            index = 1;
        }
        return values[index - 1];
    };
    out.mean = total / static_cast<double>(values.size());
    out.p50 = rank(0.50);
    out.p90 = rank(0.90);
    out.p99 = rank(0.99);
    out.max = values.back();
    return out;
}

/*
{
  "責務": { "Totals": "全局の集計値。想起の内訳と、学習の進み具合を持つ" },
  "フィールド": {
    "plies": "打った手の数",
    "passes": "パスの数",
    "decisions": "思考した回数（手番ごと）",
    "fallbacks": "想起できず弱いフォールバックで選んだ回数",
    "recall_path_lengths": "想起の対象になった記憶の経路長（想起の成功のみ）",
    "recall_ticks": "想起の成功にかかった仮想時間",
    "not_recalled": "記憶はあるが期限内に想起できなかった回数"
  }
}
*/
struct Totals {
    std::size_t plies{0};
    std::size_t passes{0};
    std::size_t decisions{0};
    std::size_t fallbacks{0};
    std::size_t not_recalled{0};
    std::vector<double> recall_path_lengths;
    std::vector<double> recall_ticks;
};

/*
{
  "責務": { "play_one_game": "初期盤面から1局を自己対局し、思考の結果を集計に足す" },
  "処理": [
    "手番に合法手が無ければパスとして手番を渡す",
    "両者に手が無ければ終局する",
    "slime_play_turn で1手選び、盤面へ適用する"
  ],
  "引数": {
    "store": "両者で共有する記憶表（局をまたいで学習が積もる）",
    "board_size": "盤面の一辺",
    "timing": "想起の定数",
    "totals": "集計の入れ物"
  },
  "副作用": { "store": "記憶が更新される", "totals": "集計が増える" },
  "エラー": { "std::runtime_error": "適用できない手を選んだ時、または手数が上限を超えた時（内部の不整合）" }
}
*/
void play_one_game(
    kadoka::othello::slime::SlimeMemoryStore& store,
    std::size_t board_size,
    const kadoka::othello::slime::RecallTiming& timing,
    Totals& totals) {
    Board board(board_size);
    board.reset();
    const RulesetIdentity rules{};
    Player side = Player::Black;
    const std::size_t max_plies = kadoka::othello::square_cell_count(board_size) * 2;
    std::size_t game_plies = 0;

    while (true) {
        if (!kadoka::othello::rules::has_legal_move(board, side)) {
            if (!kadoka::othello::rules::has_legal_move(board, kadoka::othello::opponent(side))) {
                break;
            }
            ++totals.passes;
            side = kadoka::othello::opponent(side);
            continue;
        }
        if (game_plies >= max_plies) {
            throw std::runtime_error("self-play exceeded the ply limit");
        }

        const SlimeTurn turn = kadoka::othello::slime_play_turn(store, board, side, rules, timing);
        ++totals.decisions;
        switch (turn.lookup.outcome) {
            case kadoka::othello::slime::RecallOutcome::Hit:
                totals.recall_path_lengths.push_back(static_cast<double>(turn.recalled_path_length));
                totals.recall_ticks.push_back(static_cast<double>(turn.lookup.arrival_ticks));
                break;
            case kadoka::othello::slime::RecallOutcome::RememberedNotRecalled:
                ++totals.not_recalled;
                break;
            case kadoka::othello::slime::RecallOutcome::Miss:
                break;
        }
        if (turn.lookup.fallback_used) {
            ++totals.fallbacks;
        }

        if (!kadoka::othello::rules::apply_move(board, turn.position, side)) {
            throw std::runtime_error("slime selected an illegal move");
        }
        ++totals.plies;
        ++game_plies;
        side = kadoka::othello::opponent(side);
    }
}

/*
{
  "責務": { "json_distribution": "分布を JSON の断片にする" },
  "引数": { "name": "項目名", "dist": "分布", "out": "書き出し先" },
  "副作用": { "out": "書き込む" }
}
*/
void json_distribution(std::ostream& out, const char* name, const Distribution& dist) {
    out << "  \"" << name << "\": {"
        << "\"count\": " << dist.count
        << ", \"mean\": " << dist.mean
        << ", \"p50\": " << dist.p50
        << ", \"p90\": " << dist.p90
        << ", \"p99\": " << dist.p99
        << ", \"max\": " << dist.max << "},\n";
}

/*
{
  "責務": { "write_summary": "自己対局の集計を、決定的な書式の JSON で書く" },
  "処理": [
    "分布（想起の経路長・想起時間・最終的な記憶の経路長）を書く",
    "最終的な記憶表の使用量・累計・想起の内訳を書く",
    "小数は固定の桁数にして、同じ入力なら同じバイト列にする"
  ],
  "引数": {
    "out": "書き出し先",
    "board_size": "盤面の一辺",
    "games": "局数",
    "seed": "記憶表の乱数の種",
    "node_count": "記憶表の魔素ノード数",
    "totals": "全局の集計",
    "store": "最終的な記憶表",
    "recall_path_dist": "想起の対象になった記憶の経路長の分布",
    "recall_tick_dist": "想起の成功にかかった仮想時間の分布",
    "memory_path_dist": "最終的な記憶の経路長の分布"
  },
  "副作用": { "out": "書き込む" }
}
*/
void write_summary(
    std::ostream& out,
    std::size_t board_size,
    std::size_t games,
    std::uint64_t seed,
    std::size_t node_count,
    const Totals& totals,
    const kadoka::othello::slime::SlimeMemoryStore& store,
    const Distribution& recall_path_dist,
    const Distribution& recall_tick_dist,
    const Distribution& memory_path_dist) {
    const auto metrics = kadoka::othello::slime::inspect_slime_memory(store);
    const auto& recall = store.recall_counters();
    const auto& events = store.event_counters();

    out << std::fixed << std::setprecision(3);
    out << "{\n";
    out << "  \"schema\": \"kadoka.slime_selfplay.v1\",\n";
    out << "  \"board_size\": " << board_size << ",\n";
    out << "  \"games\": " << games << ",\n";
    out << "  \"seed\": " << seed << ",\n";
    out << "  \"node_count\": " << node_count << ",\n";
    out << "  \"plies\": " << totals.plies << ",\n";
    out << "  \"passes\": " << totals.passes << ",\n";
    out << "  \"decisions\": " << totals.decisions << ",\n";
    out << "  \"fallbacks\": " << totals.fallbacks << ",\n";
    out << "  \"recall\": {\"hits\": " << recall.hits
        << ", \"misses\": " << recall.misses
        << ", \"timeouts\": " << recall.timeouts << "},\n";
    json_distribution(out, "recall_path_length", recall_path_dist);
    json_distribution(out, "recall_ticks", recall_tick_dist);
    json_distribution(out, "memory_path_length", memory_path_dist);
    out << "  \"memory\": {"
        << "\"used_mana\": " << metrics.used_mana
        << ", \"free_mana\": " << metrics.free_mana
        << ", \"memory_count\": " << metrics.memory_count
        << ", \"average_path_length\": " << metrics.average_path_length
        << "},\n";
    out << "  \"events\": {"
        << "\"collisions\": " << events.collisions
        << ", \"displacements\": " << events.displacements
        << ", \"forgets\": " << events.forgets
        << ", \"reexperiences\": " << events.reexperiences
        << ", \"forgets_displacement_blocked\": " << events.forgets_displacement_blocked
        << ", \"forgets_unplaceable\": " << events.forgets_unplaceable
        << "},\n";
    out << "  \"path_length_histogram\": {";
    bool first = true;
    for (const auto& [length, count] : metrics.path_length_histogram) {
        out << (first ? "" : ", ") << "\"" << length << "\": " << count;
        first = false;
    }
    out << "}\n";
    out << "}\n";
}

}  // namespace

/*
{
  "責務": { "main": "自己対局を行い、記憶の経路長と想起時間の分布を JSON で出す" },
  "処理": [
    "引数を検査する",
    "記憶表を1つ作り、指定の局数を続けて自己対局する（学習量が局をまたいで積もる）",
    "各局の後に記憶表の不変条件を検査し、壊れていれば失敗にする",
    "想起の成功の経路長・仮想時間と、最終的な記憶の経路長の分布を書く"
  ],
  "引数": { "argv": "games board-size seed node-count summary の順" },
  "戻り値": "終了コード。使い方の誤りは 2、不変条件の破れや例外は 1",
  "副作用": { "summary": "指定の場所へ JSON を書く（- は標準出力）" }
}
*/
int main(int argc, char** argv) {
    if (argc != 6) {
        std::cerr << "usage: kadoka_slime_selfplay <games> <board-size> <seed> <node-count> <summary.json|->\n";
        return 2;
    }
    try {
        const std::size_t games = std::strtoull(argv[1], nullptr, 10);
        const std::size_t board_size = std::strtoull(argv[2], nullptr, 10);
        const std::uint64_t seed = std::strtoull(argv[3], nullptr, 10);
        const std::size_t node_count = std::strtoull(argv[4], nullptr, 10);
        if (games == 0 || board_size < 4 || node_count == 0) {
            std::cerr << "games, board-size (>=4) and node-count must be positive\n";
            return 2;
        }

        kadoka::othello::slime::SlimeMemoryStore store(node_count, seed);
        const kadoka::othello::slime::RecallTiming timing{};
        Totals totals;
        for (std::size_t game = 0; game < games; ++game) {
            play_one_game(store, board_size, timing, totals);
            std::string reason;
            if (!store.check_invariants(&reason)) {
                std::cerr << "slime memory invariant broken after game " << game << ": " << reason << '\n';
                return 1;
            }
        }

        // 最終的な記憶の経路長の分布。集計の順序は記憶の識別子順で固定される
        std::vector<double> memory_lengths;
        for (const auto& [id, memory] : store.memories()) {
            static_cast<void>(id);
            memory_lengths.push_back(static_cast<double>(memory.path.size()));
        }
        Distribution memory_path_dist = summarize(memory_lengths);
        Distribution recall_path_dist = summarize(totals.recall_path_lengths);
        Distribution recall_tick_dist = summarize(totals.recall_ticks);

        if (std::string(argv[5]) == "-") {
            write_summary(std::cout, board_size, games, seed, node_count, totals, store,
                          recall_path_dist, recall_tick_dist, memory_path_dist);
        } else {
            std::ofstream output(argv[5], std::ios::binary);
            if (!output) {
                throw std::runtime_error("cannot write summary: " + std::string(argv[5]));
            }
            write_summary(output, board_size, games, seed, node_count, totals, store,
                          recall_path_dist, recall_tick_dist, memory_path_dist);
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "kadoka_slime_selfplay failed: " << error.what() << '\n';
        return 1;
    }
}
