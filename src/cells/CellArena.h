#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

namespace infocell::cells {
class World;
}

namespace infocell::cells::graph {

using CellId = uint32_t;
using SlotId = uint16_t;
using TypeId = uint16_t;

constexpr CellId kNullCell = 0;
constexpr SlotId kNullSlot = 0;
constexpr TypeId kNullType = 0;

using GridData = std::vector<std::vector<int>>;

enum class ValKind : uint8_t
{
    Empty = 0,
    Int,
    Bool,
    Ref,
    Set
};

struct Val
{
    ValKind kind = ValKind::Empty;
    int64_t num  = 0;
    std::vector<CellId> items;

    static Val empty() { return {}; }
    static Val makeInt(int64_t v)
    {
        Val r;
        r.kind = ValKind::Int;
        r.num  = v;
        return r;
    }
    static Val makeBool(bool v)
    {
        Val r;
        r.kind = ValKind::Bool;
        r.num  = v ? 1 : 0;
        return r;
    }
    static Val makeRef(CellId c)
    {
        if (c == kNullCell) return {};
        Val r;
        r.kind = ValKind::Ref;
        r.num  = static_cast<int64_t>(c);
        return r;
    }
    static Val makeSet(std::vector<CellId> s)
    {
        Val r;
        r.kind  = ValKind::Set;
        r.items = std::move(s);
        return r;
    }

    bool isEmpty() const { return kind == ValKind::Empty; }
    int64_t asInt(int64_t fallback = 0) const { return kind == ValKind::Int ? num : (kind == ValKind::Bool ? num : fallback); }
    bool asBool() const { return kind == ValKind::Bool ? (num != 0) : (kind == ValKind::Int ? (num != 0) : !isEmpty()); }
    CellId asRef() const { return kind == ValKind::Ref ? static_cast<CellId>(num) : kNullCell; }

    bool operator==(const Val& o) const
    {
        if (kind != o.kind) return false;
        if (kind == ValKind::Set) return items == o.items;
        if (kind == ValKind::Empty) return true;
        return num == o.num;
    }
    bool operator!=(const Val& o) const { return !(*this == o); }
};

enum class ParseMode : uint8_t
{
    Parts4 = 0,
    Figs8,
    Multi8,
    ByColor
};

enum class EdgePolicy : uint8_t
{
    Stop = 0,
    Wrap,
    Bounce
};

enum class OrderKind : uint8_t
{
    StrictConflictFree = 0,
    Sequential,
    BySlotAsc,
    BySlotDesc,
    SequentialDesc
};

enum class QueryScope : uint8_t
{
    ActiveScene = 0,
    OriginalInput,
    EnvSlot,
    AllArena
};

struct SlotEntry
{
    SlotId slot = kNullSlot;
    Val val;
};

struct CellRecord
{
    TypeId type = kNullType;
    bool alive  = false;
    std::vector<SlotEntry> slots;
};

enum class SlotType : uint8_t
{
    Unknown = 0,
    Int,
    Bool,
    Color,
    Nominal,
    Ref,
    Set,
    Hidden,
    Coord
};

struct SlotDecl
{
    std::string slot;
    SlotType type = SlotType::Unknown;
    std::string target;
};

struct SymbolTable
{
    std::vector<std::string> slotNames { "" };
    std::unordered_map<std::string, SlotId> slotLookup;
    std::vector<std::string> typeNames { "" };
    std::unordered_map<std::string, TypeId> typeLookup;
    std::vector<std::string> textPool { "" };
    std::unordered_map<std::string, uint32_t> textLookup;

    SlotId internSlot(std::string_view name);
    SlotId findSlot(std::string_view name) const;
    const std::string& slotName(SlotId id) const;

    TypeId internType(std::string_view name);
    TypeId findType(std::string_view name) const;
    const std::string& typeName(TypeId id) const;

    uint32_t internText(std::string_view text);
    const std::string& getText(uint32_t id) const;

    std::unordered_map<TypeId, std::vector<SlotDecl>> declarations;
    void declare(std::string_view type, std::string_view slot, SlotType kind, std::string_view target = "");
    SlotType declaredType(std::string_view type, std::string_view slot) const;
};

class CellArena
{
public:
    static constexpr size_t kPageShift = 6;
    static constexpr size_t kPageSize  = 1ULL << kPageShift;
    static constexpr size_t kPageMask  = kPageSize - 1;

