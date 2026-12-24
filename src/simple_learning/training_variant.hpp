#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/types.hpp"
#include "simple_learning/path_history.hpp"

namespace kadoka::othello::simple_learning {

// 学習の入力の variant の種類。position-only は局面だけ、last-N は直近 N 手、route identity は経路全体の同一性を足す（#102）
enum class TrainingVariant {
    kPositionOnly,
    kPositionLastN,
    kPositionRouteIdentity,
};

// variant の版の識別子。representation metadata と artifact の名前に使う
inline constexpr std::string_view kTrainingVariantPositionOnlyV1 = "kadoka.simple_learning.variant.position_only.v1";
inline constexpr std::string_view kTrainingVariantPositionLastNV1 = "kadoka.simple_learning.variant.position_last_n.v1";
inline constexpr std::string_view kTrainingVariantPositionRouteIdentityV1 =
    "kadoka.simple_learning.variant.position_route_identity.v1";

// last-N の N の上限。入力次元を有限に保つための上限（#102）
inline constexpr std::size_t kTrainingVariantLastNMax = 16;
// last-N の 1 手ぶんの入力。10x10 の 100 マス（one-hot）・pass の印・指した側が自分かの印の 102 次元
inline constexpr std::size_t kLastNSlotSize = 102;
// route identity の入力。経路の同一性 64 bit を 1 bit ずつ入れる
inline constexpr std::size_t kRouteIdentityBits = 64;
// 局面の入力の次元（encode_state_input の position-only と同じ）
inline constexpr std::size_t kVariantPositionInputSize = 301;

/*
{
  "責務": { "training_variant_name": "variant を版の識別子の文字列にする（#102）" },
  "引数": { "variant": "variant の種類" },
  "戻り値": { "string_view": "variant の版の識別子" },
  "エラー": { "invalid_argument": "知らない種類の時" }
}
*/
[[nodiscard]] std::string_view training_variant_name(TrainingVariant variant);

/*
{
  "責務": { "parse_training_variant": "版の識別子から variant の種類を求める（#102）" },
  "引数": { "name": "training_variant_name が返した識別子" },
  "戻り値": { "TrainingVariant": "対応する種類" },
  "エラー": { "invalid_argument": "知らない識別子の時" }
}
*/
[[nodiscard]] TrainingVariant parse_training_variant(const std::string& name);

/*
{
  "責務": { "validate_training_variant": "variant と last-N の N の組み合わせが規則に合うかを確かめる（#102）" },
  "処理": [
    "position-only と route identity は last_n が 0 であることを確かめる",
    "last-N は last_n が 1 以上 kTrainingVariantLastNMax 以下であることを確かめる"
  ],
  "引数": {
    "variant": "variant の種類",
    "last_n": "直近 N 手の N（position-only と route identity では 0）"
  },
  "戻り値": { "なし": "" },
  "副作用": "なし",
  "エラー": { "invalid_argument": "組み合わせが規則に合わない時" }
}
*/
void validate_training_variant(TrainingVariant variant, std::size_t last_n);

/*
{
  "責務": { "training_variant_input_size": "variant ごとの入力ベクトルの次元を返す（#102）" },
  "処理": [
    "position-only は 301、route identity は 301 + 64、last-N は 301 + N × 102 を返す",
    "先に validate_training_variant で組み合わせを確かめる"
  ],
  "引数": {
    "variant": "variant の種類",
    "last_n": "直近 N 手の N"
  },
  "戻り値": { "size_t": "入力ベクトルの次元" },
  "副作用": "なし",
  "エラー": { "invalid_argument": "組み合わせが規則に合わない時" }
}
*/
[[nodiscard]] std::size_t training_variant_input_size(TrainingVariant variant, std::size_t last_n);

/*
{
  "責務": { "encode_training_variant_input": "局面と経路から、variant の入力ベクトルを作る（#102）" },
  "処理": [
    "先頭 301 次元は encode_state_input の position-only（局面だけ）をそのまま使う",
    "position-only は先頭だけを返す",
    "last-N は経路の直近 N 手（pass を含む）を着手順に、1 手 102 次元の枠へ並べる。枠が足りない後ろは 0 で埋める",
    "last-N の枠は、マスの one-hot（100）・pass の印（1）・指した側が side なら 1 の印（1）の順",
    "route identity は経路全体の route_identity（64 bit）を、下位のビットから順に入れる"
  ],
  "引数": {
    "board": "盤面（一辺は 10 でなければならない）",
    "side": "手番側（視点の側）",
    "record": "経路（盤面の一辺は 10。空の経路は局面だけの入力になる）",
    "variant": "variant の種類",
    "last_n": "直近 N 手の N（last-N 以外は 0）"
  },
  "戻り値": { "vector<float>": "training_variant_input_size と同じ長さの入力ベクトル" },
  "副作用": "なし",
  "エラー": { "invalid_argument": "組み合わせが不正、盤面の一辺が 10 でない、経路の構造が不正な時" },
  "補足": "経路の合法性は見ない。必要なら replay_path_history で別に確かめる"
}
*/
[[nodiscard]] std::vector<float> encode_training_variant_input(
    const Board& board,
    Player side,
    const PathHistoryRecord& record,
    TrainingVariant variant,
    std::size_t last_n);

/*
{
  "責務": { "training_variant_metadata_json": "variant の representation metadata を固定の順の JSON にする（#102）" },
  "処理": ["variant・last_n・input_size・route_identity（full か none）の順に書く"],
  "引数": {
    "variant": "variant の種類",
    "last_n": "直近 N 手の N"
  },
  "戻り値": { "string": "kadoka.simple_learning.variant の metadata の JSON 文字列" },
  "副作用": "なし",
  "エラー": { "invalid_argument": "組み合わせが規則に合わない時" }
}
*/
[[nodiscard]] std::string training_variant_metadata_json(TrainingVariant variant, std::size_t last_n);

}  // namespace kadoka::othello::simple_learning
