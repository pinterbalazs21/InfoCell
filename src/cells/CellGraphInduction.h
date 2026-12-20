#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "CellArena.h"

namespace infocell::cells::graph {

constexpr int64_t kNoValue = INT64_MIN;

struct CellRef
{
    const CellArena* arena = nullptr;
    CellId id              = kNullCell;
    size_t demo            = 0;
};

struct TypedSlot
{
    std::string slot;
    SlotType type = SlotType::Unknown;
    std::string target;
};

struct Term
{
    ExprPtr expr;
    double cost   = 0;
    SlotType type = SlotType::Int;
    int depth     = 1;
};

struct InductionStats
{
    int termsIndexed    = 0;
    int obligations     = 0;
    int solved          = 0;
    int toolFinderCalls = 0;
    int toolFinderHits  = 0;
    std::map<std::string, int> residuals;
};

using Box = std::array<int, 4>;

struct MapSource
{
    std::string type, key, value;
    PredPtr filter;
    double cost = 0;
    std::vector<std::map<int64_t, int64_t>> maps;
    OpPtr builder() const;
    ExprPtr lookup(ExprPtr keyExpr, QueryScope scope) const;
};

struct KeyTerm
{
    Term term;
    std::vector<std::map<int64_t, int64_t>> required;
    std::map<int64_t, int64_t> merged;
    bool constant = false;
};

struct NumericRelation
{
    ArithOp op       = ArithOp::Add;
    int64_t constant = 0;
    bool constantFirst = false;
};

std::vector<TypedSlot> discoverSchema(const std::vector<const CellArena*>& scenes, std::string_view type, QueryScope scope = QueryScope::ActiveScene);
std::vector<Term> cellTerms(const std::vector<const CellArena*>& scenes, std::string_view type, const std::string& var);
std::vector<Term> sceneTerms(const std::vector<const CellArena*>& scenes, QueryScope scope);
std::vector<int64_t> evaluateCells(const Term& term, const std::vector<CellRef>& cells, const std::string& var);
std::vector<int64_t> evaluateScenes(const Term& term, const std::vector<const CellArena*>& scenes);

struct CellTable
{
    std::string type, var;
    std::vector<CellRef> cells;
    std::vector<TypedSlot> schema;
    std::vector<Term> terms, sceneColors;
    std::vector<std::vector<int64_t>> values, sceneValues;
    std::vector<std::vector<int64_t>> links;
};

CellTable indexCells(std::string_view type, const std::string& var, std::vector<CellRef> cells, InductionStats* stats = nullptr);
void keepSlots(CellTable& table, const std::set<std::string>& slots);
std::vector<PredPtr> induceSelectors(const CellTable& table, const std::vector<size_t>& pos, const std::vector<size_t>& neg, int limit, bool rejectChance = false);
std::vector<PredPtr> induceSelectors(std::string_view type, const std::string& var, const std::vector<CellRef>& pos, const std::vector<CellRef>& neg, int limit, InductionStats* stats = nullptr);
std::vector<PredPtr> extremalSelectors(const std::vector<const CellArena*>& scenes, std::string_view type, const std::string& var);
std::vector<ExprPtr> solveCellValues(std::string_view type, const std::string& var, const std::vector<CellRef>& cells, const std::vector<int64_t>& goal, int limit, InductionStats* stats = nullptr);
std::vector<ExprPtr> solveSceneValues(const std::vector<const CellArena*>& scenes, const std::vector<int64_t>& goal, QueryScope emitScope, const std::vector<Box>* boxes, int limit, InductionStats* stats = nullptr);
std::vector<ExprPtr> solveSizes(const std::vector<const CellArena*>& scenes, const std::vector<int64_t>& goal, const std::string& axis, int limit, InductionStats* stats = nullptr);
std::optional<ExprPtr> solveSceneValue(const std::vector<const CellArena*>& scenes, const std::vector<int64_t>& goal, QueryScope emitScope, const std::vector<Box>* boxes, InductionStats* stats = nullptr);
std::vector<MapSource> mapSourceCatalog(const std::vector<const CellArena*>& scenes, const std::vector<Box>* boxes);
std::vector<MapSource> solveMapSources(const std::vector<const CellArena*>& scenes, const std::vector<std::map<int64_t, int64_t>>& required, const std::vector<Box>* boxes, InductionStats* stats = nullptr);
std::vector<KeyTerm> functionalKeys(std::string_view type, const std::string& var, const std::vector<CellRef>& cells, const std::vector<int64_t>& goal, size_t demos, int limit);
OpPtr literalTable(const std::map<int64_t, int64_t>& table);
std::vector<NumericRelation> toolFinderRelations(const std::vector<std::pair<int64_t, int64_t>>& pairs);
void recordResidual(InductionStats* stats, const std::string& need);

} // namespace infocell::cells::graph
