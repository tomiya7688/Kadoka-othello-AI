#include "kadoka_othello/family_split.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::othello {

namespace {

/*
{
  "責務": { "splitmix64": "64 bit の値を撹拌する。同じ入力なら常に同じ値になる（分割の鍵に使う）" },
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
  "責務": { "require_same_length": "ラベルの family_id と側の長さが揃っているかを確かめる" },
  "引数": {
    "family_ids_size": "family_id の件数",
    "sides_size": "側の件数"
  },
  "エラー": { "std::invalid_argument": "件数が違う時" }
}
*/
void require_same_length(std::size_t family_ids_size, std::size_t sides_size) {
    if (family_ids_size != sides_size) {
        throw std::invalid_argument("item_family_ids and item_sides must have the same length");
    }
}

} // namespace

std::uint64_t family_split_key(std::uint64_t seed, std::uint64_t family_id) noexcept {
    // seed を先に撹拌してから family_id と混ぜ、もう一度撹拌する（seed が違えば並びが変わる）
    return splitmix64(family_id ^ splitmix64(seed));
}

std::vector<FamilySplitSide> assign_family_splits(const std::vector<std::uint64_t>& item_family_ids,
                                                  const FamilySplitRule& rule) {
    if (rule.validation_permille > 1000) {
        throw std::invalid_argument("validation_permille must be 1000 or less");
    }

    // 同じ family は1回だけ数えるため、family_id を重複なしで集める
    std::set<std::uint64_t> unique(item_family_ids.begin(), item_family_ids.end());

    // 鍵の昇順に並べ、同じ鍵なら family_id で決める（並びを一意にする）
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ordered; // (鍵, family_id)
    ordered.reserve(unique.size());
    for (const std::uint64_t family_id : unique) {
        ordered.emplace_back(family_split_key(rule.seed, family_id), family_id);
    }
    std::sort(ordered.begin(), ordered.end());

    // 先頭から validation の family 数だけ Validation にする（床関数で数える）
    const std::size_t validation_count = (ordered.size() * rule.validation_permille) / 1000;
    std::map<std::uint64_t, FamilySplitSide> side_of_family;
    for (std::size_t index = 0; index < ordered.size(); ++index) {
        const FamilySplitSide side = index < validation_count ? FamilySplitSide::Validation : FamilySplitSide::Train;
        side_of_family[ordered[index].second] = side;
    }

    // ラベルごとに、その family の側をそのまま渡す（入力と同じ順）
    std::vector<FamilySplitSide> sides;
    sides.reserve(item_family_ids.size());
    for (const std::uint64_t family_id : item_family_ids) {
        sides.push_back(side_of_family.at(family_id));
    }
    return sides;
}

std::vector<std::uint64_t> find_cross_split_families(const std::vector<std::uint64_t>& item_family_ids,
                                                     const std::vector<FamilySplitSide>& item_sides) {
    require_same_length(item_family_ids.size(), item_sides.size());

    // family_id ごとに、現れた側のビットを持つ（1: Train、2: Validation）
    std::map<std::uint64_t, unsigned> seen_sides;
    for (std::size_t index = 0; index < item_family_ids.size(); ++index) {
        const unsigned bit = item_sides[index] == FamilySplitSide::Train ? 1U : 2U;
        seen_sides[item_family_ids[index]] |= bit;
    }

    // 両方のビットが立つ family が跨がり（map なので昇順になる）
    std::vector<std::uint64_t> crossing;
    for (const auto& [family_id, bits] : seen_sides) {
        if (bits == 3U) {
            crossing.push_back(family_id);
        }
    }
    return crossing;
}

void require_no_cross_split_families(const std::vector<std::uint64_t>& item_family_ids,
                                     const std::vector<FamilySplitSide>& item_sides) {
    const std::vector<std::uint64_t> crossing = find_cross_split_families(item_family_ids, item_sides);
    if (!crossing.empty()) {
        throw std::runtime_error("family split crosses train and validation: " + std::to_string(crossing.size()) +
                                 " families");
    }
}

std::string family_split_to_json(const FamilySplitRule& rule, const std::vector<std::uint64_t>& item_family_ids,
                                 const std::vector<FamilySplitSide>& item_sides) {
    require_same_length(item_family_ids.size(), item_sides.size());

    // family ごとの側を集計（跨がりは検査結果として書く）
    std::map<std::uint64_t, unsigned> seen_sides;
    std::size_t train_items = 0;
    std::size_t validation_items = 0;
    for (std::size_t index = 0; index < item_family_ids.size(); ++index) {
        const bool is_train = item_sides[index] == FamilySplitSide::Train;
        seen_sides[item_family_ids[index]] |= is_train ? 1U : 2U;
        if (is_train) {
            ++train_items;
        } else {
            ++validation_items;
        }
    }
    std::size_t train_families = 0;
    std::size_t validation_families = 0;
    for (const auto& entry : seen_sides) {
        // entry.second は family ごとの側のビット（1: Train、2: Validation）
        if ((entry.second & 1U) != 0U) {
            ++train_families;
        }
        if ((entry.second & 2U) != 0U) {
            ++validation_families;
        }
    }
    const std::size_t cross_families = find_cross_split_families(item_family_ids, item_sides).size();

    // 数値と固定の文字列だけを書くため、エスケープは不要
    std::string json = "{";
    json += "\"format\":\"" + std::string(kFamilySplitFormat) + "\",";
    json += "\"rule\":{\"seed\":\"" + std::to_string(rule.seed) + "\",";
    json += "\"validation_permille\":" + std::to_string(rule.validation_permille) + ",";
    json += "\"method\":\"family_id を seed 付きの splitmix64 で並べ、先頭から validation の family 数を取る\"},";
    json += "\"counts\":{";
    json += "\"items\":" + std::to_string(item_family_ids.size()) + ",";
    json += "\"families\":" + std::to_string(seen_sides.size()) + ",";
    json += "\"train_items\":" + std::to_string(train_items) + ",";
    json += "\"validation_items\":" + std::to_string(validation_items) + ",";
    json += "\"train_families\":" + std::to_string(train_families) + ",";
    json += "\"validation_families\":" + std::to_string(validation_families) + ",";
    json += "\"cross_split_families\":" + std::to_string(cross_families);
    json += "}}";
    return json;
}

} // namespace kadoka::othello
