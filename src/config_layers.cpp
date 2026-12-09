#include "kadoka_othello/config_layers.hpp"

#include <set>
#include <stdexcept>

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

}  // namespace kadoka::othello
