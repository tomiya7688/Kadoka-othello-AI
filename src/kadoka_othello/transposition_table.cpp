#include "kadoka_othello/transposition_table.hpp"

#include <stdexcept>
#include <utility>

namespace kadoka::othello {

namespace {

/*
{
  "責務": { "floor_power_of_two": "要求された件数以下で最大の2の冪を返す" },
  "処理": ["1 から始めて2倍にしながら、要求を超えない最大の値を探す"],
  "引数": { "value": "要求された件数（1 以上）" },
  "戻り値": { "size_t": "2の冪の件数" },
  "副作用": "なし"
}
*/
std::size_t floor_power_of_two(std::size_t value) {
    std::size_t power = 1;
    while (power <= value / 2) {
        power *= 2;
    }
    return power;
}

}  // namespace

/*
{
  "責務": { "TranspositionTable(requested_entries)": "要求された件数以下で最大の2の冪の件数を持つ置換表を作る" },
  "引数": { "requested_entries": "要求する件数。1 以上であること" },
  "副作用": "件数分のメモリを確保する",
  "エラー": "requested_entries が 0 の時は std::invalid_argument を投げる（置換表を使わない時は nullptr を渡す）"
}
*/
TranspositionTable::TranspositionTable(std::size_t requested_entries) {
    if (requested_entries == 0) {
        throw std::invalid_argument("transposition table needs at least one entry");
    }
    entries_.resize(floor_power_of_two(requested_entries));
}

/*
{
  "責務": { "capacity": "件数（2の冪）を返す" },
  "戻り値": { "size_t": "件数" }
}
*/
std::size_t TranspositionTable::capacity() const noexcept {
    return entries_.size();
}

/*
{
  "責務": { "stats": "これまでの使用量の統計を返す" },
  "戻り値": { "TranspositionStats": "統計の写し" }
}
*/
const TranspositionStats& TranspositionTable::stats() const noexcept {
    return stats_;
}

/*
{
  "責務": { "clear": "全件を空にし、統計と世代を初期化する" },
  "副作用": "全件と統計を変える"
}
*/
void TranspositionTable::clear() noexcept {
    for (auto& entry : entries_) {
        entry = TranspositionEntry{};
    }
    generation_ = 0;
    stats_ = TranspositionStats{};
}

/*
{
  "責務": { "new_generation": "探索の世代を1つ進める（古い世代の件は置き換えやすくなる）" },
  "処理": ["世代は8 bit で、255 の次は 0 に戻る"],
  "副作用": "世代の値を変える"
}
*/
void TranspositionTable::new_generation() noexcept {
    ++generation_;
}

/*
{
  "責務": { "probe": "局面の件を探し、鍵と盤面の一辺が一致した件を返す" },
  "処理": [
    "参照回数を1増やす",
    "位置の件が空なら何も返さない",
    "鍵または盤面の一辺が一致しない時は collisions を増やして何も返さない",
    "一致した時は hits を増やし、残り深さも一致すれば usable_hits を増やす"
  ],
  "引数": {
    "key": "局面の hash",
    "board_size": "盤面の一辺",
    "depth": "今回の探索で要求する残り深さ"
  },
  "戻り値": { "optional<TranspositionEntry>": "一致した件の写し。無ければ空" },
  "副作用": "統計を変える"
}
*/
std::optional<TranspositionEntry> TranspositionTable::probe(
    std::uint64_t key,
    std::size_t board_size,
    std::uint32_t depth) {
    ++stats_.probes;
    const TranspositionEntry& entry = entries_[slot_index(key)];
    if (!entry.occupied) {
        return std::nullopt;
    }
    if (entry.key != key || entry.board_size != board_size) {
        ++stats_.collisions;
        return std::nullopt;
    }
    ++stats_.hits;
    if (entry.depth == depth) {
        ++stats_.usable_hits;
    }
    return entry;
}

/*
{
  "責務": { "record_cutoff": "探索が置換表の値で打ち切った回数を1増やす" },
  "副作用": "cutoffs を増やす"
}
*/
void TranspositionTable::record_cutoff() noexcept {
    ++stats_.cutoffs;
}

/*
{
  "責務": { "store": "局面の結果を格納する。同じ局面は上書きし、別の局面は古い世代か残り深さが深い時だけ置き換える" },
  "処理": [
    "格納回数を1増やす",
    "位置の件が空なら格納する",
    "鍵と盤面の一辺が一致すれば上書きする",
    "別の局面で、件が古い世代、または新しい残り深さ以上の時は置き換え、replacements を増やす",
    "それ以外は格納せず、rejects を増やす"
  ],
  "引数": { "entry": "格納する件。occupied と generation は関数が設定する" },
  "副作用": "件と統計を変える"
}
*/
void TranspositionTable::store(TranspositionEntry entry) {
    ++stats_.stores;
    entry.occupied = true;
    entry.generation = generation_;
    TranspositionEntry& slot = entries_[slot_index(entry.key)];
    if (!slot.occupied) {
        slot = std::move(entry);
        return;
    }
    if (slot.key == entry.key && slot.board_size == entry.board_size) {
        slot = std::move(entry);
        return;
    }
    // 別の局面の件は、古い世代か、新しい件の残り深さ以上の時だけ置き換える
    const bool stale = slot.generation != generation_;
    if (stale || entry.depth >= slot.depth) {
        slot = std::move(entry);
        ++stats_.replacements;
        return;
    }
    ++stats_.rejects;
}

/*
{
  "責務": { "slot_index": "hash から件の位置を決める" },
  "引数": { "key": "局面の hash" },
  "戻り値": { "size_t": "件の添字（下位ビットで決まる）" }
}
*/
std::size_t TranspositionTable::slot_index(std::uint64_t key) const noexcept {
    return static_cast<std::size_t>(key) & (entries_.size() - 1);
}

}  // namespace kadoka::othello
