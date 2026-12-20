#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "CellGraphSolver.h"

namespace infocell::cells::graph {

struct RecoveryTask
{
    std::string family;
    GridPairs train;
    GridData testIn, testOut;
    std::string truth;
};

std::vector<std::string> recoveryFamilies(bool validation);
std::vector<RecoveryTask> generateRecoveryTasks(int perFamily, uint32_t seed, bool validation);
std::vector<RecoveryTask> generateDepthTasks(const std::vector<std::vector<GridData>>& scenes, int perDepth, int maxDepth, uint32_t seed);

} // namespace infocell::cells::graph
