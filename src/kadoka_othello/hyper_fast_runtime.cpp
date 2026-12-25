#include "kadoka_othello/hyper_fast_runtime.hpp"

#include <initializer_list>
#include <stdexcept>
#include <utility>

namespace kadoka::othello::hyper_fast {
namespace {

// 8 方向の増分（行, 列）
constexpr std::array<std::pair<int, int>, 8> kDirections{{
    {-1, -1}, {-1, 0}, {-1, 1},
    {0, -1},           {0, 1},
    {1, -1},  {1, 0},  {1, 1},
}};

// 側を合法手配列の添字へ直す（黒は0、白は1）
std::size_t player_index(Player player) noexcept {
    return player == Player::Black ? 0 : 1;
}

// 石の状態を石数の配列の添字へ直す（空は0、黒は1、白は2）
std::size_t cell_index(Cell cell) noexcept {
    return static_cast<std::size_t>(cell);
}

}  // namespace

/*
{
  "責務": { "IncrementalBoard": "一辺を指定して初期配置の差分盤面を作る" },
  "処理": ["Board で一辺を検証し、その盤面を読み込む"],
  "引数": { "size": "盤面の一辺（4〜10 の偶数）" },
  "副作用": { "保持領域": "固定長の配列を初期化する（heap は確保しない）" },
  "エラー": { "invalid_argument": "一辺が範囲外・奇数、または 10 を超える" }
}
*/
IncrementalBoard::IncrementalBoard(std::size_t size) {
    // Board 側で寸法を検証してから読み込む
    load(Board(size));
}

/*
{
  "責務": { "from_board": "既存の Board から差分盤面を作る（比較・移行用）" },
  "処理": ["盤面の一辺が上限内かを確かめ、マスと石数と合法手キャッシュを全て求め直す"],
  "引数": { "board": "取り込む盤面" },
  "戻り値": { "board": "同じマス・同じ手番の情報を持つ差分盤面" },
  "副作用": "なし（board は変更しない）",
  "エラー": { "invalid_argument": "盤面の一辺が 10 を超える" }
}
*/
IncrementalBoard IncrementalBoard::from_board(const Board& board) {
    IncrementalBoard result(4);
    result.load(board);
    return result;
}

/*
{
  "責務": { "to_board": "差分盤面の内容を Board として書き出す（比較・確認用。ホットパスでは使わない）" },
  "処理": ["同じ一辺の Board を作り、全マスの状態を書き写す"],
  "戻り値": { "board": "同じ内容の Board" },
  "副作用": "なし",
  "補足": ["Board の確保を伴うため、対局中の探索では呼ばない"]
}
*/
Board IncrementalBoard::to_board() const {
    Board board(size_);
    for (std::size_t row = 0; row < size_; ++row) {
        for (std::size_t col = 0; col < size_; ++col) {
            board.set(Position{row, col}, cells_[row * size_ + col]);
        }
    }
    return board;
}

/*
{
  "責務": { "size": "盤面の一辺を返す" },
  "戻り値": { "size": "一辺（4〜10）" },
  "副作用": "なし"
}
*/
std::size_t IncrementalBoard::size() const noexcept {
    return size_;
}

/*
{
  "責務": { "at": "マスの状態を返す" },
  "引数": { "position": "調べるマス（盤内であること）" },
  "戻り値": { "cell": "空・黒・白のいずれか。盤外は空として扱う" },
  "副作用": "なし"
}
*/
Cell IncrementalBoard::at(Position position) const noexcept {
    if (position.row >= size_ || position.col >= size_) {
        return Cell::Empty;
    }
    return cells_[position.row * size_ + position.col];
}

/*
{
  "責務": { "count": "指定の状態の石数（空を含む）を返す" },
  "引数": { "cell": "数える状態" },
  "戻り値": { "count": "その状態のマス数" },
  "副作用": "なし",
  "補足": ["着手ごとに差分で更新された値を返すため、盤面の走査はしない"]
}
*/
std::size_t IncrementalBoard::count(Cell cell) const noexcept {
    return counts_[cell_index(cell)];
}

/*
{
  "責務": { "undo_depth": "取り消せる手数を返す" },
  "戻り値": { "depth": "取り消し可能な着手の数" },
  "副作用": "なし"
}
*/
std::size_t IncrementalBoard::undo_depth() const noexcept {
    return undo_depth_;
}

/*
{
  "責務": { "counters": "差分更新の計測値を返す" },
  "戻り値": { "counters": "着手・取り消し・再計算の延べ数" },
  "副作用": "なし"
}
*/
const RuntimeCounters& IncrementalBoard::counters() const noexcept {
    return counters_;
}

/*
{
  "責務": { "candidate_count": "指定の側の合法手数をキャッシュから返す" },
  "処理": ["キャッシュの手数をそのまま返す（盤面の走査はしない）"],
  "引数": { "player": "手を打つ側" },
  "戻り値": { "count": "合法手の数" },
  "副作用": "なし"
}
*/
std::size_t IncrementalBoard::candidate_count(Player player) const noexcept {
    return legal_count_[player_index(player)];
}

/*
{
  "責務": { "candidate_at": "キャッシュの index 番目の合法手を、行優先の並びで返す" },
  "処理": ["合法フラグを先頭から数え、index 番目のマスを返す（盤面の再計算はしない）"],
  "引数": {
    "player": "手を打つ側",
    "index": "0 以上 candidate_count 未満の番号"
  },
  "戻り値": { "move": "合法手のマス" },
  "副作用": "なし",
  "補足": ["index が範囲外の時の動作は未定義。呼び出し側が candidate_count で確かめる"]
}
*/
Position IncrementalBoard::candidate_at(Player player, std::size_t index) const noexcept {
    const auto& flags = legal_[player_index(player)];
    std::size_t seen = 0;
    for (std::size_t cell = 0; cell < size_ * size_; ++cell) {
        if (flags[cell] == 0) {
            continue;
        }
        if (seen == index) {
            return Position{cell / size_, cell % size_};
        }
        ++seen;
    }
    // 呼び出し側が範囲を確かめている前提。見つからない時は先頭を返す
    return Position{};
}

/*
{
  "責務": { "collect_candidates": "キャッシュの合法手を、呼び出し側の固定長バッファへ一度の走査で写す（割り当てなし）" },
  "処理": [
    "合法フラグを行優先に1回だけ走査し、立っているマスを buffer.moves へ順に書く",
    "書いた個数を buffer.count に入れる"
  ],
  "引数": {
    "player": "手を打つ側",
    "buffer": "結果を受け取る固定長バッファ（呼び出し前の内容は無視する）"
  },
  "戻り値": { "count": "書いた合法手の数（buffer.count と同じ）" },
  "副作用": { "buffer": "内容を上書きする。盤面・キャッシュは変えない" },
  "補足": [
    "candidate_at を index ごとに呼ぶより走査が1回で済む",
    "heap を確保しないので、探索の内側で呼んでよい"
  ]
}
*/
std::size_t IncrementalBoard::collect_candidates(Player player, CandidateBuffer& buffer) const noexcept {
    const auto& flags = legal_[player_index(player)];
    const std::size_t cell_count = size_ * size_;
    std::size_t count = 0;
    // 行優先の1回の走査で、合法なマスを固定長配列へ並べる
    for (std::size_t cell = 0; cell < cell_count; ++cell) {
        if (flags[cell] != 0) {
            buffer.moves[count] = static_cast<std::uint8_t>(cell);
            ++count;
        }
    }
    buffer.count = count;
    return count;
}

/*
{
  "責務": { "is_legal": "キャッシュを使って、指定の側がマスに打てるかを返す" },
  "引数": {
    "position": "調べるマス",
    "player": "手を打つ側"
  },
  "戻り値": { "legal": "打てれば true" },
  "副作用": "なし"
}
*/
bool IncrementalBoard::is_legal(Position position, Player player) const noexcept {
    if (position.row >= size_ || position.col >= size_) {
        return false;
    }
    return legal_[player_index(player)][position.row * size_ + position.col] != 0;
}

/*
{
  "責務": { "apply": "指定の側の着手を盤面に適用し、差分と合法手キャッシュを更新する" },
  "処理": [
    "マスが空で盤内かを確かめる",
    "8 方向の挟める石を固定長の配列に集める",
    "置いた石と裏返した石を書き換え、石数を差分で加減する",
    "取り消し用の差分を積み、変わったマスの周りのキャッシュを再計算する"
  ],
  "引数": {
    "position": "置くマス",
    "player": "置く側"
  },
  "戻り値": { "applied": "着手できた時 true。合法でなければ盤面は変えない" },
  "副作用": { "盤面・石数・キャッシュ・取り消しスタック・計測値": "着手に応じて更新する" },
  "エラー": {},
  "補足": ["合法性は rules::is_legal_move と同じ判定を使う"]
}
*/
bool IncrementalBoard::apply(Position position, Player player) noexcept {
    if (position.row >= size_ || position.col >= size_) {
        return false;
    }
    const std::size_t cell = position.row * size_ + position.col;
    if (cells_[cell] != Cell::Empty || undo_depth_ >= kMaxCells) {
        return false;
    }

    const Cell own = to_cell(player);
    const Cell enemy = to_cell(opponent(player));
    const int n = static_cast<int>(size_);
    const int row0 = static_cast<int>(position.row);
    const int col0 = static_cast<int>(position.col);

    // 裏返す石を方向ごとに集める。閉じなかった方向の候補は捨てる
    UndoRecord record{};
    record.cell = static_cast<std::uint8_t>(cell);
    record.mover = player;
    for (const auto& [dr, dc] : kDirections) {
        std::array<std::uint8_t, kMaxSize> run{};
        std::size_t run_length = 0;
        int r = row0 + dr;
        int c = col0 + dc;
        bool closed = false;
        while (r >= 0 && c >= 0 && r < n && c < n) {
            const std::size_t idx = static_cast<std::size_t>(r) * size_ + static_cast<std::size_t>(c);
            if (cells_[idx] == enemy) {
                run[run_length++] = static_cast<std::uint8_t>(idx);
            } else {
                closed = cells_[idx] == own && run_length > 0;
                break;
            }
            r += dr;
            c += dc;
        }
        if (closed) {
            for (std::size_t i = 0; i < run_length; ++i) {
                record.flips[record.flip_count++] = run[i];
            }
        }
    }

    if (record.flip_count == 0) {
        return false;
    }

    // 置いた石と裏返した石の変化を盤面と石数へ反映する
    cells_[cell] = own;
    --counts_[cell_index(Cell::Empty)];
    ++counts_[cell_index(own)];
    for (std::size_t i = 0; i < record.flip_count; ++i) {
        const std::size_t idx = record.flips[i];
        cells_[idx] = own;
        --counts_[cell_index(enemy)];
        ++counts_[cell_index(own)];
    }

    undo_[undo_depth_++] = record;
    ++counters_.applies;

    // 変わったマス（置いたマスと裏返したマス）の周りだけキャッシュを直す
    std::array<std::uint8_t, kMaxFlipsPerMove + 1> changed{};
    changed[0] = record.cell;
    for (std::size_t i = 0; i < record.flip_count; ++i) {
        changed[i + 1] = record.flips[i];
    }
    refresh_after_change(changed.data(), static_cast<std::size_t>(record.flip_count) + 1);
    return true;
}

/*
{
  "責務": { "undo": "直前の着手を取り消し、盤面と合法手キャッシュを元に戻す" },
  "処理": [
    "取り消し用の差分を1つ取り出す",
    "置いた石を空に戻し、裏返した石を相手の色へ戻す",
    "変わったマスの周りのキャッシュを再計算する"
  ],
  "戻り値": { "undone": "取り消せた時 true。取り消す手が無ければ false" },
  "副作用": { "盤面・石数・キャッシュ・取り消しスタック・計測値": "取り消しに応じて更新する" }
}
*/
bool IncrementalBoard::undo() noexcept {
    if (undo_depth_ == 0) {
        return false;
    }
    const UndoRecord record = undo_[--undo_depth_];
    const Cell own = to_cell(record.mover);
    const Cell enemy = to_cell(opponent(record.mover));

    // 置いた石を空に戻し、裏返した石を相手の色へ戻す
    cells_[record.cell] = Cell::Empty;
    --counts_[cell_index(own)];
    ++counts_[cell_index(Cell::Empty)];
    for (std::size_t i = 0; i < record.flip_count; ++i) {
        const std::size_t idx = record.flips[i];
        cells_[idx] = enemy;
        --counts_[cell_index(own)];
        ++counts_[cell_index(enemy)];
    }

    ++counters_.undos;

    std::array<std::uint8_t, kMaxFlipsPerMove + 1> changed{};
    changed[0] = record.cell;
    for (std::size_t i = 0; i < record.flip_count; ++i) {
        changed[i + 1] = record.flips[i];
    }
    refresh_after_change(changed.data(), static_cast<std::size_t>(record.flip_count) + 1);
    return true;
}

/*
{
  "責務": { "choose_min_opp_mobility": "1手読みで、着手後の相手の合法手数が最も少ない候補を選ぶ（direct think path）" },
  "処理": [
    "手番側の候補を先に写し取る（盤面の変化で並びが変わらないようにする）",
    "候補を1つずつ打って相手の合法手数を読み、取り消す",
    "相手の合法手数が最小の候補を選ぶ。同数なら行優先で先に並ぶ手"
  ],
  "引数": { "player": "手を打つ側" },
  "戻り値": { "choice": "選ばれた手。候補が無い時は found が偽" },
  "副作用": { "盤面・キャッシュ・計測値": "一時的に試し打ちするが、呼び出し後は元に戻る" },
  "補足": ["学習済みの値は使わない。mobility::move_mobility の opp_mobility_after と同じ値で比べる"]
}
*/
DirectChoice IncrementalBoard::choose_min_opp_mobility(Player player) noexcept {
    DirectChoice choice{};
    const Player opp = opponent(player);

    // 候補を固定長バッファへ一度の走査で写し取り、試し打ちで並びが動かないようにする
    CandidateBuffer moves{};
    const std::size_t move_count = collect_candidates(player, moves);

    for (std::size_t i = 0; i < move_count; ++i) {
        const std::size_t cell = moves.moves[i];
        const Position move{cell / size_, cell % size_};
        // 候補は合法なので apply は必ず成功する
        if (!apply(move, player)) {
            continue;
        }
        const std::size_t opp_mobility = candidate_count(opp);
        undo();
        if (!choice.found || opp_mobility < choice.opp_mobility_after) {
            choice.found = true;
            choice.move = move;
            choice.opp_mobility_after = opp_mobility;
        }
    }
    return choice;
}

/*
{
  "責務": { "load": "Board の内容を差分盤面へ読み込み、石数と合法手キャッシュを全て求め直す" },
  "処理": ["盤面の一辺を確かめ、マスと石数を写す", "両側の合法手をマスごとに求め、数を数える"],
  "引数": { "board": "読み込む盤面" },
  "副作用": { "保持領域": "全マスの状態・石数・キャッシュを上書きする" },
  "エラー": { "invalid_argument": "盤面の一辺が 10 を超える" }
}
*/
void IncrementalBoard::load(const Board& board) {
    if (board.size() > kMaxSize) {
        throw std::invalid_argument("hyper_fast: 盤面の一辺が上限を超えています");
    }
    size_ = static_cast<std::uint8_t>(board.size());
    counts_ = {};
    undo_depth_ = 0;
    for (auto& flags : legal_) {
        flags = {};
    }
    legal_count_ = {};

    for (std::size_t row = 0; row < size_; ++row) {
        for (std::size_t col = 0; col < size_; ++col) {
            const Cell cell = board.at(Position{row, col});
            cells_[row * size_ + col] = cell;
            ++counts_[cell_index(cell)];
        }
    }
    // 全マスの合法フラグを求め、数を数える
    for (std::size_t cell = 0; cell < size_ * size_; ++cell) {
        for (Player player : {Player::Black, Player::White}) {
            set_legal(player_index(player), cell, compute_legal(cell, player));
        }
    }
}

/*
{
  "責務": { "set_legal": "マスの合法フラグを変え、合法手数を差分で合わせる" },
  "引数": {
    "player_index": "黒なら0、白なら1",
    "cell": "マスの添字",
    "legal": "新しい合法フラグ"
  },
  "副作用": { "legal_ と legal_count_": "値が変わる時だけ更新する" }
}
*/
void IncrementalBoard::set_legal(std::size_t player_index, std::size_t cell, bool legal) noexcept {
    const std::uint8_t value = legal ? 1 : 0;
    if (legal_[player_index][cell] == value) {
        return;
    }
    legal_[player_index][cell] = value;
    if (legal) {
        ++legal_count_[player_index];
    } else {
        --legal_count_[player_index];
    }
}

/*
{
  "責務": { "refresh_after_change": "変わったマスと、その直線上の空きマスの合法フラグを再計算する" },
  "処理": [
    "世代番号を進め、変わったマスを先に処理する（空なら再計算、埋まったら両側を偽にする）",
    "変わったマスから8方向へ盤端まで進み、通った空きマスを一度だけ再計算する"
  ],
  "引数": {
    "changed": "変わったマスの添字の配列（置いたマスと裏返したマス）",
    "changed_count": "changed の有効な個数"
  },
  "副作用": { "legal_・legal_count_・dirty_mark_・counters_": "再計算に応じて更新する" },
  "補足": [
    "マスの合法性は、そのマスから出る8方向の石にしか依らないため、直線上にないマスは再計算しなくてよい",
    "直線上の空きマスを多めに数えても結果は変わらない（安全側）"
  ]
}
*/
void IncrementalBoard::refresh_after_change(const std::uint8_t* changed, std::size_t changed_count) noexcept {
    // 世代番号を進める。0 に戻った時は印を全て消してから 1 から数え直す
    ++dirty_generation_;
    if (dirty_generation_ == 0) {
        dirty_mark_ = {};
        dirty_generation_ = 1;
    }

    const int n = static_cast<int>(size_);
    for (std::size_t k = 0; k < changed_count; ++k) {
        const std::size_t origin = changed[k];

        // 変わったマス自身：空なら打てるかを求め直し、埋まっていれば両側とも偽
        for (Player player : {Player::Black, Player::White}) {
            const bool empty = cells_[origin] == Cell::Empty;
            set_legal(player_index(player), origin, empty && compute_legal(origin, player));
        }

        // 変わったマスから8方向へ進み、通った空きマスを再計算する
        const int row0 = static_cast<int>(origin / size_);
        const int col0 = static_cast<int>(origin % size_);
        for (const auto& [dr, dc] : kDirections) {
            int r = row0 + dr;
            int c = col0 + dc;
            while (r >= 0 && c >= 0 && r < n && c < n) {
                const std::size_t cell = static_cast<std::size_t>(r) * size_ + static_cast<std::size_t>(c);
                if (cells_[cell] == Cell::Empty && dirty_mark_[cell] != dirty_generation_) {
                    dirty_mark_[cell] = dirty_generation_;
                    for (Player player : {Player::Black, Player::White}) {
                        set_legal(player_index(player), cell, compute_legal(cell, player));
                    }
                    ++counters_.dirty_refreshes;
                }
                r += dr;
                c += dc;
            }
        }
    }
}

/*
{
  "責務": { "compute_legal": "空きマスについて、指定の側が打てるかを盤面の配列から直接求める" },
  "処理": ["マスが空かを確かめる", "8方向について、相手の石が続いた後に自分の石があるかを見る"],
  "引数": {
    "cell": "マスの添字",
    "player": "手を打つ側"
  },
  "戻り値": { "legal": "打てれば true" },
  "副作用": "なし",
  "エラー": {},
  "補足": ["方向ごとの一時配列を作らない"]
}
*/
bool IncrementalBoard::compute_legal(std::size_t cell, Player player) const noexcept {
    if (cells_[cell] != Cell::Empty) {
        return false;
    }
    const Cell own = to_cell(player);
    const Cell enemy = to_cell(opponent(player));
    const int n = static_cast<int>(size_);
    const int row0 = static_cast<int>(cell / size_);
    const int col0 = static_cast<int>(cell % size_);

    for (const auto& [dr, dc] : kDirections) {
        int r = row0 + dr;
        int c = col0 + dc;
        std::size_t seen_enemy = 0;
        while (r >= 0 && c >= 0 && r < n && c < n) {
            const Cell state = cells_[static_cast<std::size_t>(r) * size_ + static_cast<std::size_t>(c)];
            if (state == enemy) {
                ++seen_enemy;
            } else {
                // 相手の石が1つ以上続いた後に自分の石で閉じれば挟める
                if (state == own && seen_enemy > 0) {
                    return true;
                }
                break;
            }
            r += dr;
            c += dc;
        }
    }
    return false;
}

/*
{
  "責務": { "make_playout": "決まった seed から、合法手をランダムに選んで進めた対局の手順を作る（benchmark と再現テストの fixture）" },
  "処理": [
    "初期配置から、seed で決まる擬似乱数で手番側の合法手を1つ選んで打つ",
    "手番側が打てない時は相手へ手番を渡す（パス）",
    "両側とも続けて打てない、または max_plies に達した時に止める"
  ],
  "引数": {
    "size": "盤面の一辺（IncrementalBoard の制約に従う）",
    "seed": "擬似乱数の種",
    "max_plies": "進める手数の上限"
  },
  "戻り値": { "steps": "打った手の順序。同じ引数には必ず同じ列を返す" },
  "副作用": "なし（引数のみから決まる）",
  "エラー": { "invalid_argument": "盤面の一辺が範囲外の時" },
  "補足": ["結果は benchmark と再現テストで同じ局面を使うための固定データになる"]
}
*/
std::vector<PlayoutStep> make_playout(std::size_t size, std::uint32_t seed, std::size_t max_plies) {
    IncrementalBoard board(size);
    std::vector<PlayoutStep> steps;
    steps.reserve(max_plies);

    // xorshift32。種が 0 だと全て 0 になるため、既定の値に置き換える
    std::uint32_t state = seed == 0 ? 0x9E3779B9u : seed;
    auto next = [&state]() {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    };

    Player side = Player::Black;
    bool previous_passed = false;
    while (steps.size() < max_plies) {
        const std::size_t count = board.candidate_count(side);
        if (count == 0) {
            // 両側とも続けて打てない時は終局
            if (previous_passed) {
                break;
            }
            previous_passed = true;
            side = opponent(side);
            continue;
        }
        const std::size_t index = next() % count;
        const Position move = board.candidate_at(side, index);
        board.apply(move, side);
        steps.push_back(PlayoutStep{side, move});
        previous_passed = false;
        side = opponent(side);
    }
    return steps;
}

}  // namespace kadoka::othello::hyper_fast