    struct Page
    {
        std::array<CellRecord, kPageSize> records;
    };

    struct Checkpoint
    {
        size_t numCells      = 0;
        size_t journalPos    = 0;
        uint64_t savedEpoch  = 0;
    };

    CellArena();
    explicit CellArena(std::shared_ptr<SymbolTable> symbols);

    SlotId internSlot(std::string_view name) { return m_symbols->internSlot(name); }
    SlotId findSlot(std::string_view name) const { return m_symbols->findSlot(name); }
    const std::string& slotName(SlotId id) const { return m_symbols->slotName(id); }

    TypeId internType(std::string_view name) { return m_symbols->internType(name); }
    TypeId findType(std::string_view name) const { return m_symbols->findType(name); }
    const std::string& typeName(TypeId id) const { return m_symbols->typeName(id); }

    uint32_t internText(std::string_view text) { return m_symbols->internText(text); }
    const std::string& getText(uint32_t id) const { return m_symbols->getText(id); }

    void declareSlot(std::string_view type, std::string_view slot, SlotType kind, std::string_view target = "") { m_symbols->declare(type, slot, kind, target); }
    std::vector<SlotDecl> declaredSlots(std::string_view type) const;
    SlotType declaredType(std::string_view type, std::string_view slot) const { return m_symbols->declaredType(type, slot); }
    CellId materializeSchema();

    CellId env() const { return m_env; }
    CellId activeScene() const;
    CellId originalInputScene() const;
    size_t cellCount() const { return m_numCells > 1 ? m_numCells - 1 : 0; }
    size_t liveCount() const;
    uint64_t mutationEpoch() const { return m_epoch; }
    uint64_t sceneVersion() const { return m_sceneVersion; }
    bool perceptsValid() const { return !m_perceptsStale; }
    uint64_t pageDetaches() const { return m_pageDetaches; }
    void resetPageDetaches() { m_pageDetaches = 0; }
    size_t sharedPageCountWith(const CellArena& other) const;

    Checkpoint checkpoint();
    void rollback(const Checkpoint& cp);
    void clearJournal();

    CellId create(TypeId type);
    CellId create(std::string_view typeName);
    bool alive(CellId c) const;
    TypeId typeOf(CellId c) const;

    bool has(CellId c, SlotId s) const;
    bool has(CellId c, std::string_view slotName) const;

    Val get(CellId c, SlotId s) const;
    Val get(CellId c, std::string_view slotName) const;

    void set(CellId c, SlotId s, Val v);
    void set(CellId c, std::string_view slotName, Val v);

    void erase(CellId c, SlotId s);
    void erase(CellId c, std::string_view slotName);
    void eraseCell(CellId c);

    void addToSet(CellId c, SlotId s, CellId item);
    void addToSet(CellId c, std::string_view slotName, CellId item);

    void mapPut(CellId mapCell, int64_t key, Val val);
    bool mapHas(CellId mapCell, int64_t key) const;
    Val mapGet(CellId mapCell, int64_t key) const;
    std::vector<std::pair<int64_t, Val>> mapEntries(CellId mapCell) const;

    std::vector<CellId> ofType(TypeId t) const;
    std::vector<CellId> ofType(std::string_view typeName) const;
    std::vector<CellId> inScene(CellId sceneCell, TypeId t) const;
    std::vector<CellId> inScene(CellId sceneCell, std::string_view typeName) const;
    std::vector<CellId> queryScoped(QueryScope scope, std::string_view typeName, std::string_view envSlot = "") const;
    const std::vector<SlotEntry>& slotsOf(CellId c) const;

    CellId loadGrid(const GridData& g, ParseMode mode = ParseMode::Parts4, bool enrich = true, int forcedBg = -1);
    void preserveInput();
    bool isInputCell(CellId id) const;
    CellId sourceOf(CellId gridCell) const { return get(gridCell, m_sSource).asRef(); }
    void linkSource(CellId source);
    static bool isLinkSlot(std::string_view slot);
    void trackWrites()
    {
        m_trackWrites = true;
        m_writes.clear();
    }
    bool isTrackingWrites() const { return m_trackWrites; }
    void stopTrackWrites()
    {
        m_trackWrites = false;
        m_writes.clear();
    }
    std::vector<std::pair<CellId, SlotId>> takeWrites()
    {
        auto w = std::move(m_writes);
        m_writes.clear();
        return w;
    }
    void resumeTrackWrites(std::vector<std::pair<CellId, SlotId>> prev)
    {
        m_trackWrites = true;
        m_writes      = std::move(prev);
    }
    const auto& writes() const { return m_writes; }
    void enrichGridPercepts(CellId gridCell, ParseMode mode = ParseMode::Parts4);
    std::optional<GridData> extractGrid(CellId gridCell = kNullCell) const;

