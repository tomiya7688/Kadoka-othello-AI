#include <exception>
#include <iostream>
#include <set>
#include <string>

#include "kadoka_othello/model_pack_runtime.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 読み込み・解放の回数を数え、生きているモデルの集合を持つ偽の読み込み器
struct FakeLoader {
    std::set<std::string> live;
    std::set<std::string> failing;
    int loads{0};
    int unloads{0};

    ModelLoadFn load_fn() {
        return [this](const std::string& key, std::string* error) {
            ++loads;
            if (failing.count(key) > 0) {
                *error = "load failed: " + key;
                return false;
            }
            live.insert(key);
            return true;
        };
    }

    ModelUnloadFn unload_fn() {
        return [this](const std::string& key) {
            ++unloads;
            live.erase(key);
        };
    }
};

// 起動時には何も読まず、選んだモデルだけを読む（#338）
void test_startup_does_not_load_all_advanced_models() {
    FakeLoader loader;
    ModelLifetimeManager manager(loader.load_fn(), loader.unload_fn(), "std.beta");
    manager.register_model("std.beta");
    manager.register_model("adv.a");
    manager.register_model("adv.b");
    manager.register_model("adv.c");
    KADOKA_REQUIRE(loader.loads == 0);
    KADOKA_REQUIRE(manager.loaded_count() == 0);

    const auto result = manager.select("adv.a");
    KADOKA_REQUIRE(result.ok);
    KADOKA_REQUIRE(result.selected == "adv.a");
    KADOKA_REQUIRE(loader.loads == 1);
    KADOKA_REQUIRE(manager.is_loaded("adv.a"));
    KADOKA_REQUIRE(!manager.is_loaded("adv.b"));
}

// 切り替えを繰り返しても、読み込みは残らず、前のモデルは解放される（#338）
void test_repeated_switch_releases_previous() {
    FakeLoader loader;
    ModelLifetimeManager manager(loader.load_fn(), loader.unload_fn());
    manager.register_model("adv.a");
    manager.register_model("adv.b");

    for (int i = 0; i < 5; ++i) {
        KADOKA_REQUIRE(manager.select("adv.a").ok);
        KADOKA_REQUIRE(manager.select("adv.b").ok);
        // 生きているのは選ばれた 1 つだけ（メモリが解放されている）
        KADOKA_REQUIRE(manager.loaded_count() == 1);
        KADOKA_REQUIRE(loader.live.size() == manager.loaded_count());
    }
    KADOKA_REQUIRE(manager.selected() == std::optional<std::string>("adv.b"));
    // 同じモデルを選び直しても読み直さない
    const int loads_before = loader.loads;
    KADOKA_REQUIRE(manager.select("adv.b").ok);
    KADOKA_REQUIRE(loader.loads == loads_before);
    KADOKA_REQUIRE(loader.unloads == 9);
}

// 使用中のモデルは、切り替えても解放されず、使用が終わると解放される（#338）
void test_referenced_model_is_not_released() {
    FakeLoader loader;
    ModelLifetimeManager manager(loader.load_fn(), loader.unload_fn());
    manager.register_model("adv.a");
    manager.register_model("adv.b");

    KADOKA_REQUIRE(manager.select("adv.a").ok);
    KADOKA_REQUIRE(manager.acquire("adv.a"));
    KADOKA_REQUIRE(manager.select("adv.b").ok);
    // 使用中の adv.a は、選択から外れても残る
    KADOKA_REQUIRE(manager.is_loaded("adv.a"));
    KADOKA_REQUIRE(manager.reference_count("adv.a") == 1);

    manager.release("adv.a");
    KADOKA_REQUIRE(!manager.is_loaded("adv.a"));
    KADOKA_REQUIRE(manager.is_loaded("adv.b"));
    KADOKA_REQUIRE(loader.live == std::set<std::string>{"adv.b"});
}

