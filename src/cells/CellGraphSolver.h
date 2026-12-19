#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "CellArena.h"

namespace infocell::cells::graph {

using GridPairs = std::vector<std::pair<GridData, GridData>>;

enum class SynthArm : uint8_t
{
    ArmA_GridOnly = 0,
    ArmB_ImmutableInput,
    ArmC_ForwardBindings,
    ArmD_DemandObligations
};

struct SynthCandidate
{
    OpProgram program;
    std::string dsl;
    double cost          = 0.0;
    int bindingsConsumed = 0;
};

struct SynthTelemetry
{
    SynthArm arm            = SynthArm::ArmD_DemandObligations;
    int candidatesGenerated = 0;
    int statesExpanded      = 0;
    int bindingsConsumed    = 0;
    size_t peakArenaCells   = 0;
    double winningCost      = 0.0;
    std::string winningDsl;
};

struct SynthConfig
{
    SynthArm arm        = SynthArm::ArmD_DemandObligations;
    int maxStates       = 64;
    int maxForwardBinds = 8;
    bool verifyLopo     = true;
};

const char* synthArmName(SynthArm arm);
std::optional<SynthArm> parseSynthArm(std::string_view text);

std::vector<SynthCandidate> synthesizePrograms(const GridPairs& train, const SynthConfig& cfg = {}, SynthTelemetry* telemetry = nullptr);
std::optional<GridData> predictWithArm(const OpProgram& prog, const GridData& input, SynthArm arm);

} // namespace infocell::cells::graph