    CellId loadString(std::string_view text);
    std::optional<std::string> extractString(CellId strCell = kNullCell) const;

    uint64_t stateHash() const;
    bool structurallyEqual(const CellArena& other) const;
    nlohmann::json summaryJson() const;

private:
    struct UndoEntry
    {
        enum Kind : uint8_t
        {
            SlotChange = 0,
            AliveChange
        } kind = SlotChange;
        CellId cell = kNullCell;
        SlotId slot = kNullSlot;
        Val oldVal;
        bool wasAlive = true;
        std::vector<SlotEntry> oldSlots;
    };

    using TypeBuckets = std::vector<std::vector<CellId>>;

    struct BridgeCache
    {
        CellId grid           = kNullCell;
        uint64_t sceneVersion = 0;
        uint64_t pixelEpoch   = 0;
        std::vector<std::array<int8_t, 5>> slots;
    };

    static constexpr size_t kPixelRefs   = 11;
    static constexpr size_t kPixelColors = 12;
    static constexpr size_t kPixelLinks  = 12;

    struct PixelRelations
    {
        CellId grid           = kNullCell;
        uint64_t sceneVersion = 0;
        int width             = 0;
        std::vector<CellId> pixels;
        std::vector<std::array<CellId, kPixelRefs>> refs;
        mutable std::vector<int8_t> period;
        mutable bool periodKnown = false;
    };

    void initStandardSymbols();
    const CellRecord& record(CellId c) const;
    CellRecord& mutableRecord(CellId c);
    TypeBuckets& mutableTypeBuckets();
    int bridgeSlotIndex(SlotId s) const;
    void ensureBridgeCache(CellId gridCell) const;
    const PixelRelations& ensurePixelRelations(CellId gridCell) const;
    Val pixelRelation(CellId pixel, SlotId s) const;
    Val pixelLink(CellId pixel, size_t link) const;
    const std::vector<CellId>& itemsOf(CellId c, SlotId s) const;

    std::shared_ptr<SymbolTable> m_symbols;
    std::vector<std::shared_ptr<Page>> m_pages;
    std::shared_ptr<TypeBuckets> m_byType;
    size_t m_numCells        = 0;
    CellId m_env             = kNullCell;
    uint64_t m_epoch         = 0;
    uint64_t m_sceneVersion  = 0;
    uint64_t m_gridPixelEpoch = 0;
    bool m_perceptsStale     = false;
    uint64_t m_pageDetaches  = 0;
    bool m_trackWrites       = false;
    std::vector<std::pair<CellId, SlotId>> m_writes;
    bool m_journaling = false;
    std::vector<UndoEntry> m_journal;
    mutable std::shared_ptr<const BridgeCache> m_bridgeCache;
    mutable std::array<std::shared_ptr<const PixelRelations>, 2> m_pixelRelations;
    std::array<SlotId, kPixelRefs> m_sPixelRefs {};
    std::array<SlotId, kPixelColors> m_sPixelColors {};
    std::array<SlotId, kPixelLinks> m_sPixelLinks {};
    SlotId m_sPeriodColor    = kNullSlot;
    SlotId m_sSource         = kNullSlot;
    SlotId m_sPixels         = kNullSlot;
    TypeId m_tPixel          = kNullType;
    SlotId m_sColor          = kNullSlot;
    SlotId m_sIndex          = kNullSlot;
    SlotId m_sSceneOwner     = kNullSlot;
    SlotId m_sBridgeColor    = kNullSlot;
    SlotId m_sRowBridge      = kNullSlot;
    SlotId m_sColBridge      = kNullSlot;
    SlotId m_sDiagBridge     = kNullSlot;
    SlotId m_sAntiDiagBridge = kNullSlot;
};

struct ExprNode;
struct PredNode;
struct OpNode;

using ExprPtr = std::shared_ptr<ExprNode>;
using PredPtr = std::shared_ptr<PredNode>;
using OpPtr   = std::shared_ptr<OpNode>;

enum class ArithOp : uint8_t
{
    Add = 0,
    Sub,
    Mul,
    Mod,
    Div
};

enum class AggOp : uint8_t
{
    RankDesc = 0,
    RankAsc,
    CountEq,
    Max,
    Min,
    Count
};

enum class CmpOp : uint8_t
{
    Eq = 0,
    Ne,
    Lt,
    Le,
    Gt,
    Ge
};

struct QueryNode
{
    std::string typeName;
    PredPtr where;
    QueryScope scope = QueryScope::ActiveScene;
    std::string scopeSlot;
};

enum class ExprKind : uint8_t
{
    LitInt = 0,
    LitBool,
    EnvRef,
    VarRef,
    CellConst,
    GetSlot,
    MapLookup,
    Arith,
    NewCell,
    Unique,
    UniqueValue,
    Aggregate
};

struct ExprNode
{
    ExprKind kind   = ExprKind::LitInt;
    int64_t intVal  = 0;
    bool boolVal    = false;
    CellId cellVal  = kNullCell;
    std::string name;
    ArithOp arith   = ArithOp::Add;
    AggOp agg       = AggOp::RankDesc;
    ExprPtr lhs;
    ExprPtr rhs;
    QueryNode query;

