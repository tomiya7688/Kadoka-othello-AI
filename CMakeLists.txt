cmake_minimum_required(VERSION 3.20)

project(KadokaOthelloAI LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(KADOKA_BUILD_AI_CREATOR "Build AI Creator support library and executable" ON)

find_package(Python3 COMPONENTS Interpreter REQUIRED)
find_package(Threads REQUIRED)

add_custom_target(kadoka_rule_check
    COMMAND
        ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/tools/kadoka_rule_checker/script/kadoka_rule_checker.py
        ${CMAKE_CURRENT_SOURCE_DIR}
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    COMMENT "Checking Kadoka coding rules"
    VERBATIM
)

# Runtime-only library used by games, headless execution and packaged AIs.
# Keep Creator analysis/conversion/import code out of this target so hot-path
# binaries do not carry development-tool dependencies.
add_library(kadoka_othello_runtime
    src/board.cpp
    src/rules.cpp
    src/game.cpp
    src/state.cpp
    src/score_value.cpp
    src/search_budget.cpp
    src/time_control.cpp
    src/position_identity.cpp
    src/kadoka_othello/canonical_family.cpp
    src/kadoka_othello/pure_tree.cpp
    src/kadoka_othello/pure_tree_ai.cpp
    src/kadoka_othello/pure_tree_gate.cpp
    src/kadoka_othello/tuned_tree.cpp
    src/kadoka_othello/tuned_tree_gate.cpp
    src/kadoka_othello/mcgs.cpp
    src/kadoka_othello/batched_search.cpp
    src/kadoka_othello/family_split.cpp
    src/kadoka_othello/symmetry_augmentation.cpp
    src/seed_context.cpp
    src/capability.cpp
    src/json_reader.cpp
    src/artifact_adapters.cpp
    src/input_contract.cpp
    src/move_encoding.cpp
    src/metric_registry.cpp
    src/promotion_transaction.cpp
    src/ai_instance_lifecycle.cpp
    src/config_layers.cpp
    src/ai_match_factory.cpp
    src/opening_set.cpp
    src/data_roles.cpp
    src/promotion_gate.cpp
    src/full_engine.cpp
    src/artifact_registry.cpp
    src/league_resolution.cpp
    src/artifact_generation.cpp
    src/core_state.cpp
    src/game_record.cpp
    src/kadoka_othello/json_escape.cpp
    src/ai.cpp
    src/playout.cpp
    src/pure_monte_carlo.cpp
    src/gumbel_allocation.cpp
    src/selective_allocation.cpp
    src/model_descriptor.cpp
    src/script_evaluator.cpp
    src/kadoka_othello/process_launcher.cpp
    src/native_in_process_evaluator.cpp
    src/evaluator_ai.cpp
    src/external_ai_session.cpp
    official/src/obake_kadoka_evaluator.cpp
    official/src/obake_kadoka_model.cpp
    official/src/obake_kadoka.cpp
    official/src/obake_maru_model.cpp
    official/src/obake_maru.cpp
    src/package.cpp
    src/artifact_fingerprint.cpp
    src/artifact_envelope.cpp
    src/diagnostic_envelope.cpp
    src/model_pack_manifest.cpp
    src/model_pack_catalog.cpp
    src/model_pack_verify.cpp
    src/model_pack_store.cpp
    src/model_pack_runtime.cpp
    src/model_pack_benchmark.cpp
    src/model_pack_view.cpp
    src/advanced_candidate.cpp
    src/sha256.cpp
    src/control_profile.cpp
    src/character_band.cpp
    src/presentation.cpp
    src/turn_state.cpp
    src/presentation_motion.cpp
    src/presentation_flip.cpp
    src/presentation_settings.cpp
    src/package_loader.cpp
    src/headless.cpp
    src/kadoka_othello/slime_memory.cpp
    src/kadoka_othello/slime_recall.cpp
    src/kadoka_othello/opening_book.cpp
    src/kadoka_othello/defensive_regression_gate.cpp
    src/kadoka_othello/custom_opening_book.cpp
    src/kadoka_othello/custom_book_session.cpp
    src/kadoka_othello/custom_opening_seed.cpp
    src/kadoka_othello/candidate_score_bundle.cpp
    src/kadoka_othello/book_proposal.cpp
    src/kadoka_othello/fixed_response_candidate.cpp
    src/kadoka_othello/fallback_recipe.cpp
    src/kadoka_othello/frontier_sampler.cpp
    src/kadoka_othello/book_promotion_gate.cpp
    src/kadoka_othello/opening_bundle.cpp
    src/kadoka_othello/opening_generation.cpp
    src/kadoka_othello/opening_cycle.cpp
    src/kadoka_othello/phase_profile.cpp
    src/kadoka_othello/time_allocation.cpp
    src/kadoka_othello/manual_tuning_record.cpp
    src/kadoka_othello/midgame_evaluator.cpp
    src/kadoka_othello/empty_region.cpp
    src/kadoka_othello/parity_evaluator.cpp
    src/kadoka_othello/mobility_features.cpp
    src/kadoka_othello/hyper_fast_runtime.cpp
    src/kadoka_othello/edge_corner_evaluator.cpp
    src/kadoka_othello/tempo_disc_evaluator.cpp
    src/kadoka_othello/late_evaluator.cpp
    src/kadoka_othello/stable_evaluator.cpp
    src/kadoka_othello/evaluator_core.cpp
    src/kadoka_othello/evaluator_features.cpp
    src/kadoka_othello/handwritten_evaluator.cpp
    src/kadoka_othello/feature_ablation.cpp
    src/kadoka_othello/candidate_randomizer.cpp
    src/kadoka_othello/move_ranker.cpp
    src/kadoka_othello/dan_diagnostics.cpp
    src/kadoka_othello/dan_fixture.cpp
    src/kadoka_othello/dan_strength_gate.cpp
    src/kadoka_othello/fast_profile_gate.cpp
    src/kadoka_othello/kadoka_best_promotion_gate.cpp
    src/kadoka_othello/randomizer_promotion_gate.cpp
    src/kadoka_othello/midgame_ablation.cpp
    src/kadoka_othello/slime_experience.cpp
    src/kadoka_othello/slime_curriculum.cpp
    src/kadoka_othello/slime_benchmark.cpp
    src/kadoka_othello/slime_ai.cpp
    src/kadoka_othello/pgn_import.cpp
    src/kadoka_othello/holdout_eval.cpp
    src/kadoka_othello/bitboard_exact.cpp
    src/kadoka_othello/exact_solver.cpp
    src/kadoka_othello/benchmark_corpus.cpp
    src/kadoka_othello/hot_path_benchmark.cpp
    src/kadoka_othello/hot_path_latency.cpp
    src/kadoka_othello/move_ordering.cpp
    src/kadoka_othello/strong_search.cpp
    src/kadoka_othello/search_core.cpp
    src/kadoka_othello/candidate_verification.cpp
    src/kadoka_othello/search_ablation.cpp
    src/kadoka_othello/multi_probcut.cpp
    src/kadoka_othello/zobrist.cpp
    src/kadoka_othello/transposition_table.cpp
    src/misere/features.cpp
    src/misere/selfplay.cpp
    src/misere/learner.cpp
    src/misere/search.cpp
    src/misere/runtime.cpp
    src/misere/strength.cpp
    src/misere/dataset_recipe.cpp
    src/simple_learning/mlp10.cpp
    src/simple_learning/artifact.cpp
    src/simple_learning/training.cpp
    src/simple_learning/trainer.cpp
    src/simple_learning/path_heads.cpp
    src/simple_learning/state_representation.cpp
    src/simple_learning/path_history.cpp
    src/simple_learning/training_variant.cpp
    src/simple_learning/path_variant_gate.cpp
    src/simple_learning/runtime.cpp
    src/simple_learning/simple_learning_ai.cpp
    src/simple_learning/klent.cpp
)

add_dependencies(kadoka_othello_runtime kadoka_rule_check)

target_include_directories(kadoka_othello_runtime
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/official/src
)

target_compile_features(kadoka_othello_runtime PUBLIC cxx_std_17)
target_link_libraries(kadoka_othello_runtime PUBLIC Threads::Threads)
if(CMAKE_DL_LIBS)
    target_link_libraries(kadoka_othello_runtime PRIVATE ${CMAKE_DL_LIBS})
endif()

add_executable(kadoka_othello_headless
    src/tools/headless_main.cpp
)

target_link_libraries(kadoka_othello_headless
    PRIVATE
        kadoka_othello_runtime
)

add_executable(kadoka_headless_benchmark
    src/tools/headless_benchmark.cpp
)

target_link_libraries(kadoka_headless_benchmark
    PRIVATE
        kadoka_othello_runtime
)

# League orchestration is intentionally outside the runtime library. It uses the
# same packaged AI/headless path without becoming a dependency of game binaries.
add_library(kadoka_othello_league_support
    src/glicko2.cpp
    src/kadoka_othello/strength_calibration.cpp
    src/league.cpp
    src/league_registry.cpp
    src/league_scheduler.cpp
    src/league_metrics.cpp
    src/league_regression.cpp
    src/regression_10x10.cpp
    src/promotion.cpp
)

target_link_libraries(kadoka_othello_league_support
    PUBLIC
        kadoka_othello_runtime
)

target_compile_features(kadoka_othello_league_support PUBLIC cxx_std_17)

add_executable(kadoka_ai_league
    src/tools/ai_league_main.cpp
)

target_link_libraries(kadoka_ai_league
    PRIVATE
        kadoka_othello_league_support
)

# 10x10 の 4 family の regression suite を実行し、結果 artifact を書く（#317）
add_executable(kadoka_regression_10x10
    src/tools/regression_10x10_main.cpp
)

target_link_libraries(kadoka_regression_10x10
    PRIVATE
        kadoka_othello_league_support
)

# スライムAI の自己対局で、記憶の経路長と想起時間の分布を集計する（#309）
add_executable(kadoka_slime_selfplay
    src/tools/slime_selfplay_main.cpp
)

target_link_libraries(kadoka_slime_selfplay
    PRIVATE
        kadoka_othello_runtime
)

# スライムの記憶の専用 benchmark を JSON で書き出す（#146）
add_executable(kadoka_slime_benchmark
    src/tools/slime_benchmark_main.cpp
)

target_link_libraries(kadoka_slime_benchmark
    PRIVATE
        kadoka_othello_runtime
)

# AI Creator is optional by design. Runtime/headless must remain buildable when
# Creator support is disabled so the development path cannot become a runtime dependency.
if(KADOKA_BUILD_AI_CREATOR)
    add_library(kadoka_othello_creator_support
        src/ai_creator.cpp
        src/package_import.cpp
        src/model_data.cpp
        src/conversion.cpp
        src/dataset_pool.cpp
        src/confidence.cpp
        src/calibration_eval.cpp
        src/risk_calibration.cpp
        src/defensive_selection.cpp
        src/pessimistic_search.cpp
        src/relabel.cpp
        src/relabel_exact_solver.cpp
        src/relabel_serialization.cpp
        src/relabel_dataset_adapter.cpp
        src/teacher_label.cpp
        src/teacher_label_dataset.cpp
        src/kadoka_othello/weak_solved_import.cpp
        src/kadoka_othello/training_sample.cpp
        src/kadoka_othello/distill_target.cpp
        src/kadoka_othello/defensive_label.cpp
        src/kadoka_othello/defensive_label_export.cpp
        src/kadoka_othello/defensive_board_features.cpp
        src/kadoka_othello/defensive_model.cpp
        src/kadoka_othello/blame_assignment.cpp
        src/kadoka_othello/candidate_coverage.cpp
        src/kadoka_othello/hard_negative.cpp
        src/kadoka_othello/family_label_merge.cpp
        src/kadoka_othello/relabel_checkpoint.cpp
        src/kadoka_othello/relabel_checkpoint_file.cpp
        src/kadoka_othello/position_source.cpp
        src/kadoka_othello/engine_pool.cpp
        src/kadoka_othello/external_engine_adapter.cpp
        src/kadoka_othello/relabel_planner.cpp
        src/kadoka_othello/hard_example_loop.cpp
        src/kadoka_othello/exact_handoff.cpp
        src/kadoka_othello/tree_exact_bridge.cpp
        src/kadoka_othello/relabel_record_schema.cpp
    )

    target_include_directories(kadoka_othello_creator_support
        PUBLIC
            ${CMAKE_CURRENT_SOURCE_DIR}/src
    )

    target_compile_features(kadoka_othello_creator_support PUBLIC cxx_std_17)

    target_link_libraries(kadoka_othello_creator_support
        PUBLIC
            kadoka_othello_runtime
    )

    add_executable(kadoka_othello_ai_creator
        src/tools/ai_creator_main.cpp
    )

    target_link_libraries(kadoka_othello_ai_creator
        PRIVATE
            kadoka_othello_creator_support
    )

    add_executable(kadoka_dataset_tool
        src/tools/dataset_tool_main.cpp
    )

    target_link_libraries(kadoka_dataset_tool
        PRIVATE
            kadoka_othello_creator_support
    )

    add_executable(kadoka_relabel_tool
        src/tools/relabel_tool_main.cpp
    )

    target_link_libraries(kadoka_relabel_tool
        PRIVATE
            kadoka_othello_creator_support
    )
endif()

add_executable(kadoka_pgn_import_tool
    src/tools/pgn_import_tool.cpp
)

target_link_libraries(kadoka_pgn_import_tool
    PRIVATE
        kadoka_othello_runtime
)

add_executable(kadoka_holdout_extract_tool
    src/tools/holdout_extract_tool.cpp
)

# 6x6 初期局面などの完全読みを手動で実測するツール（CTest には入れない）
add_executable(kadoka_bitboard_exact_tool
    src/tools/bitboard_exact_tool.cpp
)

target_link_libraries(kadoka_bitboard_exact_tool
    PRIVATE
        kadoka_othello_runtime
)

target_link_libraries(kadoka_holdout_extract_tool
    PRIVATE
        kadoka_othello_runtime
)

add_executable(kadoka_script_evaluator_probe
    src/tools/script_evaluator_probe.cpp
)

target_link_libraries(kadoka_script_evaluator_probe
    PRIVATE
        kadoka_othello_runtime
)

add_executable(kadoka_script_evaluator_benchmark
    src/tools/script_evaluator_benchmark.cpp
)

target_link_libraries(kadoka_script_evaluator_benchmark
    PRIVATE
        kadoka_othello_runtime
)

# Reference implementation for runtime=native_process.
add_executable(kadoka_native_evaluator_sample
    samples/script_evaluator/native_evaluator.cpp
)

# Reference implementation for runtime=native_in_process.
add_library(kadoka_in_process_evaluator_sample SHARED
    samples/script_evaluator/in_process_evaluator.cpp
)

target_include_directories(kadoka_in_process_evaluator_sample
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_compile_features(kadoka_in_process_evaluator_sample PUBLIC cxx_std_17)

# Generate runnable evaluator configs in the build tree so no platform-specific
# executable/DLL/SO path needs to be committed to the source tree. Include the
# build configuration in the output path for Visual Studio and other multi-config generators.
file(GENERATE
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/python_evaluator.json"
    CONTENT "{\n  \"format\": \"kadoka.script_evaluator.v1\",\n  \"runtime\": \"python_process\",\n  \"script\": \"${CMAKE_CURRENT_SOURCE_DIR}/samples/script_evaluator/evaluator.py\",\n  \"executable\": \"${Python3_EXECUTABLE}\"\n}\n"
)

file(GENERATE
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/native_process_evaluator.json"
    CONTENT "{\n  \"format\": \"kadoka.script_evaluator.v1\",\n  \"runtime\": \"native_process\",\n  \"program\": \"$<TARGET_FILE:kadoka_native_evaluator_sample>\"\n}\n"
)

file(GENERATE
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/in_process_evaluator.json"
    CONTENT "{\n  \"format\": \"kadoka.script_evaluator.v1\",\n  \"runtime\": \"native_in_process\",\n  \"library\": \"$<TARGET_FILE:kadoka_in_process_evaluator_sample>\",\n  \"symbol\": \"kadoka_script_evaluator_v1\"\n}\n"
)

# A real native package backed by the in-process evaluator. Headless and AI Creator
# load this package through the same package/model path used by distributable AIs.
file(GENERATE
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/evaluator_ai_model.json"
    CONTENT "{\n  \"format\": \"kadoka.model.v1\",\n  \"model_id\": \"kadoka.sample.evaluator_ai.model\",\n  \"model_kind\": \"evaluator_ai_demo\",\n  \"engine\": \"kadoka.evaluator_ai.v1\",\n  \"assets\": [\n    {\n      \"id\": \"evaluator\",\n      \"type\": \"kadoka.script_evaluator.v1\",\n      \"path\": \"in_process_evaluator.json\",\n      \"required\": true\n    }\n  ]\n}\n"
)

file(GENERATE
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/evaluator_ai_manifest.json"
    CONTENT "{\n  \"id\": \"kadoka.sample.evaluator_ai\",\n  \"name\": \"Kadoka Evaluator AI Sample\",\n  \"version\": \"0.1.0\",\n  \"protocol_version\": 1,\n  \"board_sizes\": [6, 8, 10],\n  \"interface\": \"native\",\n  \"entry\": \"builtin:kadoka.evaluator_ai\",\n  \"model\": \"evaluator_ai_model.json\",\n  \"capabilities\": [\"move\", \"inspection\"]\n}\n"
)

include(CTest)

if(BUILD_TESTING)
    add_executable(kadoka_othello_core_tests
        src/tests/core_tests.cpp
    )

    target_link_libraries(kadoka_othello_core_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_othello_core_tests
        COMMAND kadoka_othello_core_tests
    )

    add_executable(kadoka_process_launcher_tests
        src/tests/process_launcher_tests.cpp
    )

    target_link_libraries(kadoka_process_launcher_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_process_launcher_tests
        COMMAND kadoka_process_launcher_tests
    )

    add_executable(kadoka_script_evaluator_lifecycle_tests
        src/tests/script_evaluator_lifecycle_tests.cpp
    )

    target_link_libraries(kadoka_script_evaluator_lifecycle_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_script_evaluator_lifecycle_tests
        COMMAND kadoka_script_evaluator_lifecycle_tests
    )

    add_executable(kadoka_model_pack_store_tests
        src/tests/model_pack_store_tests.cpp
    )

    target_link_libraries(kadoka_model_pack_store_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_model_pack_store_tests
        COMMAND kadoka_model_pack_store_tests
    )

    add_executable(kadoka_model_pack_runtime_tests
        src/tests/model_pack_runtime_tests.cpp
    )

    target_link_libraries(kadoka_model_pack_runtime_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_model_pack_runtime_tests
        COMMAND kadoka_model_pack_runtime_tests
    )

    add_executable(kadoka_model_pack_benchmark_tests
        src/tests/model_pack_benchmark_tests.cpp
    )

    target_link_libraries(kadoka_model_pack_benchmark_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_model_pack_benchmark_tests
        COMMAND kadoka_model_pack_benchmark_tests
    )

    add_executable(kadoka_model_pack_view_tests
        src/tests/model_pack_view_tests.cpp
    )

    target_link_libraries(kadoka_model_pack_view_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_model_pack_view_tests
        COMMAND kadoka_model_pack_view_tests
    )

    add_executable(kadoka_advanced_candidate_tests
        src/tests/advanced_candidate_tests.cpp
    )

    target_link_libraries(kadoka_advanced_candidate_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_advanced_candidate_tests
        COMMAND kadoka_advanced_candidate_tests
    )

    # think() 経路の確保回数の計測（#387）。operator new の差し替えはこの実行ファイルだけに置く
    add_executable(kadoka_think_allocation_tests
        src/tests/think_allocation_tests.cpp
    )

    target_link_libraries(kadoka_think_allocation_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_think_allocation_tests
        COMMAND kadoka_think_allocation_tests
    )

    # Advanced model pack の release ツールの自己検査と、標準ソースに重みが無いことの検査（#342）
    add_test(
        NAME model_pack_release_selftest
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/model_pack_release.py selftest
    )

    add_test(
        NAME model_pack_standard_source_has_no_weights
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/model_pack_release.py check-source --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    # Windows の既定の出力文字コードは cp1252 のため、日本語の表示を UTF-8 に揃える（POSIX には影響しない）
    if(WIN32)
        set_tests_properties(model_pack_release_selftest model_pack_standard_source_has_no_weights
            PROPERTIES ENVIRONMENT "PYTHONUTF8=1;PYTHONIOENCODING=utf-8")
    endif()

    add_executable(kadoka_model_pack_catalog_tests
        src/tests/model_pack_catalog_tests.cpp
    )

    target_link_libraries(kadoka_model_pack_catalog_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_model_pack_catalog_tests
        COMMAND kadoka_model_pack_catalog_tests
    )

    add_executable(kadoka_capability_tests
        src/tests/capability_tests.cpp
    )

    target_link_libraries(kadoka_capability_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_capability_tests
        COMMAND kadoka_capability_tests
    )

    add_executable(kadoka_json_escape_tests
        src/tests/json_escape_tests.cpp
    )

    target_link_libraries(kadoka_json_escape_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_json_escape_tests
        COMMAND kadoka_json_escape_tests
    )

    add_executable(kadoka_artifact_generation_tests
        src/tests/artifact_generation_tests.cpp
    )

    target_link_libraries(kadoka_artifact_generation_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_artifact_generation_tests
        COMMAND kadoka_artifact_generation_tests
    )

    add_executable(kadoka_artifact_registry_tests
        src/tests/artifact_registry_tests.cpp
    )

    target_link_libraries(kadoka_artifact_registry_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_artifact_registry_tests
        COMMAND kadoka_artifact_registry_tests
    )

    add_executable(kadoka_legal_move_parity_tests
        src/tests/legal_move_parity_tests.cpp
    )

    target_link_libraries(kadoka_legal_move_parity_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_legal_move_parity_tests
        COMMAND kadoka_legal_move_parity_tests
    )

    add_executable(kadoka_full_engine_tests
        src/tests/full_engine_tests.cpp
    )

    target_link_libraries(kadoka_full_engine_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_full_engine_tests
        COMMAND kadoka_full_engine_tests
    )

    add_executable(kadoka_promotion_gate_tests
        src/tests/promotion_gate_tests.cpp
    )

    target_link_libraries(kadoka_promotion_gate_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_promotion_gate_tests
        COMMAND kadoka_promotion_gate_tests
    )

    # 昇格プロファイルの閾値検証（NaN/Inf による昇格判定の迂回を防ぐ）
    add_executable(kadoka_promotion_profile_tests
        src/tests/promotion_profile_tests.cpp
    )

    target_link_libraries(kadoka_promotion_profile_tests
        PRIVATE
            kadoka_othello_league_support
    )

    add_test(
        NAME kadoka_promotion_profile_tests
        COMMAND kadoka_promotion_profile_tests
    )

    # 昇格判定の信頼区間（有限標本で幅 0 に退化しない Wilson score interval・#40）
    add_executable(kadoka_promotion_confidence_tests
        src/tests/promotion_confidence_tests.cpp
    )

    target_link_libraries(kadoka_promotion_confidence_tests
        PRIVATE
            kadoka_othello_league_support
    )

    add_test(
        NAME kadoka_promotion_confidence_tests
        COMMAND kadoka_promotion_confidence_tests
    )

    # 世代と League の役割の整合性（Champion/Candidate で同じ participant を共有させない・#42）
    add_executable(kadoka_promotion_generation_tests
        src/tests/promotion_generation_tests.cpp
    )

    target_link_libraries(kadoka_promotion_generation_tests
        PRIVATE
            kadoka_othello_league_support
    )

    add_test(
        NAME kadoka_promotion_generation_tests
        COMMAND kadoka_promotion_generation_tests
            "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/random/manifest.json"
    )

    # Champion / Candidate 昇格の自動評価を CLI（kadoka_ai_league promotion-run）から一度通す（Issue #39）。
    # 各 case は専用の League Registry を作り直してから、昇格・棄却の結果を標準出力の promoted= で確かめる。
    # participant_id は manifest の内容と seed から決まる fingerprint なので、registry-add の seed（9301〜9304）に対応する値を直接使う。
    set(kadoka_promotion_cli_out_promote "${CMAKE_CURRENT_BINARY_DIR}/promotion_cli_promote")
    set(kadoka_promotion_cli_out_reject "${CMAKE_CURRENT_BINARY_DIR}/promotion_cli_reject")
    set(kadoka_promotion_cli_out_multi "${CMAKE_CURRENT_BINARY_DIR}/promotion_cli_multi")
    set(kadoka_promotion_cli_random "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/random/manifest.json")
    set(kadoka_promotion_cli_maru "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/obake_maru/manifest.json")
    set(kadoka_promotion_cli_slime "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/slime/manifest.json")
    add_test(
        NAME kadoka_promotion_cli_promote_reset
        COMMAND ${CMAKE_COMMAND} -E rm -rf "${kadoka_promotion_cli_out_promote}"
    )
    add_test(
        NAME kadoka_promotion_cli_promote_make_dir
        COMMAND ${CMAKE_COMMAND} -E make_directory "${kadoka_promotion_cli_out_promote}"
    )
    add_test(
        NAME kadoka_promotion_cli_promote_add_champion
        COMMAND kadoka_ai_league registry-add "${kadoka_promotion_cli_out_promote}/promote-registry.jsonl"
            standard 6 9301 - champion-random "${kadoka_promotion_cli_random}"
    )
    add_test(
        NAME kadoka_promotion_cli_promote_add_candidate
        COMMAND kadoka_ai_league registry-add "${kadoka_promotion_cli_out_promote}/promote-registry.jsonl"
            standard 6 9301 - candidate-slime "${kadoka_promotion_cli_slime}"
    )
    # Candidate（slime）は Champion（random）に対して、閾値を CLI で下げた場合に昇格する（既定の閾値では同程度の強さの組は通らない）
    add_test(
        NAME kadoka_promotion_cli_promote
        COMMAND kadoka_ai_league promotion-run "${kadoka_promotion_cli_out_promote}/promote-registry.jsonl"
            kadoka.random@0.1.0:b6:s9301:h7d30aacfffa87f59 kadoka.slime@0.1.0:b6:s9301:h6570d90c49cf1f9b 100 9400 "${kadoka_promotion_cli_out_promote}/promote-decision.json" --reproducible --min-score-rate 0.5 --min-confidence-lower 0.4
    )
    set_tests_properties(kadoka_promotion_cli_promote PROPERTIES PASS_REGULAR_EXPRESSION "promoted=true")
    add_test(
        NAME kadoka_promotion_cli_reject_reset
        COMMAND ${CMAKE_COMMAND} -E rm -rf "${kadoka_promotion_cli_out_reject}/reject"
    )
    add_test(
        NAME kadoka_promotion_cli_reject_make_dir
        COMMAND ${CMAKE_COMMAND} -E make_directory "${kadoka_promotion_cli_out_reject}/reject"
    )
    add_test(
        NAME kadoka_promotion_cli_reject_add_champion
        COMMAND kadoka_ai_league registry-add "${kadoka_promotion_cli_out_reject}/reject/registry.jsonl"
            standard 6 9303 - champion-maru "${kadoka_promotion_cli_maru}"
    )
    add_test(
        NAME kadoka_promotion_cli_reject_add_candidate
        COMMAND kadoka_ai_league registry-add "${kadoka_promotion_cli_out_reject}/reject/registry.jsonl"
            standard 6 9304 - candidate-random "${kadoka_promotion_cli_random}"
    )
    # 弱い Candidate（random）は強い Champion（maru）に対して棄却される
    add_test(
        NAME kadoka_promotion_cli_reject
        COMMAND kadoka_ai_league promotion-run "${kadoka_promotion_cli_out_reject}/reject/registry.jsonl"
            kadoka.obake_maru@0.1.0:b6:s9303:hc811c93ce7ba03a3 kadoka.random@0.1.0:b6:s9304:h58775984171ca6bf 10 9401 "${kadoka_promotion_cli_out_reject}/reject/decision.json" --reproducible
    )
    set_tests_properties(kadoka_promotion_cli_reject PROPERTIES PASS_REGULAR_EXPRESSION "promoted=false")
    # 再現性が確認されていない Candidate は、既定の Profile で評価しても棄却される（fail closed）
    add_test(
        NAME kadoka_promotion_cli_unreproducible_reject
        COMMAND kadoka_ai_league promotion-run "${kadoka_promotion_cli_out_reject}/reject/registry.jsonl"
            kadoka.obake_maru@0.1.0:b6:s9303:hc811c93ce7ba03a3 kadoka.random@0.1.0:b6:s9304:h58775984171ca6bf 10 9402 -
    )
    set_tests_properties(kadoka_promotion_cli_unreproducible_reject PROPERTIES PASS_REGULAR_EXPRESSION "promoted=false")
    # 盤面サイズ 6・8・10 の三組を一つの Profile で評価し、盤面サイズごとの判定が一度に通ることを確かめる（#39）
    add_test(
        NAME kadoka_promotion_cli_multi_board_reset
        COMMAND ${CMAKE_COMMAND} -E rm -rf "${kadoka_promotion_cli_out_multi}/multi"
    )
    add_test(
        NAME kadoka_promotion_cli_multi_board_make_dir
        COMMAND ${CMAKE_COMMAND} -E make_directory "${kadoka_promotion_cli_out_multi}/multi"
    )
    add_test(
        NAME kadoka_promotion_cli_multi_board_add_champion_6
        COMMAND kadoka_ai_league registry-add "${kadoka_promotion_cli_out_multi}/multi/registry.jsonl"
            standard 6 9321 - champion-random-6 "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/random/manifest.json"
    )
    add_test(
        NAME kadoka_promotion_cli_multi_board_add_candidate_6
        COMMAND kadoka_ai_league registry-add "${kadoka_promotion_cli_out_multi}/multi/registry.jsonl"
            standard 6 9322 - candidate-slime-6 "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/slime/manifest.json"
    )
    add_test(
        NAME kadoka_promotion_cli_multi_board_add_champion_8
        COMMAND kadoka_ai_league registry-add "${kadoka_promotion_cli_out_multi}/multi/registry.jsonl"
            standard 8 9321 - champion-random-8 "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/random/manifest.json"
    )
    add_test(
        NAME kadoka_promotion_cli_multi_board_add_candidate_8
        COMMAND kadoka_ai_league registry-add "${kadoka_promotion_cli_out_multi}/multi/registry.jsonl"
            standard 8 9322 - candidate-slime-8 "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/slime/manifest.json"
    )
    add_test(
        NAME kadoka_promotion_cli_multi_board_add_champion_10
        COMMAND kadoka_ai_league registry-add "${kadoka_promotion_cli_out_multi}/multi/registry.jsonl"
            standard 10 9321 - champion-random-10 "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/random/manifest.json"
    )
    add_test(
        NAME kadoka_promotion_cli_multi_board_add_candidate_10
        COMMAND kadoka_ai_league registry-add "${kadoka_promotion_cli_out_multi}/multi/registry.jsonl"
            standard 10 9322 - candidate-slime-10 "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/slime/manifest.json"
    )
    add_test(
        NAME kadoka_promotion_cli_multi_board
        COMMAND kadoka_ai_league promotion-run "${kadoka_promotion_cli_out_multi}/multi/registry.jsonl"
            kadoka.random@0.1.0:b6:s9321:h738e1586968215bd,kadoka.random@0.1.0:b8:s9321:h4585f63af4ed9ca1,kadoka.random@0.1.0:b10:s9321:hbccde4ea640dd2dd
            kadoka.slime@0.1.0:b6:s9322:h60e4770fb90eeee4,kadoka.slime@0.1.0:b8:s9322:hba593767c031dd04,kadoka.slime@0.1.0:b10:s9322:h12ea4fc601d43710
            5 9400 "${kadoka_promotion_cli_out_multi}/multi/decision.json" --reproducible --min-score-rate 0.5 --min-confidence-lower 0.4
    )
    set_tests_properties(kadoka_promotion_cli_multi_board PROPERTIES PASS_REGULAR_EXPRESSION "promoted=(true|false) decision_id=")
    set_tests_properties(kadoka_promotion_cli_multi_board_add_champion_6 PROPERTIES DEPENDS kadoka_promotion_cli_multi_board_make_dir)
    set_tests_properties(kadoka_promotion_cli_promote_add_candidate PROPERTIES DEPENDS kadoka_promotion_cli_promote_add_champion)
    set_tests_properties(kadoka_promotion_cli_promote PROPERTIES DEPENDS "kadoka_promotion_cli_promote_add_candidate;kadoka_promotion_cli_promote_make_dir")
    set_tests_properties(kadoka_promotion_cli_reject PROPERTIES DEPENDS "kadoka_promotion_cli_reject_add_candidate;kadoka_promotion_cli_reject_make_dir")
    set_tests_properties(kadoka_promotion_cli_unreproducible_reject PROPERTIES DEPENDS kadoka_promotion_cli_reject)
    # 出力ディレクトリを作る make_dir の後に、登録の追加を行う（単独実行でも順序が崩れないように）
    set_tests_properties(kadoka_promotion_cli_promote_add_champion PROPERTIES DEPENDS kadoka_promotion_cli_promote_make_dir)
    set_tests_properties(kadoka_promotion_cli_reject_add_champion PROPERTIES DEPENDS kadoka_promotion_cli_reject_make_dir)
    set_tests_properties(kadoka_promotion_cli_promote_make_dir PROPERTIES DEPENDS kadoka_promotion_cli_promote_reset)
    set_tests_properties(kadoka_promotion_cli_reject_make_dir PROPERTIES DEPENDS kadoka_promotion_cli_reject_reset)
    set_tests_properties(kadoka_promotion_cli_multi_board_make_dir PROPERTIES DEPENDS kadoka_promotion_cli_multi_board_reset)
    set_tests_properties(kadoka_promotion_cli_reject_add_candidate PROPERTIES DEPENDS kadoka_promotion_cli_reject_add_champion)
    set_tests_properties(kadoka_promotion_cli_multi_board_add_candidate_6 PROPERTIES DEPENDS kadoka_promotion_cli_multi_board_add_champion_6)
    set_tests_properties(kadoka_promotion_cli_multi_board_add_candidate_8 PROPERTIES DEPENDS kadoka_promotion_cli_multi_board_add_champion_8)
    set_tests_properties(kadoka_promotion_cli_multi_board_add_candidate_10 PROPERTIES DEPENDS kadoka_promotion_cli_multi_board_add_champion_10)
    set_tests_properties(kadoka_promotion_cli_multi_board PROPERTIES DEPENDS "kadoka_promotion_cli_multi_board_add_candidate_6;kadoka_promotion_cli_multi_board_add_candidate_8;kadoka_promotion_cli_multi_board_add_candidate_10")
    # 全件は同じ出力ディレクトリを消したり作ったりするため、並列実行（ctest -j）でも直列にする
    set_tests_properties(
        kadoka_promotion_cli_multi_board
        kadoka_promotion_cli_multi_board_add_candidate_10
        kadoka_promotion_cli_multi_board_add_candidate_6
        kadoka_promotion_cli_multi_board_add_candidate_8
        kadoka_promotion_cli_multi_board_add_champion_10
        kadoka_promotion_cli_multi_board_add_champion_6
        kadoka_promotion_cli_multi_board_add_champion_8
        kadoka_promotion_cli_multi_board_make_dir
        kadoka_promotion_cli_multi_board_reset
        kadoka_promotion_cli_promote
        kadoka_promotion_cli_promote_add_candidate
        kadoka_promotion_cli_promote_add_champion
        kadoka_promotion_cli_promote_make_dir
        kadoka_promotion_cli_promote_reset
        kadoka_promotion_cli_reject
        kadoka_promotion_cli_reject_add_candidate
        kadoka_promotion_cli_reject_add_champion
        kadoka_promotion_cli_reject_make_dir
        kadoka_promotion_cli_reject_reset
        kadoka_promotion_cli_unreproducible_reject
        PROPERTIES RESOURCE_LOCK kadoka_promotion_cli_out
    )
    set_tests_properties(kadoka_promotion_cli_multi_board_add_champion_8 PROPERTIES DEPENDS kadoka_promotion_cli_multi_board_make_dir)
    set_tests_properties(kadoka_promotion_cli_multi_board_add_champion_10 PROPERTIES DEPENDS kadoka_promotion_cli_multi_board_make_dir)

    add_executable(kadoka_benchmark_corpus_tests
        src/tests/benchmark_corpus_tests.cpp
    )

    target_link_libraries(kadoka_benchmark_corpus_tests
        PRIVATE
            kadoka_othello_runtime
    )

    target_compile_definitions(kadoka_benchmark_corpus_tests
        PRIVATE
            KADOKA_REPO_ROOT="${CMAKE_SOURCE_DIR}"
    )

    add_test(
        NAME kadoka_benchmark_corpus_tests
        COMMAND kadoka_benchmark_corpus_tests
    )

    add_executable(kadoka_benchmark_corpus_tool
        src/tools/benchmark_corpus_tool.cpp
    )

    target_link_libraries(kadoka_benchmark_corpus_tool
        PRIVATE
            kadoka_othello_runtime
    )

    add_executable(kadoka_data_roles_tests
        src/tests/data_roles_tests.cpp
    )

    target_link_libraries(kadoka_data_roles_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_data_roles_tests
        COMMAND kadoka_data_roles_tests
    )

    add_executable(kadoka_opening_set_tests
        src/tests/opening_set_tests.cpp
    )

    target_link_libraries(kadoka_opening_set_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_opening_set_tests
        COMMAND kadoka_opening_set_tests
    )

    add_executable(kadoka_ai_match_factory_tests
        src/tests/ai_match_factory_tests.cpp
    )

    target_link_libraries(kadoka_ai_match_factory_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_ai_match_factory_tests
        COMMAND kadoka_ai_match_factory_tests
    )

    add_executable(kadoka_config_layers_tests
        src/tests/config_layers_tests.cpp
    )

    target_link_libraries(kadoka_config_layers_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_config_layers_tests
        COMMAND kadoka_config_layers_tests
    )

    add_executable(kadoka_ai_instance_lifecycle_tests
        src/tests/ai_instance_lifecycle_tests.cpp
    )

    target_link_libraries(kadoka_ai_instance_lifecycle_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_ai_instance_lifecycle_tests
        COMMAND kadoka_ai_instance_lifecycle_tests
    )

    add_executable(kadoka_promotion_transaction_tests
        src/tests/promotion_transaction_tests.cpp
    )

    target_link_libraries(kadoka_promotion_transaction_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_promotion_transaction_tests
        COMMAND kadoka_promotion_transaction_tests
    )

    add_executable(kadoka_metric_registry_tests
        src/tests/metric_registry_tests.cpp
    )

    target_link_libraries(kadoka_metric_registry_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_metric_registry_tests
        COMMAND kadoka_metric_registry_tests
    )

    add_executable(kadoka_move_encoding_tests
        src/tests/move_encoding_tests.cpp
    )

    target_link_libraries(kadoka_move_encoding_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_move_encoding_tests
        COMMAND kadoka_move_encoding_tests
    )

    add_executable(kadoka_input_contract_tests
        src/tests/input_contract_tests.cpp
    )

    target_link_libraries(kadoka_input_contract_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_input_contract_tests
        COMMAND kadoka_input_contract_tests
    )

    add_executable(kadoka_artifact_envelope_tests
        src/tests/artifact_envelope_tests.cpp
    )

    target_link_libraries(kadoka_artifact_envelope_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_artifact_envelope_tests
        COMMAND kadoka_artifact_envelope_tests
    )

    add_executable(kadoka_diagnostic_envelope_tests
        src/tests/diagnostic_envelope_tests.cpp
    )

    target_link_libraries(kadoka_diagnostic_envelope_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_diagnostic_envelope_tests
        COMMAND kadoka_diagnostic_envelope_tests
    )

    add_executable(kadoka_package_manifest_tests
        src/tests/package_manifest_tests.cpp
    )

    target_link_libraries(kadoka_package_manifest_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_package_manifest_tests
        COMMAND kadoka_package_manifest_tests
    )

    add_executable(kadoka_artifact_adapter_tests
        src/tests/artifact_adapters_tests.cpp
    )

    target_link_libraries(kadoka_artifact_adapter_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_artifact_adapter_tests
        COMMAND kadoka_artifact_adapter_tests
    )

    add_executable(kadoka_seed_context_tests
        src/tests/seed_context_tests.cpp
    )

    target_link_libraries(kadoka_seed_context_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_seed_context_tests
        COMMAND kadoka_seed_context_tests
    )

    add_executable(kadoka_opening_book_tests
        src/tests/opening_book_tests.cpp
    )

    target_link_libraries(kadoka_opening_book_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_opening_book_tests
        COMMAND kadoka_opening_book_tests
    )

    add_executable(kadoka_phase_profile_tests
        src/tests/phase_profile_tests.cpp
    )

    target_link_libraries(kadoka_phase_profile_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_phase_profile_tests
        COMMAND kadoka_phase_profile_tests
    )

    add_executable(kadoka_manual_tuning_record_tests
        src/tests/manual_tuning_record_tests.cpp
    )

    target_link_libraries(kadoka_manual_tuning_record_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_manual_tuning_record_tests
        COMMAND kadoka_manual_tuning_record_tests
    )

    add_executable(kadoka_midgame_evaluator_tests
        src/tests/midgame_evaluator_tests.cpp
    )

    target_link_libraries(kadoka_midgame_evaluator_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_midgame_evaluator_tests
        COMMAND kadoka_midgame_evaluator_tests
    )

    add_executable(kadoka_mobility_features_tests
        src/tests/mobility_features_tests.cpp
    )

    target_link_libraries(kadoka_mobility_features_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_mobility_features_tests
        COMMAND kadoka_mobility_features_tests
    )

    add_executable(kadoka_hyper_fast_runtime_tests
        src/tests/hyper_fast_runtime_tests.cpp
    )

    target_link_libraries(kadoka_hyper_fast_runtime_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_hyper_fast_runtime_tests
        COMMAND kadoka_hyper_fast_runtime_tests
    )

    add_executable(kadoka_hot_path_benchmark_tool
        src/tools/hot_path_benchmark_tool.cpp
    )

    target_link_libraries(kadoka_hot_path_benchmark_tool
        PRIVATE
            kadoka_othello_runtime
    )

    add_executable(kadoka_hot_path_benchmark_tests
        src/tests/hot_path_benchmark_tests.cpp
    )

    target_link_libraries(kadoka_hot_path_benchmark_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_dependencies(kadoka_hot_path_benchmark_tests kadoka_hot_path_latency_tool)

    target_compile_definitions(kadoka_hot_path_benchmark_tests
        PRIVATE
            KADOKA_REPO_ROOT="${CMAKE_SOURCE_DIR}"
    )

    add_test(
        NAME kadoka_hot_path_benchmark_tests
        COMMAND kadoka_hot_path_benchmark_tests $<TARGET_FILE:kadoka_hot_path_benchmark_tool> $<TARGET_FILE:kadoka_hot_path_latency_tool>
    )

    add_executable(kadoka_hot_path_latency_tool
        src/tools/hot_path_latency_tool.cpp
    )

    target_link_libraries(kadoka_hot_path_latency_tool
        PRIVATE
            kadoka_othello_runtime
    )

    add_executable(kadoka_parity_evaluator_tests
        src/tests/parity_evaluator_tests.cpp
    )

    target_link_libraries(kadoka_parity_evaluator_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_parity_evaluator_tests
        COMMAND kadoka_parity_evaluator_tests
    )

    add_executable(kadoka_edge_corner_evaluator_tests
        src/tests/edge_corner_evaluator_tests.cpp
    )

    target_link_libraries(kadoka_edge_corner_evaluator_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_edge_corner_evaluator_tests
        COMMAND kadoka_edge_corner_evaluator_tests
    )

    add_executable(kadoka_tempo_disc_evaluator_tests
        src/tests/tempo_disc_evaluator_tests.cpp
    )

    target_link_libraries(kadoka_tempo_disc_evaluator_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_tempo_disc_evaluator_tests
        COMMAND kadoka_tempo_disc_evaluator_tests
    )

    add_executable(kadoka_late_evaluator_tests
        src/tests/late_evaluator_tests.cpp
    )

    target_link_libraries(kadoka_late_evaluator_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_late_evaluator_tests
        COMMAND kadoka_late_evaluator_tests
    )

    add_executable(kadoka_stable_evaluator_tests
        src/tests/stable_evaluator_tests.cpp
    )

    target_link_libraries(kadoka_stable_evaluator_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_stable_evaluator_tests
        COMMAND kadoka_stable_evaluator_tests
    )

    add_executable(kadoka_evaluator_features_tests
        src/tests/evaluator_features_tests.cpp
    )

    target_link_libraries(kadoka_evaluator_features_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_evaluator_features_tests
        COMMAND kadoka_evaluator_features_tests
    )

    add_executable(kadoka_evaluator_core_tests
        src/tests/evaluator_core_tests.cpp
    )

    target_link_libraries(kadoka_evaluator_core_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_evaluator_core_tests
        COMMAND kadoka_evaluator_core_tests
    )

    add_executable(kadoka_handwritten_evaluator_tests
        src/tests/handwritten_evaluator_tests.cpp
    )

    target_link_libraries(kadoka_handwritten_evaluator_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_handwritten_evaluator_tests
        COMMAND kadoka_handwritten_evaluator_tests
    )

    add_executable(kadoka_feature_ablation_tests
        src/tests/feature_ablation_tests.cpp
    )

    target_link_libraries(kadoka_feature_ablation_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_feature_ablation_tests
        COMMAND kadoka_feature_ablation_tests
    )

    # CI・定期実行から呼ぶ feature ablation の CLI（Issue #188）
    add_executable(kadoka_feature_ablation_tool
        src/tools/feature_ablation_tool.cpp
    )

    target_link_libraries(kadoka_feature_ablation_tool
        PRIVATE
            kadoka_othello_runtime
    )

    # 固定 baseline（Issue #94）との比較。保存した結果（合成の局面だけで作る）と今回の結果が一致することを確かめる
    add_test(
        NAME kadoka_feature_ablation_baseline
        COMMAND kadoka_feature_ablation_tool --compare ${CMAKE_CURRENT_SOURCE_DIR}/src/tests/fixtures/ablation/handcrafted_baseline.json
    )

    add_executable(kadoka_evaluator_feature_fixture_tests
        src/tests/evaluator_feature_fixture_tests.cpp
    )

    target_link_libraries(kadoka_evaluator_feature_fixture_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_evaluator_feature_fixture_tests
        COMMAND kadoka_evaluator_feature_fixture_tests
    )

    add_executable(kadoka_candidate_randomizer_tests
        src/tests/candidate_randomizer_tests.cpp
    )

    target_link_libraries(kadoka_candidate_randomizer_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_candidate_randomizer_tests
        COMMAND kadoka_candidate_randomizer_tests
    )

    # 強さ帯 profile の順序と Glicko-2 による校正。合成の勝敗だけで検査する（#107）
    add_executable(kadoka_strength_calibration_tests
        src/tests/strength_calibration_tests.cpp
    )

    target_link_libraries(kadoka_strength_calibration_tests
        PRIVATE
            kadoka_othello_runtime
            kadoka_othello_league_support
    )

    add_test(
        NAME kadoka_strength_calibration_tests
        COMMAND kadoka_strength_calibration_tests
    )

    # 候補手ランカー（learned move-ranker と uncertainty gating）。合成データだけで検査する（#165）
    add_executable(kadoka_move_ranker_tests
        src/tests/move_ranker_tests.cpp
    )

    target_link_libraries(kadoka_move_ranker_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_move_ranker_tests
        COMMAND kadoka_move_ranker_tests
    )

    # 有段者型 AI の診断と human-style fixture（#332）。fast は通常 CI、extended は拡張 CI
    add_executable(kadoka_dan_diagnostics_tests
        src/tests/dan_diagnostics_tests.cpp
    )

    target_compile_definitions(kadoka_dan_diagnostics_tests
        PRIVATE
            KADOKA_DAN_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/src/tests/fixtures/dan"
    )

    target_link_libraries(kadoka_dan_diagnostics_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_dan_diagnostics_fast
        COMMAND kadoka_dan_diagnostics_tests fast
    )

    add_test(
        NAME kadoka_dan_diagnostics_extended
        COMMAND kadoka_dan_diagnostics_tests extended
    )

    # 有段者型 AI の strength gate（#333）。判定規則と fixture の検査のみで、実対局は行わない
    add_executable(kadoka_dan_strength_gate_tests
        src/tests/dan_strength_gate_tests.cpp
    )

    target_link_libraries(kadoka_dan_strength_gate_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_dan_strength_gate_tests
        COMMAND kadoka_dan_strength_gate_tests
    )

    # fast profile の速度と強さの複合 gate（#100）。合成の計測値と合成の勝敗だけで検査し、実対局は行わない
    add_executable(kadoka_fast_profile_gate_tests
        src/tests/fast_profile_gate_tests.cpp
    )

    target_link_libraries(kadoka_fast_profile_gate_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_fast_profile_gate_tests
        COMMAND kadoka_fast_profile_gate_tests
    )

    # Kadoka Best の総合最強 promotion gate（#112）。合成の成績と合否だけで検査し、実対局は行わない
    add_executable(kadoka_best_promotion_gate_tests
        src/tests/kadoka_best_promotion_gate_tests.cpp
    )

    target_link_libraries(kadoka_best_promotion_gate_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_best_promotion_gate_tests
        COMMAND kadoka_best_promotion_gate_tests
    )

    # Randomizer AI の promotion gate（#108）。合成の勝敗と blunder 数だけで検査し、実対局は行わない
    add_executable(kadoka_randomizer_promotion_gate_tests
        src/tests/randomizer_promotion_gate_tests.cpp
    )

    target_link_libraries(kadoka_randomizer_promotion_gate_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_randomizer_promotion_gate_tests
        COMMAND kadoka_randomizer_promotion_gate_tests
    )

    # 中盤評価器の feature ablation と採否の判定（Issue #105）。合成局面だけを使い、実対局は行わない
    add_executable(kadoka_midgame_ablation_tests
        src/tests/midgame_ablation_tests.cpp
    )

    target_link_libraries(kadoka_midgame_ablation_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_midgame_ablation_tests
        COMMAND kadoka_midgame_ablation_tests
    )

    add_executable(kadoka_defensive_regression_gate_tests
        src/tests/defensive_regression_gate_tests.cpp
    )

    target_link_libraries(kadoka_defensive_regression_gate_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_defensive_regression_gate_tests
        COMMAND kadoka_defensive_regression_gate_tests
    )

    add_executable(kadoka_custom_opening_book_tests
        src/tests/custom_opening_book_tests.cpp
    )

    target_link_libraries(kadoka_custom_opening_book_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_custom_opening_book_tests
        COMMAND kadoka_custom_opening_book_tests
    )

    add_executable(kadoka_custom_book_session_tests
        src/tests/custom_book_session_tests.cpp
    )

    target_link_libraries(kadoka_custom_book_session_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_custom_book_session_tests
        COMMAND kadoka_custom_book_session_tests
    )

    add_executable(kadoka_custom_opening_seed_tests
        src/tests/custom_opening_seed_tests.cpp
    )

    target_link_libraries(kadoka_custom_opening_seed_tests
        PRIVATE
            kadoka_othello_runtime
    )

    target_compile_definitions(kadoka_custom_opening_seed_tests
        PRIVATE
            KADOKA_REPO_ROOT="${CMAKE_SOURCE_DIR}"
    )

    add_test(
        NAME kadoka_custom_opening_seed_tests
        COMMAND kadoka_custom_opening_seed_tests
    )

    add_executable(kadoka_candidate_score_bundle_tests
        src/tests/candidate_score_bundle_tests.cpp
    )

    target_link_libraries(kadoka_candidate_score_bundle_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_candidate_score_bundle_tests
        COMMAND kadoka_candidate_score_bundle_tests
    )

    add_executable(kadoka_book_proposal_tests
        src/tests/book_proposal_tests.cpp
    )

    target_link_libraries(kadoka_book_proposal_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_book_proposal_tests
        COMMAND kadoka_book_proposal_tests
    )

    add_executable(kadoka_fixed_response_candidate_tests
        src/tests/fixed_response_candidate_tests.cpp
    )

    target_link_libraries(kadoka_fixed_response_candidate_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_fixed_response_candidate_tests
        COMMAND kadoka_fixed_response_candidate_tests
    )

    add_executable(kadoka_fallback_recipe_tests
        src/tests/fallback_recipe_tests.cpp
    )

    target_link_libraries(kadoka_fallback_recipe_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_fallback_recipe_tests
        COMMAND kadoka_fallback_recipe_tests
    )

    add_executable(kadoka_frontier_sampler_tests
        src/tests/frontier_sampler_tests.cpp
    )

    target_link_libraries(kadoka_frontier_sampler_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_frontier_sampler_tests
        COMMAND kadoka_frontier_sampler_tests
    )

    add_executable(kadoka_book_promotion_gate_tests
        src/tests/book_promotion_gate_tests.cpp
    )

    target_link_libraries(kadoka_book_promotion_gate_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_book_promotion_gate_tests
        COMMAND kadoka_book_promotion_gate_tests
    )

    add_executable(kadoka_opening_bundle_tests
        src/tests/opening_bundle_tests.cpp
    )

    target_link_libraries(kadoka_opening_bundle_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_opening_bundle_tests
        COMMAND kadoka_opening_bundle_tests
    )

    add_executable(kadoka_opening_generation_tests
        src/tests/opening_generation_tests.cpp
    )

    target_link_libraries(kadoka_opening_generation_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_opening_generation_tests
        COMMAND kadoka_opening_generation_tests
    )

    add_executable(kadoka_opening_cycle_tests
        src/tests/opening_cycle_tests.cpp
    )

    target_link_libraries(kadoka_opening_cycle_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_opening_cycle_tests
        COMMAND kadoka_opening_cycle_tests
    )

    add_executable(kadoka_slime_memory_tests
        src/tests/slime_memory_tests.cpp
    )

    target_link_libraries(kadoka_slime_memory_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_slime_memory_tests
        COMMAND kadoka_slime_memory_tests
    )

    add_executable(kadoka_slime_curriculum_tests
        src/tests/slime_curriculum_tests.cpp
    )

    target_link_libraries(kadoka_slime_curriculum_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_slime_curriculum_tests
        COMMAND kadoka_slime_curriculum_tests
    )

    add_executable(kadoka_slime_benchmark_tests
        src/tests/slime_benchmark_tests.cpp
    )

    target_link_libraries(kadoka_slime_benchmark_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_slime_benchmark_tests
        COMMAND kadoka_slime_benchmark_tests
    )

    # 記憶の benchmark の JSON（#146）。同じ引数から同じ JSON になることを確かめる（2回の実行を比べる）
    set(kadoka_slime_benchmark_out "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>")
    add_test(
        NAME kadoka_slime_benchmark_first
        COMMAND kadoka_slime_benchmark 128 9201 64
            "${kadoka_slime_benchmark_out}/slime_benchmark_first.json"
    )
    add_test(
        NAME kadoka_slime_benchmark_second
        COMMAND kadoka_slime_benchmark 128 9201 64
            "${kadoka_slime_benchmark_out}/slime_benchmark_second.json"
    )
    add_test(
        NAME kadoka_slime_benchmark_reproducible
        COMMAND ${CMAKE_COMMAND} -E compare_files
            "${kadoka_slime_benchmark_out}/slime_benchmark_first.json"
            "${kadoka_slime_benchmark_out}/slime_benchmark_second.json"
    )
    set_tests_properties(kadoka_slime_benchmark_first PROPERTIES FIXTURES_SETUP "kadoka_slime_benchmark_first_fx")
    set_tests_properties(kadoka_slime_benchmark_second PROPERTIES FIXTURES_SETUP "kadoka_slime_benchmark_second_fx")
    set_tests_properties(kadoka_slime_benchmark_reproducible PROPERTIES FIXTURES_REQUIRED "kadoka_slime_benchmark_first_fx;kadoka_slime_benchmark_second_fx")

    # 自己対局の記憶分布（#309）。同じ入力から同じ集計になることを確かめる（2回の実行を比べる）
    set(kadoka_slime_selfplay_out "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>")
    add_test(
        NAME kadoka_slime_selfplay_first
        COMMAND kadoka_slime_selfplay 40 6 9101 256
            "${kadoka_slime_selfplay_out}/slime_selfplay_first.json"
    )
    add_test(
        NAME kadoka_slime_selfplay_second
        COMMAND kadoka_slime_selfplay 40 6 9101 256
            "${kadoka_slime_selfplay_out}/slime_selfplay_second.json"
    )
    add_test(
        NAME kadoka_slime_selfplay_reproducible
        COMMAND ${CMAKE_COMMAND} -E compare_files
            "${kadoka_slime_selfplay_out}/slime_selfplay_first.json"
            "${kadoka_slime_selfplay_out}/slime_selfplay_second.json"
    )
    set_tests_properties(kadoka_slime_selfplay_first PROPERTIES FIXTURES_SETUP "kadoka_slime_selfplay_first_fx")
    set_tests_properties(kadoka_slime_selfplay_second PROPERTIES FIXTURES_SETUP "kadoka_slime_selfplay_second_fx")
    set_tests_properties(kadoka_slime_selfplay_reproducible PROPERTIES FIXTURES_REQUIRED "kadoka_slime_selfplay_first_fx;kadoka_slime_selfplay_second_fx")

    # League の強さの artifact（#309）。Slime を Random・Obake と round robin で対局させ、集計と強さ帯の判定を fixture と照合する
    set(kadoka_slime_league_out "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/slime_league")
    set(kadoka_slime_league_registry "${kadoka_slime_league_out}/registry.jsonl")
    set(kadoka_slime_league_games "${kadoka_slime_league_out}/games.jsonl")
    set(kadoka_slime_league_summary "${kadoka_slime_league_out}/summary.json")
    set(kadoka_slime_band_artifact "${kadoka_slime_league_out}/strength-band-artifact.json")
    set(kadoka_slime_band_fixture "${CMAKE_CURRENT_SOURCE_DIR}/src/tests/fixtures/slime/strength-band-artifact-001.json")
    add_test(
        NAME kadoka_slime_league_reset
        COMMAND ${CMAKE_COMMAND} -E rm -rf "${kadoka_slime_league_out}"
    )
    add_test(
        NAME kadoka_slime_league_make_dir
        COMMAND ${CMAKE_COMMAND} -E make_directory "${kadoka_slime_league_out}"
    )
    add_test(
        NAME kadoka_slime_league_add_random
        COMMAND kadoka_ai_league registry-add "${kadoka_slime_league_registry}"
            standard 6 9201 - random-v1 "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/random/manifest.json"
    )
    add_test(
        NAME kadoka_slime_league_add_maru
        COMMAND kadoka_ai_league registry-add "${kadoka_slime_league_registry}"
            standard 6 9202 - maru-v1 "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/obake_maru/manifest.json"
    )
    add_test(
        NAME kadoka_slime_league_add_kadoka
        COMMAND kadoka_ai_league registry-add "${kadoka_slime_league_registry}"
            standard 6 9203 - kadoka-v1 "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/obake_kadoka/manifest.json"
    )
    add_test(
        NAME kadoka_slime_league_add_slime
        COMMAND kadoka_ai_league registry-add "${kadoka_slime_league_registry}"
            standard 6 9204 - slime-v1 "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/slime/manifest.json"
    )
    add_test(
        NAME kadoka_slime_league_run
        COMMAND kadoka_ai_league registry-run "${kadoka_slime_league_registry}"
            round_robin 6 100 9900 "${kadoka_slime_league_games}" - -
    )
    add_test(
        NAME kadoka_slime_league_summarize
        COMMAND kadoka_ai_league summarize "${kadoka_slime_league_games}" "${kadoka_slime_league_summary}"
    )
    # 思考時間を含む集計は実行ごとに変わるので、決定的な項目だけを artifact にして fixture と照合する
    add_test(
        NAME kadoka_slime_band_artifact
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_slime_band.py
            "${kadoka_slime_league_summary}" "${kadoka_slime_band_artifact}"
    )
    add_test(
        NAME kadoka_slime_band_matches_fixture
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tools/compare_text_files.py
            "${kadoka_slime_band_artifact}"
            "${kadoka_slime_band_fixture}"
    )
    set_tests_properties(kadoka_slime_league_make_dir PROPERTIES FIXTURES_REQUIRED "kadoka_slime_league_reset_fx")
    set_tests_properties(kadoka_slime_league_reset PROPERTIES FIXTURES_SETUP "kadoka_slime_league_reset_fx")
    set_tests_properties(kadoka_slime_league_make_dir PROPERTIES FIXTURES_SETUP "kadoka_slime_league_make_dir_fx")
    set_tests_properties(kadoka_slime_league_add_random PROPERTIES FIXTURES_REQUIRED "kadoka_slime_league_make_dir_fx")
    set_tests_properties(kadoka_slime_league_add_random PROPERTIES FIXTURES_SETUP "kadoka_slime_league_add_random_fx")
    set_tests_properties(kadoka_slime_league_add_maru PROPERTIES FIXTURES_REQUIRED "kadoka_slime_league_add_random_fx")
    set_tests_properties(kadoka_slime_league_add_maru PROPERTIES FIXTURES_SETUP "kadoka_slime_league_add_maru_fx")
    set_tests_properties(kadoka_slime_league_add_kadoka PROPERTIES FIXTURES_REQUIRED "kadoka_slime_league_add_maru_fx")
    set_tests_properties(kadoka_slime_league_add_kadoka PROPERTIES FIXTURES_SETUP "kadoka_slime_league_add_kadoka_fx")
    set_tests_properties(kadoka_slime_league_add_slime PROPERTIES FIXTURES_REQUIRED "kadoka_slime_league_add_kadoka_fx")
    set_tests_properties(kadoka_slime_league_add_slime PROPERTIES FIXTURES_SETUP "kadoka_slime_league_add_slime_fx")
    set_tests_properties(kadoka_slime_league_run PROPERTIES FIXTURES_REQUIRED "kadoka_slime_league_add_slime_fx")
    set_tests_properties(kadoka_slime_league_run PROPERTIES FIXTURES_SETUP "kadoka_slime_league_run_fx")
    set_tests_properties(kadoka_slime_league_summarize PROPERTIES FIXTURES_REQUIRED "kadoka_slime_league_run_fx")
    set_tests_properties(kadoka_slime_league_summarize PROPERTIES FIXTURES_SETUP "kadoka_slime_league_summarize_fx")
    set_tests_properties(kadoka_slime_band_artifact PROPERTIES FIXTURES_REQUIRED "kadoka_slime_league_summarize_fx")
    set_tests_properties(kadoka_slime_band_artifact PROPERTIES FIXTURES_SETUP "kadoka_slime_band_artifact_fx")
    set_tests_properties(kadoka_slime_band_matches_fixture PROPERTIES FIXTURES_REQUIRED "kadoka_slime_band_artifact_fx")

    add_executable(kadoka_pgn_import_tests
        src/tests/pgn_import_tests.cpp
    )

    target_link_libraries(kadoka_pgn_import_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_pgn_import_tests
        COMMAND kadoka_pgn_import_tests
    )

    add_executable(kadoka_holdout_eval_tests
        src/tests/holdout_eval_tests.cpp
    )

    target_link_libraries(kadoka_holdout_eval_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_holdout_eval_tests
        COMMAND kadoka_holdout_eval_tests
    )

    add_executable(kadoka_bitboard_exact_tests
        src/tests/bitboard_exact_tests.cpp
    )

    target_link_libraries(kadoka_bitboard_exact_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_bitboard_exact_tests
        COMMAND kadoka_bitboard_exact_tests
    )

    # サニタイザー付きビルドでは実行時間が通常の数倍になる（ASan CI で既定の 1500 秒を超えた）。
    # テストは削らず、この検査だけ上限を延ばす。通常ビルドの上限は変えない（#502）
    string(FIND "${CMAKE_CXX_FLAGS} ${CMAKE_EXE_LINKER_FLAGS}" "-fsanitize=" KADOKA_SANITIZER_POS)
    if(NOT KADOKA_SANITIZER_POS EQUAL -1)
        set_tests_properties(kadoka_bitboard_exact_tests PROPERTIES TIMEOUT 3000)
    endif()

    # 検証用 exact book と teacher dataset への取り込み（Issue #172）。教師ラベルの部品を使うので創作支援ライブラリに依存する
    add_executable(kadoka_weak_solved_import_tests
        src/tests/weak_solved_import_tests.cpp
    )

    target_link_libraries(kadoka_weak_solved_import_tests
        PRIVATE
            kadoka_othello_runtime
            kadoka_othello_creator_support
    )

    add_test(
        NAME kadoka_weak_solved_import_tests
        COMMAND kadoka_weak_solved_import_tests
    )

    add_executable(kadoka_exact_solver_tests
        src/tests/exact_solver_tests.cpp
    )

    target_link_libraries(kadoka_exact_solver_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_exact_solver_tests
        COMMAND kadoka_exact_solver_tests
    )

    add_executable(kadoka_random_ai_tests
        src/tests/random_ai_tests.cpp
    )

    target_link_libraries(kadoka_random_ai_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_random_ai_tests
        COMMAND kadoka_random_ai_tests
    )

    add_executable(kadoka_pure_monte_carlo_tests
        src/tests/pure_monte_carlo_tests.cpp
    )

    target_link_libraries(kadoka_pure_monte_carlo_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_pure_monte_carlo_tests
        COMMAND kadoka_pure_monte_carlo_tests
    )

    add_executable(kadoka_playout_tests
        src/tests/playout_tests.cpp
    )

    target_link_libraries(kadoka_playout_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_playout_tests
        COMMAND kadoka_playout_tests
    )

    add_executable(kadoka_random_uniformity_tests
        src/tests/random_uniformity_tests.cpp
    )

    target_link_libraries(kadoka_random_uniformity_tests
        PRIVATE
            kadoka_othello_runtime
    )

    target_compile_definitions(kadoka_random_uniformity_tests
        PRIVATE
            KADOKA_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    )

    add_test(
        NAME kadoka_random_uniformity_tests
        COMMAND kadoka_random_uniformity_tests
    )

    add_executable(kadoka_control_profile_tests
        src/tests/control_profile_tests.cpp
    )

    target_link_libraries(kadoka_control_profile_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_control_profile_tests
        COMMAND kadoka_control_profile_tests
    )

    add_executable(kadoka_character_band_tests
        src/tests/character_band_tests.cpp
    )

    target_link_libraries(kadoka_character_band_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_character_band_tests
        COMMAND kadoka_character_band_tests
    )

    add_executable(kadoka_presentation_tests
        src/tests/presentation_tests.cpp
    )

    target_link_libraries(kadoka_presentation_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_presentation_tests
        COMMAND kadoka_presentation_tests
    )

    add_executable(kadoka_obake_e2e_tests
        src/tests/obake_e2e_tests.cpp
    )

    target_link_libraries(kadoka_obake_e2e_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_obake_e2e_tests
        COMMAND kadoka_obake_e2e_tests
    )

    add_executable(kadoka_turn_state_tests
        src/tests/turn_state_tests.cpp
    )

    target_link_libraries(kadoka_turn_state_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_turn_state_tests
        COMMAND kadoka_turn_state_tests
    )

    add_executable(kadoka_presentation_motion_tests
        src/tests/presentation_motion_tests.cpp
    )

    target_link_libraries(kadoka_presentation_motion_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_presentation_motion_tests
        COMMAND kadoka_presentation_motion_tests
    )

    add_executable(kadoka_presentation_flip_tests
        src/tests/presentation_flip_tests.cpp
    )

    target_link_libraries(kadoka_presentation_flip_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_presentation_flip_tests
        COMMAND kadoka_presentation_flip_tests
    )

    add_executable(kadoka_presentation_settings_tests
        src/tests/presentation_settings_tests.cpp
    )

    target_link_libraries(kadoka_presentation_settings_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_presentation_settings_tests
        COMMAND kadoka_presentation_settings_tests
    )

    add_executable(kadoka_obake_maru_behavior_tests
        official/tests/obake_maru_behavior_tests.cpp
    )

    target_include_directories(kadoka_obake_maru_behavior_tests
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src/tests
    )

    target_link_libraries(kadoka_obake_maru_behavior_tests
        PRIVATE
            kadoka_othello_runtime
    )

    target_compile_definitions(kadoka_obake_maru_behavior_tests
        PRIVATE
            KADOKA_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    )

    add_test(
        NAME kadoka_obake_maru_behavior_tests
        COMMAND kadoka_obake_maru_behavior_tests
    )

    add_executable(kadoka_obake_kadoka_behavior_tests
        official/tests/obake_kadoka_behavior_tests.cpp
    )

    target_include_directories(kadoka_obake_kadoka_behavior_tests
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src/tests
    )

    target_link_libraries(kadoka_obake_kadoka_behavior_tests
        PRIVATE
            kadoka_othello_runtime
    )

    target_compile_definitions(kadoka_obake_kadoka_behavior_tests
        PRIVATE
            KADOKA_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    )

    add_test(
        NAME kadoka_obake_kadoka_behavior_tests
        COMMAND kadoka_obake_kadoka_behavior_tests
    )

    add_executable(kadoka_obake_maru_telemetry_tests
        official/tests/obake_maru_telemetry_tests.cpp
    )

    target_include_directories(kadoka_obake_maru_telemetry_tests
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src/tests
    )

    target_link_libraries(kadoka_obake_maru_telemetry_tests
        PRIVATE
            kadoka_othello_runtime
    )

    target_compile_definitions(kadoka_obake_maru_telemetry_tests
        PRIVATE
            KADOKA_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    )

    add_test(
        NAME kadoka_obake_maru_telemetry_tests
        COMMAND kadoka_obake_maru_telemetry_tests
    )

    add_executable(kadoka_obake_kadoka_telemetry_tests
        official/tests/obake_kadoka_telemetry_tests.cpp
    )

    target_include_directories(kadoka_obake_kadoka_telemetry_tests
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src/tests
    )

    target_link_libraries(kadoka_obake_kadoka_telemetry_tests
        PRIVATE
            kadoka_othello_runtime
    )

    target_compile_definitions(kadoka_obake_kadoka_telemetry_tests
        PRIVATE
            KADOKA_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    )

    add_test(
        NAME kadoka_obake_kadoka_telemetry_tests
        COMMAND kadoka_obake_kadoka_telemetry_tests
    )

    add_executable(kadoka_position_identity_tests
        src/tests/position_identity_tests.cpp
    )

    target_link_libraries(kadoka_position_identity_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_position_identity_tests
        COMMAND kadoka_position_identity_tests
    )

    add_executable(kadoka_pure_tree_tests
        src/tests/pure_tree_tests.cpp
    )

    target_link_libraries(kadoka_pure_tree_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_pure_tree_tests
        COMMAND kadoka_pure_tree_tests
    )

    add_executable(kadoka_pure_tree_ai_tests
        src/tests/pure_tree_ai_tests.cpp
    )

    target_link_libraries(kadoka_pure_tree_ai_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_pure_tree_ai_tests
        COMMAND kadoka_pure_tree_ai_tests
    )

    add_executable(kadoka_pure_tree_gate_tests
        src/tests/pure_tree_gate_tests.cpp
    )

    target_link_libraries(kadoka_pure_tree_gate_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_pure_tree_gate_tests
        COMMAND kadoka_pure_tree_gate_tests
    )

    add_executable(kadoka_tuned_tree_tests
        src/tests/tuned_tree_tests.cpp
    )

    target_link_libraries(kadoka_tuned_tree_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_tuned_tree_tests
        COMMAND kadoka_tuned_tree_tests
    )

    add_executable(kadoka_tuned_tree_gate_tests
        src/tests/tuned_tree_gate_tests.cpp
    )

    target_link_libraries(kadoka_tuned_tree_gate_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_tuned_tree_gate_tests
        COMMAND kadoka_tuned_tree_gate_tests
    )

    add_executable(kadoka_mcgs_tests
        src/tests/mcgs_tests.cpp
    )

    target_link_libraries(kadoka_mcgs_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_mcgs_tests
        COMMAND kadoka_mcgs_tests
    )

    add_executable(kadoka_batched_search_tests
        src/tests/batched_search_tests.cpp
    )

    target_link_libraries(kadoka_batched_search_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_batched_search_tests
        COMMAND kadoka_batched_search_tests
    )

    add_executable(kadoka_canonical_family_tests
        src/tests/canonical_family_tests.cpp
    )

    target_link_libraries(kadoka_canonical_family_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_canonical_family_tests
        COMMAND kadoka_canonical_family_tests
    )

    add_executable(kadoka_family_split_tests
        src/tests/family_split_tests.cpp
    )

    target_link_libraries(kadoka_family_split_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_family_split_tests
        COMMAND kadoka_family_split_tests
    )

    add_executable(kadoka_symmetry_augmentation_tests
        src/tests/symmetry_augmentation_tests.cpp
    )

    target_link_libraries(kadoka_symmetry_augmentation_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_symmetry_augmentation_tests
        COMMAND kadoka_symmetry_augmentation_tests
    )

    add_executable(kadoka_score_value_tests
        src/tests/score_value_tests.cpp
    )

    target_link_libraries(kadoka_score_value_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_score_value_tests
        COMMAND kadoka_score_value_tests
    )

    add_executable(kadoka_search_budget_tests
        src/tests/search_budget_tests.cpp
    )

    target_link_libraries(kadoka_search_budget_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_search_budget_tests
        COMMAND kadoka_search_budget_tests
    )

    add_executable(kadoka_transposition_table_tests
        src/tests/transposition_table_tests.cpp
    )

    target_link_libraries(kadoka_transposition_table_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_transposition_table_tests
        COMMAND kadoka_transposition_table_tests
    )

    # 校正済み Multi-ProbCut（#162）: 既定は無効で結果不変。有効でも合法手を返し、校正と監査が決定的
    add_executable(kadoka_multi_probcut_tests
        src/tests/multi_probcut_tests.cpp
    )

    target_link_libraries(kadoka_multi_probcut_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_multi_probcut_tests
        COMMAND kadoka_multi_probcut_tests
    )

    add_executable(kadoka_search_core_tests
        src/tests/search_core_tests.cpp
    )

    target_link_libraries(kadoka_search_core_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_search_core_tests
        COMMAND kadoka_search_core_tests
    )

    # 上位候補の verification lane（#160）: 浅い読みで並べた上位候補を深い PVS・NWS で読み直す
    add_executable(kadoka_candidate_verification_tests
        src/tests/candidate_verification_tests.cpp
    )

    target_link_libraries(kadoka_candidate_verification_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_candidate_verification_tests
        COMMAND kadoka_candidate_verification_tests
    )

    # 探索の回帰 suite（#186）: 固定の合成局面で探索どうしの一致・決定性・診断 schema を検査する
    add_executable(kadoka_search_regression_suite_tests
        src/tests/search_regression_suite_tests.cpp
    )

    target_link_libraries(kadoka_search_regression_suite_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_executable(kadoka_move_ordering_tests
        src/tests/move_ordering_tests.cpp
    )

    target_link_libraries(kadoka_move_ordering_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_executable(kadoka_search_ablation_tests
        src/tests/search_ablation_tests.cpp
    )

    target_link_libraries(kadoka_search_ablation_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_search_regression_suite_tests
        COMMAND kadoka_search_regression_suite_tests
    )

    add_test(
        NAME kadoka_move_ordering_tests
        COMMAND kadoka_move_ordering_tests
    )

    add_test(
        NAME kadoka_search_ablation_tests
        COMMAND kadoka_search_ablation_tests
    )

    add_executable(kadoka_search_ablation_tool
        src/tools/search_ablation_tool.cpp
    )

    target_link_libraries(kadoka_search_ablation_tool
        PRIVATE
            kadoka_othello_runtime
    )

    add_executable(kadoka_time_control_tests
        src/tests/time_control_tests.cpp
    )

    target_link_libraries(kadoka_time_control_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_time_control_tests
        COMMAND kadoka_time_control_tests
    )

    # Kadoka Best の時間 profile と計算資源の配分（#111）。実時間を測らず、決定的な配分と超過の検査だけを行う
    add_executable(kadoka_time_allocation_tests
        src/tests/time_allocation_tests.cpp
    )

    target_link_libraries(kadoka_time_allocation_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_time_allocation_tests
        COMMAND kadoka_time_allocation_tests
    )

    # CLI の数値引数（#53）。共通 helper の単体テストと、各 CLI の不正値の拒否を確かめる
    add_executable(kadoka_cli_number_tests
        src/tests/cli_number_tests.cpp
    )

    target_link_libraries(kadoka_cli_number_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_cli_number_tests
        COMMAND kadoka_cli_number_tests
    )

    # 不正な数値引数は、対局や計算の前に拒否メッセージを出す（abc・12junk・負数・nan・空）
    foreach(bad "abc" "12junk" "-1" "")
        string(MAKE_C_IDENTIFIER "${bad}" bad_id)
        add_test(
            NAME kadoka_headless_cli_number_rejects_games_${bad_id}
            COMMAND kadoka_othello_headless "${bad}" 8 - 1
        )
        set_tests_properties(kadoka_headless_cli_number_rejects_games_${bad_id} PROPERTIES
            PASS_REGULAR_EXPRESSION "invalid argument: games"
            FAIL_REGULAR_EXPRESSION "games=")
    endforeach()
    add_test(
        NAME kadoka_headless_cli_number_rejects_seed
        COMMAND kadoka_othello_headless 1 8 - -5
    )
    set_tests_properties(kadoka_headless_cli_number_rejects_seed PROPERTIES
        PASS_REGULAR_EXPRESSION "invalid argument: seed"
        FAIL_REGULAR_EXPRESSION "games=")
    add_test(
        NAME kadoka_headless_benchmark_rejects_games
        COMMAND kadoka_headless_benchmark 12junk 8 a b
    )
    set_tests_properties(kadoka_headless_benchmark_rejects_games PROPERTIES
        PASS_REGULAR_EXPRESSION "games: not an unsigned integer")
    add_test(
        NAME kadoka_league_cli_number_rejects_board
        COMMAND kadoka_ai_league registry-regress reg abc 1 - - -
    )
    set_tests_properties(kadoka_league_cli_number_rejects_board PROPERTIES
        PASS_REGULAR_EXPRESSION "board-size: not an unsigned integer")
    if(TARGET kadoka_relabel_tool)
        add_test(
            NAME kadoka_relabel_cli_number_rejects_budget
            COMMAND kadoka_relabel_tool b a c o - abc 1 1 1 all 1 1
        )
        set_tests_properties(kadoka_relabel_cli_number_rejects_budget PROPERTIES
            PASS_REGULAR_EXPRESSION "max-positions: not an unsigned integer")
        add_test(
            NAME kadoka_relabel_cli_number_rejects_nan_rating
            COMMAND kadoka_relabel_tool b a c o - 1 1 1 1 all 1 1 nan.json,nan
        )
        set_tests_properties(kadoka_relabel_cli_number_rejects_nan_rating PROPERTIES
            PASS_REGULAR_EXPRESSION "engine rating: must be finite")
    endif()

    # CLI の時間制御指定（argv[10]）の入口。正常系は対局まで走り、不正な指定は対局前に非 0 で終わる（#454）
    add_test(
        NAME kadoka_headless_cli_time_control_accepts
        COMMAND kadoka_othello_headless 1 8 - 1 - - - - player move=60000,policy=auto_move
    )
    set_tests_properties(kadoka_headless_cli_time_control_accepts PROPERTIES
        PASS_REGULAR_EXPRESSION "games=1")

    add_test(
        NAME kadoka_headless_cli_time_control_unlimited
        COMMAND kadoka_othello_headless 1 8 - 1 - - - - player -
    )
    set_tests_properties(kadoka_headless_cli_time_control_unlimited PROPERTIES
        PASS_REGULAR_EXPRESSION "games=1")

    foreach(spec "speed=5" "move=abc" "move=-5" "move=5,bank=5" "=5" "")
        string(MAKE_C_IDENTIFIER "${spec}" spec_id)
        add_test(
            NAME kadoka_headless_cli_time_control_rejects_${spec_id}
            COMMAND kadoka_othello_headless 1 8 - 1 - - - - player "${spec}"
        )
        set_tests_properties(kadoka_headless_cli_time_control_rejects_${spec_id} PROPERTIES
            PASS_REGULAR_EXPRESSION "invalid time control"
            FAIL_REGULAR_EXPRESSION "games=")
    endforeach()

    # マニフェストの time_control（#454）。正常な値は対局まで走り、不正な値は対局前に非 0 で終わる
    file(WRITE "${CMAKE_BINARY_DIR}/tc_manifest_ok.json"
        "{\"id\":\"kadoka.random\",\"name\":\"TC OK\",\"version\":\"0.1.0\",\"protocol_version\":1,\"board_sizes\":[6,8,10],\"interface\":\"native\",\"entry\":\"builtin:kadoka.random\",\"time_control\":{\"move_ms\":600000,\"on_timeout\":\"auto_move\"}}")
    file(WRITE "${CMAKE_BINARY_DIR}/tc_manifest_bad.json"
        "{\"id\":\"kadoka.random\",\"name\":\"TC BAD\",\"version\":\"0.1.0\",\"protocol_version\":1,\"board_sizes\":[6,8,10],\"interface\":\"native\",\"entry\":\"builtin:kadoka.random\",\"time_control\":{\"move_ms\":5,\"bank_ms\":5}}")
    add_test(
        NAME kadoka_headless_cli_manifest_time_control_accepts
        COMMAND kadoka_othello_headless 1 8 - 1 ${CMAKE_BINARY_DIR}/tc_manifest_ok.json ${CMAKE_BINARY_DIR}/tc_manifest_ok.json - - player -
    )
    set_tests_properties(kadoka_headless_cli_manifest_time_control_accepts PROPERTIES
        PASS_REGULAR_EXPRESSION "games=1")
    add_test(
        NAME kadoka_headless_cli_manifest_time_control_rejects
        COMMAND kadoka_othello_headless 1 8 - 1 ${CMAKE_BINARY_DIR}/tc_manifest_bad.json ${CMAKE_BINARY_DIR}/tc_manifest_ok.json - - player -
    )
    set_tests_properties(kadoka_headless_cli_manifest_time_control_rejects PROPERTIES
        PASS_REGULAR_EXPRESSION "time_control"
        FAIL_REGULAR_EXPRESSION "games=")

    add_executable(kadoka_headless_time_control_tests
        src/tests/headless_time_control_tests.cpp
    )

    target_link_libraries(kadoka_headless_time_control_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_headless_time_control_tests
        COMMAND kadoka_headless_time_control_tests
    )

    add_executable(kadoka_misere_variant_tests
        src/tests/misere_variant_tests.cpp
    )

    target_link_libraries(kadoka_misere_variant_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_misere_variant_tests
        COMMAND kadoka_misere_variant_tests
    )

    add_executable(kadoka_misere_ai_tests
        src/tests/misere_ai_tests.cpp
    )

    target_link_libraries(kadoka_misere_ai_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_misere_ai_tests
        COMMAND kadoka_misere_ai_tests
    )

    add_executable(kadoka_misere_dataset_recipe_tests
        src/tests/misere_dataset_recipe_tests.cpp
    )

    target_link_libraries(kadoka_misere_dataset_recipe_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_misere_dataset_recipe_tests
        COMMAND kadoka_misere_dataset_recipe_tests
    )

    add_executable(kadoka_simple_learning_mlp10_tests
        src/tests/simple_learning_mlp10_tests.cpp
    )

    target_link_libraries(kadoka_simple_learning_mlp10_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_simple_learning_mlp10_tests
        COMMAND kadoka_simple_learning_mlp10_tests
    )

    add_executable(kadoka_simple_learning_trainer_tests
        src/tests/simple_learning_trainer_tests.cpp
    )

    target_link_libraries(kadoka_simple_learning_trainer_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_simple_learning_trainer_tests
        COMMAND kadoka_simple_learning_trainer_tests
    )

    # KLENT 型 regularized self-play の目標方策・λ-return・joint 学習（Issue #171）。合成データだけを使う
    add_executable(kadoka_simple_learning_klent_tests
        src/tests/simple_learning_klent_tests.cpp
    )

    target_link_libraries(kadoka_simple_learning_klent_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_simple_learning_klent_tests
        COMMAND kadoka_simple_learning_klent_tests
    )

    # 転置局面の一致と Path 側 head の学習（#137）。合成データだけを使う
    add_executable(kadoka_simple_learning_path_head_tests
        src/tests/simple_learning_path_head_tests.cpp
    )

    target_link_libraries(kadoka_simple_learning_path_head_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_simple_learning_path_head_tests
        COMMAND kadoka_simple_learning_path_head_tests
    )

    # 経路の schema（PathHistory）・pass/ply・直列化・route identity（#249）。合成の局面だけを使う
    add_executable(kadoka_simple_learning_path_history_tests
        src/tests/simple_learning_path_history_tests.cpp
    )

    target_link_libraries(kadoka_simple_learning_path_history_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_simple_learning_path_history_tests
        COMMAND kadoka_simple_learning_path_history_tests
    )

    # position-only / history-aware の状態表現 I/F（#101・#250）。既存の入力を変えないことを確かめる
    add_executable(kadoka_simple_learning_state_representation_tests
        src/tests/simple_learning_state_representation_tests.cpp
    )

    target_link_libraries(kadoka_simple_learning_state_representation_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_simple_learning_state_representation_tests
        COMMAND kadoka_simple_learning_state_representation_tests
    )

    # 学習の入力の variant（position-only・last-N・route identity）の定義と入力次元（#102）
    add_executable(kadoka_simple_learning_training_variant_tests
        src/tests/simple_learning_training_variant_tests.cpp
    )

    target_link_libraries(kadoka_simple_learning_training_variant_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_simple_learning_training_variant_tests
        COMMAND kadoka_simple_learning_training_variant_tests
    )

    # path-history 系 variant の採否 gate（#103）。合成の実測値で判定規則を検査する
    add_executable(kadoka_simple_learning_path_variant_gate_tests
        src/tests/simple_learning_path_variant_gate_tests.cpp
    )

    target_link_libraries(kadoka_simple_learning_path_variant_gate_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_simple_learning_path_variant_gate_tests
        COMMAND kadoka_simple_learning_path_variant_gate_tests
    )

    # Simple Learning の推論 Runtime（#315）。package の manifest と model を読むため、ソースの場所を渡す
    add_executable(kadoka_simple_learning_runtime_tests
        src/tests/simple_learning_runtime_tests.cpp
    )

    target_link_libraries(kadoka_simple_learning_runtime_tests
        PRIVATE
            kadoka_othello_runtime
    )

    target_compile_definitions(kadoka_simple_learning_runtime_tests
        PRIVATE
            KADOKA_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    )

    add_test(
        NAME kadoka_simple_learning_runtime_tests
        COMMAND kadoka_simple_learning_runtime_tests
    )

    add_executable(kadoka_core_state_v2_tests
        src/tests/core_state_v2_tests.cpp
    )

    target_link_libraries(kadoka_core_state_v2_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_core_state_v2_tests
        COMMAND kadoka_core_state_v2_tests
    )

    add_executable(kadoka_ai_decision_tests
        src/tests/ai_decision_tests.cpp
    )

    target_link_libraries(kadoka_ai_decision_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_ai_decision_tests
        COMMAND kadoka_ai_decision_tests
    )

    add_executable(kadoka_game_record_tests
        src/tests/game_record_tests.cpp
    )

    target_link_libraries(kadoka_game_record_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_test(
        NAME kadoka_game_record_tests
        COMMAND kadoka_game_record_tests
    )

    add_test(
        NAME kadoka_game_record_headless_smoke
        COMMAND kadoka_othello_headless
            1
            6
            -
            1818
            -
            -
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/record_board_state.jsonl"
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/record_game_aux.jsonl"
    )

    add_executable(kadoka_othello_league_tests
        src/tests/league_tests.cpp
    )

    target_link_libraries(kadoka_othello_league_tests
        PRIVATE
            kadoka_othello_league_support
    )

    add_test(
        NAME kadoka_othello_league_tests
        COMMAND kadoka_othello_league_tests
            "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/random/manifest.json"
    )

    add_executable(kadoka_regression_10x10_tests
        src/tests/regression_10x10_tests.cpp
    )

    target_include_directories(kadoka_regression_10x10_tests
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src/tests
    )

    target_link_libraries(kadoka_regression_10x10_tests
        PRIVATE
            kadoka_othello_league_support
    )

    target_compile_definitions(kadoka_regression_10x10_tests
        PRIVATE
            KADOKA_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    )

    add_test(
        NAME kadoka_regression_10x10_tests
        COMMAND kadoka_regression_10x10_tests
    )

    add_test(
        NAME kadoka_ai_league_smoke
        COMMAND kadoka_ai_league
            6
            1
            4242
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/league_games.jsonl"
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/league_positions.jsonl"
            "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/random/manifest.json"
            "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/obake_kadoka/manifest.json"
    )

    # 集計の成果物（#196）は、同じ game log から同じバイト列になることを確かめる
    set(kadoka_league_summary_first "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/league_summary_first.json")
    set(kadoka_league_summary_second "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/league_summary_second.json")
    add_test(
        NAME kadoka_league_summary_first
        COMMAND kadoka_ai_league summarize
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/league_games.jsonl"
            "${kadoka_league_summary_first}"
    )
    add_test(
        NAME kadoka_league_summary_second
        COMMAND kadoka_ai_league summarize
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/league_games.jsonl"
            "${kadoka_league_summary_second}"
    )
    add_test(
        NAME kadoka_league_summary_reproducible
        COMMAND ${CMAKE_COMMAND} -E compare_files
            "${kadoka_league_summary_first}"
            "${kadoka_league_summary_second}"
    )
    set_tests_properties(kadoka_league_summary_first PROPERTIES FIXTURES_REQUIRED "kadoka_ai_league_smoke_fx")
    set_tests_properties(kadoka_league_summary_second PROPERTIES FIXTURES_REQUIRED "kadoka_ai_league_smoke_fx")
    set_tests_properties(kadoka_league_summary_reproducible PROPERTIES FIXTURES_REQUIRED "kadoka_league_summary_first_fx;kadoka_league_summary_second_fx")

    add_test(
        NAME kadoka_league_registry_reset
        COMMAND ${CMAKE_COMMAND} -E rm -f
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/league_registry.jsonl"
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/league_registry_games.jsonl"
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/league_registry_board.jsonl"
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/league_registry_aux.jsonl"
    )

    add_test(
        NAME kadoka_league_registry_add_champion
        COMMAND kadoka_ai_league
            registry-add
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/league_registry.jsonl"
            champion
            6
            9001
            champion-v1
            -
            "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/random/manifest.json"
    )

    add_test(
        NAME kadoka_league_registry_add_candidate
        COMMAND kadoka_ai_league
            registry-add
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/league_registry.jsonl"
            candidate
            6
            9002
            candidate-v2
            -
            "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/random/manifest.json"
    )

    add_test(
        NAME kadoka_league_registry_run_candidate
        COMMAND kadoka_ai_league
            registry-run
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/league_registry.jsonl"
            candidate_champion
            6
            1
            9900
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/league_registry_games.jsonl"
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/league_registry_board.jsonl"
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/league_registry_aux.jsonl"
    )

    add_test(
        NAME kadoka_league_registry_table
        COMMAND kadoka_ai_league
            registry-table
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/league_registry.jsonl"
    )

    set_tests_properties(kadoka_league_registry_add_champion PROPERTIES FIXTURES_REQUIRED "kadoka_league_registry_reset_fx")
    set_tests_properties(kadoka_league_registry_add_candidate PROPERTIES FIXTURES_REQUIRED "kadoka_league_registry_add_champion_fx")
    set_tests_properties(kadoka_league_registry_run_candidate PROPERTIES FIXTURES_REQUIRED "kadoka_league_registry_add_candidate_fx")
    set_tests_properties(kadoka_league_registry_table PROPERTIES FIXTURES_REQUIRED "kadoka_league_registry_run_candidate_fx")

    # 回帰（#197）: 現チャンピオンと Hall of Fame の対局・報告が同じ入力から同じバイト列になることと、
    # manifest が欠けた参加者があれば回帰を始めないこと（fail closed）を確かめる
    set(kadoka_regression_out "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>")
    set(kadoka_regression_registry "${kadoka_regression_out}/league_regression_registry.jsonl")
    set(kadoka_regression_registry_a "${kadoka_regression_out}/league_regression_registry_a.jsonl")
    set(kadoka_regression_registry_b "${kadoka_regression_out}/league_regression_registry_b.jsonl")
    set(kadoka_regression_missing_registry "${kadoka_regression_out}/league_regression_missing_registry.jsonl")
    set(kadoka_regression_missing_package "${kadoka_regression_out}/regression_missing/obake_kadoka")
    set(kadoka_regression_report_a "${kadoka_regression_out}/league_regression_report_a.json")
    set(kadoka_regression_report_b "${kadoka_regression_out}/league_regression_report_b.json")

    add_test(
        NAME kadoka_league_regression_reset
        COMMAND ${CMAKE_COMMAND} -E rm -f
            "${kadoka_regression_registry}"
            "${kadoka_regression_registry_a}"
            "${kadoka_regression_registry_b}"
            "${kadoka_regression_missing_registry}"
            "${kadoka_regression_report_a}"
            "${kadoka_regression_report_b}"
            "${kadoka_regression_out}/league_regression_games_a.jsonl"
            "${kadoka_regression_out}/league_regression_games_b.jsonl"
    )
    add_test(
        NAME kadoka_league_regression_add_champion
        COMMAND kadoka_ai_league
            registry-add
            "${kadoka_regression_registry}"
            champion
            6
            9301
            champion-r
            current-champion
            "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/random/manifest.json"
    )
    add_test(
        NAME kadoka_league_regression_add_hall_of_fame
        COMMAND kadoka_ai_league
            registry-add
            "${kadoka_regression_registry}"
            hall_of_fame
            6
            9302
            hof-r
            previous-champion
            "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/obake_kadoka/manifest.json"
    )
    add_test(
        NAME kadoka_league_regression_check
        COMMAND kadoka_ai_league registry-check "${kadoka_regression_registry}"
    )
    add_test(
        NAME kadoka_league_regression_copy_a
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${kadoka_regression_registry}"
            "${kadoka_regression_registry_a}"
    )
    add_test(
        NAME kadoka_league_regression_copy_b
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${kadoka_regression_registry}"
            "${kadoka_regression_registry_b}"
    )
    add_test(
        NAME kadoka_league_regression_run_a
        COMMAND kadoka_ai_league registry-regress
            "${kadoka_regression_registry_a}"
            6
            1
            9400
            "${kadoka_regression_out}/league_regression_games_a.jsonl"
            "${kadoka_regression_report_a}"
    )
    add_test(
        NAME kadoka_league_regression_run_b
        COMMAND kadoka_ai_league registry-regress
            "${kadoka_regression_registry_b}"
            6
            1
            9400
            "${kadoka_regression_out}/league_regression_games_b.jsonl"
            "${kadoka_regression_report_b}"
    )
    add_test(
        NAME kadoka_league_regression_reproducible
        COMMAND ${CMAKE_COMMAND} -E compare_files
            "${kadoka_regression_report_a}"
            "${kadoka_regression_report_b}"
    )

    # manifest が消えた Hall of Fame: 読めない行として検出し、回帰は開始せず失敗する
    add_test(
        NAME kadoka_league_regression_missing_reset
        COMMAND ${CMAKE_COMMAND} -E rm -rf
            "${kadoka_regression_out}/regression_missing"
            "${kadoka_regression_missing_registry}"
    )
    add_test(
        NAME kadoka_league_regression_missing_stage
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/obake_kadoka"
            "${kadoka_regression_missing_package}"
    )
    add_test(
        NAME kadoka_league_regression_missing_add
        COMMAND kadoka_ai_league registry-add
            "${kadoka_regression_missing_registry}"
            hall_of_fame
            6
            9303
            hof-r
            previous-champion
            "${kadoka_regression_missing_package}/manifest.json"
    )
    add_test(
        NAME kadoka_league_regression_missing_remove
        COMMAND ${CMAKE_COMMAND} -E rm -rf
            "${kadoka_regression_out}/regression_missing"
    )
    add_test(
        NAME kadoka_league_regression_missing_check
        COMMAND kadoka_ai_league registry-check "${kadoka_regression_missing_registry}"
    )
    add_test(
        NAME kadoka_league_regression_missing_regress
        COMMAND kadoka_ai_league registry-regress
            "${kadoka_regression_missing_registry}"
            6
            1
            9500
            -
            -
    )
    set_tests_properties(kadoka_league_regression_missing_check PROPERTIES WILL_FAIL TRUE)
    set_tests_properties(kadoka_league_regression_missing_regress PROPERTIES WILL_FAIL TRUE)

    set_tests_properties(kadoka_league_regression_add_champion PROPERTIES FIXTURES_REQUIRED "kadoka_league_regression_reset_fx")
    set_tests_properties(kadoka_league_regression_add_hall_of_fame PROPERTIES FIXTURES_REQUIRED "kadoka_league_regression_add_champion_fx")
    set_tests_properties(kadoka_league_regression_check PROPERTIES FIXTURES_REQUIRED "kadoka_league_regression_add_hall_of_fame_fx")
    set_tests_properties(kadoka_league_regression_copy_a PROPERTIES FIXTURES_REQUIRED "kadoka_league_regression_check_fx")
    set_tests_properties(kadoka_league_regression_copy_b PROPERTIES FIXTURES_REQUIRED "kadoka_league_regression_check_fx")
    set_tests_properties(kadoka_league_regression_run_a PROPERTIES FIXTURES_REQUIRED "kadoka_league_regression_copy_a_fx")
    set_tests_properties(kadoka_league_regression_run_b PROPERTIES FIXTURES_REQUIRED "kadoka_league_regression_copy_b_fx")
    set_tests_properties(kadoka_league_regression_reproducible PROPERTIES FIXTURES_REQUIRED "kadoka_league_regression_run_a_fx;kadoka_league_regression_run_b_fx")
    # reset（rm -rf）と stage（copy_directory）は同じ regression_missing を書くため、必ず reset の後に stage する。
    # 並列（ctest -j）では両者に順序が無いと、削除が生成途中の複製と競合して失敗する
    set_tests_properties(kadoka_league_regression_missing_stage PROPERTIES FIXTURES_REQUIRED "kadoka_league_regression_missing_reset_fx")
    set_tests_properties(kadoka_league_regression_missing_add PROPERTIES FIXTURES_REQUIRED "kadoka_league_regression_missing_reset_fx;kadoka_league_regression_missing_stage_fx")
    set_tests_properties(kadoka_league_regression_missing_remove PROPERTIES FIXTURES_REQUIRED "kadoka_league_regression_missing_add_fx")
    set_tests_properties(kadoka_league_regression_missing_check PROPERTIES FIXTURES_REQUIRED "kadoka_league_regression_missing_remove_fx")
    set_tests_properties(kadoka_league_regression_missing_regress PROPERTIES FIXTURES_REQUIRED "kadoka_league_regression_missing_check_fx")

    # 依存は FIXTURES で明示する（#209 の league 修正）。DEPENDS は ctest -R で絞ると先行テストが実行されず失敗するため使わない
    # 先行テストは FIXTURES_SETUP で fixture を作り、後続は FIXTURES_REQUIRED で要求する。ctest -R で後続だけ選んでも先行テストが補われる
    set_tests_properties(kadoka_ai_league_smoke PROPERTIES FIXTURES_SETUP "kadoka_ai_league_smoke_fx")
    set_tests_properties(kadoka_league_registry_add_candidate PROPERTIES FIXTURES_SETUP "kadoka_league_registry_add_candidate_fx")
    set_tests_properties(kadoka_league_registry_add_champion PROPERTIES FIXTURES_SETUP "kadoka_league_registry_add_champion_fx")
    set_tests_properties(kadoka_league_registry_reset PROPERTIES FIXTURES_SETUP "kadoka_league_registry_reset_fx")
    set_tests_properties(kadoka_league_registry_run_candidate PROPERTIES FIXTURES_SETUP "kadoka_league_registry_run_candidate_fx")
    set_tests_properties(kadoka_league_regression_add_champion PROPERTIES FIXTURES_SETUP "kadoka_league_regression_add_champion_fx")
    set_tests_properties(kadoka_league_regression_add_hall_of_fame PROPERTIES FIXTURES_SETUP "kadoka_league_regression_add_hall_of_fame_fx")
    set_tests_properties(kadoka_league_regression_check PROPERTIES FIXTURES_SETUP "kadoka_league_regression_check_fx")
    set_tests_properties(kadoka_league_regression_copy_a PROPERTIES FIXTURES_SETUP "kadoka_league_regression_copy_a_fx")
    set_tests_properties(kadoka_league_regression_copy_b PROPERTIES FIXTURES_SETUP "kadoka_league_regression_copy_b_fx")
    set_tests_properties(kadoka_league_regression_missing_add PROPERTIES FIXTURES_SETUP "kadoka_league_regression_missing_add_fx")
    set_tests_properties(kadoka_league_regression_missing_check PROPERTIES FIXTURES_SETUP "kadoka_league_regression_missing_check_fx")
    set_tests_properties(kadoka_league_regression_missing_remove PROPERTIES FIXTURES_SETUP "kadoka_league_regression_missing_remove_fx")
    set_tests_properties(kadoka_league_regression_missing_reset PROPERTIES FIXTURES_SETUP "kadoka_league_regression_missing_reset_fx")
    set_tests_properties(kadoka_league_regression_missing_stage PROPERTIES FIXTURES_SETUP "kadoka_league_regression_missing_stage_fx")
    set_tests_properties(kadoka_league_regression_reset PROPERTIES FIXTURES_SETUP "kadoka_league_regression_reset_fx")
    set_tests_properties(kadoka_league_regression_run_a PROPERTIES FIXTURES_SETUP "kadoka_league_regression_run_a_fx")
    set_tests_properties(kadoka_league_regression_run_b PROPERTIES FIXTURES_SETUP "kadoka_league_regression_run_b_fx")
    set_tests_properties(kadoka_league_summary_first PROPERTIES FIXTURES_SETUP "kadoka_league_summary_first_fx")
    set_tests_properties(kadoka_league_summary_second PROPERTIES FIXTURES_SETUP "kadoka_league_summary_second_fx")

    add_test(
        NAME kadoka_script_evaluator_in_process_smoke
        COMMAND kadoka_script_evaluator_probe
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/in_process_evaluator.json"
            memory_bonus=2.0
            recall_penalty=0.4
    )

    add_test(
        NAME kadoka_script_evaluator_runtime_benchmark
        COMMAND kadoka_script_evaluator_benchmark
            3
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/python_evaluator.json"
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/native_process_evaluator.json"
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/in_process_evaluator.json"
    )

    add_test(
        NAME kadoka_evaluator_ai_headless_smoke
        COMMAND kadoka_othello_headless
            1
            8
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/evaluator_ai_headless.jsonl"
            123
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/evaluator_ai_manifest.json"
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/evaluator_ai_manifest.json"
    )

    add_test(
        NAME kadoka_obake_6x6_headless_smoke
        COMMAND kadoka_othello_headless
            1
            6
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/obake_6x6.jsonl"
            6001
            "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/obake_kadoka/manifest.json"
            "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/random/manifest.json"
    )

    add_test(
        NAME kadoka_obake_8x8_headless_smoke
        COMMAND kadoka_othello_headless
            1
            8
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/obake_8x8.jsonl"
            8001
            "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/obake_kadoka/manifest.json"
            "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/obake_maru/manifest.json"
    )

    # 10x10 の内部用途（ベンチマーク）の対局。random は 10x10 のプレイヤーに選べないため、役割を benchmark にする（#311）
    add_test(
        NAME kadoka_obake_10x10_headless_smoke
        COMMAND kadoka_othello_headless
            1
            10
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/obake_10x10.jsonl"
            10001
            "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/random/manifest.json"
            "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/obake_maru/manifest.json"
            -
            -
            benchmark
    )

    # 10x10 の通常の対局（player）。許可一覧の AI 同士は通る（#311）
    add_test(
        NAME kadoka_obake_10x10_player_smoke
        COMMAND kadoka_othello_headless
            1
            10
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/obake_10x10_player.jsonl"
            10002
            "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/obake_kadoka/manifest.json"
            "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/obake_maru/manifest.json"
            -
            -
            player
    )

    # 10x10 の通常の対局で、許可一覧に無い random を選んだら開始前に拒否される（#311）
    add_test(
        NAME kadoka_random_10x10_player_reject_smoke
        COMMAND kadoka_othello_headless
            1
            10
            "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/random_10x10_player_reject.jsonl"
            10003
            "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/random/manifest.json"
            "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/obake_maru/manifest.json"
            -
            -
            player
    )
    # 終了コードは 2 だが、拒否の機械可読な理由が出ることを合格の条件にする
    set_tests_properties(kadoka_random_10x10_player_reject_smoke PROPERTIES
        PASS_REGULAR_EXPRESSION "reject=not_player_selectable side=black ai=kadoka.random board_size=10 role=player")

    if(KADOKA_BUILD_AI_CREATOR)
        add_test(
            NAME kadoka_evaluator_ai_creator_inspect_smoke
            COMMAND kadoka_othello_ai_creator
                analyze
                "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/evaluator_ai_manifest.json"
        )

        add_test(
            NAME kadoka_obake_kadoka_creator_inspect_smoke
            COMMAND kadoka_othello_ai_creator
                analyze
                "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/obake_kadoka/manifest.json"
        )

        add_test(
            NAME kadoka_obake_maru_creator_inspect_smoke
            COMMAND kadoka_othello_ai_creator
                analyze
                "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/obake_maru/manifest.json"
        )

        add_executable(kadoka_creator_position_tests
            src/tests/creator_position_tests.cpp
        )

        target_link_libraries(kadoka_creator_position_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_creator_position_tests
            COMMAND kadoka_creator_position_tests
        )

        # AI Creator の batch・benchmark が stateful AI の状態を局面の間で持ち越さないことを確かめる（#49）
        add_executable(kadoka_creator_isolation_tests
            src/tests/creator_isolation_tests.cpp
        )

        target_link_libraries(kadoka_creator_isolation_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_creator_isolation_tests
            COMMAND kadoka_creator_isolation_tests
        )

        # AI import の copy_source 両分岐で manifest entry が解決することを確かめる
        add_executable(kadoka_package_import_tests
            src/tests/package_import_tests.cpp
        )

        target_link_libraries(kadoka_package_import_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_package_import_tests
            COMMAND kadoka_package_import_tests
        )

        add_executable(kadoka_dataset_pool_tests
            src/tests/dataset_pool_tests.cpp
        )

        target_link_libraries(kadoka_dataset_pool_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_dataset_pool_tests
            COMMAND kadoka_dataset_pool_tests
        )

        add_executable(kadoka_confidence_tests
            src/tests/confidence_tests.cpp
        )

        target_link_libraries(kadoka_confidence_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_confidence_tests
            COMMAND kadoka_confidence_tests
        )

        add_executable(kadoka_calibration_eval_tests
            src/tests/calibration_eval_tests.cpp
        )

        target_link_libraries(kadoka_calibration_eval_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_calibration_eval_tests
            COMMAND kadoka_calibration_eval_tests
        )

        add_executable(kadoka_risk_calibration_tests
            src/tests/risk_calibration_tests.cpp
        )

        target_link_libraries(kadoka_risk_calibration_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_risk_calibration_tests
            COMMAND kadoka_risk_calibration_tests
        )

        add_executable(kadoka_defensive_selection_tests
            src/tests/defensive_selection_tests.cpp
        )

        target_link_libraries(kadoka_defensive_selection_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_defensive_selection_tests
            COMMAND kadoka_defensive_selection_tests
        )

        add_executable(kadoka_hard_example_loop_tests
            src/tests/hard_example_loop_tests.cpp
        )

        target_link_libraries(kadoka_hard_example_loop_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_hard_example_loop_tests
            COMMAND kadoka_hard_example_loop_tests
        )

        add_executable(kadoka_pessimistic_search_tests
            src/tests/pessimistic_search_tests.cpp
        )

        target_link_libraries(kadoka_pessimistic_search_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_pessimistic_search_tests
            COMMAND kadoka_pessimistic_search_tests
        )

        add_executable(kadoka_model_record_tests
            src/tests/model_record_tests.cpp
        )

        target_link_libraries(kadoka_model_record_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_model_record_tests
            COMMAND kadoka_model_record_tests
        )

        add_executable(kadoka_training_sample_tests
            src/tests/training_sample_tests.cpp
        )

        target_link_libraries(kadoka_training_sample_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_training_sample_tests
            COMMAND kadoka_training_sample_tests
        )

        add_executable(kadoka_distill_target_tests
            src/tests/distill_target_tests.cpp
        )

        target_link_libraries(kadoka_distill_target_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_distill_target_tests
            COMMAND kadoka_distill_target_tests
        )

        add_executable(kadoka_defensive_label_tests
            src/tests/defensive_label_tests.cpp
        )

        target_link_libraries(kadoka_defensive_label_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_defensive_label_tests
            COMMAND kadoka_defensive_label_tests
        )

        add_executable(kadoka_defensive_label_export_tests
            src/tests/defensive_label_export_tests.cpp
        )

        target_link_libraries(kadoka_defensive_label_export_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_defensive_label_export_tests
            COMMAND kadoka_defensive_label_export_tests
        )

        add_executable(kadoka_defensive_board_features_tests
            src/tests/defensive_board_features_tests.cpp
        )

        target_link_libraries(kadoka_defensive_board_features_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_defensive_board_features_tests
            COMMAND kadoka_defensive_board_features_tests
        )

        add_executable(kadoka_defensive_model_tests
            src/tests/defensive_model_tests.cpp
        )

        target_link_libraries(kadoka_defensive_model_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_defensive_model_tests
            COMMAND kadoka_defensive_model_tests
        )

        add_executable(kadoka_blame_assignment_tests
            src/tests/blame_assignment_tests.cpp
        )

        target_link_libraries(kadoka_blame_assignment_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_blame_assignment_tests
            COMMAND kadoka_blame_assignment_tests
        )

        add_executable(kadoka_teacher_label_tests
            src/tests/teacher_label_tests.cpp
        )

        target_link_libraries(kadoka_teacher_label_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_teacher_label_tests
            COMMAND kadoka_teacher_label_tests
        )

        # 強い教師（反復深化）と holdout 評価の CLI は、判定関数を持つ創作支援ライブラリに依存する
        add_executable(kadoka_strong_search_tests
            src/tests/strong_search_tests.cpp
        )

        target_link_libraries(kadoka_strong_search_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_strong_search_tests
            COMMAND kadoka_strong_search_tests
        )

        add_executable(kadoka_holdout_eval_tool
            src/tools/holdout_eval_tool.cpp
        )

        target_link_libraries(kadoka_holdout_eval_tool
            PRIVATE
                kadoka_othello_creator_support
        )

        add_executable(kadoka_family_label_merge_tests
            src/tests/family_label_merge_tests.cpp
        )

        target_link_libraries(kadoka_family_label_merge_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_family_label_merge_tests
            COMMAND kadoka_family_label_merge_tests
        )

        add_executable(kadoka_candidate_coverage_tests
            src/tests/candidate_coverage_tests.cpp
        )

        add_executable(kadoka_position_source_tests
            src/tests/position_source_tests.cpp
        )

        target_link_libraries(kadoka_position_source_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_position_source_tests
            COMMAND kadoka_position_source_tests
        )

        add_executable(kadoka_engine_pool_tests
            src/tests/engine_pool_tests.cpp
        )

        target_link_libraries(kadoka_engine_pool_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_engine_pool_tests
            COMMAND kadoka_engine_pool_tests
        )

        add_executable(kadoka_external_engine_adapter_tests
            src/tests/external_engine_adapter_tests.cpp
        )

        target_link_libraries(kadoka_external_engine_adapter_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_external_engine_adapter_tests
            COMMAND kadoka_external_engine_adapter_tests
        )

        add_executable(kadoka_relabel_planner_tests
            src/tests/relabel_planner_tests.cpp
        )

        target_link_libraries(kadoka_relabel_planner_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_relabel_planner_tests
            COMMAND kadoka_relabel_planner_tests
        )

        add_executable(kadoka_exact_handoff_tests
            src/tests/exact_handoff_tests.cpp
        )

        target_link_libraries(kadoka_exact_handoff_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_exact_handoff_tests
            COMMAND kadoka_exact_handoff_tests
        )

        add_executable(kadoka_tree_exact_bridge_tests
            src/tests/tree_exact_bridge_tests.cpp
        )

        target_link_libraries(kadoka_tree_exact_bridge_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_tree_exact_bridge_tests
            COMMAND kadoka_tree_exact_bridge_tests
        )

        add_executable(kadoka_relabel_record_schema_tests
            src/tests/relabel_record_schema_tests.cpp
        )

        target_link_libraries(kadoka_relabel_record_schema_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_relabel_record_schema_tests
            COMMAND kadoka_relabel_record_schema_tests
        )

        target_link_libraries(kadoka_candidate_coverage_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_candidate_coverage_tests
            COMMAND kadoka_candidate_coverage_tests
        )

        add_executable(kadoka_hard_negative_tests
            src/tests/hard_negative_tests.cpp
        )

        target_link_libraries(kadoka_hard_negative_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_hard_negative_tests
            COMMAND kadoka_hard_negative_tests
        )

        add_executable(kadoka_relabel_checkpoint_tests
            src/tests/relabel_checkpoint_tests.cpp
        )

        target_link_libraries(kadoka_relabel_checkpoint_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_relabel_checkpoint_tests
            COMMAND kadoka_relabel_checkpoint_tests
        )

        add_executable(kadoka_relabel_tests
            src/tests/relabel_tests.cpp
        )

        target_link_libraries(kadoka_relabel_tests
            PRIVATE
                kadoka_othello_creator_support
        )

        add_test(
            NAME kadoka_relabel_tests
            COMMAND kadoka_relabel_tests
                "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/random/manifest.json"
                "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/obake_kadoka/manifest.json"
        )

        add_test(
            NAME kadoka_relabel_tool_smoke
            COMMAND kadoka_relabel_tool
                "${CMAKE_CURRENT_SOURCE_DIR}/samples/relabel/board_state.jsonl"
                "${CMAKE_CURRENT_SOURCE_DIR}/samples/relabel/game_aux.jsonl"
                "${CMAKE_CURRENT_SOURCE_DIR}/samples/relabel/confidence.jsonl"
                "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/relabel_output.jsonl"
                sample-raw
                1
                1
                1000
                10000
                all
                8
                12345
                "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/random/manifest.json,1700,60,777,smoke"
        )

        # 中断再開の E2E（#209）: 1回目で checkpoint を作り、2回目は同じ checkpoint で再開する。
        # 再開後の出力は最初から実行した出力と同じバイト列でなければならない（完了済みの記録を失わない）
        set(kadoka_relabel_ckpt_dir "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/relabel_checkpoint_smoke")
        set(kadoka_relabel_ckpt_inputs
            "${CMAKE_CURRENT_SOURCE_DIR}/samples/relabel/board_state.jsonl"
            "${CMAKE_CURRENT_SOURCE_DIR}/samples/relabel/game_aux.jsonl"
            "${CMAKE_CURRENT_SOURCE_DIR}/samples/relabel/confidence.jsonl")
        add_test(
            NAME kadoka_relabel_checkpoint_smoke_reset
            COMMAND ${CMAKE_COMMAND} -E rm -rf "${kadoka_relabel_ckpt_dir}"
        )
        add_test(
            NAME kadoka_relabel_checkpoint_smoke_prepare
            COMMAND ${CMAKE_COMMAND} -E make_directory "${kadoka_relabel_ckpt_dir}"
        )
        add_test(
            NAME kadoka_relabel_checkpoint_smoke_fresh
            COMMAND kadoka_relabel_tool
                ${kadoka_relabel_ckpt_inputs}
                "${kadoka_relabel_ckpt_dir}/first.jsonl"
                sample-raw 1 1 1000 10000 all 8 12345
                "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/random/manifest.json,1700,60,777,smoke"
                --checkpoint=${kadoka_relabel_ckpt_dir}/checkpoint.json
        )
        add_test(
            NAME kadoka_relabel_checkpoint_smoke_resume
            COMMAND kadoka_relabel_tool
                ${kadoka_relabel_ckpt_inputs}
                "${kadoka_relabel_ckpt_dir}/resumed.jsonl"
                sample-raw 1 1 1000 10000 all 8 12345
                "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/random/manifest.json,1700,60,777,smoke"
                --checkpoint=${kadoka_relabel_ckpt_dir}/checkpoint.json
        )
        add_test(
            NAME kadoka_relabel_checkpoint_smoke_compare
            COMMAND ${CMAKE_COMMAND} -E compare_files
                "${kadoka_relabel_ckpt_dir}/first.jsonl"
                "${kadoka_relabel_ckpt_dir}/resumed.jsonl"
        )
        set_tests_properties(kadoka_relabel_checkpoint_smoke_prepare PROPERTIES FIXTURES_REQUIRED "kadoka_relabel_checkpoint_smoke_reset_fx" FIXTURES_SETUP "kadoka_relabel_checkpoint_smoke_prepare_fx")
        set_tests_properties(kadoka_relabel_checkpoint_smoke_fresh PROPERTIES FIXTURES_REQUIRED "kadoka_relabel_checkpoint_smoke_prepare_fx" FIXTURES_SETUP "kadoka_relabel_checkpoint_smoke_fresh_fx")
        set_tests_properties(kadoka_relabel_checkpoint_smoke_resume PROPERTIES FIXTURES_REQUIRED "kadoka_relabel_checkpoint_smoke_fresh_fx" FIXTURES_SETUP "kadoka_relabel_checkpoint_smoke_resume_fx")
        set_tests_properties(kadoka_relabel_checkpoint_smoke_compare PROPERTIES FIXTURES_REQUIRED "kadoka_relabel_checkpoint_smoke_resume_fx")
        set_tests_properties(kadoka_relabel_checkpoint_smoke_reset PROPERTIES FIXTURES_SETUP "kadoka_relabel_checkpoint_smoke_reset_fx")

        # 途中で止まった局面の再開（#209）: 2 engine の局面を engine 1 回で止め、同じ checkpoint で再開する。
        # 再開後の記録は、最初から一度だけ実行した記録と一致しなければならない（engine 結果を欠かない）
        add_test(
            NAME kadoka_relabel_resume_engine_results
            COMMAND ${Python3_EXECUTABLE} -I
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/relabel_resume_check.py"
                $<TARGET_FILE:kadoka_relabel_tool>
                "${CMAKE_CURRENT_SOURCE_DIR}/samples/relabel/board_state.jsonl"
                "${CMAKE_CURRENT_SOURCE_DIR}/samples/relabel/game_aux.jsonl"
                "${CMAKE_CURRENT_SOURCE_DIR}/samples/relabel/confidence.jsonl"
                "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/relabel_resume_engine_results"
                "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/random/manifest.json"
                "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/obake_kadoka/manifest.json"
        )

        # 計画（teacher_plan）つきの中断再開（#205）: 計画つきの run を途中で止め、同じ checkpoint で再開した記録が
        # 最初から一度だけ実行した記録と一致することを確かめる（engine 結果を欠かさず、重複させない）
        add_test(
            NAME kadoka_relabel_teacher_plan_resume
            COMMAND ${Python3_EXECUTABLE} -I
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/relabel_resume_check.py"
                $<TARGET_FILE:kadoka_relabel_tool>
                "${CMAKE_CURRENT_SOURCE_DIR}/samples/relabel/board_state.jsonl"
                "${CMAKE_CURRENT_SOURCE_DIR}/samples/relabel/game_aux.jsonl"
                "${CMAKE_CURRENT_SOURCE_DIR}/samples/relabel/confidence.jsonl"
                "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/relabel_teacher_plan_resume"
                "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/random/manifest.json"
                "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/obake_kadoka/manifest.json"
                "--teacher-plan=T2"
        )

        # bounded memory（#209）: 局面数を増やしても CLI の最大メモリがほぼ増えないことを確かめる
        # 検査は os.fork と POSIX の rusage に依存するため、Windows では登録しない（設計書の CI 節を参照）
        if(NOT WIN32)
            add_test(
                NAME kadoka_relabel_bounded_memory
                COMMAND ${Python3_EXECUTABLE} -I
                    "${CMAKE_CURRENT_SOURCE_DIR}/tools/relabel_bounded_memory_check.py"
                    $<TARGET_FILE:kadoka_relabel_tool>
                    "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/random/manifest.json"
                    "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/relabel_bounded_memory"
            )
            # サニタイザー付きでは ASan の quarantine（既定 256MB）が RSS に乗り、局面数に依らない増分が出る。
            # この検査の実行だけ quarantine を 1MB にして、RSS が CLI 自身のヒープを反映するようにする。
            # 閾値とアサーションは変えない。他のテストには設定を入れない（UAF 検出を弱めないため）（#502）
            if(NOT KADOKA_SANITIZER_POS EQUAL -1)
                set_tests_properties(kadoka_relabel_bounded_memory PROPERTIES
                    ENVIRONMENT "ASAN_OPTIONS=detect_leaks=1:halt_on_error=1:strict_string_checks=1:quarantine_size_mb=1")
            endif()
        endif()

        add_test(
            NAME kadoka_dataset_tool_validate
            COMMAND kadoka_dataset_tool
                validate
                "${CMAKE_CURRENT_SOURCE_DIR}/samples/dataset_pool/registry.jsonl"
        )

        add_test(
            NAME kadoka_dataset_tool_plan
            COMMAND kadoka_dataset_tool
                plan
                "${CMAKE_CURRENT_SOURCE_DIR}/samples/dataset_pool/registry.jsonl"
                "${CMAKE_CURRENT_SOURCE_DIR}/samples/dataset_pool/recipe.json"
        )

        add_test(
            NAME kadoka_dataset_tool_attach_recipe
            COMMAND kadoka_dataset_tool
                attach-recipe
                "${CMAKE_CURRENT_SOURCE_DIR}/official/packages/obake_kadoka/metadata.json"
                "${CMAKE_CURRENT_SOURCE_DIR}/samples/dataset_pool/recipe.json"
                "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/dataset_recipe_metadata.json"
        )

        add_test(
            NAME kadoka_dataset_tool_metadata_validation
            COMMAND
                ${Python3_EXECUTABLE}
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/family_metadata/script/validate_metadata.py"
                --game othello
                "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/dataset_recipe_metadata.json"
        )

        # 依存は FIXTURES で明示する（league と同じ方式）。DEPENDS は ctest -R で絞ると先行テストが実行されず失敗するため使わない。
        # attach_recipe が作る生成物を、後続の検査が要求する
        set_tests_properties(
            kadoka_dataset_tool_attach_recipe
            PROPERTIES
                FIXTURES_SETUP "kadoka_dataset_recipe_metadata_fx"
        )
        set_tests_properties(
            kadoka_dataset_tool_metadata_validation
            PROPERTIES
                FIXTURES_REQUIRED "kadoka_dataset_recipe_metadata_fx"
        )
    endif()

    add_executable(kadoka_external_ai_session_helper
        src/tests/external_ai_session_helper.cpp
    )

    target_link_libraries(kadoka_external_ai_session_helper
        PRIVATE
            kadoka_othello_runtime
    )

    add_executable(kadoka_package_factory_tests
        src/tests/package_factory_tests.cpp
    )

    target_link_libraries(kadoka_package_factory_tests
        PRIVATE
            kadoka_othello_runtime
    )

    add_dependencies(kadoka_package_factory_tests kadoka_external_ai_session_helper)

    add_test(
        NAME kadoka_package_factory_tests
        COMMAND kadoka_package_factory_tests
            "$<TARGET_FILE:kadoka_external_ai_session_helper>"
    )

    add_executable(kadoka_external_ai_session_test
        src/tests/external_ai_session_test.cpp
    )

    target_link_libraries(kadoka_external_ai_session_test
        PRIVATE
            kadoka_othello_runtime
    )

    # Windows でも実行する。子プロセスの終了を ProcessExit として伝えないと、捕捉されない例外が 0xc0000409 で
    # 異常終了していた（doc/build.md の「Windows CI のテスト差分」を参照）
    add_test(
        NAME kadoka_external_ai_session_test
        COMMAND kadoka_external_ai_session_test
            "$<TARGET_FILE:kadoka_external_ai_session_helper>"
    )

    # legacy_oneshot の応答の検証（#148）。合成の /bin/sh スクリプトを外部 AI として使うため POSIX だけ
    if(NOT WIN32)
        add_executable(kadoka_legacy_oneshot_tests
            src/tests/legacy_oneshot_tests.cpp
        )

        target_link_libraries(kadoka_legacy_oneshot_tests
            PRIVATE
                kadoka_othello_runtime
        )

        add_test(
            NAME kadoka_legacy_oneshot_tests
            COMMAND kadoka_legacy_oneshot_tests
        )
    endif()

    # Headless benchmark で legacy_oneshot と persistent の計測出力（時間・invalid の件数）を検査する（#148）。
    # 合成の /bin/sh スクリプトを使うため POSIX だけ
    if(NOT WIN32)
        add_test(
            NAME kadoka_headless_benchmark_transports
            COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/tools/headless_benchmark_transport_check.sh
                $<TARGET_FILE:kadoka_headless_benchmark>
                $<TARGET_FILE:kadoka_external_ai_session_helper>
        )
    endif()

    if(NOT WIN32)
        add_library(kadoka_test_script_evaluator_module MODULE
            src/tests/script_evaluator_test_module.cpp
        )
        target_include_directories(kadoka_test_script_evaluator_module
            PRIVATE
                ${CMAKE_CURRENT_SOURCE_DIR}/src
        )

        add_executable(kadoka_evaluator_ai_tests
            src/tests/evaluator_ai_tests.cpp
        )
        target_link_libraries(kadoka_evaluator_ai_tests
            PRIVATE
                kadoka_othello_runtime
        )
        add_dependencies(kadoka_evaluator_ai_tests kadoka_test_script_evaluator_module)

        add_test(
            NAME kadoka_evaluator_ai_tests
            COMMAND kadoka_evaluator_ai_tests
                "$<TARGET_FILE:kadoka_test_script_evaluator_module>"
        )
    endif()
endif()
