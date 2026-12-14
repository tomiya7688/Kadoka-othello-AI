#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "kadoka_othello/model_pack_manifest.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "HardwareProfile": "実行環境の資源（CPU・メモリ・GPU）の利用可能量。不明な項目は nullopt で表す（#339）" },
  "フィールド": {
    "cpu_threads": "利用できる CPU スレッド数",
    "ram_mb": "利用できるメモリ（MB）。不明なら nullopt",
    "vram_mb": "利用できる VRAM（MB）。不明または GPU が無ければ nullopt",
    "gpu_available": "GPU が使えるか"
  }
}
*/
struct HardwareProfile {
    std::uint32_t cpu_threads{1};
    std::optional<std::uint64_t> ram_mb;
    std::optional<std::uint64_t> vram_mb;
    bool gpu_available{false};
};

// メモリ・VRAM の量を返す hook。nullopt は『不明』を表す（#339）
using ResourceProbe = std::function<HardwareProfile()>;

/*
{
  "責務": { "detect_hardware_profile": "実行環境の資源を集める。CPU のスレッド数は標準ライブラリから、メモリと GPU は hook から受ける（#339）" },
  "処理": [
    "スレッド数は std::thread::hardware_concurrency を使う（0 なら 1 とみなす）",
    "hook が設定されていれば、その返す値をメモリ・VRAM・GPU の情報として使う",
    "hook が無ければ、メモリ・VRAM は不明、GPU は無しとする（安全側の既定値）"
  ],
  "引数": { "probe": "メモリ・GPU の情報を返す hook（省略可能）" },
  "戻り値": { "HardwareProfile": "集めた資源の情報" }
}
*/
[[nodiscard]] HardwareProfile detect_hardware_profile(const ResourceProbe& probe = {});

// 資源が足りないときの扱い（#339）
enum class ResourcePolicy : std::uint8_t {
    Reject,
    WarnOnly,
};

// 選択を止める理由。分岐はこの値で行う（#339）
enum class SelectionBlock : std::uint8_t {
    None,
    GpuRequiredWithoutGpu,
    InsufficientRam,
    InsufficientVram,
    InsufficientThreads,
};

/*
{
  "責務": { "SelectionDecision": "Advanced model を選んでよいかの判定結果。止める理由と警告を分けて返す（#339）" },
  "フィールド": {
    "allowed": "選択してよければ true",
    "block": "止める理由。allowed が true のときは None",
    "warnings": "選択はできるが注意すべき点（利用者に見せる文）",
    "message": "利用者に見せる説明の文（止めた理由、または警告の要約）"
  }
}
*/
struct SelectionDecision {
    bool allowed{true};
    SelectionBlock block{SelectionBlock::None};
    std::vector<std::string> warnings;
    std::string message;
};

/*
{
  "責務": { "decide_selection": "宣言された資源の要求を、実行環境と照らして選択可否を決める（#339）" },
  "処理": [
    "GPU 必須（gpu_required）で GPU が無ければ、方針によらず止める",
    "GPU 推奨（gpu_recommended）で GPU が無ければ警告を出す",
    "メモリ・VRAM・スレッドの要求が利用可能量を超えれば、方針が Reject なら止め、WarnOnly なら警告にする",
    "利用可能量が不明な項目は止めずに、不明である警告を出す",
    "要求が未宣言の項目は確かめない（未宣言を 0 とみなさない）"
  ],
  "引数": {
    "resources": "モデルの資源の要求",
    "profile": "実行環境の資源",
    "policy": "資源不足の扱い"
  },
  "戻り値": { "SelectionDecision": "判定の結果" }
}
*/
[[nodiscard]] SelectionDecision decide_selection(
    const ModelResourceRequirements& resources,
    const HardwareProfile& profile,
    ResourcePolicy policy = ResourcePolicy::Reject);

