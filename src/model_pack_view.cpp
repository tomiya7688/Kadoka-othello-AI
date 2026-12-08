#include "kadoka_othello/model_pack_view.hpp"

#include <cstdint>
#include <string>

namespace kadoka::othello {

namespace {

// 盤面の一覧を『8x8・10x10』の形にする
std::string board_list(const std::vector<std::size_t>& sizes) {
    std::string out;
    for (const std::size_t size : sizes) {
        if (!out.empty()) out += "・";
        out += std::to_string(size) + "x" + std::to_string(size);
    }
    return out;
}

// GPU の扱いを利用者向けの文にする
std::string gpu_text(const ModelResourceRequirements& resources) {
    if (!resources.gpu) return "未宣言";
    switch (*resources.gpu) {
        case GpuPolicy::CpuOnly: return "CPU のみ";
        case GpuPolicy::GpuOptional: return "GPU 任意（CPU でも動作）";
        case GpuPolicy::GpuRecommended: return "GPU 推奨";
        case GpuPolicy::GpuRequired: return "GPU 必須";
    }
    return "未宣言";
}

// 数値の項目を『項目 値』の文にする。未宣言なら『未宣言』
std::string number_or_undeclared(const std::string& label, const std::optional<std::uint64_t>& value, const std::string& unit) {
    if (!value) return label + " 未宣言";
    return label + " " + std::to_string(*value) + unit;
}

// 既定の利用不可の文
std::string default_unavailable_text(const CatalogEntry& entry) {
    if (entry.unavailable_reason == "not_installed") return "未導入です（取得して導入してください）";
    if (entry.unavailable_reason.empty()) return "";
    return "この環境では使えません（理由: " + entry.unavailable_reason + "）";
}

}  // namespace

ModelPackView build_model_pack_view(
    const ModelPackManifest& manifest,
    const CatalogEntry& entry,
    const UnavailableLabelHook& unavailable_hook) {
    ModelPackView view;
    view.title = manifest.id + " " + manifest.version;

    const bool advanced = manifest.model_class == ModelClass::Advanced;
    view.class_label = advanced ? "Advanced（資源の区分）" : "標準";
    if (advanced) view.advanced_notice = std::string(kAdvancedNotice);

    // 強さは宣言の目安だけを使い、資源の文には混ぜない
    view.strength_label = manifest.strength_estimate ? *manifest.strength_estimate : "未評価";

    const auto& resources = manifest.resources;
    view.resource_label = number_or_undeclared("メモリ", resources.ram_mb, " MB") + "・" +
                          number_or_undeclared("VRAM", resources.vram_mb, " MB") + "・" + gpu_text(resources) + "・" +
                          (resources.threads ? "CPU " + std::to_string(*resources.threads) + " スレッド" : std::string("CPU 未宣言")) + "・" +
                          (resources.expected_move_ms ? "想定 " + std::to_string(*resources.expected_move_ms) + " ms/手" : std::string("想定時間 未宣言"));

    view.board_label = board_list(manifest.capability.supported_board_sizes);
    view.variant_label = manifest.capability.supported_variants.size() > 1 ? "標準・ミゼール" : "標準";

    if (advanced) {
        std::uint64_t total = 0;
        for (const auto& artifact : manifest.artifacts) total += artifact.size_bytes;
        view.size_label = std::to_string(total) + " バイト（取得）";
    } else {
        view.size_label = "同梱";
    }

    // 導入が必要な Advanced は取得を示し、使えるのは導入済みかつ互換の時だけ
    view.download_required = advanced && !entry.installed;
    view.available = entry.installed && entry.compatible;
    if (!view.available) {
        std::string text;
        if (unavailable_hook) text = unavailable_hook(entry.unavailable_reason);
        if (text.empty()) text = default_unavailable_text(entry);
        view.unavailable_label = text;
    }
    return view;
}

}  // namespace kadoka::othello
