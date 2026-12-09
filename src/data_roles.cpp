#include "kadoka_othello/data_roles.hpp"

#include <map>
#include <stdexcept>

namespace kadoka::othello {
namespace {

// 役割の厳しさ（大きいほど厳しい）
int strictness(DataRole role) {
    switch (role) {
        case DataRole::Training:
            return 0;
        case DataRole::Tuning:
            return 1;
        case DataRole::Benchmark:
            return 2;
        case DataRole::FinalHoldout:
            return 3;
    }
    return 0;
}

const char* role_name(DataRole role) {
    switch (role) {
        case DataRole::Training:
            return "training";
        case DataRole::Tuning:
            return "tuning";
        case DataRole::Benchmark:
            return "benchmark";
        case DataRole::FinalHoldout:
            return "final_holdout";
    }
    return "unknown";
}

}  // namespace

void check_role_disjoint(const std::vector<RoleAssignment>& assignments) {
    std::map<std::string, DataRole> seen;
    for (const RoleAssignment& assignment : assignments) {
        for (const std::string& game : assignment.game_ids) {
            const auto found = seen.find(game);
            if (found != seen.end() && found->second != assignment.role) {
                throw std::invalid_argument("game " + game + " appears in both " +
                                            role_name(found->second) + " and " + role_name(assignment.role));
            }
            seen.emplace(game, assignment.role);
        }
    }
}

DataRole inherited_role(const std::vector<DataRole>& parents) {
    DataRole strictest = DataRole::Training;
    for (const DataRole parent : parents) {
        if (strictness(parent) > strictness(strictest)) strictest = parent;
    }
    return strictest;
}

void check_final_holdout_isolated(
    const std::set<std::string>& training_and_tuning,
    const std::set<std::string>& final_holdout) {
    for (const std::string& game : final_holdout) {
        if (training_and_tuning.count(game) != 0) {
            throw std::invalid_argument("final holdout game " + game + " was used for training or tuning");
        }
    }
}

std::string leakage_audit_json(const std::vector<RoleAssignment>& assignments, const std::string& at) {
    std::string verdict = "passed";
    std::string violation = "none";
    try {
        check_role_disjoint(assignments);
    } catch (const std::invalid_argument& error) {
        verdict = "failed";
        violation = error.what();
    }
    std::string counts;
    for (std::size_t index = 0; index < assignments.size(); ++index) {
        if (index > 0) counts += ",";
        counts += "{\"role\":\"" + std::string(role_name(assignments[index].role)) + "\",\"games\":" +
                  std::to_string(assignments[index].game_ids.size()) + "}";
    }
    std::string escaped;
    for (const char ch : violation) {
        if (ch == '"' || ch == '\\') escaped.push_back('\\');
        escaped.push_back(ch);
    }
    return "{\"format\":\"kadoka.leakage_audit.v1\",\"at\":\"" + at + "\",\"verdict\":\"" + verdict +
           "\",\"violation\":\"" + escaped + "\",\"roles\":[" + counts + "]}";
}

}  // namespace kadoka::othello
