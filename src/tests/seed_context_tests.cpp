#include <cstdint>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>

#include "kadoka_othello/seed_context.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 呼び出しが std::invalid_argument を投げるかを返す
template <typename Callable>
bool throws_invalid_argument(const Callable& callable) {
    try {
        callable();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

// 基準となる文脈。各テストはここから一部だけ変える
SeedContext base_context() {
    SeedContext context;
    context.root_seed = 42;
    context.game_id = "g1";
    context.ply = 3;
    context.component_id = "kadoka.random";
    context.purpose = std::string(kSeedPurposeMoveSelection);
    return context;
}

// 書式と導出値が版ごとに固定であることを確認する（golden vector）
void test_golden_vectors() {
    const SeedContext context = base_context();
    KADOKA_REQUIRE(serialize_seed_context(context) ==
                   "kadoka.seed.v1|derivation=1|root=42|game=2:g1|ply=3|"
                   "component=13:kadoka.random|candidate=-|worker=-|purpose=14:move_selection|");
    KADOKA_REQUIRE(derive_seed(context) == 18375019214766560110ULL);

    SeedContext with_indices = context;
    with_indices.candidate_index = 5;
    with_indices.worker_index = 2;
    KADOKA_REQUIRE(derive_seed(with_indices) == 2058891572067869014ULL);

    SeedContext minimal;
    minimal.component_id = "x";
    minimal.purpose = "random_ai";
    KADOKA_REQUIRE(serialize_seed_context(minimal) ==
                   "kadoka.seed.v1|derivation=1|root=0|game=0:|ply=0|"
                   "component=1:x|candidate=-|worker=-|purpose=9:random_ai|");
    KADOKA_REQUIRE(derive_seed(minimal) == 14645387274480444020ULL);
}

// 生成器の最初の値も固定であることを確認する（mt19937_64 は規格で固定）
void test_golden_rng_stream() {
    auto rng = make_seed_rng(base_context());
    KADOKA_REQUIRE(rng() == 6473547721619300810ULL);
}

// 同じ文脈からは常に同じ seed と同じ乱数列が得られることを確認する
void test_same_context_same_stream() {
    auto first = make_seed_rng(base_context());
    auto second = make_seed_rng(base_context());
    for (int i = 0; i < 16; ++i) {
        KADOKA_REQUIRE(first() == second());
    }
}

// 用途・部品・対局・手数・候補・root のどれが違っても seed が変わることを確認する（component independence）
void test_components_are_independent() {
    const std::uint64_t reference = derive_seed(base_context());

    SeedContext other = base_context();
    other.purpose = std::string(kSeedPurposeRollout);
    KADOKA_REQUIRE(derive_seed(other) != reference);

    other = base_context();
    other.component_id = "kadoka.other";
    KADOKA_REQUIRE(derive_seed(other) != reference);

    other = base_context();
    other.game_id = "g2";
    KADOKA_REQUIRE(derive_seed(other) != reference);

    other = base_context();
    other.ply = 4;
    KADOKA_REQUIRE(derive_seed(other) != reference);

    other = base_context();
    other.candidate_index = 0;
    KADOKA_REQUIRE(derive_seed(other) != reference);

    other = base_context();
    other.root_seed = 43;
    KADOKA_REQUIRE(derive_seed(other) != reference);

    // 用途が違えば同じ root でも乱数列が一致しないこと
    auto move_stream = make_seed_rng(base_context());
    SeedContext rollout = base_context();
    rollout.purpose = std::string(kSeedPurposeRollout);
    auto rollout_stream = make_seed_rng(rollout);
    KADOKA_REQUIRE(move_stream() != rollout_stream());
}

// 区切り文字を含む値が別の文脈と衝突しないことを確認する（長さ付きの書式）
void test_no_separator_collision() {
    SeedContext left = base_context();
    left.game_id = "a|ply=9";
    left.ply = 0;

    SeedContext right = base_context();
    right.game_id = "a";
    right.ply = 9;

    KADOKA_REQUIRE(serialize_seed_context(left) != serialize_seed_context(right));
    KADOKA_REQUIRE(derive_seed(left) != derive_seed(right));
}

// 任意指定の有無が区別されることを確認する（未指定と 0 は別の文脈）
void test_optional_indices_are_distinct() {
    SeedContext unset = base_context();
    SeedContext zero = base_context();
    zero.candidate_index = 0;
    KADOKA_REQUIRE(derive_seed(unset) != derive_seed(zero));
}

// 不正な文脈を例外にすることを確認する
void test_invalid_contexts_are_rejected() {
    SeedContext empty_purpose = base_context();
    empty_purpose.purpose.clear();
    KADOKA_REQUIRE(throws_invalid_argument([&] { derive_seed(empty_purpose); }));

    SeedContext empty_component = base_context();
    empty_component.component_id.clear();
    KADOKA_REQUIRE(throws_invalid_argument([&] { serialize_seed_context(empty_component); }));

    SeedContext future_version = base_context();
    future_version.derivation_version = 2;
    KADOKA_REQUIRE(throws_invalid_argument([&] { make_seed_rng(future_version); }));
}

// 候補順序の規約の名前が書式どおりであることを確認する
void test_candidate_order_name() {
    KADOKA_REQUIRE(candidate_order_name(CandidateOrderPolicy::MovePositionAscendingV1) ==
                   "move_position_ascending:v1");
}

}  // namespace

template <typename Callable>
void expect_throw_invalid(Callable&& callable) {
    bool rejected = false;
    try {
        callable();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

SeedContext replay_context() {
    SeedContext context;
    context.root_seed = 12345;
    context.game_id = "game-9";
    context.ply = 14;
    context.component_id = "search";
    context.candidate_index = 3;
    context.purpose = "replay-check";
    return context;
}

// 再現用の記録は、文脈と seed を読み直して同じ文脈に戻る（#455）
void test_replay_record_round_trips() {
    const SeedContext context = replay_context();
    const std::string text = seed_replay_json(context);
    const SeedContext back = parse_seed_replay_json(text);
    KADOKA_REQUIRE(derive_seed(back) == derive_seed(context));
    KADOKA_REQUIRE(back.root_seed == context.root_seed);
    KADOKA_REQUIRE(back.game_id == context.game_id);
    KADOKA_REQUIRE(back.candidate_index == context.candidate_index);
    KADOKA_REQUIRE(!back.worker_index.has_value());
}

// 文脈や記録された seed が書き換えられていたら、読み直しで拒否する（#455）
void test_replay_record_rejects_tampering() {
    const std::string text = seed_replay_json(replay_context());
    std::string other_root = text;
    other_root.replace(other_root.find("\"12345\""), 7, "\"12346\"");
    expect_throw_invalid([&] { static_cast<void>(parse_seed_replay_json(other_root)); });

    const std::string marker = "\"derived_seed\":\"";
    std::string forged = text;
    const std::size_t at = forged.find(marker) + marker.size();
    forged[at] = forged[at] == '1' ? '2' : '1';
    expect_throw_invalid([&] { static_cast<void>(parse_seed_replay_json(forged)); });

    expect_throw_invalid([&] { static_cast<void>(parse_seed_replay_json("[]")); });
}

// 決定的な実行では、ワーカーの割り当てに依らず同じ seed になる（#455）
void test_worker_independent_mode_ignores_worker_assignment() {
    SeedContext on_first = replay_context();
    on_first.worker_index = 0;
    SeedContext on_second = replay_context();
    on_second.worker_index = 3;
    // 通常の導出はワーカーで変わる
    KADOKA_REQUIRE(derive_seed(on_first) != derive_seed(on_second));
    // 決定的な導出は、ワーカーを外すので同じ
    KADOKA_REQUIRE(derive_seed(worker_independent_context(on_first)) ==
                   derive_seed(worker_independent_context(on_second)));
    // 外しても他の項目は変わらない
    KADOKA_REQUIRE(worker_independent_context(on_first).purpose == on_first.purpose);
    KADOKA_REQUIRE(!worker_independent_context(on_first).worker_index.has_value());
}

int main() {
    try {
        test_golden_vectors();
        test_golden_rng_stream();
        test_same_context_same_stream();
        test_components_are_independent();
        test_no_separator_collision();
        test_optional_indices_are_distinct();
        test_invalid_contexts_are_rejected();
        test_candidate_order_name();
        test_replay_record_round_trips();
        test_replay_record_rejects_tampering();
        test_worker_independent_mode_ignores_worker_assignment();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "seed context tests passed\n";
    return 0;
}
