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

}  // namespace kadoka::othello
