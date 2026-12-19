#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/game_record.hpp"
#include "kadoka_othello/slime_experience.hpp"
#include "kadoka_othello/slime_memory.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::slime {

// 教育側の処理（#141 教師選別、#142 反復カリキュラム、#143 対称 augmentation、#144 混合 Recipe）。
// スライムの Runtime へは通常の棋譜（GameRecord）だけを渡す。評価値・教師情報は入力に含めない。

/*
{
  "責務": { "SymmetryKind": "正方形盤の D4 対称群（恒等・回転3種・反転2種・対角反転2種）の1要素" },
  "補足": ["恒等を含め8種。盤の寸法が正方形でなければ使えない"]
}
*/
enum class SymmetryKind : std::uint8_t {
    Identity,
    Rot90,
    Rot180,
    Rot270,
    FlipHorizontal,
    FlipVertical,
    Diagonal,
    AntiDiagonal,
};

inline constexpr std::array<SymmetryKind, 8> kAllSymmetries{
    SymmetryKind::Identity,       SymmetryKind::Rot90,
    SymmetryKind::Rot180,         SymmetryKind::Rot270,
    SymmetryKind::FlipHorizontal, SymmetryKind::FlipVertical,
    SymmetryKind::Diagonal,       SymmetryKind::AntiDiagonal,
};

/*
{
  "責務": { "symmetry_name": "対称変換を保存用の文字列にする" },
  "引数": { "kind": "変換の種類" },
  "戻り値": { "string_view": "identity, rot90, rot180, rot270, flip_h, flip_v, diag, anti_diag のいずれか" }
}
*/
[[nodiscard]] std::string_view symmetry_name(SymmetryKind kind) noexcept;

/*
{
  "責務": { "symmetry_set": "augmentation の倍率に応じた対称変換の集合を返す" },
  "処理": [
    "1: 恒等のみ",
    "2: 恒等と水平反転",
    "4: 恒等と90/180/270度回転",
    "8: D4 の全要素"
  ],
  "引数": { "count": "倍率（1, 2, 4, 8 のいずれか）" },
  "戻り値": { "vector<SymmetryKind>": "恒等を先頭にした変換の並び" },
  "エラー": { "std::invalid_argument": "倍率が 1, 2, 4, 8 以外" }
}
*/
[[nodiscard]] std::vector<SymmetryKind> symmetry_set(std::size_t count);

/*
{
  "責務": { "transform_position": "盤上の座標を対称変換する" },
  "引数": {
    "position": "変換前の座標",
    "board_size": "正方形盤の一辺",
    "kind": "変換の種類"
  },
  "戻り値": { "Position": "変換後の座標" },
  "補足": ["盤の内側へ写すので、同じ変換を盤面と指し手へ同時に当てれば合法性は保たれる"]
}
*/
[[nodiscard]] Position transform_position(Position position, std::size_t board_size, SymmetryKind kind);

/*
{
  "責務": { "transform_game_record": "1局の棋譜の盤面と指し手を対称変換し、通常の棋譜として返す" },
  "処理": [
    "全ての盤面（セル配列）を変換先へ並べ替える",
    "指し手の事象の座標を同じ変換で写す",
    "パスと終局の事象はそのまま残す",
    "game_id に変換名を付け、元の棋譜と区別できるようにする"
  ],
  "引数": {
    "record": "変換する棋譜",
    "kind": "対称変換の種類"
  },
  "戻り値": { "GameRecord": "変換後の通常の棋譜" },
  "エラー": { "std::invalid_argument": "盤が正方形でない、または座標が盤の外" }
}
*/
[[nodiscard]] GameRecord transform_game_record(const GameRecord& record, SymmetryKind kind);

/*
{
  "責務": { "augment_game_record": "1局から、倍率に応じた対称棋譜の一覧を作る" },
  "処理": ["symmetry_set(count) の各変換で transform_game_record を呼ぶ"],
  "引数": {
    "record": "元の棋譜",
    "count": "倍率（1, 2, 4, 8）"
  },
  "戻り値": { "vector<GameRecord>": "恒等を先頭にした棋譜の一覧" },
  "補足": ["出力は別の実体験として記憶表へ入れる。Runtime は対称性を推論しない"]
}
*/
[[nodiscard]] std::vector<GameRecord> augment_game_record(const GameRecord& record, std::size_t count);

