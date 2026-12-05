#include "kadoka_othello/model_pack_runtime.hpp"

#include <chrono>
#include <thread>
#include <utility>

namespace kadoka::othello {

HardwareProfile detect_hardware_profile(const ResourceProbe& probe) {
    HardwareProfile profile;
    // スレッド数が分からない環境は 1 とみなす（安全側）
    const unsigned int threads = std::thread::hardware_concurrency();
    profile.cpu_threads = threads == 0 ? 1U : static_cast<std::uint32_t>(threads);
    if (probe) {
        const HardwareProfile reported = probe();
        profile.ram_mb = reported.ram_mb;
        profile.vram_mb = reported.vram_mb;
        profile.gpu_available = reported.gpu_available;
    }
    return profile;
}

SelectionDecision decide_selection(
    const ModelResourceRequirements& resources,
    const HardwareProfile& profile,
    ResourcePolicy policy) {
    SelectionDecision decision;

    // 資源不足の扱いは方針で分ける。Reject は止め、WarnOnly は警告にする
    const auto issue = [&](SelectionBlock block, const std::string& message) -> bool {
        if (policy == ResourcePolicy::Reject) {
            decision.allowed = false;
            decision.block = block;
            decision.message = message;
            return false;
        }
        decision.warnings.push_back(message);
        return true;
    };

    // GPU 必須は、方針によらず GPU が無ければ止める
    if (resources.gpu && *resources.gpu == GpuPolicy::GpuRequired && !profile.gpu_available) {
        decision.allowed = false;
        decision.block = SelectionBlock::GpuRequiredWithoutGpu;
        decision.message = "GPU が必要ですが、この環境には GPU がありません";
        return decision;
    }
    if (resources.gpu && *resources.gpu == GpuPolicy::GpuRecommended && !profile.gpu_available) {
        decision.warnings.push_back("GPU を推奨しますが、GPU が無いため CPU で動かします（遅くなる見込みです）");
    }

    if (resources.ram_mb) {
        if (!profile.ram_mb) {
            decision.warnings.push_back("メモリ量が不明のため、必要な " + std::to_string(*resources.ram_mb) + " MB を確かめられません");
        } else if (*profile.ram_mb < *resources.ram_mb) {
            if (!issue(SelectionBlock::InsufficientRam,
                       "メモリが不足しています（必要 " + std::to_string(*resources.ram_mb) + " MB、利用可能 " +
                           std::to_string(*profile.ram_mb) + " MB）")) {
                return decision;
            }
        }
    }

    // VRAM は GPU を使う時だけ確かめる。CPU で動く場合は VRAM を使わない
    if (resources.vram_mb && profile.gpu_available) {
        if (!profile.vram_mb) {
            decision.warnings.push_back("VRAM 量が不明のため、必要な " + std::to_string(*resources.vram_mb) + " MB を確かめられません");
        } else if (*profile.vram_mb < *resources.vram_mb) {
            if (!issue(SelectionBlock::InsufficientVram,
                       "VRAM が不足しています（必要 " + std::to_string(*resources.vram_mb) + " MB、利用可能 " +
                           std::to_string(*profile.vram_mb) + " MB）")) {
                return decision;
            }
        }
    }

    if (resources.threads && *resources.threads > profile.cpu_threads) {
        if (!issue(SelectionBlock::InsufficientThreads,
                   "スレッド数が不足しています（必要 " + std::to_string(*resources.threads) + "、利用可能 " +
                       std::to_string(profile.cpu_threads) + "）")) {
            return decision;
        }
    }

    if (decision.warnings.empty()) {
        decision.message = "選択できます";
    } else {
        decision.message = "注意: " + decision.warnings.front();
    }
    return decision;
}

ModelLifetimeManager::ModelLifetimeManager(ModelLoadFn load, ModelUnloadFn unload, std::string fallback_key)
    : load_(std::move(load)), unload_(std::move(unload)), fallback_key_(std::move(fallback_key)) {}

void ModelLifetimeManager::register_model(const std::string& key) {
    registered_.insert(key);
}

bool ModelLifetimeManager::load_timed(const std::string& key, std::string* error, double* load_ms) {
    const auto started = std::chrono::steady_clock::now();
    std::string reason;
    const bool ok = load_ && load_(key, &reason);
    const auto elapsed = std::chrono::steady_clock::now() - started;
    *load_ms = std::chrono::duration<double, std::milli>(elapsed).count();
    metrics_.push_back(ModelLoadMetric{key, *load_ms, ok});
    if (ok) {
        loaded_.insert(key);
    } else if (error != nullptr) {
        *error = reason.empty() ? "読み込みに失敗しました: " + key : reason;
    }
    return ok;
}

void ModelLifetimeManager::unload_if_idle(const std::string& key) {
    if (loaded_.count(key) == 0) return;
    const auto refs = references_.find(key);
    if (refs != references_.end() && refs->second > 0) return;
    if (selected_ && *selected_ == key) return;
    if (unload_) unload_(key);
    loaded_.erase(key);
}

SelectResult ModelLifetimeManager::select(const std::string& key) {
    SelectResult result;
    if (registered_.count(key) == 0) {
        result.error = "登録されていないモデルです: " + key;
        result.selected = selected_ ? *selected_ : "";
        return result;
    }
    // 既に選ばれていて読み込み済みなら、何もしない
    if (selected_ && *selected_ == key && loaded_.count(key) > 0) {
        result.ok = true;
        result.selected = key;
        return result;
    }

    std::string error;
    double load_ms = 0.0;
    if (load_timed(key, &error, &load_ms)) {
        const std::optional<std::string> previous = selected_;
        selected_ = key;
        if (previous && *previous != key) {
            unload_if_idle(*previous);
        }
        result.ok = true;
        result.selected = key;
        result.load_ms = load_ms;
        return result;
    }

    // 読み込みに失敗したら、読み込み済みの前の選択を維持する
    result.load_ms = load_ms;
    result.error = error;
    if (selected_ && loaded_.count(*selected_) > 0) {
        result.selected = *selected_;
        return result;
    }

    // 前の選択も無ければ、代わりのモデル（fallback）を読む。要求が通らなかったことは ok=false で示す
    if (!fallback_key_.empty() && fallback_key_ != key) {
        double fallback_ms = 0.0;
        std::string fallback_error;
        if (load_timed(fallback_key_, &fallback_error, &fallback_ms)) {
            selected_ = fallback_key_;
            result.selected = fallback_key_;
            result.fallback_used = true;
            result.load_ms += fallback_ms;
        }
    }
    return result;
}

bool ModelLifetimeManager::acquire(const std::string& key) {
    if (registered_.count(key) == 0) return false;
    if (loaded_.count(key) == 0) {
        std::string error;
        double load_ms = 0.0;
        if (!load_timed(key, &error, &load_ms)) return false;
    }
    ++references_[key];
    return true;
}

void ModelLifetimeManager::release(const std::string& key) {
    const auto refs = references_.find(key);
    if (refs == references_.end() || refs->second == 0) return;
    --refs->second;
    if (refs->second == 0) {
        references_.erase(refs);
    }
    unload_if_idle(key);
}

bool ModelLifetimeManager::is_loaded(const std::string& key) const {
    return loaded_.count(key) > 0;
}

std::optional<std::string> ModelLifetimeManager::selected() const {
    return selected_;
}

std::size_t ModelLifetimeManager::loaded_count() const {
    return loaded_.size();
}

std::size_t ModelLifetimeManager::reference_count(const std::string& key) const {
    const auto refs = references_.find(key);
    return refs == references_.end() ? 0 : refs->second;
}

}  // namespace kadoka::othello
