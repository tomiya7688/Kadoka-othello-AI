#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/teacher_label.hpp"
#include "kadoka_othello/teacher_quality.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello {

// 学習の例（TrainingSample）の書式版。読み書きの両方でこの版だけを受け付ける
inline constexpr int kTrainingSampleVersion = 1;
// 学習の例の JSON の format 名
inline constexpr std::string_view kTrainingSampleFormat = "kadoka.training_sample.v1";
// 盤面サイズの許容値（6・8・10 のみ。混在の既定は 10 だけに限らず、ここで列挙する）
inline constexpr std::size_t kTrainingSampleBoardSizes[] = {6, 8, 10};

/*
{
  "責務": { "TargetSource": "学習の目標の出所を表す。exact（完全読み）・search（探索・エンジン評価）・terminal（対局結果だけ）を区別する" },
  "補足": [
    "Exact: T0（完全読み）の教師から作る。policy と value の両方を持てる",
    "Search: T1〜T3（決定的探索・複数エンジン・単一エンジン）の教師から作る",
    "Terminal: T4（対局結果だけ）の教師から作る。候補が無いので policy は持てず、value は終局の結果から決める"
  ]
}
*/
enum class TargetSource {
    Exact = 0,
    Search = 1,
    Terminal = 2,
};

/*
{
  "責務": { "TrainingPolicyEntry": "policy 目標の1要素（着手と確率）を保持する" },
  "フィールド": {
    "move": "着手の座標（盤面の内側であること）",
    "probability": "その手の目標確率（0 以上 1 以下で有限）"
  }
}
*/
struct TrainingPolicyEntry {
    Position move{};
    double probability{0.0};
};

/*
{
  "責務": { "TrainingSample": "学習の 1 例（局面・手番・目標・出所・重み・由来）を保持する。JSON Lines の 1 行に対応する（#235）" },
  "フィールド": {
    "schema_version": "書式版（kTrainingSampleVersion と一致すること）",
    "label_id": "元の教師ラベル（TeacherLabel）の ID",
    "game_id": "元の対局の ID",
    "ply": "対局内の手数（0 始まり）",
    "board_size": "盤面の一辺（6・8・10 のいずれか）",
    "side_to_move": "手番側（Black または White）。value と policy は手番側の視点",
    "target_source": "目標の出所（exact / search / terminal）",
    "teacher_quality": "元の教師の品質（T0〜T4）。target_source と対応すること",
    "policy": "policy 目標。空なら policy 無し。空でなければ確率の合計は 1、着手は重複しない",
    "value": "value 目標（手番側視点・-1 以上 1 以下）。無ければ空",
    "final_disc_difference": "終局の石数差（手番側視点）。terminal の時は必須、それ以外は空でもよい",
    "confidence": "目標の確からしさ（0 以上 1 以下で有限）",
    "sample_weight": "学習での重み（0 以上で有限）"
  },
  "補足": "値の範囲・有限性・合計・出所と品質の対応は validate_training_sample が検査する"
}
*/
struct TrainingSample {
    int schema_version{kTrainingSampleVersion};
    std::string label_id;
    std::string game_id;
    std::size_t ply{0};
    std::size_t board_size{0};
    Player side_to_move{Player::Black};
    TargetSource target_source{TargetSource::Exact};
    TeacherQuality teacher_quality{TeacherQuality::T0Exact};
    std::vector<TrainingPolicyEntry> policy;
    std::optional<double> value;
    std::optional<int> final_disc_difference;
    double confidence{1.0};
    double sample_weight{1.0};
};

/*
{
  "責務": { "is_supported_sample_board_size": "盤面の一辺が学習の例で許される 6・8・10 のどれかを判定する" },
  "引数": { "board_size": "判定する一辺" },
  "戻り値": { "bool": "許される盤面サイズなら真" }
}
*/
[[nodiscard]] bool is_supported_sample_board_size(std::size_t board_size) noexcept;

