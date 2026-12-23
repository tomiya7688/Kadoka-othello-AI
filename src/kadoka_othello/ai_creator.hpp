#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/game_record.hpp"
#include "kadoka_othello/package_loader.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "CreatorPosition": "AI Creator が解析する1局面。入力は canonical な CoreState（kadoka.core_state.v1）から作る（#150）" },
  "フィールド": {
    "board": "盤面",
    "player": "手番",
    "ply": "手数。canonical JSON には無いので 0。legacy text の header と BoardState の ply から入れる",
    "rules": "規則の識別子",
    "time": "時間情報。canonical JSON の time を保持する"
  }
}
*/
struct CreatorPosition {
    Board board;
    Player player{Player::Black};
    std::size_t ply{};
    RulesetIdentity rules;
    CoreTimeState time;

    explicit CreatorPosition(std::size_t board_size = 8)
        : board(board_size) {}
};

struct AICreatorRunResult {
    std::string model_id;
    AIInspection inspection;
    double elapsed_us{};
};

struct AIBenchmarkResult {
    std::string model_id;
    std::size_t iterations{};
    double total_us{};
    double average_us{};
    double min_us{};
    double max_us{};
};

/*
{
  "責務": { "CreatorStateMode": "batch 解析で、AI の実体（記憶・乱数などの内部状態）を局面の間でどう扱うかを表す（#49）" },
  "値": {
    "IsolatedPosition": "局面ごとに新しい実体を作る。既定。局面の順序や他の局面に依らず、単体解析と同じ結果になる",
    "Session": "1 つの実体を局面をまたいで使う。前の局面の状態が次の局面へ持ち越されるため、連続対局の再現にだけ使う"
  }
}
*/
enum class CreatorStateMode {
    IsolatedPosition,
    Session,
};

/*
{
  "責務": { "BenchmarkStateMode": "benchmark で、計測の反復の間に AI の内部状態を引き継ぐかを表す（#49）" },
  "値": {
    "ColdPerIteration": "反復ごとに新しい実体を作る。既定。前回の状態の影響を受けない（実体の作成時間は計測に含めない）",
    "WarmSession": "1 つの実体を全反復で使い回す。記憶や乱数の進行を含む継続推論の時間を計る"
  }
}
*/
enum class BenchmarkStateMode {
    ColdPerIteration,
    WarmSession,
};

struct BatchAnalysisItem {
    std::string position_path;
    CreatorPosition position;
    AICreatorRunResult result;

    BatchAnalysisItem(
        std::string path,
        CreatorPosition loaded_position,
        AICreatorRunResult run_result)
        : position_path(std::move(path)),
          position(std::move(loaded_position)),
          result(std::move(run_result)) {}
};

/*
{
  "責務": { "load_creator_position": "局面ファイルを読んで CreatorPosition を作る。canonical JSON を正本とし、legacy text は import adapter で受ける（#150）" },
  "処理": [
    "ファイル全体を読み、先頭の空白を除いた最初の文字で形式を判定する（'{' なら canonical JSON）",
    "canonical JSON は parse_creator_position_text へ、それ以外は legacy の import adapter へ渡す"
  ],
  "引数": { "path": "局面ファイルのパス" },
  "戻り値": { "CreatorPosition": "読み込んだ局面" },
  "例外": "ファイルが開けない・形式が不正な時は runtime_error または invalid_argument",
  "副作用": "ファイルを読む"
}
*/
[[nodiscard]] CreatorPosition load_creator_position(const std::string& path);

/*
{
  "責務": { "parse_creator_position_text": "局面の文字列を CreatorPosition にする。canonical な CoreState JSON を正本とする（#150）" },
  "処理": [
    "先頭の空白を除いた最初の文字が '{' なら kadoka.core_state.v1 として parse_core_state_json で読む",
    "それ以外は import_legacy_position_text で読む（legacy 互換）"
  ],
  "引数": { "text": "局面の文字列" },
  "戻り値": { "CreatorPosition": "読み込んだ局面" },
  "例外": "形式が不正な時は invalid_argument"
}
*/
[[nodiscard]] CreatorPosition parse_creator_position_text(std::string_view text);

/*
{
  "責務": { "import_legacy_position_text": "旧い text 形式（size player ply と盤面の行）を import adapter として CoreState に正規化し、局面にする（#150）" },
  "処理": [
    "header の size・player・ply を読み、盤面の行を canonical な CoreState の cells に変換する",
    "作った CoreState を creator_position_from_core_state へ渡し、正規の経路（CoreState）を通す"
  ],
  "引数": { "text": "legacy text の局面（1行目が header、続けて size 行の盤面）" },
  "戻り値": { "CreatorPosition": "読み込んだ局面。ply は header の値" },
  "例外": "header・盤面の行の長さ・セルの文字が不正な時は invalid_argument",
  "補足": "text 形式は第2の canonical API にしない。新しい入力は canonical JSON で書く"
}
*/
[[nodiscard]] CreatorPosition import_legacy_position_text(std::string_view text);

/*
{
  "責務": { "creator_position_from_core_state": "CoreState から CreatorPosition を作る。Core state の唯一の解析経路（#150）" },
  "処理": ["盤面・手番・規則・時間を CoreState から写す。ply は引数の値"],
  "引数": {
    "state": "正規化済みの CoreState",
    "ply": "手数（canonical JSON では 0、BoardState では record の ply）"
  },
  "戻り値": { "CreatorPosition": "解析用の局面" },
  "例外": "CoreState の盤面が不正な時は board_from_core_state と同じ例外",
  "副作用": "なし"
}
*/
[[nodiscard]] CreatorPosition creator_position_from_core_state(const CoreState& state, std::size_t ply = 0);