// 読み込みに失敗したら、前の選択を維持し、保存された読み込みの履歴に残す（#338）
void test_failed_load_keeps_previous_selection() {
    FakeLoader loader;
    loader.failing.insert("adv.broken");
    ModelLifetimeManager manager(loader.load_fn(), loader.unload_fn());
    manager.register_model("adv.a");
    manager.register_model("adv.broken");
    KADOKA_REQUIRE(manager.select("adv.a").ok);

    const auto result = manager.select("adv.broken");
    KADOKA_REQUIRE(!result.ok);
    KADOKA_REQUIRE(!result.fallback_used);
    KADOKA_REQUIRE(result.selected == "adv.a");
    KADOKA_REQUIRE(result.error == "load failed: adv.broken");
    KADOKA_REQUIRE(manager.selected() == std::optional<std::string>("adv.a"));
    KADOKA_REQUIRE(manager.is_loaded("adv.a"));

    const auto& metrics = manager.metrics();
    KADOKA_REQUIRE(!metrics.empty());
    KADOKA_REQUIRE(!metrics.back().ok);
    KADOKA_REQUIRE(metrics.back().key == "adv.broken");
    KADOKA_REQUIRE(metrics.back().load_ms >= 0.0);
}

// 前の選択が無い時に読み込みが失敗すれば、代わりのモデルへ戻す。要求は通らなかったと示す（#338）
void test_fallback_when_nothing_selected() {
    FakeLoader loader;
    loader.failing.insert("adv.broken");
    ModelLifetimeManager manager(loader.load_fn(), loader.unload_fn(), "std.beta");
    manager.register_model("std.beta");
    manager.register_model("adv.broken");

    const auto result = manager.select("adv.broken");
    KADOKA_REQUIRE(!result.ok);
    KADOKA_REQUIRE(result.fallback_used);
    KADOKA_REQUIRE(result.selected == "std.beta");
    KADOKA_REQUIRE(manager.is_loaded("std.beta"));
    KADOKA_REQUIRE(!manager.is_loaded("adv.broken"));
}

// 未登録のモデルは読まずに拒否する
void test_unregistered_model_is_refused() {
    FakeLoader loader;
    ModelLifetimeManager manager(loader.load_fn(), loader.unload_fn());
    const auto result = manager.select("adv.unknown");
    KADOKA_REQUIRE(!result.ok);
    KADOKA_REQUIRE(loader.loads == 0);
    KADOKA_REQUIRE(!manager.acquire("adv.unknown"));
}

// GPU 必須は GPU が無ければ、方針によらず止める（#339）
void test_gpu_required_blocks_without_gpu() {
    ModelResourceRequirements resources;
    resources.gpu = GpuPolicy::GpuRequired;
    HardwareProfile cpu_only;
    cpu_only.gpu_available = false;

    const auto reject = decide_selection(resources, cpu_only, ResourcePolicy::Reject);
    KADOKA_REQUIRE(!reject.allowed);
    KADOKA_REQUIRE(reject.block == SelectionBlock::GpuRequiredWithoutGpu);
    const auto warn = decide_selection(resources, cpu_only, ResourcePolicy::WarnOnly);
    KADOKA_REQUIRE(!warn.allowed);

    HardwareProfile with_gpu;
    with_gpu.gpu_available = true;
    KADOKA_REQUIRE(decide_selection(resources, with_gpu).allowed);
}

