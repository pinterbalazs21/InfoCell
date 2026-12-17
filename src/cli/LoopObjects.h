#pragma once

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace infocell {
namespace cli {
namespace objects {

using Grid      = std::vector<std::vector<int>>;
using Pairs     = std::vector<std::pair<Grid, Grid>>;
using TableLoop = std::function<std::map<int, int>(const std::map<int, int>&, const std::set<int>&)>;

struct CandidateProgram
{
    std::string text;
    double cost = 0;
    std::function<std::optional<Grid>(const Grid&, const TableLoop&)> predict;
};

std::vector<CandidateProgram> solveAll(const Pairs& train);
std::vector<CandidateProgram> proposePartial(const Pairs& train, int limit = 6);

} // namespace objects
} // namespace cli
} // namespace infocell
