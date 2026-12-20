#include "kadoka_othello/slime_memory.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/board_size.hpp"

namespace kadoka::othello::slime {
namespace {

/*
{
  "責務": { "parse_u64": "十進数の文字列を、全体を消費して64ビット整数にする" },
  "引数": { "text": "数字だけの文字列", "field": "エラー文に出す項目名" },
  "戻り値": { "uint64_t": "解析した値" },
  "エラー": { "std::invalid_argument": "空・数字以外・桁あふれ" }
}
*/
std::uint64_t parse_u64(std::string_view text, std::string_view field) {
    std::uint64_t value = 0;
    const char* first = text.data();
    const char* last = text.data() + text.size();
    const auto result = std::from_chars(first, last, value);
    if (text.empty() || result.ec != std::errc{} || result.ptr != last) {
        throw std::invalid_argument("slime memory: 数値として読めない項目: " + std::string(field));
    }
    return value;
}

/*
{
  "責務": { "split_spaces": "空白区切りの行を、空でない要素の列にする" },
  "引数": { "line": "1行分の文字列" },
  "戻り値": { "vector": "空白で区切った要素の列" }
}
*/
std::vector<std::string_view> split_spaces(std::string_view line) {
    std::vector<std::string_view> tokens;
    std::size_t pos = 0;
    while (pos < line.size()) {
        while (pos < line.size() && line[pos] == ' ') ++pos;
        if (pos >= line.size()) break;
        const std::size_t begin = pos;
        while (pos < line.size() && line[pos] != ' ') ++pos;
        tokens.push_back(line.substr(begin, pos - begin));
    }
    return tokens;
}

/*
{
  "責務": { "parse_fields": "「タグ key=value ...」の行を、項目名の表にする。項目は過不足なく揃っていなければならない" },
  "処理": [
    "タグが指定されていれば先頭要素と一致するか確かめる",
    "残りの要素を key=value に分ける",
    "想定外の項目・重複・欠落があれば拒否する"
  ],
  "引数": {
    "line": "1行分の文字列",
    "tag": "先頭に置くタグ。空なら先頭にタグを置かない",
    "keys": "必要な項目名の一覧"
  },
  "戻り値": { "map": "項目名から値への表" },
  "エラー": { "std::invalid_argument": "タグ違い、項目の欠落・重複・未知の項目" }
}
*/
std::map<std::string, std::string> parse_fields(
    std::string_view line,
    std::string_view tag,
    const std::vector<std::string_view>& keys) {
    auto tokens = split_spaces(line);
    if (!tag.empty()) {
        if (tokens.empty() || tokens.front() != tag) {
            throw std::invalid_argument("slime memory: 行のタグが違う: " + std::string(tag));
        }
        tokens.erase(tokens.begin());
    }
    std::map<std::string, std::string> fields;
    for (const auto token : tokens) {
        const auto eq = token.find('=');
        if (eq == std::string_view::npos || eq == 0) {
            throw std::invalid_argument("slime memory: key=value になっていない項目");
        }
        const std::string name(token.substr(0, eq));
        if (fields.count(name) != 0) {
            throw std::invalid_argument("slime memory: 項目が重複: " + name);
        }
        fields.emplace(name, std::string(token.substr(eq + 1)));
    }
    if (fields.size() != keys.size()) {
        throw std::invalid_argument("slime memory: 項目数が一致しない");
    }
    for (const auto key : keys) {
        if (fields.count(std::string(key)) == 0) {
            throw std::invalid_argument("slime memory: 必要な項目がない: " + std::string(key));
        }
    }
    return fields;
}

/*
{
  "責務": { "player_letter": "手番を保存用の1文字（B または W）にする" },
  "引数": { "player": "手番" },
  "戻り値": { "char": "B または W" }
}
*/
char player_letter(Player player) noexcept {
    return player == Player::Black ? 'B' : 'W';
}

/*
{
  "責務": { "parse_player_letter": "保存用の1文字を手番に戻す" },
  "引数": { "text": "B または W" },
  "戻り値": { "Player": "解析した手番" },
  "エラー": { "std::invalid_argument": "B でも W でもない" }
}
*/
Player parse_player_letter(std::string_view text) {
    if (text == "B") return Player::Black;
    if (text == "W") return Player::White;
    throw std::invalid_argument("slime memory: 手番は B か W で書く");
}

/*
{
  "責務": { "validate_board_text": "盤面の文字列が寸法と文字種に合うかを確かめる" },
  "引数": { "board": "盤面の文字列（. B W）", "board_size": "盤面の一辺" },
  "エラー": { "std::invalid_argument": "長さが一辺の二乗と違う、または未知の文字がある" }
}
*/
void validate_board_text(const std::string& board, std::size_t board_size) {
    if (board.size() != square_cell_count(board_size)) {
        throw std::invalid_argument("slime memory: 盤面の文字数が寸法と合わない");
    }
    for (const char c : board) {
        if (c != '.' && c != 'B' && c != 'W') {
            throw std::invalid_argument("slime memory: 盤面に未知の文字がある");
        }
    }
}

/*
{
  "責務": { "format_path": "経路を、カンマ区切りの魔素番号の列にする" },
  "引数": { "path": "経路の魔素の列" },
  "戻り値": { "string": "例: 3,7,8" }
}
*/
std::string format_path(const std::vector<NodeId>& path) {
    std::string text;
    for (std::size_t i = 0; i < path.size(); ++i) {
        if (i > 0) text += ',';
        text += std::to_string(path[i]);
    }
    return text;
}

}  // namespace

std::string_view experience_source_name(ExperienceSource source) noexcept {
    switch (source) {
        case ExperienceSource::Teacher:
            return "teacher";
        case ExperienceSource::Self:
            return "self";
        case ExperienceSource::Unknown:
            break;
    }
    return "unknown";
}

ExperienceSource parse_experience_source(std::string_view text) {
    if (text == "teacher") return ExperienceSource::Teacher;
    if (text == "self") return ExperienceSource::Self;
    if (text == "unknown") return ExperienceSource::Unknown;
    throw std::invalid_argument("slime memory: 未知の由来: " + std::string(text));
}

std::string payload_key(const MemoryPayload& payload) {
    // 局面の固定書式に、指し手の手番と座標を続ける
    return serialize_position_identity(payload.position) + "|" +
           player_letter(payload.move.player) + ":" +
           std::to_string(payload.move.position.row) + "," +
           std::to_string(payload.move.position.col);
}

SlimeMemoryStore::SlimeMemoryStore(
    std::size_t node_count,
    std::uint64_t seed,
    std::size_t max_path_length)
    : node_count_(node_count),
      max_path_length_(max_path_length),
      owner_(node_count, kNoMemory),
      rng_(seed) {
    if (node_count == 0) {
        throw std::invalid_argument("slime memory: 総魔素量は1以上にする");
    }
    if (max_path_length < kMaxNewPathLength) {
        throw std::invalid_argument("slime memory: 経路上限は新規経路長以上にする");
    }
    if (node_count >= static_cast<std::size_t>(kNoNode)) {
        throw std::invalid_argument("slime memory: 総魔素量が多すぎる");
    }
}

std::size_t SlimeMemoryStore::node_count() const noexcept {
    return node_count_;
}

std::size_t SlimeMemoryStore::max_path_length() const noexcept {
    return max_path_length_;
}

std::size_t SlimeMemoryStore::used_node_count() const noexcept {
    return used_nodes_;
}

std::size_t SlimeMemoryStore::free_node_count() const noexcept {
    return node_count_ - used_nodes_;
}

std::size_t SlimeMemoryStore::memory_count() const noexcept {
    return memories_.size();
}

const SlimeMemory* SlimeMemoryStore::find(MemoryId id) const noexcept {
    const auto it = memories_.find(id);
    return it == memories_.end() ? nullptr : &it->second;
}

const SlimeMemory* SlimeMemoryStore::find_by_key(const std::string& key) const {
    const auto it = key_index_.find(key);
    return it == key_index_.end() ? nullptr : find(it->second);
}

const std::map<MemoryId, SlimeMemory>& SlimeMemoryStore::memories() const noexcept {
    return memories_;
}

MemoryId SlimeMemoryStore::owner_of(NodeId node) const {
    if (node >= node_count_) {
        throw std::out_of_range("slime memory: 魔素番号が総魔素量を超えている");
    }
    return owner_[node];
}

const SlimeEventCounters& SlimeMemoryStore::event_counters() const noexcept {
    return event_counters_;
}

const SlimeRecallCounters& SlimeMemoryStore::recall_counters() const noexcept {
    return recall_counters_;
}

void SlimeMemoryStore::record_recall(RecallOutcome outcome, std::uint64_t ticks) noexcept {
    switch (outcome) {
        case RecallOutcome::Hit:
            // 成功時だけ仮想時間を平均に含める
            recall_counters_.hits++;
            recall_counters_.hit_ticks_total += ticks;
            recall_counters_.hit_ticks_samples++;
            break;
        case RecallOutcome::Miss:
            recall_counters_.misses++;
            break;
        case RecallOutcome::RememberedNotRecalled:
            recall_counters_.timeouts++;
            break;
    }
}

SlimeRng& SlimeMemoryStore::rng() noexcept {
    return rng_;
}

InsertResult SlimeMemoryStore::insert(const MemoryPayload& payload, ExperienceSource source) {
    const std::string key = payload_key(payload);
    // 同一記憶は複製せず、再経験として経路を張り直す
    const auto existing = key_index_.find(key);
    if (existing != key_index_.end()) {
        return reexperience(existing->second);
    }

    SlimeMemory memory;
    memory.id = next_id_++;
    memory.key = key;
    memory.payload = payload;
    memory.source = source;
    memory.exposure_count = 1;
    const MemoryId id = memory.id;
    if (place_new(memory)) {
        return InsertResult{InsertStatus::Inserted, id};
    }
    return InsertResult{InsertStatus::NoPlacement, kNoMemory};
}

InsertResult SlimeMemoryStore::reexperience(MemoryId id) {
    const auto it = memories_.find(id);
    if (it == memories_.end()) {
        throw std::invalid_argument("slime memory: 再経験する記憶が無い");
    }
    // 古い経路を外してから、同じ識別子で短い経路を張り直す。件数は変わらない
    SlimeMemory memory = it->second;
    release_path(memory);
    memories_.erase(it);
    key_index_.erase(memory.key);
    memory.path.clear();
    memory.exposure_count++;
    event_counters_.reexperiences++;

    if (place_new(memory)) {
        return InsertResult{InsertStatus::Refreshed, id};
    }
    // 張れなかった記憶は残らない（容量を超えて持たないため）
    event_counters_.forgets++;
    return InsertResult{InsertStatus::NoPlacement, kNoMemory};
}

bool SlimeMemoryStore::forget(MemoryId id, ForgetReason reason) {
    const auto it = memories_.find(id);
    if (it == memories_.end()) {
        return false;
    }
    release_path(it->second);
    key_index_.erase(it->second.key);
    memories_.erase(it);
    event_counters_.forgets++;
    if (reason == ForgetReason::DisplacementBlocked) {
        event_counters_.forgets_displacement_blocked++;
    } else {
        event_counters_.forgets_unplaceable++;
    }
    return true;
}

bool SlimeMemoryStore::check_invariants(std::string* reason) const {
    const auto fail = [reason](const char* message) {
        if (reason != nullptr) *reason = message;
        return false;
    };

    std::vector<bool> seen_node(node_count_, false);
    std::size_t path_total = 0;
    for (const auto& [id, memory] : memories_) {
        if (memory.id != id || id == kNoMemory || id >= next_id_) {
            return fail("記憶の識別子が表と一致しない");
        }
        if (memory.path.empty() || memory.path.size() > max_path_length_) {
            return fail("経路が空、または経路上限を超えている");
        }
        for (const NodeId node : memory.path) {
            if (node >= node_count_) return fail("経路が総魔素量を超えている");
            if (seen_node[node]) return fail("同じ魔素が複数の経路に入っている");
            seen_node[node] = true;
            if (owner_[node] != id) return fail("魔素の所有者が経路と一致しない");
        }
        path_total += memory.path.size();
        const auto indexed = key_index_.find(memory.key);
        if (indexed == key_index_.end() || indexed->second != id) {
            return fail("索引が記憶と対応しない");
        }
    }
    if (key_index_.size() != memories_.size()) {
        return fail("索引の件数が表と一致しない");
    }
    if (path_total != used_nodes_ || used_nodes_ > node_count_) {
        return fail("使用中の魔素数が経路の合計と一致しない、または総魔素量を超えている");
    }
    for (NodeId node = 0; node < node_count_; ++node) {
        if (owner_[node] != kNoMemory && !seen_node[node]) {
            return fail("所有者があるのに経路に入っていない魔素がある");
        }
    }
    return true;
}

std::string SlimeMemoryStore::serialize() const {
    std::ostringstream out;
    out << kSlimeMemoryFormatHeader << '\n';
    out << "node_count=" << node_count_ << " max_path_length=" << max_path_length_
        << " next_id=" << next_id_ << '\n';
    // 乱数の状態を残すと、読み込み後の配置も同じ列になる
    std::ostringstream rng_text;
    rng_text << rng_;
    out << "rng " << rng_text.str() << '\n';
    out << "counters collisions=" << event_counters_.collisions
        << " displacements=" << event_counters_.displacements
        << " forgets=" << event_counters_.forgets
        << " reexperiences=" << event_counters_.reexperiences
        << " forgets_displacement_blocked=" << event_counters_.forgets_displacement_blocked
        << " forgets_unplaceable=" << event_counters_.forgets_unplaceable << '\n';
    out << "recall hits=" << recall_counters_.hits << " misses=" << recall_counters_.misses
        << " timeouts=" << recall_counters_.timeouts
        << " hit_ticks_total=" << recall_counters_.hit_ticks_total
        << " hit_ticks_samples=" << recall_counters_.hit_ticks_samples << '\n';
    for (const auto& [id, memory] : memories_) {
        const auto& position = memory.payload.position;
        out << "memory id=" << id
            << " source=" << experience_source_name(memory.source)
            << " exposure=" << memory.exposure_count
            << " variant=" << game_variant_name(position.rules.variant)
            << " rules_version=" << position.rules.rules_version
            << " board_size=" << position.board_size
            << " side=" << player_letter(position.side_to_move)
            << " board=" << position.board
            << " move=" << player_letter(memory.payload.move.player) << ':'
            << memory.payload.move.position.row << ',' << memory.payload.move.position.col
            << " path=" << format_path(memory.path) << '\n';
    }
    return out.str();
}

SlimeMemoryStore SlimeMemoryStore::deserialize(std::string_view text) {
    std::vector<std::string_view> lines;
    std::size_t pos = 0;
    while (pos < text.size()) {
        const std::size_t end = text.find('\n', pos);
        const std::size_t stop = end == std::string_view::npos ? text.size() : end;
        lines.push_back(text.substr(pos, stop - pos));
        pos = stop + 1;
    }
    if (lines.size() < 5 || lines[0] != kSlimeMemoryFormatHeader) {
        throw std::invalid_argument("slime memory: 版の見出しが無い、または版が違う");
    }

    const auto header = parse_fields(
        lines[1], "", {"node_count", "max_path_length", "next_id"});
    const std::size_t node_count = static_cast<std::size_t>(
        parse_u64(header.at("node_count"), "node_count"));
    const std::size_t max_path_length = static_cast<std::size_t>(
        parse_u64(header.at("max_path_length"), "max_path_length"));
    const MemoryId next_id = parse_u64(header.at("next_id"), "next_id");
    if (next_id < 1) {
        throw std::invalid_argument("slime memory: 採番が1未満");
    }

    if (lines[2].size() < 4 || lines[2].substr(0, 4) != "rng ") {
        throw std::invalid_argument("slime memory: 乱数の行が無い");
    }
    SlimeRng restored_rng;
    std::istringstream rng_in{std::string(lines[2].substr(4))};
    rng_in >> restored_rng;
    if (rng_in.fail()) {
        throw std::invalid_argument("slime memory: 乱数の状態が壊れている");
    }

    SlimeMemoryStore store(node_count, 0, max_path_length);
    store.next_id_ = next_id;
    store.rng_ = restored_rng;

    const auto counters = parse_fields(
        lines[3],
        "counters",
        {"collisions", "displacements", "forgets", "reexperiences",
         "forgets_displacement_blocked", "forgets_unplaceable"});
    store.event_counters_.collisions = parse_u64(counters.at("collisions"), "collisions");
    store.event_counters_.displacements = parse_u64(counters.at("displacements"), "displacements");
    store.event_counters_.forgets = parse_u64(counters.at("forgets"), "forgets");
    store.event_counters_.reexperiences = parse_u64(counters.at("reexperiences"), "reexperiences");
    store.event_counters_.forgets_displacement_blocked =
        parse_u64(counters.at("forgets_displacement_blocked"), "forgets_displacement_blocked");
    store.event_counters_.forgets_unplaceable =
        parse_u64(counters.at("forgets_unplaceable"), "forgets_unplaceable");

    const auto recall = parse_fields(
        lines[4], "recall", {"hits", "misses", "timeouts", "hit_ticks_total", "hit_ticks_samples"});
    store.recall_counters_.hits = parse_u64(recall.at("hits"), "hits");
    store.recall_counters_.misses = parse_u64(recall.at("misses"), "misses");
    store.recall_counters_.timeouts = parse_u64(recall.at("timeouts"), "timeouts");
    store.recall_counters_.hit_ticks_total = parse_u64(recall.at("hit_ticks_total"), "hit_ticks_total");
    store.recall_counters_.hit_ticks_samples =
        parse_u64(recall.at("hit_ticks_samples"), "hit_ticks_samples");

    for (std::size_t line_index = 5; line_index < lines.size(); ++line_index) {
        const auto fields = parse_fields(
            lines[line_index],
            "memory",
            {"id", "source", "exposure", "variant", "rules_version", "board_size",
             "side", "board", "move", "path"});

        SlimeMemory memory;
        memory.id = parse_u64(fields.at("id"), "id");
        if (memory.id == kNoMemory || memory.id >= next_id) {
            throw std::invalid_argument("slime memory: 記憶の識別子が範囲外");
        }
        memory.source = parse_experience_source(fields.at("source"));
        memory.exposure_count = parse_u64(fields.at("exposure"), "exposure");
        if (memory.exposure_count < 1) {
            throw std::invalid_argument("slime memory: 経験回数は1以上");
        }

        PositionIdentity position;
        try {
            position.rules.variant = parse_game_variant(fields.at("variant"));
        } catch (const std::exception&) {
            throw std::invalid_argument("slime memory: 規則の種類が未知");
        }
        position.rules.rules_version = static_cast<std::uint32_t>(
            parse_u64(fields.at("rules_version"), "rules_version"));
        position.board_size = static_cast<std::size_t>(
            parse_u64(fields.at("board_size"), "board_size"));
        if (position.board_size < 4 || position.board_size > 26) {
            throw std::invalid_argument("slime memory: 盤面寸法が範囲外");
        }
        position.side_to_move = parse_player_letter(fields.at("side"));
        position.board = fields.at("board");
        validate_board_text(position.board, position.board_size);

        MemoryPayload payload;
        payload.position = position;
        const std::string& move_text = fields.at("move");
        if (move_text.size() < 4 || move_text[1] != ':') {
            throw std::invalid_argument("slime memory: 指し手の書式が違う");
        }
        payload.move.player = parse_player_letter(move_text.substr(0, 1));
        const std::string_view coords(move_text.data() + 2, move_text.size() - 2);
        const auto comma = coords.find(',');
        if (comma == std::string_view::npos) {
            throw std::invalid_argument("slime memory: 指し手の座標が違う");
        }
        payload.move.position.row = static_cast<std::size_t>(parse_u64(coords.substr(0, comma), "row"));
        payload.move.position.col = static_cast<std::size_t>(parse_u64(coords.substr(comma + 1), "col"));
        if (payload.move.position.row >= position.board_size ||
            payload.move.position.col >= position.board_size) {
            throw std::invalid_argument("slime memory: 指し手の座標が盤面の外");
        }
        memory.payload = payload;
        memory.key = payload_key(payload);

        // 経路は「数字,数字,...」。空要素や上限超えは壊れた保存として拒否する
        const std::string& path_text = fields.at("path");
        std::size_t start = 0;
        while (start <= path_text.size()) {
            const std::size_t next = path_text.find(',', start);
            const std::size_t stop = next == std::string::npos ? path_text.size() : next;
            const auto node = parse_u64(std::string_view(path_text).substr(start, stop - start), "path");
            if (node >= node_count) {
                throw std::invalid_argument("slime memory: 経路の魔素番号が総魔素量を超える");
            }
            memory.path.push_back(static_cast<NodeId>(node));
            if (next == std::string::npos) break;
            start = next + 1;
        }
        if (memory.path.size() > max_path_length) {
            throw std::invalid_argument("slime memory: 経路が上限を超える");
        }

        if (store.memories_.count(memory.id) != 0 || store.key_index_.count(memory.key) != 0) {
            throw std::invalid_argument("slime memory: 記憶が重複している");
        }
        store.register_memory(std::move(memory));
    }

    std::string reason;
    if (!store.check_invariants(&reason)) {
        throw std::invalid_argument("slime memory: 不変条件に反する: " + reason);
    }
    return store;
}

bool SlimeMemoryStore::place_new(SlimeMemory& memory) {
    // 経路長は 2〜3 の乱数。空きが足りなければ register 時点で短くなる
    const std::size_t span = kMaxNewPathLength - kMinNewPathLength + 1;
    const std::size_t wanted = kMinNewPathLength + static_cast<std::size_t>(rng_() % span);

    for (std::size_t attempt = 0; attempt < kMaxTargetAttempts; ++attempt) {
        // 開始点は総魔素の中から一様に選ぶ
        const auto target = static_cast<NodeId>(rng_() % node_count_);
        const MemoryId owner = owner_[target];

        if (owner == kNoMemory) {
            // 空きなので開始点にし、残りは空きから選んで経路を伸ばす
            std::vector<NodeId> path{target};
            while (path.size() < wanted) {
                const auto next = pick_free_node(path);
                if (!next) break;
                path.push_back(*next);
            }
            memory.path = std::move(path);
            register_memory(memory);
            return true;
        }

        // 衝突: 開始点が既存記憶の魔素
        event_counters_.collisions++;
        const auto found = memories_.find(owner);
        if (found == memories_.end()) {
            throw std::logic_error("slime memory: 所有者の記憶が表に無い");
        }
        SlimeMemory& old = found->second;
        if (retreat_possible(old)) {
            // 押し出し: 既存記憶の経路の先頭へ退避用の空きを足す（経路が1魔素伸びる）
            const auto retreat = pick_free_node({});
            old.path.insert(old.path.begin(), *retreat);
            owner_[*retreat] = owner;
            used_nodes_++;
            event_counters_.displacements++;
        } else {
            // 退避できない: 既存記憶を忘れて、その魔素を空きに戻す
            forget(owner, ForgetReason::DisplacementBlocked);
        }
    }
    return false;
}

bool SlimeMemoryStore::retreat_possible(const SlimeMemory& memory) const {
    return free_node_count() > 0 && memory.path.size() < max_path_length_;
}

std::optional<NodeId> SlimeMemoryStore::pick_free_node(const std::vector<NodeId>& excluded) {
    std::vector<NodeId> candidates;
    for (NodeId node = 0; node < node_count_; ++node) {
        if (owner_[node] != kNoMemory) continue;
        if (std::find(excluded.begin(), excluded.end(), node) != excluded.end()) continue;
        candidates.push_back(node);
    }
    if (candidates.empty()) {
        return std::nullopt;
    }
    const std::size_t index = static_cast<std::size_t>(rng_() % candidates.size());
    return candidates[index];
}

void SlimeMemoryStore::release_path(const SlimeMemory& memory) {
    for (const NodeId node : memory.path) {
        owner_[node] = kNoMemory;
    }
    used_nodes_ -= memory.path.size();
}

void SlimeMemoryStore::register_memory(SlimeMemory memory) {
    for (const NodeId node : memory.path) {
        owner_[node] = memory.id;
    }
    used_nodes_ += memory.path.size();
    key_index_[memory.key] = memory.id;
    const MemoryId id = memory.id;
    memories_[id] = std::move(memory);
}

SlimeMemoryMetrics inspect_slime_memory(const SlimeMemoryStore& store) {
    SlimeMemoryMetrics metrics;
    metrics.node_count = store.node_count();
    metrics.used_mana = store.used_node_count();
    metrics.free_mana = store.free_node_count();
    metrics.memory_count = store.memory_count();

    std::size_t path_total = 0;
    for (const auto& [id, memory] : store.memories()) {
        (void)id;
        metrics.path_length_histogram[memory.path.size()]++;
        path_total += memory.path.size();
    }
    if (metrics.memory_count > 0) {
        metrics.average_path_length =
            static_cast<double>(path_total) / static_cast<double>(metrics.memory_count);
    }

    const auto& events = store.event_counters();
    metrics.collisions = events.collisions;
    metrics.displacements = events.displacements;
    metrics.forgets = events.forgets;
    metrics.reexperiences = events.reexperiences;

    const auto& recall = store.recall_counters();
    metrics.recall_hits = recall.hits;
    metrics.recall_misses = recall.misses;
    metrics.recall_timeouts = recall.timeouts;
    if (recall.hit_ticks_samples > 0) {
        metrics.average_recall_ticks = static_cast<double>(recall.hit_ticks_total) /
                                       static_cast<double>(recall.hit_ticks_samples);
    }
    return metrics;
}

}  // namespace kadoka::othello::slime
