#include <iostream>
#include <stdexcept>
#include <string>

#include "kadoka_othello/input_contract.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

InputContract sample_contract() {
    InputContract contract;
    contract.name = "kadoka.simple_learning.input.v1";
    contract.board_size = 10;
    contract.input_size = 200;
    contract.move_encoding = "kadoka.move.row_col.v1";
    contract.perspective = "side_to_move";
    return contract;
}

template <typename Callable>
void expect_invalid(Callable&& callable) {
    bool rejected = false;
    try {
        callable();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 同じ契約は同じ fingerprint になり、どのフィールドを変えても別の fingerprint になる（#406）
void test_fingerprint_follows_every_field() {
    const InputContract base = sample_contract();
    const std::string expected = input_contract_fingerprint(base);
    KADOKA_REQUIRE(expected.rfind("fnv1a64:", 0) == 0);
    KADOKA_REQUIRE(input_contract_fingerprint(sample_contract()) == expected);

    InputContract changed = base;
    changed.name = "kadoka.simple_learning.input.v2";
    KADOKA_REQUIRE(input_contract_fingerprint(changed) != expected);
    changed = base;
    changed.board_size = 8;
    KADOKA_REQUIRE(input_contract_fingerprint(changed) != expected);
    changed = base;
    changed.input_size = 201;
    KADOKA_REQUIRE(input_contract_fingerprint(changed) != expected);
    changed = base;
    changed.move_encoding = "kadoka.move.index.v1";
    KADOKA_REQUIRE(input_contract_fingerprint(changed) != expected);
    changed = base;
    changed.perspective = "black";
    KADOKA_REQUIRE(input_contract_fingerprint(changed) != expected);
}

// 不正な値は fingerprint も作らず拒否する
void test_invalid_contracts_are_rejected() {
    InputContract contract = sample_contract();
    contract.name.clear();
    expect_invalid([&] { static_cast<void>(input_contract_fingerprint(contract)); });
    contract = sample_contract();
    contract.board_size = 0;
    expect_invalid([&] { validate_input_contract(contract); });
    contract = sample_contract();
    contract.input_size = 0;
    expect_invalid([&] { validate_input_contract(contract); });
    contract = sample_contract();
    contract.move_encoding.clear();
    expect_invalid([&] { validate_input_contract(contract); });
    contract = sample_contract();
    contract.perspective = "red";
    expect_invalid([&] { validate_input_contract(contract); });
}

// 学習時と実行時が同じなら通し、違うフィールドがあれば拒否する（drift の防止）
void test_runtime_drift_is_rejected() {
    const InputContract trained = sample_contract();
    check_input_contract_compatible(trained, sample_contract());

    InputContract runtime = sample_contract();
    runtime.board_size = 8;
    expect_invalid([&] { check_input_contract_compatible(trained, runtime); });
    runtime = sample_contract();
    runtime.input_size = 199;
    expect_invalid([&] { check_input_contract_compatible(trained, runtime); });
    runtime = sample_contract();
    runtime.move_encoding = "kadoka.move.index.v1";
    expect_invalid([&] { check_input_contract_compatible(trained, runtime); });
    runtime = sample_contract();
    runtime.perspective = "white";
    expect_invalid([&] { check_input_contract_compatible(trained, runtime); });
    runtime = sample_contract();
    runtime.name = "other.input";
    expect_invalid([&] { check_input_contract_compatible(trained, runtime); });
}

}  // namespace

int main() {
    try {
        test_fingerprint_follows_every_field();
        test_invalid_contracts_are_rejected();
        test_runtime_drift_is_rejected();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "input contract tests: OK\n";
    return 0;
}
