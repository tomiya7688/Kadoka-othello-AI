#pragma once

#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "kadoka_othello/game_record.hpp"
#include "misere/features.hpp"
#include "misere/selfplay.hpp"

namespace kadoka::othello::benchmark {
struct BenchmarkEntry;
}

namespace kadoka::othello::misere {

// 軽量な学習サンプルと Dataset Recipe の書式の識別子（#312）
inline constexpr const char* kLightweightRecipeFormat = "kadoka.misere.dataset_recipe.v1";
// 特徴量の版。extract_features の並びや意味を変えたら上げる
inline constexpr const char* kLightweightFeatureVersion = "misere.features.v1";
// 分割の規則の名前。is_holdout_game と同じ game_index の剰余で分ける
inline constexpr const char* kLightweightSplitRule = "game_index_mod5_holdout";
// このモジュールが扱う盤面の一辺（10x10 だけ。6x6・8x8 は拒否する）
inline constexpr std::size_t kLightweightBoardSize = 10;

/*
{
  "責務": { "LightweightSource": "学習サンプルの入力の由来（#312）" },
  "値": {
    "SelfPlay": "自己対戦（generate_misere_games）から作る",
    "GameRecord": "既存の Game Record（kadoka.board_state・kadoka.game_aux）の指し手を負けオセロの規則で再生して作る"
  }
}
*/
enum class LightweightSource : std::uint8_t {
    SelfPlay,
    GameRecord,
};

/*
{
  "責務": { "SplitLabel": "サンプルが属する分割（学習か保留か）（#312）" },
  "値": {
    "Train": "学習に使う対局",
    "Holdout": "保留（評価用）の対局。学習に入れない"
  }
}
*/
enum class SplitLabel : std::uint8_t {
    Train,
    Holdout,
};

/*
{
  "責務": { "DatasetRecipe": "軽量な学習サンプルの作り方を宣言する Recipe（#312）" },
  "フィールド": {
    "recipe_id": "Recipe の識別子（英数字・ . _ - のみ。JSON に escape なしで書くため）",
    "board_size": "盤面の一辺。10 だけを許す",
    "feature_version": "特徴量の版（kLightweightFeatureVersion と一致させる）",
    "split_rule": "分割の規則（kLightweightSplitRule と一致させる）",
    "source": "入力の由来",
    "seed": "自己対戦の基点 seed（局 i は seed + i）。棋譜の由来では使わない",
    "games": "対局数。自己対戦では生成数、棋譜では棋譜の件数と一致させる",
    "policy_black": "自己対戦の黒の方策。棋譜の由来では使わないが、hash には含める",
    "policy_white": "自己対戦の白の方策。棋譜の由来では使わないが、hash には含める"
  },
  "補足": "Recipe の内容はすべて JSON に書き、その sha256 を recipe_hash とする"
}
*/
struct DatasetRecipe {
    std::string recipe_id{"misere-lightweight-10x10-v1"};
    std::size_t board_size{kLightweightBoardSize};
    std::string feature_version{kLightweightFeatureVersion};
    std::string split_rule{kLightweightSplitRule};
    LightweightSource source{LightweightSource::SelfPlay};
    std::uint64_t seed{1};
    std::size_t games{0};
    SelfPlayPolicy policy_black{SelfPlayPolicy::Random};
    SelfPlayPolicy policy_white{SelfPlayPolicy::Random};
};

/*
{
  "責務": { "LightweightSample": "1 局面の軽量な学習サンプル。特徴量と教師の値だけを持つ（#312）" },
  "フィールド": {
    "sample_id": "dataset 内で一意な識別子（game_key と局面の順番で作る）",
    "game_key": "対局の出所の識別子（自己対戦なら selfplay:seed、棋譜なら game_id）",
    "game_index": "dataset 内の対局の番号。分割はこの番号で決める",
    "board_size": "盤面の一辺（Recipe と一致しなければ拒否する）",
    "split": "学習か保留か",
    "ply": "局面までの手数",
    "side_to_move": "その局面で行動する側。特徴量と目的値はこの側の視点",
    "pass_forced": "強制パスになった局面か",
    "phase": "段階（0=序盤, 1=中盤, 2=終盤）",
    "features": "負けオセロの特徴量（手番側視点の差分）",
    "wdl": "手番側から見た最終結果（勝ち +1、引き分け 0、負け -1）",
    "disc_diff_target": "（相手の石数 − 手番側の石数）を総マス数で割った値（-1 以上 1 以下）"
  }
}
*/
struct LightweightSample {
    std::string sample_id;
    std::string game_key;
    std::size_t game_index{0};
    std::size_t board_size{kLightweightBoardSize};
    SplitLabel split{SplitLabel::Train};
    std::size_t ply{0};
    Player side_to_move{Player::Black};
    bool pass_forced{false};
    std::size_t phase{0};
    FeatureVector features{};
    int wdl{0};
    double disc_diff_target{0.0};
};

/*
{
  "責務": { "lightweight_source_name": "入力の由来を Recipe の書式の文字列にする（#312）" },
  "引数": { "source": "入力の由来" },
  "戻り値": { "string": "self_play または game_record" }
}
*/
[[nodiscard]] std::string lightweight_source_name(LightweightSource source);

/*
{
  "責務": { "split_label_name": "分割を文字列にする（#312）" },
  "引数": { "split": "分割" },
  "戻り値": { "string": "train または holdout" }
}
*/
[[nodiscard]] std::string split_label_name(SplitLabel split);

/*
{
  "責務": { "split_for_game_index": "対局の番号から分割を決める（#312）" },
  "処理": ["is_holdout_game と同じ規則で、game_index を kHoldoutModulus で割った余りが最後の値なら保留にする"],
  "引数": { "game_index": "dataset 内の対局の番号" },
  "戻り値": { "SplitLabel": "学習か保留か" },
  "副作用": "なし",
  "補足": "分割単位は局（局面ではない）。同じ局の局面は必ず同じ分割に入る"
}
*/
[[nodiscard]] SplitLabel split_for_game_index(std::size_t game_index);

/*
{
  "責務": { "validate_recipe": "Recipe の宣言が 10x10 の規則に合うかを検査する（#312）" },
  "処理": [
    "盤面の一辺が 10 であることを確かめる。6x6・8x8 の Recipe は拒否する",
    "feature_version と split_rule が既知の値であることを確かめる",
    "recipe_id が英数字と . _ - だけであることを確かめる",
    "games が 1 以上であることを確かめる"
  ],
  "引数": { "recipe": "検査する Recipe" },
  "戻り値": { "なし": "" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "上の条件を満たさない時" }
}
*/
void validate_recipe(const DatasetRecipe& recipe);

/*
{
  "責務": { "dataset_recipe_to_json": "Recipe を固定の順序の JSON にする（#312）" },
  "処理": ["format・recipe_id・board_size・特徴量の版・分割の規則・holdout_modulus・source・seed・games・方策の順に書く"],
  "引数": { "recipe": "書き出す Recipe" },
  "戻り値": { "string": "kadoka.misere.dataset_recipe.v1 の JSON 文字列" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "Recipe が validate_recipe に通らない時" }
}
*/
[[nodiscard]] std::string dataset_recipe_to_json(const DatasetRecipe& recipe);

/*
{
  "責務": { "recipe_hash": "Recipe の sha256（64 桁の小文字 16 進数）を返す（#312）" },
  "処理": ["dataset_recipe_to_json の出力の sha256 を求める"],
  "引数": { "recipe": "対象の Recipe" },
  "戻り値": { "string": "Recipe の hash" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "Recipe が validate_recipe に通らない時" }
}
*/
[[nodiscard]] std::string recipe_hash(const DatasetRecipe& recipe);

/*
{
  "責務": { "verify_recipe_hash": "Recipe の hash が期待値と一致するかを確かめる（#312）" },
  "引数": {
    "recipe": "確かめる Recipe",
    "expected_hash": "保存されている hash"
  },
  "戻り値": { "なし": "" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "hash が一致しない時（Recipe が変わった）" }
}
*/
void verify_recipe_hash(const DatasetRecipe& recipe, const std::string& expected_hash);

/*
{
  "責務": { "replay_game_record": "Game Record の指し手を負けオセロの規則で再生し、局面の記録を作る（#312）" },
  "処理": [
    "盤面の記録の盤面サイズが 10 であることを確かめる",
    "accepted_move（move）と pass の事象だけを順に適用する。結果が accepted 以外の事象は無視する",
    "各手の前に局面を記録する。強制パスは pass_forced を付ける",
    "行動者の記録があれば、再生中の手番と一致することを確かめる",
    "終局していなければ例外にする"
  ],
  "引数": {
    "record": "Game Record",
    "game_index": "dataset 内の対局の番号"
  },
  "戻り値": { "MisereGameRecord": "再生した対局の記録（学習サンプルの作成に使う）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "盤面が 10 でない・指し手が違法・手番が一致しない・終局していない時" }
}
*/
[[nodiscard]] MisereGameRecord replay_game_record(const GameRecord& record, std::size_t game_index);

/*
{
  "責務": { "build_samples_from_record": "1 局の記録から軽量な学習サンプルを作る（#312）" },
  "処理": [
    "局面ごとに盤面を復元し、手番側視点の特徴量・段階・目的値を求める",
    "分割は game_index で決める",
    "sample_id は game_key と局面の順番（pass を含む）で作る"
  ],
  "引数": {
    "record": "1 局の記録（盤面サイズは 10）",
    "game_key": "対局の出所の識別子（空でないこと）"
  },
  "戻り値": { "vector": "局面順の軽量サンプル" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "盤面が 10 でない、または game_key が空の時" }
}
*/
[[nodiscard]] std::vector<LightweightSample> build_samples_from_record(
    const MisereGameRecord& record,
    const std::string& game_key);

/*
{
  "責務": { "BenchmarkExclusion": "学習の入力から外す benchmark corpus の局面と識別子を保持する（#187）" },
  "フィールド": {
    "ids": "benchmark の局面の識別子の集合。対局の識別子（game_key）と一致したら拒否する",
    "position_keys": "benchmark の局面（盤サイズ・手番・盤面）を正規化した文字列の集合。盤の一致で判定する"
  },
  "補足": "既定の空の除外は、benchmark を含まない入力と同じ結果になる（既存の挙動を変えない）"
}
*/
struct BenchmarkExclusion {
    std::set<std::string> ids;
    std::set<std::string> position_keys;
};

/*
{
  "責務": { "make_benchmark_exclusion": "benchmark corpus の局面から、学習の入力から外す除外の集合を作る（#187）" },
  "処理": [
    "各局面の識別子を ids に入れる",
    "各局面の盤サイズ・手番・盤面を position_keys の書式にして入れる"
  ],
  "引数": { "entries": "benchmark corpus の局面一覧（DataRole::Benchmark）" },
  "戻り値": { "BenchmarkExclusion": "除外の集合" },
  "副作用": "なし"
}
*/
[[nodiscard]] BenchmarkExclusion make_benchmark_exclusion(
    const std::vector<benchmark::BenchmarkEntry>& entries);

/*
{
  "責務": { "validate_no_benchmark_positions": "1 局の自己対戦・棋譜の記録に benchmark の局面や識別子が無いかを検査する（#187）" },
  "処理": [
    "game_key が除外の ids に含まれれば拒否する",
    "記録の各局面（盤サイズ・手番・盤面）が position_keys に含まれれば拒否する（盤の一致で判定する）"
  ],
  "引数": {
    "record": "検査する 1 局の記録（盤サイズは 10）",
    "game_key": "その局の識別子",
    "exclusion": "除外の集合"
  },
  "戻り値": { "なし": "" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "benchmark の識別子または局面が含まれる時。メッセージは dataset.benchmark_leak で始まる" }
}
*/
void validate_no_benchmark_positions(
    const MisereGameRecord& record,
    const std::string& game_key,
    const BenchmarkExclusion& exclusion);

/*
{
  "責務": { "build_lightweight_dataset": "Recipe に従って軽量な学習サンプルの dataset を作る（#312・#187）" },
  "処理": [
    "validate_recipe で Recipe を検査する",
    "self_play なら recipe の seed・games・方策で自己対戦を生成する。records は空でなければならない",
    "game_record なら records の件数が games と一致することを確かめ、各棋譜を再生する",
    "作る前に、各局を validate_no_benchmark_positions で検査し、benchmark の局面・識別子が入っていれば拒否する",
    "作った dataset を validate_samples_against_recipe で検査する"
  ],
  "引数": {
    "recipe": "Recipe",
    "records": "棋譜の由来の時の Game Record の一覧（自己対戦では空）",
    "exclusion": "学習の入力から外す benchmark の集合（既定は空で、除外しない）"
  },
  "戻り値": { "vector": "局順・局面順の軽量サンプル" },
  "副作用": "なし。同じ Recipe（と棋譜）からは同じ dataset を作る",
  "エラー": { "std::invalid_argument": "Recipe・棋譜・作られた dataset のどれかが宣言と合わない時、または benchmark の局面・識別子が入っている時" }
}
*/
[[nodiscard]] std::vector<LightweightSample> build_lightweight_dataset(
    const DatasetRecipe& recipe,
    const std::vector<GameRecord>& records = {},
    const BenchmarkExclusion& exclusion = {});

/*
{
  "責務": { "validate_samples_against_recipe": "dataset が Recipe の宣言と一致するかを検査する（#312）" },
  "処理": [
    "すべてのサンプルの盤面サイズが Recipe と一致することを確かめる（6x6・8x8 の混入を拒否する）",
    "sample_id の重複、空の game_key、段階・値（有限・範囲）を確かめる",
    "分割が split_for_game_index と一致することを確かめる",
    "対局の数が Recipe の games と一致することを確かめる"
  ],
  "引数": {
    "recipe": "宣言の Recipe",
    "samples": "検査する dataset"
  },
  "戻り値": { "なし": "" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "上のどれかに合わない時" }
}
*/
void validate_samples_against_recipe(
    const DatasetRecipe& recipe,
    const std::vector<LightweightSample>& samples);

/*
{
  "責務": { "dataset_fingerprint": "dataset の内容を固定の書式にして sha256 を返す（#312）" },
  "処理": [
    "各サンプルを 1 行の固定の書式（数値は %.17g）にする",
    "行を順に連結して sha256 を求める"
  ],
  "引数": { "samples": "dataset" },
  "戻り値": { "string": "dataset の fingerprint（64 桁の小文字 16 進数）" },
  "副作用": "なし",
  "補足": "同じ Recipe から作った dataset は同じ fingerprint になる（再現性の検査に使う）"
}
*/
[[nodiscard]] std::string dataset_fingerprint(const std::vector<LightweightSample>& samples);

/*
{
  "責務": { "DatasetLineageNode": "Dataset 1 つの由来（盤面サイズ・派生元・raw Game Record の識別子）を保持する（#316）" },
  "フィールド": {
    "dataset_id": "Dataset の識別子（空は不可・一覧の中で一意）",
    "board_size": "Dataset の盤面の一辺",
    "parent_ids": "派生元の dataset_id の一覧。raw の Game Record から作った時は空",
    "raw_game_keys": "raw の Game Record の識別子の一覧（raw の Dataset だけが持つ）"
  },
  "補足": "派生 Dataset は親を辿って、祖先の盤面サイズと raw Game Record を確かめる"
}
*/
struct DatasetLineageNode {
    std::string dataset_id;
    std::size_t board_size{0};
    std::vector<std::string> parent_ids;
    std::vector<std::string> raw_game_keys;
};

/*
{
  "責務": { "validate_lineage_board_sizes": "Dataset と、その祖先の全てが指定の盤面サイズかを確かめる（#316）" },
  "処理": [
    "dataset_id から親を深さ優先で辿り、全ての祖先を訪れる",
    "祖先のどれかの盤面サイズが expected_board_size と違えば拒否する（8x8 由来の混入を防ぐ）",
    "親が一覧に無い・循環がある時は拒否する"
  ],
  "引数": {
    "nodes": "由来の一覧",
    "dataset_id": "確かめる Dataset の識別子",
    "expected_board_size": "許す盤面の一辺（10x10 の処理では 10）"
  },
  "戻り値": { "なし": "" },
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "祖先の盤面サイズが違う・親が無い・循環がある時。メッセージは dataset.<code> で始まる"
  }
}
*/
void validate_lineage_board_sizes(
    const std::vector<DatasetLineageNode>& nodes,
    const std::string& dataset_id,
    std::size_t expected_board_size);

/*
{
  "責務": { "validate_split_ancestry_disjoint": "train と validation が同じ raw Game Record の祖先を持たないことを確かめる（#316）" },
  "処理": [
    "train と validation のそれぞれについて、祖先を含めた raw_game_keys の集合を求める",
    "両者の集合に共通の要素があれば拒否する（同じ対局の派生が両方に入ると、評価が学習データで汚れる）"
  ],
  "引数": {
    "nodes": "由来の一覧",
    "train_id": "学習の Dataset の識別子",
    "validation_id": "検証の Dataset の識別子"
  },
  "戻り値": { "なし": "" },
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "共通の raw Game Record がある時、または由来が辿れない時。メッセージは dataset.split_ancestor_overlap で始まる"
  }
}
*/
void validate_split_ancestry_disjoint(
    const std::vector<DatasetLineageNode>& nodes,
    const std::string& train_id,
    const std::string& validation_id);

}  // namespace kadoka::othello::misere
