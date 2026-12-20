#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/data_roles.hpp"
#include "kadoka_othello/exact_solver.hpp"
#include "kadoka_othello/types.hpp"

// 固定 benchmark corpus（Issue #187）。Evaluate の回帰と ablation だけに使う、固定の局面集。
// 局面は決定的な乱打ち（seed 固定の random playout）で作り、分類・期待 feature・期待 move 集合・
// exact annotation は再計算して一致することを検査する。学習・自動重み調整には投入しない（DataRole::Benchmark）。
namespace kadoka::othello::benchmark {

/*
{
  "責務": { "kBenchmarkCorpusVersion・kBenchmarkCorpusFormat": "corpus ファイルの版と形式名。形式を変えたら版を上げる" }
}
*/
inline constexpr int kBenchmarkCorpusVersion = 1;
inline constexpr const char* kBenchmarkCorpusFormat = "kadoka.benchmark_corpus";

/*
{
  "責務": { "kCorpusSeed": "corpus 生成の基準 seed。局面の並びと内容を決める唯一の入力" }
}
*/
inline constexpr std::uint64_t kCorpusSeed = 0x187C0DEBA5E5ULL;

/*
{
  "責務": { "kPositionsPerCategory": "盤サイズと分類ごとに保持する局面数" }
}
*/
inline constexpr int kPositionsPerCategory = 2;

/*
{
  "責務": { "kMaxPlayouts": "局面を集めるための playout の上限。上限までに枠が埋まらなければ生成は失敗する" }
}
*/
inline constexpr int kMaxPlayouts = 20000;

/*
{
  "責務": { "kExactEmptiesLimit": "exact annotation を付ける空きマス数の上限。標準 exact solver の実用範囲に合わせる" }
}
*/
inline constexpr std::size_t kExactEmptiesLimit = 12;

/*
{
  "責務": { "kExactMaxNodes": "exact annotation を求める時のノード上限。上限で打ち切られた局面は annotation を付けず、生成を失敗させる" }
}
*/
inline constexpr std::uint64_t kExactMaxNodes = 50000000ULL;

/*
{
  "責務": { "BenchmarkFeature": "局面の期待 feature。合法手数・隅の数と、その大小関係を保持する" },
  "フィールド": {
    "mobility_side": "手番側の合法手数",
    "mobility_opponent": "相手の合法手数（手番を相手に替えた時の合法手数）",
    "corners_side": "手番側の石がある隅の数",
    "corners_opponent": "相手の石がある隅の数",
    "relation": "合法手数の大小関係（side_ahead・opponent_ahead・even）"
  }
}
*/
struct BenchmarkFeature {
    std::size_t mobility_side{};
    std::size_t mobility_opponent{};
    std::size_t corners_side{};
    std::size_t corners_opponent{};
    std::string relation;
};

/*
{
  "責務": { "BenchmarkMoveSplit": "手番側の合法手を、期待される安全手と危険手に分けた結果を保持する" },
  "フィールド": {
    "safe_moves": "安全手（隅・安全な X/C・その他の手）",
    "unsafe_moves": "危険手（隅が空いたままの X 打ち・C 打ち）"
  }
}
*/
struct BenchmarkMoveSplit {
    std::vector<Position> safe_moves;
    std::vector<Position> unsafe_moves;
};

/*
{
  "責務": { "BenchmarkExact": "exact solver で確定した値。勝敗・石差・最善手集合と solver の識別を保持する" },
  "フィールド": {
    "wdl": "手番側視点の勝敗引分け",
    "disc_difference": "手番側視点の最終石差",
    "best_moves": "最善手集合（盤のマス順）",
    "solver_name": "solver の名前",
    "solver_version": "solver の版"
  }
}
*/
struct BenchmarkExact {
    standard_exact::ExactWdl wdl{standard_exact::ExactWdl::Draw};
    int disc_difference{};
    std::vector<Position> best_moves;
    std::string solver_name;
    int solver_version{};
};

/*
{
  "責務": { "BenchmarkProvenance": "局面の出典。生成元・seed・playout の番号と手数を保持し、再生成の手掛かりにする" },
  "フィールド": {
    "source": "出典の種類（generated 固定。外部の棋譜は使わない）",
    "generator": "生成方法の名前",
    "seed": "その局面を含む playout の seed",
    "playout_index": "playout の番号（0 始まり）",
    "ply": "playout 内での手数（pass も 1 手と数える）"
  }
}
*/
struct BenchmarkProvenance {
    std::string source;
    std::string generator;
    std::uint64_t seed{};
    std::size_t playout_index{};
    std::size_t ply{};
};

/*
{
  "責務": { "BenchmarkEntry": "固定 benchmark corpus の 1 局面。盤・手番・分類・期待値・出典・理由を保持する" },
  "フィールド": {
    "id": "局面の一意な識別子（例: bench-8x8-corner_access-01）",
    "category": "局面を選んだ分類の名前",
    "board": "盤面（一辺は盤サイズと一致する）",
    "side": "手番",
    "tags": "局面に該当する分類の一覧（再計算の結果と一致する）",
    "feature": "期待 feature",
    "move_split": "期待される安全手と危険手の集合",
    "exact": "exact annotation。付けられない局面は空",
    "provenance": "出典",
    "reason": "この分類で保持する理由（日本語）"
  }
}
*/
struct BenchmarkEntry {
    std::string id;
    std::string category;
    Board board{8};
    Player side{Player::Black};
    std::vector<std::string> tags;
    BenchmarkFeature feature;
    BenchmarkMoveSplit move_split;
    std::optional<BenchmarkExact> exact;
    BenchmarkProvenance provenance;
    std::string reason;
};

/*
{
  "責務": { "benchmark_categories": "盤の一辺に対して保持する分類の名前を、生成と検査の順に返す" },
  "処理": [
    "全盤サイズに共通の分類を並べる",
    "exact annotation を付ける分類（exact_small_empties）は一辺 8 以下の盤だけに入れる"
  ],
  "引数": { "board_size": "盤の一辺" },
  "戻り値": { "vector<string>": "分類の名前の一覧" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<std::string> benchmark_categories(std::size_t board_size);

/*
{
  "責務": { "compute_tags": "盤と手番から、該当する分類の名前を決める（分類の定義はこの関数だけが持つ）" },
  "処理": [
    "opening_representative: 空きマスが 7 割以上",
    "mobility_trap: 手番側の合法手が 1 または 2",
    "potential_mobility: 相手の石に隣接する空きマスが盤の一辺以上",
    "frontier_heavy_midgame: 空きマスが全体の 25% 以上・70% 未満で、石の 2/3 以上が空きマスに接する",
    "corner_access: 手番側に隅への合法手がある",
    "corner_sacrifice: 手番側の合法手が 1 つ以上あり、すべて隅が空いたままの X/C 打ち",
    "x_square_safe・x_square_unsafe: X 打ちの合法手があり、隅が埋まっている・空いている",
    "c_square_safe・c_square_unsafe: C 打ちの合法手があり、隅が埋まっている・空いている",
    "edge_structure: 隅以外の辺に石が 4 つ以上ある",
    "stable_edge: 埋まった隅と、その隅に隣接する辺の 1 マスが同じ色",
    "forced_pass: 手番側に合法手が無く、相手には有る",
    "multi_region_parity: 空きマスが 4 近傍で 2 つ以上の領域に分かれる",
    "exact_small_empties: 一辺 8 以下で、空きマスが kExactEmptiesLimit 以下"
  ],
  "引数": {
    "board": "盤面",
    "side": "手番"
  },
  "戻り値": { "vector<string>": "該当する分類の名前（分類の順）" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<std::string> compute_tags(const Board& board, Player side);

/*
{
  "責務": { "compute_feature": "盤と手番から期待 feature を計算する" },
  "処理": [
    "手番側と相手の合法手数を数える（相手は手番を替えて数える）",
    "隅の石の数を色ごとに数える",
    "合法手数の大小で relation を決める（side_ahead・opponent_ahead・even）"
  ],
  "引数": {
    "board": "盤面",
    "side": "手番"
  },
  "戻り値": { "BenchmarkFeature": "期待 feature" },
  "副作用": "なし"
}
*/
[[nodiscard]] BenchmarkFeature compute_feature(const Board& board, Player side);

/*
{
  "責務": { "classify_moves": "手番側の合法手を安全手と危険手に分ける（隅が空いたままの X/C 打ちだけを危険手とする）" },
  "処理": [
    "隅への手は安全",
    "X 打ち・C 打ちは、対応する隅が空いていれば危険、埋まっていれば安全",
    "それ以外は安全"
  ],
  "引数": {
    "board": "盤面",
    "side": "手番"
  },
  "戻り値": { "BenchmarkMoveSplit": "行・列の順に並べた安全手と危険手" },
  "副作用": "なし"
}
*/
[[nodiscard]] BenchmarkMoveSplit classify_moves(const Board& board, Player side);

/*
{
  "責務": { "compute_exact": "一辺 8 以下で空きマスが上限以下の局面について、exact solver の値を求める" },
  "処理": [
    "対象外（一辺 8 超、または空きマスが多い）なら空を返す",
    "BitboardExactSolver で解き、exact でなければ例外にする（ノード上限での打ち切りを corpus に入れない）"
  ],
  "引数": {
    "board": "盤面",
    "side": "手番"
  },
  "戻り値": { "optional<BenchmarkExact>": "exact annotation。対象外なら空" },
  "エラー": { "runtime_error": "対象の局面が exact にならなかった時" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::optional<BenchmarkExact> compute_exact(const Board& board, Player side);

/*
{
  "責務": { "generate_benchmark_corpus": "kCorpusSeed から決定的に固定 corpus を作る（同じ入力なら常に同じ並び・内容）" },
  "処理": [
    "一辺 6・8・10 の盤ごとに、標準の開始局面から seed 付きの random playout を進める",
    "各局面の分類を compute_tags で求め、まだ枠が空いている最初の分類に入れる（盤サイズと分類ごと kPositionsPerCategory 件）",
    "同じ局面（盤と手番が同じもの）は 1 度だけ入れる",
    "枠が埋まるまで kMaxPlayouts を上限に playout を続け、埋まらなければ失敗させる",
    "exact annotation と安全手・危険手を付け、盤サイズ・分類の順に並べる"
  ],
  "戻り値": { "vector<BenchmarkEntry>": "固定 corpus の局面一覧" },
  "副作用": "なし",
  "エラー": { "runtime_error": "枠が kMaxPlayouts までに埋まらない時、または exact にならない時" }
}
*/
[[nodiscard]] std::vector<BenchmarkEntry> generate_benchmark_corpus();

/*
{
  "責務": { "verify_benchmark_entry": "1 局面が契約を満たすかを、盤から再計算して確かめる" },
  "処理": [
    "盤サイズが 6・8・10 のどれかで、分類が盤サイズに対して許されているか確かめる",
    "盤の合法性を確かめる（黒白とも石が 1 つ以上、手番か相手に合法手がある）",
    "tags・feature・move_split・exact を再計算した結果と一致するか確かめる",
    "分類が tags に含まれるか確かめる",
    "出典が generated であることを確かめる"
  ],
  "引数": { "entry": "確かめる局面" },
  "エラー": { "invalid_argument": "契約に反する時（どの項目が違うかを例外の文面に含める）" },
  "副作用": "なし"
}
*/
void verify_benchmark_entry(const BenchmarkEntry& entry);

/*
{
  "責務": { "verify_benchmark_corpus": "corpus 全体が契約を満たすかを確かめる（ID の一意性・全局面・分類の網羅）" },
  "処理": [
    "ID が空でなく、重複しないことを確かめる",
    "各局面を verify_benchmark_entry で確かめる",
    "盤サイズごとに、許された分類がすべて 1 件以上あることを確かめる"
  ],
  "引数": { "entries": "corpus の局面一覧" },
  "エラー": { "invalid_argument": "契約に反する時" },
  "副作用": "なし"
}
*/
void verify_benchmark_corpus(const std::vector<BenchmarkEntry>& entries);

/*
{
  "責務": { "serialize_benchmark_corpus": "corpus を機械可読な JSON 文字列にする（1 局面 1 行・順序固定）" },
  "処理": [
    "形式名・版・data_role（benchmark）・training_allowed（false）・生成条件を先頭に書く",
    "局面は 1 件ずつ 1 行に書く。盤は行ごとの文字列（. 空き・B 黒・W 白）",
    "seed は桁落ちを避けるため文字列で書く"
  ],
  "引数": { "entries": "corpus の局面一覧" },
  "戻り値": { "string": "改行で終わる JSON 文字列" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string serialize_benchmark_corpus(const std::vector<BenchmarkEntry>& entries);

/*
{
  "責務": { "parse_benchmark_corpus": "serialize_benchmark_corpus の出力を読み直す" },
  "処理": [
    "形式名・版・data_role・training_allowed を確かめ、違えば拒否する",
    "各局面の盤を読み、盤の文字が . B W 以外なら拒否する",
    "読んだ内容の整合性（分類・期待値の再計算）は verify_benchmark_corpus に任せる"
  ],
  "引数": { "text": "corpus の JSON 文字列" },
  "戻り値": { "vector<BenchmarkEntry>": "読んだ局面一覧" },
  "エラー": { "invalid_argument": "JSON として不正、形式・版が違う、または値の型が違う時" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<BenchmarkEntry> parse_benchmark_corpus(std::string_view text);

/*
{
  "責務": { "benchmark_role_assignment": "corpus の局面 ID を benchmark の役割として返す（training 投入の除外と leakage 監査に使う）" },
  "処理": [
    "役割は DataRole::Benchmark",
    "ID の集合を RoleAssignment に入れる"
  ],
  "引数": { "entries": "corpus の局面一覧" },
  "戻り値": { "RoleAssignment": "benchmark 役割と局面 ID の集合" },
  "副作用": "なし"
}
*/
[[nodiscard]] RoleAssignment benchmark_role_assignment(const std::vector<BenchmarkEntry>& entries);

}  // namespace kadoka::othello::benchmark
