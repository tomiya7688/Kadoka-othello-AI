#include "kadoka_othello/metric_registry.hpp"

#include <cmath>
#include <sstream>
#include <stdexcept>

namespace kadoka::othello {
namespace {

// 名前は英小文字・数字・アンダースコアだけにする（識別子を比較しやすくするため）
bool is_snake_case(const std::string& text) {
    if (text.empty()) return false;
    for (const char ch : text) {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_';
        if (!ok) return false;
    }
    return true;
}

}  // namespace

std::string metric_key(const MetricDescriptor& descriptor) {
    return descriptor.ns + "." + descriptor.name + "@v" + std::to_string(descriptor.version);
}

void validate_metric_descriptor(const MetricDescriptor& descriptor) {
    if (descriptor.ns.empty() || !is_snake_case(descriptor.name)) {
        throw std::invalid_argument("metric namespace must be set and the name must be snake_case");
    }
    if (descriptor.unit.empty()) {
        throw std::invalid_argument("metric unit must not be empty");
    }
    if (descriptor.version == 0) {
        throw std::invalid_argument("metric version must be at least 1");
    }
}

std::string comparability_problem(
    const MetricDescriptor& lhs,
    const MetricDescriptor& rhs,
    bool same_family) {
    if (lhs.ns != rhs.ns || lhs.name != rhs.name) {
        return "different metrics: " + metric_key(lhs) + " and " + metric_key(rhs);
    }
    if (lhs.unit != rhs.unit) {
        return "unit differs: " + lhs.unit + " and " + rhs.unit;
    }
    if (lhs.version != rhs.version) {
        return "definition version differs for " + metric_key(lhs);
    }
    if (!same_family && !(lhs.comparable_across_families && rhs.comparable_across_families)) {
        return "metric " + metric_key(lhs) + " is not comparable across search families";
    }
    return {};
}

std::vector<MetricDescriptor> builtin_metric_registry() {
    // リーグの診断（League の metrics）の名前を、単位つきで登録する
    return {
        MetricDescriptor{"ai.time", "total_ai_think_us", "us", 1, true},
        MetricDescriptor{"ai.time", "max_ai_think_us", "us", 1, true},
        MetricDescriptor{"ai.search", "total_nodes", "nodes", 1, false},
        MetricDescriptor{"ai.search", "total_simulations", "simulations", 1, false},
        MetricDescriptor{"ai.search", "max_depth", "plies", 1, false},
        MetricDescriptor{"ai.search", "total_search_effort", "effort", 1, false},
    };
}

std::vector<std::string> comparison_warnings(
    const std::vector<MetricDescriptor>& metrics,
    bool same_family) {
    std::vector<std::string> warnings;
    if (same_family) return warnings;
    for (const MetricDescriptor& metric : metrics) {
        if (!metric.comparable_across_families) {
            warnings.push_back("warning: " + metric_key(metric) + " is not comparable across search families");
        }
    }
    return warnings;
}

std::optional<MetricDescriptor> league_metric_for_field(const std::string& field) {
    for (const MetricDescriptor& metric : builtin_metric_registry()) {
        if (metric.name == field) return metric;
    }
    return std::nullopt;
}

std::vector<std::string> metric_report_lines(
    const std::vector<MetricReading>& readings,
    bool same_family) {
    std::vector<std::string> lines;
    std::vector<MetricDescriptor> reported;
    for (const MetricReading& reading : readings) {
        validate_metric_descriptor(reading.descriptor);
        if (!std::isfinite(reading.value) || reading.value < 0.0) {
            throw std::invalid_argument("metric reading must be finite and non-negative: " +
                                        metric_key(reading.descriptor));
        }
        std::ostringstream line;
        line << metric_key(reading.descriptor) << " = " << reading.value << " " << reading.descriptor.unit;
        lines.push_back(line.str());
        reported.push_back(reading.descriptor);
    }
    for (const std::string& warning : comparison_warnings(reported, same_family)) {
        lines.push_back(warning);
    }
    return lines;
}

}  // namespace kadoka::othello