    static ExprPtr litInt(int64_t v);
    static ExprPtr litBool(bool v);
    static ExprPtr env();
    static ExprPtr var(std::string varName);
    static ExprPtr cellConst(CellId id);
    static ExprPtr get(ExprPtr base, std::string slotName);
    static ExprPtr mapGet(ExprPtr mapExpr, ExprPtr keyExpr);
    static ExprPtr binary(ArithOp op, ExprPtr a, ExprPtr b);
    static ExprPtr newCell(std::string typeName);
    static ExprPtr uniqueValue(QueryNode query, std::string slot);
    static ExprPtr unique(std::string typeName, PredPtr where, QueryScope scope = QueryScope::ActiveScene, std::string scopeSlot = "");
    static ExprPtr aggregate(AggOp op, QueryNode population, std::string slot, ExprPtr subject = nullptr);
};

enum class PredKind : uint8_t
{
    LitBool = 0,
    HasSlot,
    MapHas,
    Compare,
    And,
    Or,
    Not,
    CanStepObject
};

struct PredNode
{
    PredKind kind = PredKind::LitBool;
    EdgePolicy edge = EdgePolicy::Stop;
    bool boolVal  = true;
    CmpOp cmp     = CmpOp::Eq;
    std::string slotName;
    ExprPtr lhs;
    ExprPtr rhs;
    ExprPtr extra;
    PredPtr p1;
    PredPtr p2;

    static PredPtr lit(bool v);
    static PredPtr has(ExprPtr cellExpr, std::string slot);
    static PredPtr mapHas(ExprPtr mapExpr, ExprPtr keyExpr);
    static PredPtr compare(CmpOp op, ExprPtr a, ExprPtr b);
    static PredPtr and_(PredPtr a, PredPtr b);
    static PredPtr or_(PredPtr a, PredPtr b);
    static PredPtr not_(PredPtr a);
    static PredPtr canStep(ExprPtr objExpr, ExprPtr dxExpr, ExprPtr dyExpr, EdgePolicy edge = EdgePolicy::Stop);
};

enum class OpKind : uint8_t
{
    Seq = 0,
    SetSlot,
    EraseSlot,
    MapSet,
    If,
    For,
    Repeat,
    CropToCell,
    StepObject,
    StringAppend,
    StringReplace,
    OverlayPanels,
    StampAtAnchor,
    FillRegionFromSeed,
    Canvas
};

enum class Reduction : uint8_t
{
    Or,
    And,
    Xor,
    Diff
};

enum class OverlapPolicy : uint8_t
{
    First = 0,
    Last,
    ConflictFail
};

struct OrderSpec
{
    OrderKind kind = OrderKind::StrictConflictFree;
    std::string slotName;
};

struct OpNode
{
    OpKind kind = OpKind::Seq;
    std::string name;
    std::string strArg;
    int maxSteps    = 32;
    EdgePolicy edge       = EdgePolicy::Stop;
    Reduction reduction   = Reduction::Or;
    OverlapPolicy overlap = OverlapPolicy::First;
    bool refreshScene     = false;
    bool inner = false;
    bool eraseSource = false;
    bool enclosedOnly = false;
    OrderSpec order;
    QueryNode query;
    ExprPtr e1;
    ExprPtr e2;
    ExprPtr e3;
    ExprPtr e4;
    PredPtr cond;
    OpPtr body;
    OpPtr alt;
    std::vector<OpPtr> steps;

