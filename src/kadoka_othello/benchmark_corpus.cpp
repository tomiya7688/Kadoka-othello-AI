#include "kadoka_othello/benchmark_corpus.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/rules.hpp"

namespace kadoka::othello::benchmark {

using kadoka::othello::rules::apply_move;
using kadoka::othello::rules::legal_moves;
namespace {

/*
{
  "責務": { "CategoryEntry": "分類の名前と、その分類で局面を保持する理由の対応を 1 件保持する" },
  "フィールド": {
    "name": "分類の名前（ID と corpus の category に使う）",
    "reason": "この分類で局面を保持する理由（日本語）",
    "small_board_only": "一辺 8 以下の盤だけに使う分類か"
  }
}
*/
struct CategoryEntry {
    const char* name;
    const char* reason;
    bool small_board_only;
};

// 分類の正本。順序は生成と検査の順を決める
constexpr std::array<CategoryEntry, 15> kCategoryTable{{
    {"opening_representative", "序盤の代表局面。空きマスが多く、評価の基本形を見る", false},
    {"mobility_trap", "手番側の合法手が 1 か 2 しかなく、着手の幅が狭い局面", false},
    {"potential_mobility", "相手の石に隣接する空きマスが多く、潜在的な着手候補を見る", false},
    {"frontier_heavy_midgame", "中盤で石の多くが空きマスに接する、フロンティアの重い局面", false},
    {"corner_access", "手番側に隅への合法手がある局面", false},
    {"corner_sacrifice", "手番側の合法手がすべて、隅を相手に与える X/C 打ちである局面", false},
    {"x_square_safe", "X 打ちの合法手があり、対応する隅が埋まっていて安全な局面", false},
    {"x_square_unsafe", "X 打ちの合法手があり、対応する隅が空いていて危険な局面", false},
    {"c_square_safe", "C 打ちの合法手があり、対応する隅が埋まっていて安全な局面", false},
    {"c_square_unsafe", "C 打ちの合法手があり、対応する隅が空いていて危険な局面", false},
    {"edge_structure", "隅以外の辺に石が 4 つ以上あり、辺の構造を見る局面", false},
    {"stable_edge", "埋まった隅と同じ色の辺の石がある、安定辺の候補の局面", false},
    {"forced_pass", "手番側に合法手が無く、相手には合法手がある強制 pass の局面", false},
    {"multi_region_parity", "空きマスが 2 つ以上の領域に分かれ、parity を見る局面", false},
    {"exact_small_empties", "空きマスが少なく exact annotation を付けられる局面（一辺 8 以下）", true},
}};

// 生成に使う盤サイズ。順序は corpus の並びを決める
constexpr std::array<std::size_t, 3> kCorpusSizes{6, 8, 10};

// 生成方法の名前（provenance と corpus の generator に書く）
constexpr const char* kGeneratorName = "splitmix64-random-playout";

/*
{
  "責務": { "SplitMix64": "seed から決定的な 64bit 乱数列を作る（標準ライブラリの分布実装に依らず、同じ seed なら同じ列になる）" },
  "補足": ["乱数の範囲は剰余で決める。std::uniform_int_distribution は実装ごとに結果が違うため使わない"]
}
*/
class SplitMix64 {
public:
    /*
    {
      "責務": { "SplitMix64": "状態を seed で初期化する" },
      "引数": { "seed": "初期状態" }
    }
    */
    explicit SplitMix64(std::uint64_t seed) : state_(seed) {}