/*
{
  "責務": { "SelectResult": "モデルの選択の結果。失敗時は直前のモデルに戻ったかを示す（#338）" },
  "フィールド": {
    "ok": "選んだモデルが読み込めたら true",
    "selected": "選択後のモデルの key（失敗で前のモデルを維持したときは前の key）",
    "fallback_used": "読み込みに失敗し、代わりのモデルを使うことにしたら true",
    "load_ms": "今回の読み込みにかかった時間（ミリ秒）。読み込みをしなければ 0",
    "error": "失敗の理由（成功時は空）"
  }
}
*/
struct SelectResult {
    bool ok{false};
    std::string selected;
    bool fallback_used{false};
    double load_ms{0.0};
    std::string error;
};

/*
{
  "責務": { "ModelLoadMetric": "1 回の読み込みの計測。読み込み時間と成否を残す（#338）" },
  "フィールド": {
    "key": "モデルの key",
    "load_ms": "読み込みにかかった時間（ミリ秒）",
    "ok": "読み込みに成功したか"
  }
}
*/
struct ModelLoadMetric {
    std::string key;
    double load_ms{0.0};
    bool ok{false};
};

// 読み込み・解放の hook。load は失敗時に false と理由を返す（#338）
using ModelLoadFn = std::function<bool(const std::string& key, std::string* error)>;
using ModelUnloadFn = std::function<void(const std::string& key)>;

/*
{
  "責務": { "ModelLifetimeManager": "選ばれたモデルだけを読み込み、切り替えで前のモデルを解放する。使用中のモデルは解放しない（#338）" },
  "処理": [
    "register_model は登録だけを行い、読み込まない（起動時に全てのモデルを読まない）",
    "select は目的のモデルを読み込み、成功したら選択を切り替える。前のモデルは使用中でなければ解放する",
    "select の読み込みが失敗したら、前の選択を維持する。前が無ければ代わりのモデル（fallback_key）を読む",
    "acquire と release で使用中の数を数え、使用中のモデルは解放しない",
    "読み込みの時間と成否を metrics に残す"
  ],
  "フィールド": {
    "load_": "読み込みの hook",
    "unload_": "解放の hook",
    "fallback_key_": "読み込みに失敗し、前も無い時に使うモデルの key（空なら使わない）",
    "registered_": "登録済みの key",
    "loaded_": "読み込み済みの key",
    "references_": "key ごとの使用中の数（0 のモデルは解放してよい）",
    "selected_": "選択中の key",
    "metrics_": "読み込みの計測の履歴"
  },
  "補足": ["単一スレッドで使う前提。並列化する時は呼び出し側で直列化する"]
}
*/
class ModelLifetimeManager {
public:
    ModelLifetimeManager(ModelLoadFn load, ModelUnloadFn unload, std::string fallback_key = "");

    // モデルを登録する。読み込みはしない
    void register_model(const std::string& key);

    // モデルを選ぶ。読み込みが必要ならここで行い、前のモデルは使用中でなければ解放する
    [[nodiscard]] SelectResult select(const std::string& key);

    // 使用を始める・終える。使用中は解放されない
    [[nodiscard]] bool acquire(const std::string& key);
    void release(const std::string& key);

    [[nodiscard]] bool is_loaded(const std::string& key) const;
    [[nodiscard]] std::optional<std::string> selected() const;
    [[nodiscard]] std::size_t loaded_count() const;
    [[nodiscard]] std::size_t reference_count(const std::string& key) const;
    [[nodiscard]] const std::vector<ModelLoadMetric>& metrics() const noexcept { return metrics_; }

private:
    // 読み込みを試し、計測を残す。成功なら true
    bool load_timed(const std::string& key, std::string* error, double* load_ms);

    // 使用中でなく、選択されていないモデルを解放する
    void unload_if_idle(const std::string& key);

    ModelLoadFn load_;
    ModelUnloadFn unload_;
    std::string fallback_key_;
    std::unordered_set<std::string> registered_;
    std::unordered_set<std::string> loaded_;
    std::unordered_map<std::string, std::size_t> references_;
    std::optional<std::string> selected_;
    std::vector<ModelLoadMetric> metrics_;
};

}  // namespace kadoka::othello