    static OpPtr seq(std::vector<OpPtr> items);
    static OpPtr set(ExprPtr target, std::string slot, ExprPtr val);
    static OpPtr erase(ExprPtr target, std::string slot);
    static OpPtr mapSet(ExprPtr mapExpr, ExprPtr keyExpr, ExprPtr valExpr);
    static OpPtr if_(PredPtr cond, OpPtr thenOp, OpPtr elseOp = nullptr);
    static OpPtr forEach(std::string varName, QueryNode q, OpPtr body, OrderSpec ord = {});
    static OpPtr repeat(OpPtr stepOp, PredPtr guard, int maxSteps = 32);
    static OpPtr crop(ExprPtr boxCellExpr, ParseMode mode = ParseMode::Parts4);
    static OpPtr stepObject(ExprPtr objExpr, ExprPtr dxExpr, ExprPtr dyExpr, EdgePolicy edge = EdgePolicy::Stop, ExprPtr stampColor = nullptr);
    static OpPtr overlayPanels(Reduction reduction, int transparentBg = -1, int outputBg = -1, OverlapPolicy overlap = OverlapPolicy::First);
    static OpPtr stampAtAnchor(ExprPtr tmpl, ExprPtr color, bool eraseSource = false);
    static OpPtr fillRegionFromSeed(PredPtr wall, bool enclosedOnly);
    static OpPtr canvas(ExprPtr width, ExprPtr height, ExprPtr fill);
    static OpPtr strAppend(ExprPtr chExpr);
    static OpPtr strReplace(std::string pat, std::string repl);
};

struct OpProgram
{
    OpPtr root;
    ParseMode parseMode = ParseMode::Parts4;
    int forcedBg        = -1;
};

enum class NativeSupport : uint8_t
{
    FullParity = 0,
    UnsupportedConstruct
};

bool isKernelOp(OpKind kind);

struct DomainAdapterSpec
{
    OpKind kind = OpKind::CropToCell;
    std::string_view name;
    std::string_view domain;
    std::vector<std::string_view> inputTypes;
    std::vector<std::string_view> outputTypes;
    std::string_view preconditions;
    std::string_view observableEffects;
    bool replacesScene = false;
    bool snapshotSafe  = false;
    double baseCost    = 1.0;
    std::optional<OpPtr> (*decompose)(const OpPtr&) = nullptr;
};

const std::vector<DomainAdapterSpec>& domainAdapters();
const DomainAdapterSpec* findDomainAdapter(OpKind kind);

CellId materializeProgramInArena(CellArena& arena, const OpProgram& prog);
OpProgram reconstructProgramFromArena(const CellArena& arena, CellId progCell);

struct ExecutionTrace
{
    int ticks = 0;
    std::vector<const OpNode*> activeLoops;
    std::vector<std::string> reads;
};

bool matchesCell(const CellArena& arena, const PredPtr& pred, const std::string& var, CellId id);
Val evaluateExpr(const CellArena& arena, const ExprPtr& expr, const std::string& var, CellId id);
std::string formatExpr(const ExprPtr& expr);
std::string formatPred(const PredPtr& pred);
double exprCostOf(const ExprPtr& expr);
double predCostOf(const PredPtr& pred);
bool executeProgram(CellArena& arena, const OpProgram& prog, int maxTicks = 20000, ExecutionTrace* trace = nullptr);

double programCost(const OpProgram& prog);
std::string formatProgram(const OpProgram& prog);

nlohmann::json programToJson(const OpProgram& prog);
OpProgram programFromJson(const nlohmann::json& j);

std::optional<GridData> replayGridProgramJson(const nlohmann::json& progJson, const GridData& input);
std::optional<std::string> replayStringProgramJson(const nlohmann::json& progJson, std::string_view input);

NativeSupport checkNativeOpSupport(const OpProgram& prog, std::string* reason = nullptr);
bool executeCoreOnNativeOpActivator(World& w, CellArena& arena, const OpProgram& prog);

} // namespace infocell::cells::graph