/*
{
  "責務": { "ReplayedMove": "棋譜を再生した時の1手。着手前の局面と指し手を持つ" },
  "フィールド": {
    "game_id": "棋譜の識別子",
    "board": "着手前の盤面",
    "side": "着手した側",
    "move": "指し手の座標"
  }
}
*/
struct ReplayedMove {
    std::string game_id;
    Board board;
    Player side{Player::Black};
    Position move{};
};

/*
{
  "責務": { "replay_record_moves": "棋譜を先頭から再生し、全ての着手を着手前の局面付きで返す" },
  "処理": ["先頭の盤面から手順どおりに再生し、パスは手番だけ進める", "非合法手は例外にする"],
  "引数": { "record": "再生する棋譜" },
  "戻り値": { "vector<ReplayedMove>": "着手の一覧（順序は棋譜どおり）" },
  "エラー": { "std::invalid_argument": "盤面が無い、非合法手、打てるのにパスされている" }
}
*/
[[nodiscard]] std::vector<ReplayedMove> replay_record_moves(const GameRecord& record);

/*
{
  "責務": { "SamePositionAudit": "同一局面に対する指し手の分布の監査結果" },
  "フィールド": {
    "move_counts": "局面キー → 指し手キー → 出現回数",
    "conflicting_positions": "異なる指し手が2種類以上出た局面の数"
  },
  "補足": ["局面キーは盤面と手番から作り、指し手キーは座標から作る"]
}
*/
struct SamePositionAudit {
    std::map<std::string, std::map<std::string, std::size_t>> move_counts;
    std::size_t conflicting_positions{0};
};

/*
{
  "責務": { "audit_same_position_moves": "棋譜群の全着手を集計し、同一局面の指し手の分布を作る" },
  "引数": { "records": "集計する棋譜の一覧" },
  "戻り値": { "SamePositionAudit": "集計結果" },
  "エラー": { "std::invalid_argument": "いずれかの棋譜が再生できない" }
}
*/
[[nodiscard]] SamePositionAudit audit_same_position_moves(const std::vector<GameRecord>& records);

/*
{
  "責務": { "TeacherProvenance": "教師候補の出所。学習の重みには使わず、記録と検査のために保持する" },
  "フィールド": {
    "source": "出所（例: strong_ai, champion, league）",
    "model": "出所の AI やモデルの名前",
    "version": "出所の版",
    "game_id": "元の棋譜の識別子"
  }
}
*/
struct TeacherProvenance {
    std::string source;
    std::string model;
    std::string version;
    std::string game_id;
};

/*
{
  "責務": { "TeacherCandidate": "教師候補の1局。棋譜と出所、外部で判定した重大悪手の有無を持つ" },
  "フィールド": {
    "record": "通常の棋譜",
    "provenance": "出所",
    "board_size": "盤の一辺（6, 8, 10 のいずれか）",
    "has_severe_blunder": "外部の評価で重大悪手が見つかったか（true なら教師から除外できる）"
  },
  "補足": ["評価値は外部の判定の結果を真偽値として受け取るだけで、スライムへは渡さない"]
}
*/
struct TeacherCandidate {
    GameRecord record;
    TeacherProvenance provenance;
    std::size_t board_size{0};
    bool has_severe_blunder{false};
};

/*
{
  "責務": { "TeacherSelectOptions": "教師選別の条件" },
  "フィールド": {
    "board_size": "取り出す盤の一辺。0 なら盤を区別しない",
    "exclude_severe_blunder": "重大悪手を含む棋譜を除外するか（既定 true）"
  }
}
*/
struct TeacherSelectOptions {
    std::size_t board_size{0};
    bool exclude_severe_blunder{true};
};

/*
{
  "責務": { "TeacherSelection": "教師選別の結果と内訳" },
  "フィールド": {
    "accepted": "採用した教師候補",
    "rejected_size": "盤の寸法が違って除外した件数",
    "rejected_blunder": "重大悪手を含んで除外した件数"
  }
}
*/
struct TeacherSelection {
    std::vector<TeacherCandidate> accepted;
    std::size_t rejected_size{0};
    std::size_t rejected_blunder{0};
};

