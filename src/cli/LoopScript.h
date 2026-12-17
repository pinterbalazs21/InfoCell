#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace infocell {
namespace cli {
namespace script {

using Grid  = std::vector<std::vector<int>>;
using Pairs = std::vector<std::pair<Grid, Grid>>;

struct CandidateProgram
{
    std::string text;
    double cost = 0;
    std::function<std::optional<Grid>(const Grid&)> predict;
};

std::vector<CandidateProgram> solveAll(const Pairs& train);
std::vector<CandidateProgram> proposePartial(const Pairs& train, int limit = 4);

} // namespace script
} // namespace cli
} // namespace infocell
