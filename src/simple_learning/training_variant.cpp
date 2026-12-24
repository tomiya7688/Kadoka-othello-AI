#include "simple_learning/training_variant.hpp"

#include <stdexcept>

#include "simple_learning/state_representation.hpp"

namespace kadoka::othello::simple_learning {

namespace {

// 10x10 の盤面の一辺（variant の入力は 10x10 だけを対象にする）
constexpr std::size_t kVariantBoardSize = 10;
// last-N の枠で、マスの one-hot に使う次元数（10x10 の 100 マス）
constexpr std::size_t kLastNCellCount = kVariantBoardSize * kVariantBoardSize;

/*
{
  "責務": { "write_last_n_slot": "経路の 1 手を last-N の枠（102 次元）へ書き込む（#102）" },
  "処理": [
    "pass なら pass の印を立て、着手ならマスの one-hot を立てる",
    "指した側が局面の手番側（mine）なら、自分の印を立てる"
  ],
  "引数": {
    "input": "書き込み先の入力ベクトル",
    "offset": "枠の先頭の添字",
    "step": "経路の 1 手",
    "mine": "指した側が局面の手番側か"
  },
  "戻り値": { "なし": "" },
  "副作用": "input の枠の範囲だけを書き換える"
}
*/
void write_last_n_slot(std::vector<float>& input, std::size_t offset, const PathStep& step, bool mine) {
    // 盤面の一辺を超える座標は validate_path_history で拒否済みのため、ここでは範囲内を前提にする
    if (step.pass) {
        // pass は pass の印だけを立てる（マスの one-hot は全部 0 のまま）
        input[offset + kLastNCellCount] = 1.0f;
    } else {
        const std::size_t cell = step.position.row * kVariantBoardSize + step.position.col;
        input[offset + cell] = 1.0f;
    }
    if (mine) {
        // 指した側が局面の手番側と同じなら 1 を立てる
        input[offset + kLastNCellCount + 1] = 1.0f;
    }
}

/*
{
  "責務": { "validate_variant_record": "variant の入力に使う経路を検査する（#102）" },
  "処理": [
    "盤面の一辺が 10 であることを確かめる",
    "validate_path_history で経路の構造を確かめる"
  ],
  "引数": { "record": "検査する経路" },
  "戻り値": { "なし": "" },
  "副作用": "なし",
  "エラー": { "invalid_argument": "盤面の一辺が 10 でない、または経路の構造が不正な時" }
}
*/
void validate_variant_record(const PathHistoryRecord& record) {
    if (record.board_size != kVariantBoardSize) {
        throw std::invalid_argument("variant の入力は 10x10 の経路だけを扱います");
    }
    validate_path_history(record);
}

}  // namespace

std::string_view training_variant_name(TrainingVariant variant) {
    switch (variant) {
        case TrainingVariant::kPositionOnly:
            return kTrainingVariantPositionOnlyV1;
        case TrainingVariant::kPositionLastN:
            return kTrainingVariantPositionLastNV1;
        case TrainingVariant::kPositionRouteIdentity:
            return kTrainingVariantPositionRouteIdentityV1;
    }
    throw std::invalid_argument("未知の variant です");
}

TrainingVariant parse_training_variant(const std::string& name) {
    if (name == kTrainingVariantPositionOnlyV1) {
        return TrainingVariant::kPositionOnly;
    }
    if (name == kTrainingVariantPositionLastNV1) {
        return TrainingVariant::kPositionLastN;
    }
    if (name == kTrainingVariantPositionRouteIdentityV1) {
        return TrainingVariant::kPositionRouteIdentity;
    }
    throw std::invalid_argument("知らない variant の識別子です: " + name);
}

void validate_training_variant(TrainingVariant variant, std::size_t last_n) {
    switch (variant) {
        case TrainingVariant::kPositionOnly:
        case TrainingVariant::kPositionRouteIdentity:
            // 直近 N 手の指定は持たない variant
            if (last_n != 0) {
                throw std::invalid_argument("position-only と route identity は last_n を 0 にしてください");
            }
            return;
        case TrainingVariant::kPositionLastN:
            if (last_n < 1 || last_n > kTrainingVariantLastNMax) {
                throw std::invalid_argument("last-N の N は 1 以上 16 以下にしてください");
            }
            return;
    }
    throw std::invalid_argument("未知の variant です");
}

std::size_t training_variant_input_size(TrainingVariant variant, std::size_t last_n) {
    validate_training_variant(variant, last_n);
    switch (variant) {
        case TrainingVariant::kPositionOnly:
            return kVariantPositionInputSize;
        case TrainingVariant::kPositionRouteIdentity:
            return kVariantPositionInputSize + kRouteIdentityBits;
        case TrainingVariant::kPositionLastN:
            return kVariantPositionInputSize + last_n * kLastNSlotSize;
    }
    throw std::invalid_argument("未知の variant です");
}

std::vector<float> encode_training_variant_input(
    const Board& board,
    Player side,
    const PathHistoryRecord& record,
    TrainingVariant variant,
    std::size_t last_n) {
    validate_training_variant(variant, last_n);
    validate_variant_record(record);

    // 先頭は局面の入力（position-only の既存の入力をそのまま使う）
    std::vector<float> input = encode_state_input(board, side, PathHistory{}, StateRepresentation::kPositionOnly);

    if (variant == TrainingVariant::kPositionOnly) {
        return input;
    }

    if (variant == TrainingVariant::kPositionRouteIdentity) {
        // 経路全体の同一性を下位のビットから順に入れる
        const std::uint64_t identity = route_identity(record, RouteIdentityOptions{PathViewKind::kFull, 0});
        for (std::size_t bit = 0; bit < kRouteIdentityBits; ++bit) {
            input.push_back(((identity >> bit) & 1U) != 0U ? 1.0f : 0.0f);
        }
        return input;
    }

    // last-N: 直近 N 手（pass を含む）を着手順に枠へ並べる。枠の後ろは 0 のまま
    input.resize(training_variant_input_size(variant, last_n), 0.0f);
    const std::vector<PathStep> steps = path_view(record, RouteIdentityOptions{PathViewKind::kLastN, last_n});
    const std::size_t ply = path_ply(record);
    // 見方の先頭の手の経路上の添字（見方は経路の末尾から取られる）
    const std::size_t first_index = ply - steps.size();
    for (std::size_t slot = 0; slot < steps.size(); ++slot) {
        const std::size_t global_index = first_index + slot;
        const bool mine = step_player(record, global_index) == side;
        write_last_n_slot(input, kVariantPositionInputSize + slot * kLastNSlotSize, steps[slot], mine);
    }
    return input;
}

std::string training_variant_metadata_json(TrainingVariant variant, std::size_t last_n) {
    // 入力の次元を先に求める（組み合わせの検査を兼ねる）
    const std::size_t input_size = training_variant_input_size(variant, last_n);
    const bool route_identity = variant == TrainingVariant::kPositionRouteIdentity;
    std::string json = "{";
    json += "\"variant\":\"" + std::string(training_variant_name(variant)) + "\",";
    json += "\"last_n\":" + std::to_string(last_n) + ",";
    json += "\"input_size\":" + std::to_string(input_size) + ",";
    json += std::string("\"route_identity\":\"") + (route_identity ? "full" : "none") + "\"";
    json += "}";
    return json;
}

}  // namespace kadoka::othello::simple_learning
