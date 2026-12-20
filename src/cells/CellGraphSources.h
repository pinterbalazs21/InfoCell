#pragma once

#include <functional>
#include <string>
#include <vector>

#include "CellGraphSolver.h"

namespace infocell::cells::graph {

using Scenes = std::vector<CellArena>;
using Emit   = std::function<void(OpPtr, OpPtr)>;

struct CropBox
{
    int l = -1, t = -1, r = -1, b = -1;
    bool contains(int x, int y) const { return x >= l && x <= r && y >= t && y <= b; }
};

struct Island
{
    Scenes scenes;
    OpPtr prefix;
    OpPtr frame;
    OpPtr tail;
    std::vector<CropBox> boxes;
    std::vector<GraphDelta> delta;
    double score = 0;
    int round    = 0;
    OpPtr pending;
    std::vector<GridData> goals;
    int slack = 0;
};

struct SearchContext
{
    const Scenes& inputs;
    const Scenes& targets;
    const GridPairs& train;
    const SynthCapabilities& caps;
    SynthTelemetry& tel;
    int bg;
    ParseMode mode;
};

inline int gridH(const GridData& g) { return static_cast<int>(g.size()); }
inline int gridW(const GridData& g) { return g.empty() ? 0 : static_cast<int>(g[0].size()); }
std::vector<const CellArena*> arenaPointers(const Scenes& scenes);
std::vector<Box> toBoxes(const std::vector<CropBox>& boxes);
OpPtr combineSteps(const std::vector<OpPtr>& parts);

void explain(const SearchContext& ctx, const Island& node, const Emit& emit);

} // namespace infocell::cells::graph