    /*
    {
      "責務": { "next": "次の 64bit 値を返し、状態を 1 つ進める" },
      "戻り値": { "uint64": "次の値" },
      "副作用": "内部状態を進める"
    }
    */
    [[nodiscard]] std::uint64_t next() {
        state_ += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = state_;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }

private:
    std::uint64_t state_;
};

/*
{
  "責務": { "opposite_player": "手番の相手を返す" },
  "引数": { "player": "手番" },
  "戻り値": { "Player": "相手の手番" },
  "副作用": "なし"
}
*/
Player opposite_player(Player player) {
    return player == Player::Black ? Player::White : Player::Black;
}

/*
{
  "責務": { "count_empties": "盤の空きマス数を数える" },
  "引数": { "board": "盤面" },
  "戻り値": { "size_t": "空きマスの数" },
  "副作用": "なし"
}
*/
std::size_t count_empties(const Board& board) {
    return board.size() * board.size() - board.count(Cell::Black) - board.count(Cell::White);
}

/*
{
  "責務": { "SquareKind": "マスの種類（隅・X・C・それ以外）" }
}
*/
enum class SquareKind {
    Other,
    Corner,
    XSquare,
    CSquare,
};

/*
{
  "責務": { "square_kind": "マスの種類を、最寄りの隅からの距離で決める" },
  "処理": [
    "縦と横の辺からの距離の小さい方を求める",
    "両方 0 なら隅、両方 1 なら X、0 と 1 の組なら C、それ以外は通常の手"
  ],
  "引数": {
    "size": "盤の一辺",
    "position": "マス"
  },
  "戻り値": { "SquareKind": "マスの種類" },
  "副作用": "なし"
}
*/
SquareKind square_kind(std::size_t size, Position position) {
    const std::size_t row_edge = std::min(position.row, size - 1 - position.row);
    const std::size_t col_edge = std::min(position.col, size - 1 - position.col);
    if (row_edge == 0 && col_edge == 0) {
        return SquareKind::Corner;
    }
    if (row_edge == 1 && col_edge == 1) {
        return SquareKind::XSquare;
    }
    if ((row_edge == 0 && col_edge == 1) || (row_edge == 1 && col_edge == 0)) {
        return SquareKind::CSquare;
    }
    return SquareKind::Other;
}

/*
{
  "責務": { "nearest_corner": "X・C のマスに対応する隅を返す" },
  "処理": ["行と列のそれぞれで、盤の前半なら 0、後半なら一辺 - 1 を選ぶ"],
  "引数": {
    "size": "盤の一辺",
    "position": "X または C のマス"
  },
  "戻り値": { "Position": "対応する隅" },
  "副作用": "なし"
}
*/
Position nearest_corner(std::size_t size, Position position) {
    return Position{
        position.row < size / 2 ? 0 : size - 1,
        position.col < size / 2 ? 0 : size - 1,
    };
}

/*
{
  "責務": { "corner_positions": "盤の 4 隅を返す" },
  "引数": { "size": "盤の一辺" },
  "戻り値": { "array<Position,4>": "左上・右上・左下・右下の隅" },
  "副作用": "なし"
}
*/
std::array<Position, 4> corner_positions(std::size_t size) {
    return {Position{0, 0}, Position{0, size - 1}, Position{size - 1, 0}, Position{size - 1, size - 1}};
}

/*
{
  "責務": { "is_edge": "マスが盤の辺（隅を含む）にあるかを返す" },
  "引数": {
    "size": "盤の一辺",
    "position": "マス"
  },
  "戻り値": { "bool": "辺にあれば true" },
  "副作用": "なし"
}
*/
bool is_edge(std::size_t size, Position position) {
    return position.row == 0 || position.row == size - 1 || position.col == 0 || position.col == size - 1;
}

/*
{
  "責務": { "has_neighbour_with": "マスの 8 近傍に、指定の色のマスがあるかを返す" },
  "引数": {
    "board": "盤面",
    "position": "判定するマス",
    "cell": "探す色（Empty なら空きマス）"
  },
  "戻り値": { "bool": "あれば true" },
  "副作用": "なし"
}
*/
bool has_neighbour_with(const Board& board, Position position, Cell cell) {
    const auto size = static_cast<std::ptrdiff_t>(board.size());
    for (std::ptrdiff_t dr = -1; dr <= 1; ++dr) {
        for (std::ptrdiff_t dc = -1; dc <= 1; ++dc) {
            if (dr == 0 && dc == 0) {
                continue;
            }
            const std::ptrdiff_t row = static_cast<std::ptrdiff_t>(position.row) + dr;
            const std::ptrdiff_t col = static_cast<std::ptrdiff_t>(position.col) + dc;
            if (row < 0 || col < 0 || row >= size || col >= size) {
                continue;
            }
            const Position neighbour{static_cast<std::size_t>(row), static_cast<std::size_t>(col)};
            if (board.at(neighbour) == cell) {
                return true;
            }
        }
    }
    return false;
}

/*
{
  "責務": { "count_empty_regions": "空きマスを 4 近傍でつないだ領域の数を数える" },
  "処理": ["未訪問の空きマスから深さ優先で領域を広げ、広げ終わるごとに 1 と数える"],
  "引数": { "board": "盤面" },
  "戻り値": { "size_t": "空きマスの領域の数" },
  "副作用": "なし"
}
*/
std::size_t count_empty_regions(const Board& board) {
    const std::size_t size = board.size();
    std::vector<bool> visited(size * size, false);
    std::size_t regions = 0;
    for (std::size_t row = 0; row < size; ++row) {
        for (std::size_t col = 0; col < size; ++col) {
            const Position start{row, col};
            if (board.at(start) != Cell::Empty || visited[row * size + col]) {
                continue;
            }
            ++regions;
            visited[row * size + col] = true;
            std::vector<Position> stack{start};
            while (!stack.empty()) {
                const Position current = stack.back();
                stack.pop_back();
                std::vector<Position> next;
                if (current.row > 0) {
                    next.push_back(Position{current.row - 1, current.col});
                }
                if (current.row + 1 < size) {
                    next.push_back(Position{current.row + 1, current.col});
                }
                if (current.col > 0) {
                    next.push_back(Position{current.row, current.col - 1});
                }
                if (current.col + 1 < size) {
                    next.push_back(Position{current.row, current.col + 1});
                }
                for (const Position candidate : next) {
                    const std::size_t index = candidate.row * size + candidate.col;
                    if (board.at(candidate) == Cell::Empty && !visited[index]) {
                        visited[index] = true;
                        stack.push_back(candidate);
                    }
                }
            }
        }
    }
    return regions;
}

/*
{
  "責務": { "has_stable_edge": "埋まった隅と同じ色の、隅に隣接する辺の石があるかを返す" },
  "処理": [
    "各隅について、石があれば、その隅の両隣の辺のマスを見る",
    "隣が隅と同じ色なら true"
  ],
  "引数": { "board": "盤面" },
  "戻り値": { "bool": "安定辺の候補があれば true" },
  "副作用": "なし"
}
*/
bool has_stable_edge(const Board& board) {
    const std::size_t size = board.size();
    for (const Position corner : corner_positions(size)) {
        const Cell color = board.at(corner);
        if (color == Cell::Empty) {
            continue;
        }
        const Position along_row{corner.row, corner.col == 0 ? 1 : size - 2};
        const Position along_col{corner.row == 0 ? 1 : size - 2, corner.col};
        if (board.at(along_row) == color || board.at(along_col) == color) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": { "sorted_positions": "マスの一覧を盤の行・列の順に並べ替えて返す" },
  "引数": { "positions": "並べ替える一覧" },
  "戻り値": { "vector<Position>": "行・列の順に並んだ一覧" },
  "副作用": "なし"
}
*/
std::vector<Position> sorted_positions(std::vector<Position> positions) {
    std::sort(positions.begin(), positions.end(), [](Position lhs, Position rhs) {
        return lhs.row != rhs.row ? lhs.row < rhs.row : lhs.col < rhs.col;
    });
    return positions;
}

/*
{
  "責務": { "sorted_strings": "文字列の一覧を並べ替えて返す（tags の比較のため）" },
  "引数": { "values": "並べ替える一覧" },
  "戻り値": { "vector<string>": "並べ替えた一覧" },
  "副作用": "なし"
}
*/
std::vector<std::string> sorted_strings(std::vector<std::string> values) {
    std::sort(values.begin(), values.end());
    return values;
}

/*
{
  "責務": { "contains_name": "分類の名前の一覧に、指定の名前があるかを返す" },
  "引数": {
    "names": "分類の名前の一覧",
    "name": "探す名前"
  },
  "戻り値": { "bool": "あれば true" },
  "副作用": "なし"
}
*/
bool contains_name(const std::vector<std::string>& names, std::string_view name) {
    return std::find(names.begin(), names.end(), name) != names.end();
}

/*
{
  "責務": { "find_category": "分類の表で名前を探す" },
  "引数": { "name": "分類の名前" },
  "戻り値": { "optional<size_t>": "表の中の位置。無ければ空" },
  "副作用": "なし"
}
*/
std::optional<std::size_t> find_category(std::string_view name) {
    for (std::size_t i = 0; i < kCategoryTable.size(); ++i) {
        if (name == kCategoryTable[i].name) {
            return i;
        }
    }
    return std::nullopt;
}

/*
{
  "責務": { "category_reason": "分類の理由を返す" },
  "引数": { "name": "分類の名前" },
  "戻り値": { "string": "理由の文（分類が無ければ空）" },
  "副作用": "なし"
}
*/
std::string category_reason(std::string_view name) {
    const auto index = find_category(name);
    return index ? std::string(kCategoryTable[*index].reason) : std::string();
}

/*
{
  "責務": { "cell_char": "マスの状態を corpus の 1 文字にする" },
  "引数": { "cell": "マスの状態" },
  "戻り値": { "char": "B（黒）・W（白）・.（空き）" },
  "副作用": "なし"
}
*/
char cell_char(Cell cell) {
    if (cell == Cell::Black) {
        return 'B';
    }
    if (cell == Cell::White) {
        return 'W';
    }
    return '.';
}

/*
{
  "責務": { "board_rows": "盤を行ごとの文字列にする（. 空き・B 黒・W 白）" },
  "引数": { "board": "盤面" },
  "戻り値": { "vector<string>": "行ごとの文字列" },
  "副作用": "なし"
}
*/
std::vector<std::string> board_rows(const Board& board) {
    std::vector<std::string> rows;
    for (std::size_t row = 0; row < board.size(); ++row) {
        std::string line;
        for (std::size_t col = 0; col < board.size(); ++col) {
            line.push_back(cell_char(board.at(Position{row, col})));
        }
        rows.push_back(line);
    }
    return rows;
}

/*
{
  "責務": { "board_key": "盤と手番から、同じ局面を見分けるキーを作る" },
  "引数": {
    "board": "盤面",
    "side": "手番"
  },
  "戻り値": { "string": "手番と盤の行を連結した文字列" },
  "副作用": "なし"
}
*/
std::string board_key(const Board& board, Player side) {
    std::string key = side == Player::Black ? "B:" : "W:";
    for (const std::string& line : board_rows(board)) {
        key += line;
    }
    return key;
}

/*
{
  "責務": { "board_from_rows": "行ごとの文字列から盤を作る。文字が . B W 以外なら拒否する" },
  "引数": { "rows": "行ごとの文字列" },
  "戻り値": { "Board": "作った盤面" },
  "エラー": { "invalid_argument": "行の長さが一辺と違う、または文字が不正な時" },
  "副作用": "なし"
}
*/
Board board_from_rows(const std::vector<std::string>& rows) {
    const std::size_t size = rows.size();
    Board board(size);
    for (std::size_t row = 0; row < size; ++row) {
        if (rows[row].size() != size) {
            throw std::invalid_argument("盤の行の長さが一辺と一致しない");
        }
        for (std::size_t col = 0; col < size; ++col) {
            const char ch = rows[row][col];
            if (ch != '.' && ch != 'B' && ch != 'W') {
                throw std::invalid_argument("盤の文字は . B W のいずれかである必要がある");
            }
            board.set(Position{row, col}, ch == 'B' ? Cell::Black : ch == 'W' ? Cell::White : Cell::Empty);
        }
    }
    return board;
}

/*
{
  "責務": { "side_name": "手番を corpus の文字列にする" },
  "引数": { "side": "手番" },
  "戻り値": { "string": "black または white" },
  "副作用": "なし"
}
*/
std::string side_name(Player side) {
    return side == Player::Black ? "black" : "white";
}

/*
{
  "責務": { "parse_side": "corpus の手番の文字列を読む" },
  "引数": { "text": "black または white" },
  "戻り値": { "Player": "手番" },
  "エラー": { "invalid_argument": "black・white 以外の時" }
}
*/
Player parse_side(const std::string& text) {
    if (text == "black") {
        return Player::Black;
    }
    if (text == "white") {
        return Player::White;
    }
    throw std::invalid_argument("手番は black か white である必要がある");
}

/*
{
  "責務": { "wdl_name": "WDL を corpus の文字列にする" },
  "引数": { "wdl": "勝敗引分け" },
  "戻り値": { "string": "win・draw・loss のいずれか" },
  "副作用": "なし"
}
*/
std::string wdl_name(standard_exact::ExactWdl wdl) {
    switch (wdl) {
        case standard_exact::ExactWdl::Win:
            return "win";
        case standard_exact::ExactWdl::Draw:
            return "draw";
        case standard_exact::ExactWdl::Loss:
            return "loss";
    }
    return "draw";
}

/*
{
  "責務": { "parse_wdl": "corpus の WDL の文字列を読む" },
  "引数": { "text": "win・draw・loss のいずれか" },
  "戻り値": { "standard_exact::ExactWdl": "勝敗引分け" },
  "エラー": { "invalid_argument": "ほかの文字列の時" }
}
*/
standard_exact::ExactWdl parse_wdl(const std::string& text) {
    if (text == "win") {
        return standard_exact::ExactWdl::Win;
    }
    if (text == "draw") {
        return standard_exact::ExactWdl::Draw;
    }
    if (text == "loss") {
        return standard_exact::ExactWdl::Loss;
    }
    throw std::invalid_argument("WDL は win・draw・loss のいずれかである必要がある");
}

/*
{
  "責務": { "positions_json": "マスの一覧を [[row,col],...] の JSON にする" },
  "引数": { "positions": "マスの一覧" },
  "戻り値": { "string": "JSON の配列" },
  "副作用": "なし"
}
*/
std::string positions_json(const std::vector<Position>& positions) {
    std::string text = "[";
    for (std::size_t i = 0; i < positions.size(); ++i) {
        if (i > 0) {
            text += ",";
        }
        text += "[" + std::to_string(positions[i].row) + "," + std::to_string(positions[i].col) + "]";
    }
    return text + "]";
}

/*
{
  "責務": { "strings_json": "文字列の一覧を JSON の配列にする" },
  "引数": { "values": "文字列の一覧" },
  "戻り値": { "string": "JSON の配列" },
  "副作用": "なし"
}
*/
std::string strings_json(const std::vector<std::string>& values) {
    std::string text = "[";
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (i > 0) {
            text += ",";
        }
        text += json_quote(values[i]);
    }
    return text + "]";
}

/*
{
  "責務": { "entry_json": "1 局面を 1 行の JSON にする" },
  "処理": ["フィールドの順は固定する（同じ入力から同じ文字列を作るため）"],
  "引数": { "entry": "局面" },
  "戻り値": { "string": "1 行の JSON オブジェクト" },
  "副作用": "なし"
}
*/
std::string entry_json(const BenchmarkEntry& entry) {
    std::string exact_text = "null";
    if (entry.exact) {
        exact_text = "{\"wdl\":" + json_quote(wdl_name(entry.exact->wdl)) +
                     ",\"disc_difference\":" + std::to_string(entry.exact->disc_difference) +
                     ",\"best_moves\":" + positions_json(entry.exact->best_moves) +
                     ",\"solver\":" + json_quote(entry.exact->solver_name) +
                     ",\"solver_version\":" + std::to_string(entry.exact->solver_version) + "}";
    }
    const BenchmarkFeature& feature = entry.feature;
    std::string text = "{";
    text += "\"id\":" + json_quote(entry.id);
    text += ",\"category\":" + json_quote(entry.category);
    text += ",\"board_size\":" + std::to_string(entry.board.size());
    text += ",\"side\":" + json_quote(side_name(entry.side));
    text += ",\"rows\":" + strings_json(board_rows(entry.board));
    text += ",\"tags\":" + strings_json(entry.tags);
    text += ",\"feature\":{\"mobility_side\":" + std::to_string(feature.mobility_side) +
            ",\"mobility_opponent\":" + std::to_string(feature.mobility_opponent) +
            ",\"corners_side\":" + std::to_string(feature.corners_side) +
            ",\"corners_opponent\":" + std::to_string(feature.corners_opponent) +
            ",\"relation\":" + json_quote(feature.relation) + "}";
    text += ",\"safe_moves\":" + positions_json(entry.move_split.safe_moves);
    text += ",\"unsafe_moves\":" + positions_json(entry.move_split.unsafe_moves);
    text += ",\"exact\":" + exact_text;
    text += ",\"provenance\":{\"source\":" + json_quote(entry.provenance.source) +
            ",\"generator\":" + json_quote(entry.provenance.generator) +
            ",\"seed\":" + json_quote(std::to_string(entry.provenance.seed)) +
            ",\"playout_index\":" + std::to_string(entry.provenance.playout_index) +
            ",\"ply\":" + std::to_string(entry.provenance.ply) + "}";
    text += ",\"reason\":" + json_quote(entry.reason);
    return text + "}";
}

/*
{
  "責務": { "require_member": "JSON オブジェクトから必須のキーの値を取り出す" },
  "引数": {
    "object": "読む JSON オブジェクト",
    "key": "キー"
  },
  "戻り値": { "JsonValue": "キーの値への参照" },
  "エラー": { "invalid_argument": "オブジェクトでない、またはキーが無い時" }
}
*/
const JsonValue& require_member(const JsonValue& object, std::string_view key) {
    if (object.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("corpus の値はオブジェクトである必要がある");
    }
    const JsonValue* value = object.find(key);
    if (value == nullptr) {
        throw std::invalid_argument("corpus に必須のキーが無い: " + std::string(key));
    }
    return *value;
}

/*
{
  "責務": { "as_string": "JSON の値を文字列として読む" },
  "引数": { "value": "読む値" },
  "戻り値": { "string": "文字列" },
  "エラー": { "invalid_argument": "文字列でない時" }
}
*/
std::string as_string(const JsonValue& value) {
    if (value.kind != JsonValue::Kind::String) {
        throw std::invalid_argument("文字列であるべき値が違う型");
    }
    return value.string;
}

/*
{
  "責務": { "as_size": "JSON の値を非負の整数として読む" },
  "引数": { "value": "読む値" },
  "戻り値": { "size_t": "整数" },
  "エラー": { "invalid_argument": "整数でない、または負の時" }
}
*/
std::size_t as_size(const JsonValue& value) {
    if (value.kind != JsonValue::Kind::Number || value.number_token.empty() || value.number_token[0] == '-') {
        throw std::invalid_argument("非負の整数であるべき値が違う型");
    }
    return static_cast<std::size_t>(std::stoull(value.number_token));
}

/*
{
  "責務": { "as_int": "JSON の値を整数として読む" },
  "引数": { "value": "読む値" },
  "戻り値": { "int": "整数" },
  "エラー": { "invalid_argument": "整数でない時" }
}
*/
int as_int(const JsonValue& value) {
    if (value.kind != JsonValue::Kind::Number || value.number_token.empty()) {
        throw std::invalid_argument("整数であるべき値が違う型");
    }
    return std::stoi(value.number_token);
}

/*
{
  "責務": { "as_positions": "[[row,col],...] の JSON をマスの一覧として読む" },
  "引数": { "value": "読む値" },
  "戻り値": { "vector<Position>": "マスの一覧" },
  "エラー": { "invalid_argument": "配列でない、または要素が [row,col] でない時" }
}
*/
std::vector<Position> as_positions(const JsonValue& value) {
    if (value.kind != JsonValue::Kind::Array) {
        throw std::invalid_argument("マスの一覧は配列である必要がある");
    }
    std::vector<Position> positions;
    for (const JsonValue& item : value.array) {
        if (item.kind != JsonValue::Kind::Array || item.array.size() != 2) {
            throw std::invalid_argument("マスは [row,col] である必要がある");
        }
        positions.push_back(Position{as_size(item.array[0]), as_size(item.array[1])});
    }
    return positions;
}

/*
{
  "責務": { "as_string_list": "JSON の配列を文字列の一覧として読む" },
  "引数": { "value": "読む値" },
  "戻り値": { "vector<string>": "文字列の一覧" },
  "エラー": { "invalid_argument": "配列でない、または要素が文字列でない時" }
}
*/
std::vector<std::string> as_string_list(const JsonValue& value) {
    if (value.kind != JsonValue::Kind::Array) {
        throw std::invalid_argument("文字列の一覧は配列である必要がある");
    }
    std::vector<std::string> values;
    for (const JsonValue& item : value.array) {
        values.push_back(as_string(item));
    }
    return values;
}

/*
{
  "責務": { "entry_from_json": "1 局面の JSON オブジェクトを BenchmarkEntry にする（整合性の再計算は verify に任せる）" },
  "引数": { "object": "1 局面の JSON オブジェクト" },
  "戻り値": { "BenchmarkEntry": "読んだ局面" },
  "エラー": { "invalid_argument": "キーや型が違う時" }
}
*/
BenchmarkEntry entry_from_json(const JsonValue& object) {
    BenchmarkEntry entry;
    entry.id = as_string(require_member(object, "id"));
    entry.category = as_string(require_member(object, "category"));
    const std::size_t size = as_size(require_member(object, "board_size"));
    entry.board = board_from_rows(as_string_list(require_member(object, "rows")));
    if (entry.board.size() != size) {
        throw std::invalid_argument("board_size と rows の一辺が一致しない");
    }
    entry.side = parse_side(as_string(require_member(object, "side")));
    entry.tags = as_string_list(require_member(object, "tags"));

    const JsonValue& feature = require_member(object, "feature");
    entry.feature.mobility_side = as_size(require_member(feature, "mobility_side"));
    entry.feature.mobility_opponent = as_size(require_member(feature, "mobility_opponent"));
    entry.feature.corners_side = as_size(require_member(feature, "corners_side"));
    entry.feature.corners_opponent = as_size(require_member(feature, "corners_opponent"));
    entry.feature.relation = as_string(require_member(feature, "relation"));

    entry.move_split.safe_moves = as_positions(require_member(object, "safe_moves"));
    entry.move_split.unsafe_moves = as_positions(require_member(object, "unsafe_moves"));

    const JsonValue& exact = require_member(object, "exact");
    if (exact.kind == JsonValue::Kind::Object) {
        BenchmarkExact value;
        value.wdl = parse_wdl(as_string(require_member(exact, "wdl")));
        value.disc_difference = as_int(require_member(exact, "disc_difference"));
        value.best_moves = as_positions(require_member(exact, "best_moves"));
        value.solver_name = as_string(require_member(exact, "solver"));
        value.solver_version = as_int(require_member(exact, "solver_version"));
        entry.exact = value;
    } else if (exact.kind != JsonValue::Kind::Null) {
        throw std::invalid_argument("exact は null かオブジェクトである必要がある");
    }

    const JsonValue& provenance = require_member(object, "provenance");
    entry.provenance.source = as_string(require_member(provenance, "source"));
    entry.provenance.generator = as_string(require_member(provenance, "generator"));
    entry.provenance.seed = std::stoull(as_string(require_member(provenance, "seed")));
    entry.provenance.playout_index = as_size(require_member(provenance, "playout_index"));
    entry.provenance.ply = as_size(require_member(provenance, "ply"));

    entry.reason = as_string(require_member(object, "reason"));
    return entry;
}

/*
{
  "責務": { "fail_entry": "局面の検査の失敗を、局面の ID を含む例外にする" },
  "引数": {
    "id": "局面の ID",
    "message": "失敗の内容"
  },
  "エラー": { "invalid_argument": "常に投げる" }
}
*/
[[noreturn]] void fail_entry(const std::string& id, const std::string& message) {
    throw std::invalid_argument("benchmark 局面 " + id + ": " + message);
}

/*
{
  "責務": { "generate_for_size": "1 つの盤サイズについて、分類の枠を埋めるまで seed 付きの playout から局面を集める" },
  "処理": [
    "playout ごとに seed を 1 つ作り、その seed の乱数で合法手を選ぶ（合法手が無ければ pass）",
    "各局面で、まだ枠の空いている分類に該当するかを確かめ、該当する最初の分類に入れる",
    "同じ盤と手番の局面は 1 度だけ扱う",
    "全分類の枠が埋まるか、kMaxPlayouts に達したら止める"
  ],
  "引数": { "size": "盤の一辺" },
  "戻り値": { "vector<BenchmarkEntry>": "集めた局面（発見順）" },
  "エラー": { "runtime_error": "kMaxPlayouts までに枠が埋まらない時" },
  "副作用": "なし"
}
*/
std::vector<BenchmarkEntry> generate_for_size(std::size_t size) {
    const std::vector<std::string> categories = benchmark_categories(size);
    const std::size_t quota = static_cast<std::size_t>(kPositionsPerCategory);
    std::map<std::string, std::size_t> filled;
    for (const std::string& category : categories) {
        filled[category] = 0;
    }
    const auto all_full = [&]() {
        for (const std::string& category : categories) {
            if (filled[category] < quota) {
                return false;
            }
        }
        return true;
    };

    std::vector<BenchmarkEntry> found;
    std::set<std::string> seen;
    SplitMix64 master(kCorpusSeed ^ (static_cast<std::uint64_t>(size) * 0x9E3779B97F4A7C15ULL));

    for (std::size_t playout = 0; playout < static_cast<std::size_t>(kMaxPlayouts) && !all_full(); ++playout) {
        const std::uint64_t playout_seed = master.next();
        SplitMix64 rng(playout_seed);
        Board board(size);
        board.reset();
        Player side = Player::Black;
        std::size_t ply = 0;

        while (count_empties(board) > 0) {
            if (!all_full() && seen.insert(board_key(board, side)).second) {
                const std::vector<std::string> tags = compute_tags(board, side);
                for (const std::string& category : categories) {
                    if (!contains_name(tags, category) || filled[category] >= quota) {
                        continue;
                    }
                    ++filled[category];
                    BenchmarkEntry entry;
                    entry.id = "bench-" + std::to_string(size) + "x" + std::to_string(size) + "-" + category +
                               "-" + (filled[category] < 10 ? "0" : "") + std::to_string(filled[category]);
                    entry.category = category;
                    entry.board = board;
                    entry.side = side;
                    entry.tags = tags;
                    entry.feature = compute_feature(board, side);
                    entry.move_split = classify_moves(board, side);
                    entry.exact = compute_exact(board, side);
                    entry.provenance = BenchmarkProvenance{"generated", kGeneratorName, playout_seed, playout, ply};
                    entry.reason = category_reason(category);
                    found.push_back(entry);
                    break;
                }
            }

            const std::vector<Position> moves = legal_moves(board, side);
            if (moves.empty()) {
                if (legal_moves(board, opposite_player(side)).empty()) {
                    break;
                }
                side = opposite_player(side);
                ++ply;
                continue;
            }
            const Position pick = moves[static_cast<std::size_t>(rng.next() % moves.size())];
            apply_move(board, pick, side);
            side = opposite_player(side);
            ++ply;
        }
    }

    if (!all_full()) {
        throw std::runtime_error("benchmark corpus: 一辺 " + std::to_string(size) +
                                 " の分類の枠が kMaxPlayouts までに埋まらない");
    }
    return found;
}

}  // namespace

std::vector<std::string> benchmark_categories(std::size_t board_size) {
    std::vector<std::string> names;
    for (const CategoryEntry& entry : kCategoryTable) {
        if (entry.small_board_only && board_size > 8) {
            continue;
        }
        names.emplace_back(entry.name);
    }
    return names;
}

std::vector<std::string> compute_tags(const Board& board, Player side) {
    const std::size_t size = board.size();
    const std::size_t cells = size * size;
    const std::size_t empties = count_empties(board);
    const Player other = opposite_player(side);
    const Cell opp_cell = to_cell(other);
    const std::vector<Position> own_moves = legal_moves(board, side);
    const std::vector<Position> opp_moves = legal_moves(board, other);

    std::size_t discs = 0;
    std::size_t frontier = 0;
    std::size_t potential = 0;
    std::size_t edge_stones = 0;
    for (std::size_t row = 0; row < size; ++row) {
        for (std::size_t col = 0; col < size; ++col) {
            const Position p{row, col};
            if (board.at(p) == Cell::Empty) {
                if (has_neighbour_with(board, p, opp_cell)) {
                    ++potential;
                }
                continue;
            }
            ++discs;
            if (has_neighbour_with(board, p, Cell::Empty)) {
                ++frontier;
            }
            if (is_edge(size, p) && square_kind(size, p) != SquareKind::Corner) {
                ++edge_stones;
            }
        }
    }

    bool corner_access = false;
    bool all_unsafe = !own_moves.empty();
    bool x_safe = false;
    bool x_unsafe = false;
    bool c_safe = false;
    bool c_unsafe = false;
    for (const Position move : own_moves) {
        const SquareKind kind = square_kind(size, move);
        if (kind == SquareKind::Corner) {
            corner_access = true;
            all_unsafe = false;
            continue;
        }
        if (kind == SquareKind::Other) {
            all_unsafe = false;
            continue;
        }
        const bool corner_empty = board.at(nearest_corner(size, move)) == Cell::Empty;
        if (kind == SquareKind::XSquare) {
            (corner_empty ? x_unsafe : x_safe) = true;
        } else {
            (corner_empty ? c_unsafe : c_safe) = true;
        }
        if (!corner_empty) {
            all_unsafe = false;
        }
    }

    std::vector<std::string> tags;
    if (empties * 10 >= cells * 7) {
        tags.emplace_back("opening_representative");
    }
    if (own_moves.size() >= 1 && own_moves.size() <= 2) {
        tags.emplace_back("mobility_trap");
    }
    if (potential >= size) {
        tags.emplace_back("potential_mobility");
    }
    if (empties * 4 >= cells && empties * 10 < cells * 7 && discs > 0 && frontier * 3 >= discs * 2) {
        tags.emplace_back("frontier_heavy_midgame");
    }
    if (corner_access) {
        tags.emplace_back("corner_access");
    }
    if (all_unsafe) {
        tags.emplace_back("corner_sacrifice");
    }
    if (x_safe) {
        tags.emplace_back("x_square_safe");
    }
    if (x_unsafe) {
        tags.emplace_back("x_square_unsafe");
    }
    if (c_safe) {
        tags.emplace_back("c_square_safe");
    }
    if (c_unsafe) {
        tags.emplace_back("c_square_unsafe");
    }
    if (edge_stones >= 4) {
        tags.emplace_back("edge_structure");
    }
    if (has_stable_edge(board)) {
        tags.emplace_back("stable_edge");
    }
    if (own_moves.empty() && !opp_moves.empty()) {
        tags.emplace_back("forced_pass");
    }
    if (count_empty_regions(board) >= 2) {
        tags.emplace_back("multi_region_parity");
    }
    if (size <= 8 && empties <= kExactEmptiesLimit) {
        tags.emplace_back("exact_small_empties");
    }
    return tags;
}

BenchmarkFeature compute_feature(const Board& board, Player side) {
    const Player other = opposite_player(side);
    BenchmarkFeature feature;
    feature.mobility_side = legal_moves(board, side).size();
    feature.mobility_opponent = legal_moves(board, other).size();
    for (const Position corner : corner_positions(board.size())) {
        const Cell cell = board.at(corner);
        if (cell == to_cell(side)) {
            ++feature.corners_side;
        } else if (cell == to_cell(other)) {
            ++feature.corners_opponent;
        }
    }
    if (feature.mobility_side > feature.mobility_opponent) {
        feature.relation = "side_ahead";
    } else if (feature.mobility_side < feature.mobility_opponent) {
        feature.relation = "opponent_ahead";
    } else {
        feature.relation = "even";
    }
    return feature;
}

BenchmarkMoveSplit classify_moves(const Board& board, Player side) {
    BenchmarkMoveSplit split;
    for (const Position move : legal_moves(board, side)) {
        const SquareKind kind = square_kind(board.size(), move);
        bool unsafe = false;
        if (kind == SquareKind::XSquare || kind == SquareKind::CSquare) {
            unsafe = board.at(nearest_corner(board.size(), move)) == Cell::Empty;
        }
        if (unsafe) {
            split.unsafe_moves.push_back(move);
        } else {
            split.safe_moves.push_back(move);
        }
    }
    split.safe_moves = sorted_positions(split.safe_moves);
    split.unsafe_moves = sorted_positions(split.unsafe_moves);
    return split;
}

std::optional<BenchmarkExact> compute_exact(const Board& board, Player side) {
    if (board.size() > 8 || count_empties(board) > kExactEmptiesLimit) {
        return std::nullopt;
    }
    standard_exact::ExactSolveRequest request;
    request.board = board;
    request.side = side;
    request.max_nodes = kExactMaxNodes;
    request.want_best_moves = true;
    request.want_move_values = false;
    const standard_exact::ExactSolveResult result = standard_exact::BitboardExactSolver().solve(request);
    if (!result.exact || !result.wdl || !result.disc_difference) {
        throw std::runtime_error("benchmark corpus: 空きマスが少ない局面が exact にならなかった（ノード上限）");
    }
    BenchmarkExact exact;
    exact.wdl = *result.wdl;
    exact.disc_difference = *result.disc_difference;
    exact.best_moves = sorted_positions(result.best_moves);
    exact.solver_name = result.provenance.solver_name;
    exact.solver_version = result.provenance.solver_version;
    return exact;
}

std::vector<BenchmarkEntry> generate_benchmark_corpus() {
    std::vector<BenchmarkEntry> corpus;
    for (const std::size_t size : kCorpusSizes) {
        std::vector<BenchmarkEntry> part = generate_for_size(size);
        corpus.insert(corpus.end(), part.begin(), part.end());
    }
    // 盤サイズ・分類の順・ID の順に並べ、生成の発見順に依らない並びにする
    std::sort(corpus.begin(), corpus.end(), [](const BenchmarkEntry& lhs, const BenchmarkEntry& rhs) {
        if (lhs.board.size() != rhs.board.size()) {
            return lhs.board.size() < rhs.board.size();
        }
        const std::size_t lhs_order = find_category(lhs.category).value_or(0);
        const std::size_t rhs_order = find_category(rhs.category).value_or(0);
        if (lhs_order != rhs_order) {
            return lhs_order < rhs_order;
        }
        return lhs.id < rhs.id;
    });
    return corpus;
}

void verify_benchmark_entry(const BenchmarkEntry& entry) {
    const std::string& id = entry.id;
    if (id.empty()) {
        throw std::invalid_argument("benchmark 局面の ID が空");
    }
    const Board& board = entry.board;
    const std::size_t size = board.size();
    if (size != 6 && size != 8 && size != 10) {
        fail_entry(id, "盤サイズは 6・8・10 のいずれかである必要がある");
    }
    if (!contains_name(benchmark_categories(size), entry.category)) {
        fail_entry(id, "分類 " + entry.category + " はこの盤サイズでは使えない");
    }
    if (board.count(Cell::Black) == 0 || board.count(Cell::White) == 0) {
        fail_entry(id, "黒か白の石が無い");
    }
    const Player other = opposite_player(entry.side);
    if (legal_moves(board, entry.side).empty() && legal_moves(board, other).empty()) {
        fail_entry(id, "両者に合法手が無い終局は含めない");
    }
    if (entry.provenance.source != "generated") {
        fail_entry(id, "出典は generated である必要がある");
    }
    if (entry.reason.empty()) {
        fail_entry(id, "理由が空");
    }
    if (!contains_name(entry.tags, entry.category)) {
        fail_entry(id, "分類 " + entry.category + " が tags に無い");
    }

    if (sorted_strings(entry.tags) != sorted_strings(compute_tags(board, entry.side))) {
        fail_entry(id, "tags が盤から再計算した結果と違う");
    }

    const BenchmarkFeature expected = compute_feature(board, entry.side);
    if (entry.feature.mobility_side != expected.mobility_side ||
        entry.feature.mobility_opponent != expected.mobility_opponent ||
        entry.feature.corners_side != expected.corners_side ||
        entry.feature.corners_opponent != expected.corners_opponent ||
        entry.feature.relation != expected.relation) {
        fail_entry(id, "feature が盤から再計算した結果と違う");
    }

    const BenchmarkMoveSplit split = classify_moves(board, entry.side);
    if (sorted_positions(entry.move_split.safe_moves) != split.safe_moves ||
        sorted_positions(entry.move_split.unsafe_moves) != split.unsafe_moves) {
        fail_entry(id, "安全手・危険手の集合が盤から再計算した結果と違う");
    }

    const std::optional<BenchmarkExact> exact = compute_exact(board, entry.side);
    if (exact.has_value() != entry.exact.has_value()) {
        fail_entry(id, "exact annotation の有無が空きマス数と違う");
    }
    if (exact) {
        if (entry.exact->wdl != exact->wdl || entry.exact->disc_difference != exact->disc_difference ||
            sorted_positions(entry.exact->best_moves) != exact->best_moves ||
            entry.exact->solver_name != exact->solver_name || entry.exact->solver_version != exact->solver_version) {
            fail_entry(id, "exact annotation が再計算した結果と違う");
        }
    }
}

void verify_benchmark_corpus(const std::vector<BenchmarkEntry>& entries) {
    std::set<std::string> ids;
    for (const BenchmarkEntry& entry : entries) {
        if (!ids.insert(entry.id).second) {
            throw std::invalid_argument("benchmark corpus の ID が重複: " + entry.id);
        }
        verify_benchmark_entry(entry);
    }
    for (const std::size_t size : kCorpusSizes) {
        for (const std::string& category : benchmark_categories(size)) {
            std::size_t count = 0;
            for (const BenchmarkEntry& entry : entries) {
                if (entry.board.size() == size && entry.category == category) {
                    ++count;
                }
            }
            if (count != static_cast<std::size_t>(kPositionsPerCategory)) {
                throw std::invalid_argument("benchmark corpus の件数が違う: 盤 " + std::to_string(size) +
                                            " 分類 " + category + " は " + std::to_string(count) + " 件");
            }
        }
    }
}

std::string serialize_benchmark_corpus(const std::vector<BenchmarkEntry>& entries) {
    std::string text = "{\"format\":" + json_quote(kBenchmarkCorpusFormat) +
                       ",\"version\":" + std::to_string(kBenchmarkCorpusVersion) +
                       ",\"data_role\":\"benchmark\",\"training_allowed\":false" +
                       ",\"generator\":{\"name\":" + json_quote(kGeneratorName) +
                       ",\"seed\":" + json_quote(std::to_string(kCorpusSeed)) +
                       ",\"positions_per_category\":" + std::to_string(kPositionsPerCategory) +
                       ",\"max_playouts\":" + std::to_string(kMaxPlayouts) +
                       ",\"exact_empties_limit\":" + std::to_string(kExactEmptiesLimit) +
                       ",\"exact_max_nodes\":" + std::to_string(kExactMaxNodes) + "}" +
                       ",\n\"positions\":[\n";
    for (std::size_t i = 0; i < entries.size(); ++i) {
        text += entry_json(entries[i]);
        if (i + 1 < entries.size()) {
            text += ",";
        }
        text += "\n";
    }
    text += "]}\n";
    return text;
}

std::vector<BenchmarkEntry> parse_benchmark_corpus(std::string_view text) {
    const JsonValue root = parse_json_strict(text);
    if (as_string(require_member(root, "format")) != kBenchmarkCorpusFormat) {
        throw std::invalid_argument("benchmark corpus の形式名が違う");
    }
    if (as_int(require_member(root, "version")) != kBenchmarkCorpusVersion) {
        throw std::invalid_argument("benchmark corpus の版が違う");
    }
    if (as_string(require_member(root, "data_role")) != "benchmark") {
        throw std::invalid_argument("benchmark corpus の data_role は benchmark である必要がある");
    }
    const JsonValue& training = require_member(root, "training_allowed");
    if (training.kind != JsonValue::Kind::Bool || training.boolean) {
        throw std::invalid_argument("benchmark corpus は学習に使えない（training_allowed は false）");
    }
    const JsonValue& positions = require_member(root, "positions");
    if (positions.kind != JsonValue::Kind::Array) {
        throw std::invalid_argument("positions は配列である必要がある");
    }
    std::vector<BenchmarkEntry> entries;
    for (const JsonValue& item : positions.array) {
        entries.push_back(entry_from_json(item));
    }
    return entries;
}

RoleAssignment benchmark_role_assignment(const std::vector<BenchmarkEntry>& entries) {
    RoleAssignment assignment;
    assignment.role = DataRole::Benchmark;
    for (const BenchmarkEntry& entry : entries) {
        assignment.game_ids.insert(entry.id);
    }
    return assignment;
}

}  // namespace kadoka::othello::benchmark