/*
{
  "責務": { "creator_position_from_board_state": "Game Record の BoardState から CreatorPosition を作る。CoreState と同じ経路を使う（#150）" },
  "引数": { "record": "Game Record v1 の BoardState" },
  "戻り値": { "CreatorPosition": "局面。ply は record の ply" },
  "副作用": "なし"
}
*/
[[nodiscard]] CreatorPosition creator_position_from_board_state(const BoardStateRecord& record);

/*
{
  "責務": { "core_state_from_creator_position": "CreatorPosition を canonical な CoreState にする（書き出し・検査用）" },
  "引数": { "position": "変換する局面" },
  "戻り値": { "CoreState": "盤面・手番・時間・規則を持つ CoreState" },
  "副作用": "なし"
}
*/
[[nodiscard]] CoreState core_state_from_creator_position(const CreatorPosition& position);
[[nodiscard]] std::vector<std::string> load_position_list(const std::string& path);

/*
{
  "責務": { "run_creator_inference": "1 つの局面で AI を 1 回推論する。1 回分の実体を作って使う（#444）" },
  "引数": {
    "package": "読み込み済みの AI package",
    "position": "推論する局面",
    "seed": "実体に渡す seed"
  },
  "戻り値": { "AICreatorRunResult": "推論の結果と経過時間" }
}
*/
[[nodiscard]] AICreatorRunResult run_creator_inference(
    const LoadedAIPackage& package,
    const CreatorPosition& position,
    std::uint64_t seed);

/*
{
  "責務": { "benchmark_creator_ai": "同じ局面で AI の推論時間を繰り返し計る。既定では反復ごとに新しい実体を作る（#444・#49）" },
  "処理": [
    "ColdPerIteration: 反復ごとに実体を作り、作成時間を除いて推論時間だけを計る。反復の結果は互いに独立",
    "WarmSession: 実体は 1 つだけ作り、全反復で使い回す（記憶と乱数の進行を含む）"
  ],
  "引数": {
    "package": "読み込み済みの AI package",
    "position": "計る局面",
    "iterations": "繰り返し数。0 は不可",
    "seed": "実体に渡す seed",
    "mode": "状態の扱い。既定は ColdPerIteration"
  },
  "戻り値": { "AIBenchmarkResult": "平均・最小・最大の経過時間" }
}
*/
[[nodiscard]] AIBenchmarkResult benchmark_creator_ai(
    const LoadedAIPackage& package,
    const CreatorPosition& position,
    std::size_t iterations,
    std::uint64_t seed,
    BenchmarkStateMode mode = BenchmarkStateMode::ColdPerIteration);

/*
{
  "責務": { "compare_creator_ais": "複数の package に同じ局面を推論させて比べる（#444）" },
  "処理": ["i 番目の package には base_seed + i を seed として渡す。従来の CLI と同じ"],
  "引数": {
    "packages": "読み込み済みの AI package 一覧",
    "position": "比べる局面",
    "base_seed": "先頭の package の seed"
  },
  "戻り値": { "vector<AICreatorRunResult>": "package の順の結果" }
}
*/
[[nodiscard]] std::vector<AICreatorRunResult> compare_creator_ais(
    const std::vector<LoadedAIPackage>& packages,
    const CreatorPosition& position,
    std::uint64_t base_seed);

/*
{
  "責務": { "run_batch_analysis_positions": "読み込み済みの複数の局面を、指定の状態の扱いで順に推論する（#49）" },
  "処理": [
    "IsolatedPosition: 局面ごとに新しい実体を作り、どの局面にも同じ seed を渡す。結果は局面の順序に依らない",
    "Session: 1 つの実体を全局面で使う。前の局面の状態が次の局面へ持ち越される"
  ],
  "引数": {
    "package": "読み込み済みの AI package",
    "positions": "推論する局面の一覧（順序どおり）",
    "seed": "実体に渡す seed",
    "mode": "状態の扱い。既定は IsolatedPosition"
  },
  "戻り値": { "vector<AICreatorRunResult>": "局面ごとの結果（positions と同じ順）" }
}
*/
[[nodiscard]] std::vector<AICreatorRunResult> run_batch_analysis_positions(
    const LoadedAIPackage& package,
    const std::vector<CreatorPosition>& positions,
    std::uint64_t seed,
    CreatorStateMode mode = CreatorStateMode::IsolatedPosition);

/*
{
  "責務": { "run_batch_analysis": "局面ファイルを読み、指定の状態の扱いで順に推論する（#444・#49）" },
  "処理": [
    "各 path を load_creator_position で読み、run_batch_analysis_positions へ渡す",
    "既定の IsolatedPosition では、batch の結果は局面の並び順や他の局面に依らない"
  ],
  "引数": {
    "package": "読み込み済みの AI package",
    "position_paths": "局面ファイルのパス一覧",
    "seed": "実体に渡す seed",
    "mode": "状態の扱い。既定は IsolatedPosition"
  },
  "戻り値": { "vector<BatchAnalysisItem>": "局面ごとの結果" },
  "副作用": "局面ファイルを読む"
}
*/
[[nodiscard]] std::vector<BatchAnalysisItem> run_batch_analysis(
    const LoadedAIPackage& package,
    const std::vector<std::string>& position_paths,
    std::uint64_t seed,
    CreatorStateMode mode = CreatorStateMode::IsolatedPosition);

}  // namespace kadoka::othello