/*
{
  "責務": { "select_teacher_games": "教師候補の pool から、条件に合う棋譜だけを選ぶ" },
  "処理": [
    "盤の寸法が指定と違う候補を除外する",
    "重大悪手を含む候補を除外する（指定時）",
    "残りを pool の順序どおりに採用する"
  ],
  "引数": {
    "pool": "教師候補の一覧",
    "options": "選別条件"
  },
  "戻り値": { "TeacherSelection": "採用と内訳" }
}
*/
[[nodiscard]] TeacherSelection select_teacher_games(
    const std::vector<TeacherCandidate>& pool,
    const TeacherSelectOptions& options);

/*
{
  "責務": { "plain_records": "採用した教師候補から、通常の棋譜だけを取り出す" },
  "処理": ["出所を外し、棋譜だけを順序どおりに返す"],
  "引数": { "selection": "教師選別の結果" },
  "戻り値": { "vector<GameRecord>": "スライムへ渡す通常の棋譜" },
  "補足": ["この出力が Runtime へ渡る唯一の経路。評価値や教師情報は含まない"]
}
*/
[[nodiscard]] std::vector<GameRecord> plain_records(const TeacherSelection& selection);

/*
{
  "責務": { "CurriculumMode": "反復カリキュラムの方式" },
  "補足": [
    "Once: 各棋譜を1回だけ順番に投入する（比較の基準）",
    "FrequencyReplay: 実戦で遭遇しやすい棋譜ほど多く反復する",
    "FrequencyWithFinalPolish: FrequencyReplay の後に、頻出棋譜を最終フェーズで再投入する",
    "RareMixed: FrequencyReplay の後に、頻度の低い棋譜を少量だけ最終フェーズへ残す"
  ]
}
*/
enum class CurriculumMode : std::uint8_t {
    Once,
    FrequencyReplay,
    FrequencyWithFinalPolish,
    RareMixed,
};

/*
{
  "責務": { "CurriculumRecipe": "反復カリキュラムの設定。model metadata へ保存する" },
  "フィールド": {
    "curriculum_id": "カリキュラムの識別子",
    "version": "カリキュラムの版",
    "mode": "方式",
    "max_replay": "1棋譜あたりの反復回数の上限（1以上）",
    "seed": "順序を決める乱数の種（同じ種なら同じ順序）",
    "final_polish_threshold": "最終フェーズへ入れる頻度の下限（FrequencyWithFinalPolish で使う）"
  }
}
*/
struct CurriculumRecipe {
    std::string curriculum_id{"curriculum.frequency.v1"};
    std::string version{"1"};
    CurriculumMode mode{CurriculumMode::FrequencyReplay};
    std::size_t max_replay{4};
    std::uint64_t seed{1};
    double final_polish_threshold{1.0};
};

/*
{
  "責務": { "ReplayItem": "投入予定の1件。棋譜の番号と、どのフェーズか" },
  "フィールド": {
    "record_index": "入力の棋譜一覧での番号",
    "phase": "main（本体）か final（最終フェーズ）",
    "round": "反復の何回目か（1始まり）"
  }
}
*/
struct ReplayItem {
    std::size_t record_index{0};
    bool final_phase{false};
    std::size_t round{1};
};

/*
{
  "責務": { "ReplaySchedule": "反復カリキュラムの投入順序と、その metadata" },
  "フィールド": {
    "items": "投入の順序",
    "scores": "棋譜ごとの遭遇頻度（同じ着手の出現数の平均）",
    "recipe": "作る時に使った設定",
    "total_records_fed": "投入する棋譜の総数（反復を含む）"
  },
  "補足": ["スライムでは最後に経験した記憶ほど短い経路になるため、順序自体が学習結果の一部になる"]
}
*/
struct ReplaySchedule {
    std::vector<ReplayItem> items;
    std::vector<double> scores;
    CurriculumRecipe recipe;
    std::size_t total_records_fed{0};
};

