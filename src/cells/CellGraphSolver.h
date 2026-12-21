#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "CellArena.h"
#include "CellGraphInduction.h"

namespace infocell::cells::graph {

using GridPairs = std::vector<std::pair<GridData, GridData>>;

enum class SynthArm : uint8_t
{
    ArmA_GridOnly = 0,
    ArmB_ImmutableInput,
    ArmC_ForwardBindings,
    ArmD_DemandObligations
};

struct GraphDelta
{
    int pxErr           = 0;
    int dimErr          = 0;
    bool backgroundOnly = true;
    std::vector<CellId> changedObjects;
    std::vector<CellId> unmatchedTargets;
    double error = 0;
};

GraphDelta diffScenes(const CellArena& cur, const CellArena& target);

struct SynthCandidate
{
    OpProgram program;
    std::string dsl;
    double cost          = 0.0;
    int bindingsConsumed = 0;
    int foldsRecovered   = 0;
};

struct FoldFit
{
    size_t fold = 0;
    OpProgram program;
    double cost = 0;
    bool hit    = false;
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
    int vmTicks          = 0;
    int replayed         = 0;
    int producerAttempts = 0;
    int foldStates       = 0;
    int foldCandidates   = 0;
    int lopoTop1         = 0;
    int lopoPass2        = 0;
    int lopoCoverage     = 0;
    int lopoSilent       = 0;
    int deepestRound     = 0;
    bool exhausted       = false;
    uint64_t pageDetaches = 0;
    int64_t parseUs       = 0;
    int64_t selectUs      = 0;
    int64_t branchUs      = 0;
    int64_t hashUs        = 0;
    int64_t replayUs      = 0;
    int projectedIslands  = 0;
    int slackSteps        = 0;
    double startError     = -1;
    double bestError      = -1;
    std::string bestProgram;
    int background = -1;
    int backgroundAttempts = 0;
    void addBackgroundWork(const SynthTelemetry& other);
    std::vector<OpProgram> frames;
    InductionStats induction;
    std::vector<FoldFit> foldFits;
};

enum class SearchDirection : uint8_t
{
    None = 0,
    Forward,
    Backward
};

struct SynthCapabilities
{
    bool allowOriginalInputScope = false;
    bool allowForwardBindings    = false;
    bool allowDemandBindings     = false;
    bool allowTemplateBindings   = false;
    bool matchedMaps             = false;
    bool eraseInputOnCrop        = false;
    SearchDirection direction    = SearchDirection::None;
    int maxStates                = 64;
    int maxForwardBinds          = 8;
    int rounds                   = 3;
    int beam                     = 6;
    int slack                    = 0;
};

struct SynthConfig
{
    SynthArm arm        = SynthArm::ArmD_DemandObligations;
    int maxStates       = 64;
    int maxForwardBinds = 8;
    bool verifyLopo     = true;
    bool auditFolds     = false;
    int rounds          = 3;
    int beam            = 6;
    bool matchedMaps    = false;
    int slack           = 0;
};

SynthCapabilities capabilitiesFor(const SynthConfig& cfg);
const char* synthArmName(SynthArm arm);
std::optional<SynthArm> parseSynthArm(std::string_view text);

std::vector<SynthCandidate> synthesizePrograms(const GridPairs& train, const SynthConfig& cfg = {}, SynthTelemetry* telemetry = nullptr);
std::optional<GridData> predictWithArm(const OpProgram& prog, const GridData& input, SynthArm arm);

} // namespace infocell::cells::graph
