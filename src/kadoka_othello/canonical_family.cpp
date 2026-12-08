#include "kadoka_othello/canonical_family.hpp"

#include <stdexcept>
#include <string>
#include <string_view>

namespace kadoka::othello {

namespace {

// 盤面の内側にあるマスだけを対称変換の入力として受け付ける
void require_in_board(Position position, std::size_t board_size) {
    if (position.row >= board_size || position.col >= board_size) {
        throw std::invalid_argument("move is outside the board");
    }
}

} // namespace

BoardSymmetry inverse_symmetry(BoardSymmetry symmetry) noexcept {
    // 90 度回転の逆は 270 度回転。それ以外は自分自身が逆になる（対合）
    switch (symmetry) {
    case BoardSymmetry::Rotate90:
        return BoardSymmetry::Rotate270;
    case BoardSymmetry::Rotate270:
        return BoardSymmetry::Rotate90;
    default:
        return symmetry;
    }
}

std::string_view board_symmetry_name(BoardSymmetry symmetry) noexcept {
    // JSON へ書く識別子。値の並びは BoardSymmetry の宣言順と同じ
    switch (symmetry) {
    case BoardSymmetry::Identity:
        return "identity";
    case BoardSymmetry::Rotate90:
        return "rotate90";
    case BoardSymmetry::Rotate180:
        return "rotate180";
    case BoardSymmetry::Rotate270:
        return "rotate270";
    case BoardSymmetry::FlipHorizontal:
        return "flip_horizontal";
    case BoardSymmetry::FlipVertical:
        return "flip_vertical";
    case BoardSymmetry::Transpose:
        return "transpose";
    case BoardSymmetry::AntiTranspose:
        return "anti_transpose";
    }
    return "identity";
}

BoardSymmetry board_symmetry_from_name(std::string_view name) {
    constexpr BoardSymmetry kAll[] = {
        BoardSymmetry::Identity,       BoardSymmetry::Rotate90,     BoardSymmetry::Rotate180, BoardSymmetry::Rotate270,
        BoardSymmetry::FlipHorizontal, BoardSymmetry::FlipVertical, BoardSymmetry::Transpose, BoardSymmetry::AntiTranspose,
    };
    for (BoardSymmetry symmetry : kAll) {
        if (board_symmetry_name(symmetry) == name) return symmetry;
    }
    throw std::invalid_argument("未知の対称変換の識別子です: " + std::string(name));
}

CanonicalFamily make_canonical_family(const PositionIdentity& identity) {
    // 正準化は盤面の文字列の比較で決まるため、同じ正準形なら family_id も同じになる
    const CanonicalPositionIdentity canonical = canonicalize_position_identity(identity);
    CanonicalFamily family;
    family.canonical = canonical.canonical;
    family.transform_from_raw = canonical.transform_from_raw;
    family.family_id = position_identity_hash(canonical.canonical);
    family.canonicalization_version = canonical.canonicalization_version;
    return family;
}

Position map_move_to_canonical(BoardSymmetry transform_from_raw, Position move, std::size_t board_size) {
    require_in_board(move, board_size);
    return map_position_under_symmetry(transform_from_raw, move, board_size);
}

Position map_move_from_canonical(BoardSymmetry transform_from_raw, Position canonical_move, std::size_t board_size) {
    require_in_board(canonical_move, board_size);
    // 正準形は transform_from_raw で移した像なので、逆変換で元の位置に戻る
    return map_position_under_symmetry(inverse_symmetry(transform_from_raw), canonical_move, board_size);
}

std::vector<MoveValue> map_move_values_to_canonical(BoardSymmetry transform_from_raw,
                                                    const std::vector<MoveValue>& values, std::size_t board_size) {
    std::vector<MoveValue> mapped;
    mapped.reserve(values.size());
    for (const MoveValue& item : values) {
        mapped.push_back(MoveValue{map_move_to_canonical(transform_from_raw, item.move, board_size), item.value});
    }
    return mapped;
}

} // namespace kadoka::othello
