#include "kadoka_othello/pure_tree.hpp"

#include <cstdint>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

#include "kadoka_othello/board_size.hpp"

namespace kadoka::othello {

namespace {

// 書式の版の名前（ヘッダの先頭に置く）
constexpr const char* kPureTreeHeaderTag = "kadoka.pure_tree.v1";

// 区切り文字
constexpr char kFieldSeparator = '|';

// 盤面の一辺の範囲内か、着手位置を確かめる
bool is_inside(Position position, std::size_t board_size) noexcept {
    return position.row < board_size && position.col < board_size;
}

// 手番の文字列（書式用）
const char* side_text(Player player) noexcept {
    return player == Player::Black ? "black" : "white";
}

// 書式の手番の文字列を手番へ戻す
Player parse_side(const std::string& text) {
    if (text == "black") return Player::Black;
    if (text == "white") return Player::White;
    throw std::invalid_argument("pure tree side is invalid: " + text);
}

// 数字だけの文字列を uint64 へ変換する（符号・空・overflow は拒否）
std::uint64_t parse_u64(const std::string& token) {
    if (token.empty()) {
        throw std::invalid_argument("pure tree number is empty");
    }
    std::uint64_t value = 0;
    for (const char c : token) {
        if (c < '0' || c > '9') {
            throw std::invalid_argument("pure tree number is not decimal: " + token);
        }
        const auto digit = static_cast<std::uint64_t>(c - '0');
        // 途中で overflow しないように、10 倍の前に上限を確かめる
        if (value > (UINT64_MAX - digit) / 10) {
            throw std::invalid_argument("pure tree number overflows: " + token);
        }
        value = value * 10 + digit;
    }
    return value;
}

// 符号付きの10進数を int64 へ変換する（先頭の - を許す）
std::int64_t parse_i64(const std::string& token) {
    if (!token.empty() && token.front() == '-') {
        const std::uint64_t magnitude = parse_u64(token.substr(1));
        if (magnitude > static_cast<std::uint64_t>(INT64_MAX) + 1U) {
            throw std::invalid_argument("pure tree number overflows: " + token);
        }
        return magnitude == static_cast<std::uint64_t>(INT64_MAX) + 1U
                   ? INT64_MIN
                   : -static_cast<std::int64_t>(magnitude);
    }
    const std::uint64_t magnitude = parse_u64(token);
    if (magnitude > static_cast<std::uint64_t>(INT64_MAX)) {
        throw std::invalid_argument("pure tree number overflows: " + token);
    }
    return static_cast<std::int64_t>(magnitude);
}

// 区切り文字で文字列を分ける（空の欄もそのまま残す）
std::vector<std::string> split_fields(const std::string& line) {
    std::vector<std::string> fields;
    std::string current;
    for (const char c : line) {
        if (c == kFieldSeparator) {
            fields.push_back(current);
            current.clear();
        } else {
            current.push_back(c);
        }
    }
    fields.push_back(current);
    return fields;
}

// 規則の文字列 "standard:1" を規則の識別子へ戻す
RulesetIdentity parse_rules(const std::string& text) {
    const std::size_t colon = text.rfind(':');
    if (colon == std::string::npos) {
        throw std::invalid_argument("pure tree rules is invalid: " + text);
    }
    RulesetIdentity rules;
    rules.variant = parse_game_variant(text.substr(0, colon));
    rules.rules_version = static_cast<std::uint32_t>(parse_u64(text.substr(colon + 1)));
    return rules;
}

// 1行のノード書式（12欄）を読み、統計の不変条件を確かめる
PureTreeNode parse_node_line(const std::string& line, std::size_t expected_id, std::size_t board_size) {
    const std::vector<std::string> fields = split_fields(line);
    if (fields.size() != 12 || fields[0] != "node") {
        throw std::invalid_argument("pure tree node line is malformed");
    }
    if (parse_u64(fields[1]) != expected_id) {
        throw std::invalid_argument("pure tree node ids must be sequential");
    }

    PureTreeNode node;
    node.parent = static_cast<PureTreeNodeId>(parse_u64(fields[2]));
    node.move_from_parent = Position{static_cast<std::size_t>(parse_u64(fields[3])),
                                     static_cast<std::size_t>(parse_u64(fields[4]))};
    node.side_to_move = parse_side(fields[5]);
    node.position_key = parse_u64(fields[6]);
    node.stats.visits = parse_u64(fields[7]);
    node.stats.wins = parse_u64(fields[8]);
    node.stats.draws = parse_u64(fields[9]);
    node.stats.losses = parse_u64(fields[10]);
    node.stats.final_disc_diff_sum = parse_i64(fields[11]);

    // 勝ち・引き分け・負けの合計は訪問数と一致しなければならない
    if (node.stats.visits != node.stats.wins + node.stats.draws + node.stats.losses) {
        throw std::invalid_argument("pure tree visits must equal wins + draws + losses");
    }

    if (expected_id == kPureTreeRootId) {
        if (node.parent != kPureTreeNoParent) {
            throw std::invalid_argument("pure tree root must not have a parent");
        }
    } else {
        if (node.parent >= expected_id) {
            throw std::invalid_argument("pure tree parent must precede its child");
        }
        if (!is_inside(node.move_from_parent, board_size)) {
            throw std::invalid_argument("pure tree move is outside the board");
        }
    }
    return node;
}

}  // namespace

std::uint64_t canonical_position_key(const PositionIdentity& identity) {
    // 正準形の書式の hash を鍵にする。対称な局面は同じ鍵になる
    return position_identity_hash(canonicalize_position_identity(identity).canonical);
}

int pure_tree_outcome_for(Player side_to_move, std::int64_t final_disc_diff_black, GameVariant variant) noexcept {
    // 石差をノードの手番側の符号へ直す
    std::int64_t side_diff = side_to_move == Player::Black ? final_disc_diff_black : -final_disc_diff_black;
    // misère は石数が少ない側が勝つので、符号を逆にして勝敗を決める
    if (variant == GameVariant::Misere) {
        side_diff = -side_diff;
    }
    if (side_diff > 0) return 1;
    if (side_diff < 0) return -1;
    return 0;
}

PureTree::PureTree(const PositionIdentity& root)
    : rules_(root.rules), board_size_(root.board_size) {
    if (!is_valid_board_size(root.board_size)) {
        throw std::invalid_argument("pure tree board size must be an even number between 4 and 32");
    }
    PureTreeNode root_node;
    root_node.parent = kPureTreeNoParent;
    root_node.side_to_move = root.side_to_move;
    root_node.position_key = canonical_position_key(root);
    nodes_.push_back(std::move(root_node));
}

PureTree::PureTree(RulesetIdentity rules, std::size_t board_size, std::vector<PureTreeNode> nodes)
    : rules_(rules), board_size_(board_size), nodes_(std::move(nodes)) {}

PureTreeNodeId PureTree::add_child(PureTreeNodeId parent, Position move, const PositionIdentity& child_identity) {
    if (parent >= nodes_.size()) {
        throw std::out_of_range("pure tree parent id is out of range");
    }
    if (!is_inside(move, board_size_)) {
        throw std::invalid_argument("pure tree move is outside the board");
    }
    if (child_identity.board_size != board_size_ ||
        child_identity.rules.variant != rules_.variant ||
        child_identity.rules.rules_version != rules_.rules_version) {
        throw std::invalid_argument("pure tree child must share the tree's rules and board size");
    }

    const std::uint64_t key = canonical_position_key(child_identity);
    // 同じ着手の辺が既にあれば、その子を返す。局面の鍵が違えば矛盾なので拒否する
    for (const PureTreeEdge& edge : nodes_[parent].children) {
        if (edge.move == move) {
            if (nodes_[edge.child].position_key != key) {
                throw std::invalid_argument("pure tree existing edge leads to a different position");
            }
            return edge.child;
        }
    }

    const auto child_id = static_cast<PureTreeNodeId>(nodes_.size());
    PureTreeNode child;
    child.parent = parent;
    child.move_from_parent = move;
    child.side_to_move = child_identity.side_to_move;
    child.position_key = key;
    nodes_.push_back(std::move(child));
    // 辺の追加は子の追加の後。親の children に子の添字を link する
    nodes_[parent].children.push_back(PureTreeEdge{move, child_id});
    return child_id;
}

void PureTree::record_result(PureTreeNodeId leaf, std::int64_t final_disc_diff_black) {
    if (leaf >= nodes_.size()) {
        throw std::out_of_range("pure tree leaf id is out of range");
    }
    // 葉から根へ、経路上の全ノードの統計を差分で加える
    PureTreeNodeId current = leaf;
    while (current != kPureTreeNoParent) {
        PureTreeNode& node = nodes_[current];
        const int outcome = pure_tree_outcome_for(node.side_to_move, final_disc_diff_black, rules_.variant);
        node.stats.visits += 1;
        if (outcome > 0) {
            node.stats.wins += 1;
        } else if (outcome < 0) {
            node.stats.losses += 1;
        } else {
            node.stats.draws += 1;
        }
        const std::int64_t side_diff =
            node.side_to_move == Player::Black ? final_disc_diff_black : -final_disc_diff_black;
        node.stats.final_disc_diff_sum += side_diff;
        current = node.parent;
    }
}

const PureTreeNode& PureTree::node(PureTreeNodeId id) const {
    if (id >= nodes_.size()) {
        throw std::out_of_range("pure tree node id is out of range");
    }
    return nodes_[id];
}

std::optional<PureTreeNodeId> PureTree::find_path(const std::vector<Position>& moves) const {
    PureTreeNodeId current = kPureTreeRootId;
    for (const Position move : moves) {
        bool found = false;
        for (const PureTreeEdge& edge : nodes_[current].children) {
            if (edge.move == move) {
                current = edge.child;
                found = true;
                break;
            }
        }
        if (!found) {
            return std::nullopt;
        }
    }
    return current;
}

std::vector<Position> PureTree::path_moves(PureTreeNodeId id) const {
    if (id >= nodes_.size()) {
        throw std::out_of_range("pure tree node id is out of range");
    }
    std::vector<Position> moves;
    PureTreeNodeId current = id;
    while (nodes_[current].parent != kPureTreeNoParent) {
        moves.push_back(nodes_[current].move_from_parent);
        current = nodes_[current].parent;
    }
    return std::vector<Position>(moves.rbegin(), moves.rend());
}

std::size_t PureTree::node_count() const noexcept {
    return nodes_.size();
}

std::size_t PureTree::board_size() const noexcept {
    return board_size_;
}

RulesetIdentity PureTree::rules() const noexcept {
    return rules_;
}

std::string PureTree::serialize() const {
    std::ostringstream out;
    out << kPureTreeHeaderTag << kFieldSeparator
        << "rules=" << game_variant_name(rules_.variant) << ':' << rules_.rules_version << kFieldSeparator
        << "size=" << board_size_ << '\n';
    for (std::size_t id = 0; id < nodes_.size(); ++id) {
        const PureTreeNode& node = nodes_[id];
        out << "node" << kFieldSeparator << id << kFieldSeparator << node.parent << kFieldSeparator
            << node.move_from_parent.row << kFieldSeparator << node.move_from_parent.col << kFieldSeparator
            << side_text(node.side_to_move) << kFieldSeparator << node.position_key << kFieldSeparator
            << node.stats.visits << kFieldSeparator << node.stats.wins << kFieldSeparator
            << node.stats.draws << kFieldSeparator << node.stats.losses << kFieldSeparator
            << node.stats.final_disc_diff_sum << '\n';
    }
    return out.str();
}

PureTree PureTree::parse(const std::string& text) {
    std::istringstream in(text);
    std::string line;

    // 1行目はヘッダ。版・規則・盤面の大きさを読む
    if (!std::getline(in, line)) {
        throw std::invalid_argument("pure tree header is missing");
    }
    const std::vector<std::string> header = split_fields(line);
    if (header.size() != 3 || header[0] != kPureTreeHeaderTag) {
        throw std::invalid_argument("pure tree header or version is unsupported");
    }
    if (header[1].rfind("rules=", 0) != 0 || header[2].rfind("size=", 0) != 0) {
        throw std::invalid_argument("pure tree header fields are malformed");
    }
    const RulesetIdentity rules = parse_rules(header[1].substr(6));
    const std::uint64_t size = parse_u64(header[2].substr(5));
    if (!is_valid_board_size(size)) {
        throw std::invalid_argument("pure tree board size is invalid");
    }
    const auto board_size = static_cast<std::size_t>(size);

    // 2行目以降はノード。添字は 0 から連番で、根が最初に来る
    std::vector<PureTreeNode> nodes;
    while (std::getline(in, line)) {
        if (line.empty()) {
            continue;
        }
        nodes.push_back(parse_node_line(line, nodes.size(), board_size));
    }
    if (nodes.empty()) {
        throw std::invalid_argument("pure tree must have a root node");
    }

    // 子への辺を親の children へ戻す。追加順は添字の昇順と一致する
    for (std::size_t id = 1; id < nodes.size(); ++id) {
        PureTreeNode& parent = nodes[nodes[id].parent];
        for (const PureTreeEdge& edge : parent.children) {
            if (edge.move == nodes[id].move_from_parent) {
                throw std::invalid_argument("pure tree has duplicate moves from one node");
            }
        }
        parent.children.push_back(PureTreeEdge{nodes[id].move_from_parent, static_cast<PureTreeNodeId>(id)});
    }

    // 親の訪問数は、子の訪問数の合計以上でなければならない（子を通った対局は親も通る）
    for (const PureTreeNode& node : nodes) {
        std::uint64_t child_visits = 0;
        for (const PureTreeEdge& edge : node.children) {
            child_visits += nodes[edge.child].stats.visits;
        }
        if (child_visits > node.stats.visits) {
            throw std::invalid_argument("pure tree child visits exceed parent visits");
        }
    }

    return PureTree(rules, board_size, std::move(nodes));
}

}  // namespace kadoka::othello