/*
{
  "責務": { "target_source_for_quality": "教師の品質から目標の出所を決める（T0→exact・T4→terminal・それ以外→search）" },
  "引数": { "quality": "元の教師の品質" },
  "戻り値": { "TargetSource": "目標の出所" }
}
*/
[[nodiscard]] TargetSource target_source_for_quality(TeacherQuality quality) noexcept;

/*
{
  "責務": { "validate_training_sample": "学習の例が書式・範囲・有限性・出所と品質の対応・policy と value の前提を満たすか検査する（#235）" },
  "処理": [
    "書式版・盤面サイズ（6・8・10）・手番を確かめる",
    "policy の各着手が盤内で重複せず、確率が 0 以上 1 以下の有限値で、合計が 1（許容誤差 1e-6）であることを確かめる",
    "value が有るなら有限で -1 以上 1 以下、confidence が 0 以上 1 以下、sample_weight が 0 以上で有限であることを確かめる",
    "target_source と teacher_quality が対応する（exact は T0、terminal は T4 で policy を持たない）ことを確かめる",
    "terminal は value と final_disc_difference の両方を持ち、符号が一致することを確かめる"
  ],
  "引数": { "sample": "検査する学習の例" },
  "エラー": { "invalid_argument": "いずれかの前提を満たさない時（理由を含む）" }
}
*/
void validate_training_sample(const TrainingSample& sample);

/*
{
  "責務": { "training_sample_from_teacher_label": "教師ラベルから学習の例を作る。目標の値は呼び出し側が決めた正規化済みの値を使う（#235）" },
  "処理": [
    "ラベルの盤面サイズが 6・8・10 のいずれかであることを確かめる",
    "候補のうち policy_target を持つ手だけを policy 目標にする（無ければ空）",
    "target_source は target_source_for_quality で決める",
    "作った例を validate_training_sample で検査してから返す"
  ],
  "引数": {
    "label": "元の教師ラベル",
    "side_to_move": "手番側（ラベルの視点）",
    "value": "正規化済みの value 目標（手番側視点・-1 以上 1 以下）。無ければ空",
    "confidence": "目標の確からしさ（0 以上 1 以下）",
    "sample_weight": "学習での重み（0 以上）"
  },
  "戻り値": { "TrainingSample": "作った学習の例" },
  "エラー": { "invalid_argument": "盤面サイズ・値・重みが不正な時、または作った例が検査で落ちる時" }
}
*/
[[nodiscard]] TrainingSample training_sample_from_teacher_label(
    const TeacherLabel& label,
    Player side_to_move,
    std::optional<double> value,
    double confidence,
    double sample_weight);

/*
{
  "責務": { "training_sample_to_json": "学習の例を1行の JSON 文字列にする。数値は 17 桁で書き、読み直しても同じ値になる（#235）" },
  "処理": [
    "検査してから書く（不正な例は書かない）",
    "キーの順序は固定する（同じ例なら同じ文字列）"
  ],
  "引数": { "sample": "書き出す学習の例" },
  "戻り値": { "string": "1行の JSON 文字列" },
  "エラー": { "invalid_argument": "例が検査で落ちる時" }
}
*/
[[nodiscard]] std::string training_sample_to_json(const TrainingSample& sample);

/*
{
  "責務": { "training_sample_from_json": "training_sample_to_json の出力を読み直す（厳密な JSON 読み取り・未知の書式版は拒否）（#235）" },
  "処理": [
    "parse_json_strict で読み、format と schema_version を確かめる",
    "各項目を型と範囲つきで読み、読み直した例を validate_training_sample で検査する"
  ],
  "引数": { "text": "1行の JSON 文字列" },
  "戻り値": { "TrainingSample": "読み直した学習の例" },
  "エラー": { "invalid_argument": "JSON として不正・書式版が違う・項目が欠けるか型が違う・検査で落ちる時" }
}
*/
[[nodiscard]] TrainingSample training_sample_from_json(std::string_view text);

}  // namespace kadoka::othello