// メモリ・スレッドの不足は方針で止めるか警告にする。不明は警告にする（#339）
void test_insufficient_resources_policy() {
    ModelResourceRequirements resources;
    resources.ram_mb = 4096;
    resources.threads = 8;

    HardwareProfile small;
    small.cpu_threads = 4;
    small.ram_mb = 2048;
    KADOKA_REQUIRE(!decide_selection(resources, small, ResourcePolicy::Reject).allowed);
    KADOKA_REQUIRE(decide_selection(resources, small, ResourcePolicy::Reject).block == SelectionBlock::InsufficientRam);

    const auto warned = decide_selection(resources, small, ResourcePolicy::WarnOnly);
    KADOKA_REQUIRE(warned.allowed);
    KADOKA_REQUIRE(warned.warnings.size() == 2);

    // 利用可能量が不明なら止めず、不明である警告を出す
    HardwareProfile unknown;
    unknown.cpu_threads = 16;
    const auto unknown_ram = decide_selection(resources, unknown, ResourcePolicy::Reject);
    KADOKA_REQUIRE(unknown_ram.allowed);
    KADOKA_REQUIRE(!unknown_ram.warnings.empty());

    HardwareProfile enough;
    enough.cpu_threads = 16;
    enough.ram_mb = 8192;
    KADOKA_REQUIRE(decide_selection(resources, enough).allowed);
    KADOKA_REQUIRE(decide_selection(resources, enough).warnings.empty());
}

// VRAM は GPU を使う時だけ確かめる。GPU 推奨は GPU が無いと警告にする（#339）
void test_vram_and_recommended_gpu() {
    ModelResourceRequirements vram_model;
    vram_model.vram_mb = 6000;
    vram_model.gpu = GpuPolicy::GpuOptional;

    HardwareProfile cpu;
    cpu.ram_mb = 16384;
    cpu.gpu_available = false;
    // CPU で動くなら VRAM は使わないので止めない
    KADOKA_REQUIRE(decide_selection(vram_model, cpu).allowed);

    HardwareProfile small_gpu;
    small_gpu.gpu_available = true;
    small_gpu.vram_mb = 4096;
    const auto blocked = decide_selection(vram_model, small_gpu);
    KADOKA_REQUIRE(!blocked.allowed);
    KADOKA_REQUIRE(blocked.block == SelectionBlock::InsufficientVram);

    ModelResourceRequirements recommended;
    recommended.gpu = GpuPolicy::GpuRecommended;
    const auto recommended_cpu = decide_selection(recommended, cpu);
    KADOKA_REQUIRE(recommended_cpu.allowed);
    KADOKA_REQUIRE(!recommended_cpu.warnings.empty());
}

// 未宣言の資源は確かめない（未宣言を 0 とみなさない）（#334・#339）
void test_undeclared_resources_are_not_checked() {
    const ModelResourceRequirements none;
    HardwareProfile empty;
    empty.cpu_threads = 1;
    const auto decision = decide_selection(none, empty);
    KADOKA_REQUIRE(decision.allowed);
    KADOKA_REQUIRE(decision.warnings.empty());
}

// 資源の検出は hook の値を使い、hook が無ければ安全側の既定値になる（#339）
void test_detect_hardware_profile() {
    const auto defaults = detect_hardware_profile();
    KADOKA_REQUIRE(defaults.cpu_threads >= 1);
    KADOKA_REQUIRE(!defaults.ram_mb.has_value());
    KADOKA_REQUIRE(!defaults.gpu_available);

    const auto probed = detect_hardware_profile([] {
        HardwareProfile reported;
        reported.ram_mb = 32768;
        reported.vram_mb = 12288;
        reported.gpu_available = true;
        return reported;
    });
    KADOKA_REQUIRE(probed.ram_mb == std::optional<std::uint64_t>(32768));
    KADOKA_REQUIRE(probed.vram_mb == std::optional<std::uint64_t>(12288));
    KADOKA_REQUIRE(probed.gpu_available);
}

}  // namespace

int main() {
    try {
        test_startup_does_not_load_all_advanced_models();
        test_repeated_switch_releases_previous();
        test_referenced_model_is_not_released();
        test_failed_load_keeps_previous_selection();
        test_fallback_when_nothing_selected();
        test_unregistered_model_is_refused();
        test_gpu_required_blocks_without_gpu();
        test_insufficient_resources_policy();
        test_vram_and_recommended_gpu();
        test_undeclared_resources_are_not_checked();
        test_detect_hardware_profile();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "model pack runtime tests: OK\n";
    return 0;
}
