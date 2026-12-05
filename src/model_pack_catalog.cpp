#include "kadoka_othello/model_pack_catalog.hpp"

#include <algorithm>
#include <stdexcept>

#include "kadoka_othello/artifact_fingerprint.hpp"

namespace kadoka::othello {

std::string compute_pack_fingerprint(const ModelPackManifest& manifest) {
    return fingerprint_bytes(serialize_model_pack_manifest(manifest));
}

CatalogAddResult ModelPackCatalog::add(ModelPackRecord record) {
    // 登録前に宣言を検証し、fingerprint を確定させる
    validate_model_pack_manifest(record.manifest);
    record.fingerprint = compute_pack_fingerprint(record.manifest);

    for (auto& existing : records_) {
        if (existing.manifest.id != record.manifest.id || existing.manifest.version != record.manifest.version) {
            continue;
        }
        if (existing.fingerprint != record.fingerprint) {
            // 同じ版で中身が違うのは衝突。先に登録された宣言を残し、呼び出し側に知らせる
            return CatalogAddResult::VersionConflict;
        }
        // 同じ宣言の重複は無視する。導入済みの印だけは合わせる
        existing.installed = existing.installed || record.installed;
        return CatalogAddResult::DuplicateIgnored;
    }
    records_.push_back(std::move(record));
    return CatalogAddResult::Added;
}

std::vector<CatalogEntry> ModelPackCatalog::list(const CatalogFilter& filter) const {
    std::vector<CatalogEntry> entries;
    for (const auto& record : records_) {
        const auto& manifest = record.manifest;
        if (filter.model_class && *filter.model_class != manifest.model_class) continue;
        if (filter.installed && *filter.installed != record.installed) continue;

        CatalogEntry entry;
        entry.id = manifest.id;
        entry.version = manifest.version;
        entry.fingerprint = record.fingerprint;
        entry.model_class = manifest.model_class;
        entry.installed = record.installed;

        // 互換性は要求があるときだけ判定する。理由は構造化された値と一覧用の文字列の両方で持つ
        if (filter.request) {
            const auto check = check_compatibility(build_capability_for_pack(manifest), *filter.request);
            entry.compatible = check.ok;
            entry.capability_error = check.error;
        }
        if (filter.only_compatible && !entry.compatible) continue;

        if (!entry.installed) {
            entry.unavailable_reason = "not_installed";
        } else if (!entry.compatible) {
            entry.unavailable_reason = std::string(capability_error_name(entry.capability_error));
        }
        entries.push_back(std::move(entry));
    }

    std::sort(entries.begin(), entries.end(), [](const CatalogEntry& a, const CatalogEntry& b) {
        if (a.id != b.id) return a.id < b.id;
        return a.version < b.version;
    });
    return entries;
}

const ModelPackRecord* ModelPackCatalog::find(const std::string& id, const std::string& version) const {
    for (const auto& record : records_) {
        if (record.manifest.id == id && record.manifest.version == version) {
            return &record;
        }
    }
    return nullptr;
}

}  // namespace kadoka::othello