/*
{
  "責務": { "build_replay_schedule": "棋譜の遭遇頻度から、反復と最終フェーズの投入順序を作る" },
  "処理": [
    "各棋譜の遭遇頻度（その棋譜の各着手が pool 全体で出た回数の平均）を求める",
    "頻度を平均で割った倍率を反復回数とし、1 以上 max_replay 以下に収める",
    "各ラウンドの中の順序は seed 付きの乱数で決める",
    "方式に応じて最終フェーズを付け足す"
  ],
  "引数": {
    "records": "棋譜の一覧（pool）",
    "recipe": "カリキュラムの設定"
  },
  "戻り値": { "ReplaySchedule": "投入順序" },
  "エラー": { "std::invalid_argument": "棋譜が空、max_replay が 0、再生できない棋譜を含む" }
}
*/
[[nodiscard]] ReplaySchedule build_replay_schedule(
    const std::vector<GameRecord>& records,
    const CurriculumRecipe& recipe);

/*
{
  "責務": { "feed_replay_schedule": "投入順序に従って棋譜を記憶表へ入れる" },
  "処理": ["各項目の棋譜を import_game_record で取り込む（反復は再経験になる）"],
  "引数": {
    "store": "記憶表",
    "records": "schedule が参照する棋譜の一覧",
    "schedule": "投入順序",
    "source": "取り込む由来（教師は teacher、自己出力は self）"
  },
  "戻り値": { "ExperienceImportSummary": "合算した内訳" },
  "副作用": { "store": "記憶が増える、または再経験される" },
  "エラー": { "std::invalid_argument": "参照番号が範囲外、または棋譜が取り込めない" }
}
*/
ExperienceImportSummary feed_replay_schedule(
    SlimeMemoryStore& store,
    const std::vector<GameRecord>& records,
    const ReplaySchedule& schedule,
    ExperienceSource source);

/*
{
  "責務": { "MixRecipe": "教師棋譜と自己出力棋譜の混合の設定（#144）" },
  "フィールド": {
    "generations": "世代数（1以上）",
    "teacher_per_generation": "1世代に入れる教師棋譜の件数",
    "self_per_generation": "1世代に入れる自己出力棋譜の件数（0 なら教師のみ）",
    "final_teacher_refresh": "最後に教師棋譜で仕上げ直すか",
    "seed": "各世代の順序を決める乱数の種"
  },
  "補足": ["スライムは自分の間違いを理解しない。何を繰り返すかを Recipe で管理する"]
}
*/
struct MixRecipe {
    std::size_t generations{1};
    std::size_t teacher_per_generation{1};
    std::size_t self_per_generation{0};
    bool final_teacher_refresh{false};
    std::uint64_t seed{1};
};

/*
{
  "責務": { "MixItem": "混合の投入1件。教師か自己出力か、どの世代か" },
  "フィールド": {
    "from_self": "自己出力の棋譜なら true",
    "record_index": "その側の一覧での番号",
    "generation": "世代（仕上げは generations）"
  }
}
*/
struct MixItem {
    bool from_self{false};
    std::size_t record_index{0};
    std::size_t generation{0};
};

/*
{
  "責務": { "build_mix_schedule": "教師と自己出力の混合順序を作る" },
  "処理": [
    "各世代で、教師棋譜と自己出力棋譜を seed 付きの乱数で一様に選ぶ（同じ棋譜を重複して選ぶことを許す）",
    "final_teacher_refresh が真なら、最後に教師棋譜を仕上げとして入れる"
  ],
  "引数": {
    "teacher_count": "教師棋譜の件数（1以上）",
    "self_count": "自己出力棋譜の件数（0 以上）",
    "recipe": "混合の設定"
  },
  "戻り値": { "vector<MixItem>": "投入の順序" },
  "エラー": { "std::invalid_argument": "教師棋譜が無い、世代数や件数が不正" }
}
*/
[[nodiscard]] std::vector<MixItem> build_mix_schedule(
    std::size_t teacher_count,
    std::size_t self_count,
    const MixRecipe& recipe);

/*
{
  "責務": { "mix_teacher_share": "混合の投入のうち、教師棋譜の割合を返す" },
  "引数": { "items": "混合の投入順序" },
  "戻り値": { "double": "教師の件数 / 全件数（件数0なら 0）" }
}
*/
[[nodiscard]] double mix_teacher_share(const std::vector<MixItem>& items) noexcept;

}  // namespace kadoka::othello::slime
