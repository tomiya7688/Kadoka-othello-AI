#include "kadoka_othello/config_layers.hpp"

#include <set>
#include <stdexcept>

#include "kadoka_othello/artifact_fingerprint.hpp"

namespace kadoka::othello {
namespace {

// 鍵は ns.name の形。名前空間と名前が空でなく、ドットはちょうど1つ
bool is_namespaced_key(const std::string& key) {
    const std::size_t dot = key.find('.');
    if (dot == std::string::npos || dot == 0 || dot + 1 == key.size()) return false;
    return key.find('.', dot + 1) == std::string::npos;
}

}  // namespace

std::map<std::string, ResolvedConfigValue> resolve_config(const std::vector<ConfigLayer>& layers) {
    std::map<std::string, ResolvedConfigValue> resolved;
    for (const ConfigLayer& layer : layers) {
        if (layer.name.empty()) {
            throw std::invalid_argument("config layer requires a name");
        }
        std::set<std::string> seen_in_layer;
        for (const ConfigEntry& entry : layer.entries) {
            if (!is_namespaced_key(entry.key)) {
                throw std::invalid_argument("config key must be namespace.name: " + entry.key);
            }
            if (!seen_in_layer.insert(entry.key).second) {
                throw std::invalid_argument("config key is set twice in layer " + layer.name + ": " + entry.key);
            }
            // 後ろの段が前の段を上書きする
            resolved[entry.key] = ResolvedConfigValue{entry.value, layer.name};
        }
    }
    return resolved;
}


std::vector<std::string> dump_effective_config(const std::map<std::string, ResolvedConfigValue>& resolved) {
    // std::map は鍵の昇順なので、その順に書く
    std::vector<std::string> lines;
    for (const auto& [key, resolved_value] : resolved) {
        lines.push_back(key + " = " + resolved_value.value + " (" + resolved_value.source + ")");
    }
    return lines;
}

std::string effective_config_fingerprint(const std::map<std::string, ResolvedConfigValue>& resolved) {
    std::string text;
    for (const auto& [key, resolved_value] : resolved) {
        // 長さ付きで書き、鍵と値の区切りが曖昧にならないようにする
        text += std::to_string(key.size()) + ":" + key + "=" + std::to_string(resolved_value.value.size()) + ":" +
                resolved_value.value + "\n";
    }
    return fingerprint_bytes("kadoka.effective_config.v1\n" + text);
}

std::map<std::string, ResolvedConfigValue> resolve_config_strict(
    const std::vector<ConfigLayer>& layers,
    const std::set<std::string>& known_keys) {
    for (const ConfigLayer& layer : layers) {
        for (const ConfigEntry& entry : layer.entries) {
            if (known_keys.count(entry.key) == 0) {
                throw std::invalid_argument("config key is not declared: " + entry.key);
            }
        }
    }
    return resolve_config(layers);
}

}  // namespace kadoka::othello
