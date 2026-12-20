#pragma once

#include "kadoka_othello/canonical_family.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/types.hpp"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace kadoka::othello {

/*
{
  "責務": { "SymmetryTrainingMode": "学習データへの D4 対称変換の使い方を表す（Issue #138 の training mode）" },
  "値": {
    "NoAugmentation": "変換を使わず、元の標本だけを使う（比較の基準）",
    "RandomSymmetry": "標本ごとに、seed から決まる対称変換を1つ選んで写す",
    "AllEight": "標本ごとに、8通りの対称変換をすべて写して展開する",
    "CanonicalOnly": "標本を正準形へ写し、1標本につき1つだけ残す"
  },
  "補足": ["比較実験で使う4種。split の後に適用し、validation へ対称コピーを漏らさないこと"]
}
*/
enum class SymmetryTrainingMode : std::uint8_t {
    NoAugmentation,
    RandomSymmetry,
    AllEight,
    CanonicalOnly,
};

/*
{
  "責務": { "PathStep": "経路（手順の履歴）の1手。パスは座標を持たないため、座標変換の対象にしない" },
  "フィールド": {
    "is_pass": "パスなら true。その時 move は使わない",
    "move": "着手位置（is_pass が false の時だけ有効）。対称変換で移る"
  }
}
*/
struct PathStep {
    bool is_pass{false};
    Position move{};
};

/*
{
  "責務": { "SymmetricSample": "対称変換の対象になる学習標本（局面・方策の候補・価値の教師・経路）を表す" },
  "フィールド": {
    "identity": "局面の同一性。盤面と手番と規則を持つ（手数・履歴は含まない）",
    "candidates": "候補手ごとの方策の値。着手位置は対称変換で移り、値は変えない",
    "value_target": "局面の価値の教師。対称変換では変えない（盤面の意味が変わらないため）",
    "path": "この局面に至った手順。着手は対称変換で移り、パスは変えない（並び順も保つ）",
    "route_id": "元の経路の canonical route id。対称変換で変えない（経路の同一性を保つ）",
    "applied_symmetry": "元の標本からこの標本へ適用した対称変換（transformed route metadata）。元の標本では Identity"
  },
  "補足": [
    "route_id は盤面の向きに依らない id として固定し、盤面の向きに依る情報は applied_symmetry で区別する",
    "変換済みの標本をさらに変換しない。変換は常に元の標本（applied_symmetry が Identity の標本）から行う"
  ]
}
*/
struct SymmetricSample {
    PositionIdentity identity;
    std::vector<MoveValue> candidates;
    double value_target{0.0};
    std::vector<PathStep> path;
    std::uint64_t route_id{0};
    BoardSymmetry applied_symmetry{BoardSymmetry::Identity};
};

/*
{
  "責務": { "symmetry_training_mode_name": "学習モードを JSON などへ書く固定の識別子へ変換する" },
  "引数": { "mode": "学習モード" },
  "戻り値": { "string_view": "none・random_symmetry・all_eight・canonical_only のいずれか" }
}
*/
[[nodiscard]] std::string_view symmetry_training_mode_name(SymmetryTrainingMode mode) noexcept;

/*
{
  "責務": { "transform_symmetric_sample": "元の標本を対称変換で写し、盤面・候補手・経路の着手を一貫して移す" },
  "処理": [
    "盤面と手番と規則を apply_symmetry で写す（手番と規則は変えない）",
    "候補手の着手位置と経路の着手を map_position_under_symmetry で移す。パスと値と route_id はそのまま残す",
    "applied_symmetry に変換を記録する"
  ],
  "引数": {
    "source": "元の標本（applied_symmetry が Identity であること）",
    "symmetry": "適用する対称変換"
  },
  "戻り値": { "SymmetricSample": "変換後の標本" },
  "エラー": {
    "std::invalid_argument": "盤面の大きさと文字列が合わない時、着手位置が盤外の時、source が変換済みの時"
  },
  "補足": ["Identity を渡すと、着手と盤面は元と同じになる"]
}
*/
[[nodiscard]] SymmetricSample transform_symmetric_sample(const SymmetricSample& source, BoardSymmetry symmetry);

/*
{
  "責務": { "expand_symmetric_samples": "学習モードに従って、元の標本の並びから学習に使う標本の並びを作る" },
  "処理": [
    "NoAugmentation は元の標本をそのまま複製する",
    "RandomSymmetry は標本の添字と seed から決定的に対称変換を1つ選び、1標本につき1つ残す",
    "AllEight は標本ごとに8通りを順に展開する（標本数の8倍）",
    "CanonicalOnly は make_canonical_family の変換で正準形へ写し、1標本につき1つ残す"
  ],
  "引数": {
    "samples": "元の標本の並び（変換されていないこと）",
    "mode": "学習モード",
    "seed": "RandomSymmetry の抽選に使う seed。同じ seed・同じ入力なら同じ結果になる"
  },
  "戻り値": { "std::vector<SymmetricSample>": "展開後の標本の並び" },
  "エラー": { "std::invalid_argument": "transform_symmetric_sample と同じ条件の時" },
  "補足": [
    "展開は split の前に行うと validation へ対称コピーが漏れるため、呼び出し側は必ず split の後（train 側だけ）に使う",
    "標本の並びは元の順を保つ（AllEight では同じ元の標本の8像が続く）"
  ]
}
*/
[[nodiscard]] std::vector<SymmetricSample> expand_symmetric_samples(const std::vector<SymmetricSample>& samples,
                                                                    SymmetryTrainingMode mode, std::uint64_t seed);

} // namespace kadoka::othello
