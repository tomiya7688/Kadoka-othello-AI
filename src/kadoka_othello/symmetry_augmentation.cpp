#include "kadoka_othello/symmetry_augmentation.hpp"

#include <array>
#include <stdexcept>

namespace kadoka::othello {

namespace {

// D4 の8通りの並び。AllEight の展開順と RandomSymmetry の抽選番号はこの並びに従う
constexpr std::array<BoardSymmetry, 8> kD4Order = {
    BoardSymmetry::Identity,       BoardSymmetry::Rotate90,     BoardSymmetry::Rotate180, BoardSymmetry::Rotate270,
    BoardSymmetry::FlipHorizontal, BoardSymmetry::FlipVertical, BoardSymmetry::Transpose, BoardSymmetry::AntiTranspose,
};

/*
{
  "責務": { "splitmix64": "64 bit の値を撹拌する。同じ入力なら常に同じ値になる（抽選の鍵に使う）" },
  "引数": { "value": "撹拌する値" },
  "戻り値": { "uint64_t": "撹拌後の値" }
}
*/
std::uint64_t splitmix64(std::uint64_t value) noexcept {
    std::uint64_t z = value + 0x9E3779B97F4A7C15ULL;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/*
{
  "責務": { "require_sample_in_board": "標本の盤面の大きさ・着手位置・変換の状態が、変換できる形かを確かめる" },
  "処理": [
    "盤面の文字列の長さが一辺の二乗と一致するかを見る",
    "候補手と経路の着手が盤内にあるかを見る",
    "applied_symmetry が Identity か（変換済みでないか）を見る"
  ],
  "引数": { "sample": "確かめる標本" },
  "エラー": { "std::invalid_argument": "どれかを満たさない時" }
}
*/
void require_sample_in_board(const SymmetricSample& sample) {
    const std::size_t n = sample.identity.board_size;
    if (n == 0 || sample.identity.board.size() != n * n) {
        throw std::invalid_argument("盤面の大きさと盤面の文字列が合いません");
    }
    if (sample.applied_symmetry != BoardSymmetry::Identity) {
        throw std::invalid_argument("変換済みの標本は変換元にできません");
    }
    for (const MoveValue& item : sample.candidates) {
        if (item.move.row >= n || item.move.col >= n) {
            throw std::invalid_argument("候補手の着手位置が盤面の外にあります");
        }
    }
    for (const PathStep& step : sample.path) {
        if (!step.is_pass && (step.move.row >= n || step.move.col >= n)) {
            throw std::invalid_argument("経路の着手位置が盤面の外にあります");
        }
    }
}

} // namespace

std::string_view symmetry_training_mode_name(SymmetryTrainingMode mode) noexcept {
    // JSON へ書く識別子。値の並びは SymmetryTrainingMode の宣言順と同じ
    switch (mode) {
    case SymmetryTrainingMode::NoAugmentation:
        return "none";
    case SymmetryTrainingMode::RandomSymmetry:
        return "random_symmetry";
    case SymmetryTrainingMode::AllEight:
        return "all_eight";
    case SymmetryTrainingMode::CanonicalOnly:
        return "canonical_only";
    }
    return "none";
}

SymmetricSample transform_symmetric_sample(const SymmetricSample& source, BoardSymmetry symmetry) {
    require_sample_in_board(source);
    const std::size_t n = source.identity.board_size;

    // 値・規則・手番・route_id は写さないのでコピーのまま残す
    SymmetricSample out = source;
    out.identity = apply_symmetry(source.identity, symmetry);
    for (MoveValue& item : out.candidates) {
        item.move = map_position_under_symmetry(symmetry, item.move, n);
    }
    for (PathStep& step : out.path) {
        // パスは座標を持たないため、そのまま残す
        if (!step.is_pass) {
            step.move = map_position_under_symmetry(symmetry, step.move, n);
        }
    }
    out.applied_symmetry = symmetry;
    return out;
}

std::vector<SymmetricSample> expand_symmetric_samples(const std::vector<SymmetricSample>& samples,
                                                      SymmetryTrainingMode mode, std::uint64_t seed) {
    std::vector<SymmetricSample> out;
    switch (mode) {
    case SymmetryTrainingMode::NoAugmentation:
        out = samples;
        break;
    case SymmetryTrainingMode::RandomSymmetry:
        out.reserve(samples.size());
        for (std::size_t index = 0; index < samples.size(); ++index) {
            // 添字と seed から決まる番号で、8通りのうち1つを選ぶ
            const std::uint64_t draw = splitmix64(seed ^ splitmix64(static_cast<std::uint64_t>(index)));
            out.push_back(transform_symmetric_sample(samples[index], kD4Order[draw % kD4Order.size()]));
        }
        break;
    case SymmetryTrainingMode::AllEight:
        out.reserve(samples.size() * kD4Order.size());
        for (const SymmetricSample& sample : samples) {
            for (const BoardSymmetry symmetry : kD4Order) {
                out.push_back(transform_symmetric_sample(sample, symmetry));
            }
        }
        break;
    case SymmetryTrainingMode::CanonicalOnly:
        out.reserve(samples.size());
        for (const SymmetricSample& sample : samples) {
            // 正準形へ写す変換は canonical_family が決める（同じ正準形なら同じ family）
            const CanonicalFamily family = make_canonical_family(sample.identity);
            out.push_back(transform_symmetric_sample(sample, family.transform_from_raw));
        }
        break;
    }
    return out;
}

} // namespace kadoka::othello
