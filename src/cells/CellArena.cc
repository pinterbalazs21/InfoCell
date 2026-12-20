#include "CellArena.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <queue>
#include <set>
#include <sstream>
#include <tuple>
#include <utility>

#include "Cells.h"
#include "Op.h"
#include "OpActivator.h"
#include "World.h"

namespace infocell::cells::graph {

namespace {

uint64_t mixHash(uint64_t h, uint64_t v)
{
    v ^= v >> 33;
    v *= 0xff51afd7ed558ccdULL;
    v ^= v >> 33;
    h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
    return h;
}

uint64_t strHash(std::string_view s)
{
    uint64_t h = 1469598103934665603ULL;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h;
}

constexpr std::array<std::string_view, 12> kLinkSlots { "tile", "block", "inset", "part", "tileX", "tileY", "bounce", "turned", "layer0", "layer1", "layer2", "layer3" };

int detectBackground(const GridData& g)
{
    if (g.empty() || g[0].empty()) return 0;
    std::array<int, 10> cnt {};
    int h = static_cast<int>(g.size());
    int w = static_cast<int>(g[0].size());
    for (auto& r : g) {
        for (int c : r) {
            if (c >= 0 && c < 10) ++cnt[c];
        }
    }
    int most = static_cast<int>(std::max_element(cnt.begin(), cnt.end()) - cnt.begin());
    int area = h * w;
    if (!cnt[0] || (most != 0 && cnt[most] * 2 > area && cnt[most] >= 4 * cnt[0])) {
        return most;
    }
    return 0;
}

} // namespace

SlotId SymbolTable::internSlot(std::string_view name)
{
    std::string key(name);
    auto it = slotLookup.find(key);
    if (it != slotLookup.end()) return it->second;
    SlotId id = static_cast<SlotId>(slotNames.size());
    slotNames.push_back(key);
    slotLookup.emplace(std::move(key), id);
    return id;
}

SlotId SymbolTable::findSlot(std::string_view name) const
{
    auto it = slotLookup.find(std::string(name));
    return it == slotLookup.end() ? kNullSlot : it->second;
}

const std::string& SymbolTable::slotName(SlotId id) const
{
    static const std::string kEmpty;
    return id < slotNames.size() ? slotNames[id] : kEmpty;
}

TypeId SymbolTable::internType(std::string_view name)
{
    std::string key(name);
    auto it = typeLookup.find(key);
    if (it != typeLookup.end()) return it->second;
    TypeId id = static_cast<TypeId>(typeNames.size());
    typeNames.push_back(key);
    typeLookup.emplace(std::move(key), id);
    return id;
}

TypeId SymbolTable::findType(std::string_view name) const
{
    auto it = typeLookup.find(std::string(name));
    return it == typeLookup.end() ? kNullType : it->second;
}

const std::string& SymbolTable::typeName(TypeId id) const
{
    static const std::string kEmpty;
    return id < typeNames.size() ? typeNames[id] : kEmpty;
}

uint32_t SymbolTable::internText(std::string_view text)
{
    std::string key(text);
    auto it = textLookup.find(key);
    if (it != textLookup.end()) return it->second;
    uint32_t id = static_cast<uint32_t>(textPool.size());
    textPool.push_back(key);
    textLookup.emplace(std::move(key), id);
    return id;
}

const std::string& SymbolTable::getText(uint32_t id) const
{
    static const std::string kEmpty;
    return id < textPool.size() ? textPool[id] : kEmpty;
}

void SymbolTable::declare(std::string_view type, std::string_view slot, SlotType kind, std::string_view target)
{
    auto& decls = declarations[internType(type)];
    internSlot(slot);
    for (auto& d : decls)
        if (d.slot == slot) {
            d.type   = kind;
            d.target = target;
            return;
        }
    decls.push_back({ std::string(slot), kind, std::string(target) });
}

SlotType SymbolTable::declaredType(std::string_view type, std::string_view slot) const
{
    auto it = declarations.find(findType(type));
    if (it == declarations.end())
        return SlotType::Unknown;
    for (auto& d : it->second)
        if (d.slot == slot)
            return d.type;
    return SlotType::Unknown;
}

CellArena::CellArena()
    : m_symbols(std::make_shared<SymbolTable>())
    , m_byType(std::make_shared<TypeBuckets>())
{
    m_pages.push_back(std::make_shared<Page>());
    m_numCells = 1;
    initStandardSymbols();
    m_env   = create("Env");
    m_epoch = 0;
}

CellArena::CellArena(std::shared_ptr<SymbolTable> symbols)
    : m_symbols(symbols ? std::move(symbols) : std::make_shared<SymbolTable>())
    , m_byType(std::make_shared<TypeBuckets>())
{
    m_pages.push_back(std::make_shared<Page>());
    m_numCells = 1;
    initStandardSymbols();
    m_env   = create("Env");
    m_epoch = 0;
}

void CellArena::initStandardSymbols()
{
    for (std::string_view t : { "Env", "Grid", "Pixel", "Object", "Hole", "Panel", "Pair", "Map", "MapEntry", "String", "Symbol", "ProgAst", "OpAst", "ExprAst", "PredAst", "QueryAst" }) {
        internType(t);
    }
    for (std::string_view s : { "scene", "input", "sceneOwner", "out", "reg0", "reg1", "map0", "x", "y", "color", "width", "height", "bg", "area", "colors", "left", "top", "right", "bottom", "pixels", "objects", "holes", "panels", "pairs", "islands", "inside", "owner", "owners", "container", "panel", "localX", "localY", "from", "to", "dx", "dy", "entries", "key", "value", "symbols", "length", "ch", "index", "next", "prev", "isHollowFrame", "fgArea", "isLargest", "kind", "nameSym", "strArgSym", "intVal", "boolVal", "cellVal", "arith", "cmp", "maxSteps", "edge", "orderKind", "orderSlotSym", "query", "queryScope", "scopeSlotSym", "typeSym", "where", "lhs", "rhs", "extra", "p1", "p2", "e1", "e2", "e3", "e4", "cond", "body", "alt", "steps", "root", "parseMode", "forcedBg", "overlap", "bridgeColor", "rowBridge", "columnBridge", "diagonalBridge", "antiDiagonalBridge" }) {
        internSlot(s);
    }
    using T = SlotType;
    for (auto [type, slot, kind, target] : std::initializer_list<std::tuple<const char*, const char*, SlotType, const char*>> {
             { "Grid", "width", T::Int, "" }, { "Grid", "height", T::Int, "" }, { "Grid", "bg", T::Color, "" },
             { "Grid", "mostFgColor", T::Color, "" }, { "Grid", "leastFgColor", T::Color, "" },
             { "Grid", "objectCount", T::Int, "" }, { "Grid", "holeCount", T::Int, "" }, { "Grid", "panelCount", T::Int, "" }, { "Grid", "pairCount", T::Int, "" },
             { "Grid", "objects", T::Set, "Object" }, { "Grid", "holes", T::Set, "Hole" }, { "Grid", "panels", T::Set, "Panel" }, { "Grid", "pairs", T::Set, "Pair" },
             { "Grid", "pixels", T::Hidden, "Pixel" }, { "Grid", "parseMode", T::Hidden, "" }, { "Grid", "source", T::Hidden, "" }, { "Grid", "forcedBg", T::Hidden, "" },
             { "Object", "color", T::Color, "" }, { "Object", "colors", T::Int, "" }, { "Object", "area", T::Int, "" },
             { "Object", "left", T::Coord, "" }, { "Object", "top", T::Coord, "" }, { "Object", "right", T::Coord, "" }, { "Object", "bottom", T::Coord, "" },
             { "Object", "width", T::Int, "" }, { "Object", "height", T::Int, "" }, { "Object", "holeCount", T::Int, "" },
             { "Object", "isHollowFrame", T::Bool, "" }, { "Object", "isRect", T::Bool, "" }, { "Object", "isLine", T::Bool, "" }, { "Object", "touchesBorder", T::Bool, "" },
             { "Object", "shapeHash", T::Nominal, "" }, { "Object", "d8ShapeHash", T::Nominal, "" },
             { "Object", "twin", T::Ref, "Object" }, { "Object", "inBbox", T::Ref, "Object" }, { "Object", "inside", T::Ref, "Hole" },
             { "Object", "dockDx", T::Hidden, "" }, { "Object", "dockDy", T::Hidden, "" },
             { "Object", "holes", T::Set, "Hole" }, { "Object", "pixels", T::Hidden, "Pixel" },
             { "Hole", "area", T::Int, "" }, { "Hole", "left", T::Coord, "" }, { "Hole", "top", T::Coord, "" }, { "Hole", "right", T::Coord, "" }, { "Hole", "bottom", T::Coord, "" },
             { "Hole", "width", T::Int, "" }, { "Hole", "height", T::Int, "" }, { "Hole", "islandCount", T::Int, "" },
             { "Hole", "container", T::Ref, "Object" }, { "Hole", "islands", T::Set, "Object" }, { "Hole", "pixels", T::Hidden, "Pixel" },
             { "Panel", "left", T::Coord, "" }, { "Panel", "top", T::Coord, "" }, { "Panel", "right", T::Coord, "" }, { "Panel", "bottom", T::Coord, "" },
             { "Panel", "width", T::Int, "" }, { "Panel", "height", T::Int, "" }, { "Panel", "area", T::Int, "" }, { "Panel", "fgArea", T::Int, "" },
             { "Panel", "distinctColors", T::Int, "" }, { "Panel", "uniqueColor", T::Color, "" }, { "Panel", "colorMask", T::Nominal, "" }, { "Panel", "pixels", T::Hidden, "Pixel" },
             { "Pair", "from", T::Color, "" }, { "Pair", "to", T::Color, "" }, { "Pair", "dx", T::Int, "" }, { "Pair", "dy", T::Int, "" }, { "Pair", "pixels", T::Hidden, "Pixel" },
             { "Pixel", "x", T::Hidden, "" }, { "Pixel", "y", T::Hidden, "" }, { "Pixel", "color", T::Color, "" }, { "Pixel", "owner", T::Ref, "Object" }, { "Pixel", "panel", T::Ref, "Panel" },
             { "Pixel", "localX", T::Coord, "" }, { "Pixel", "localY", T::Coord, "" }, { "Pixel", "index", T::Hidden, "" },
             { "Pixel", "bridgeColor", T::Color, "" }, { "Pixel", "rowBridge", T::Color, "" }, { "Pixel", "columnBridge", T::Color, "" },
             { "Pixel", "diagonalBridge", T::Color, "" }, { "Pixel", "antiDiagonalBridge", T::Color, "" },
             { "Pixel", "seenLeft", T::Ref, "Object" }, { "Pixel", "seenRight", T::Ref, "Object" }, { "Pixel", "seenUp", T::Ref, "Object" }, { "Pixel", "seenDown", T::Ref, "Object" },
             { "Pixel", "touching", T::Ref, "Object" }, { "Pixel", "boxOf", T::Ref, "Object" }, { "Pixel", "hole", T::Ref, "Hole" },
             { "Pixel", "seenUpLeft", T::Ref, "Object" }, { "Pixel", "seenUpRight", T::Ref, "Object" }, { "Pixel", "seenDownLeft", T::Ref, "Object" }, { "Pixel", "seenDownRight", T::Ref, "Object" },
             { "Pixel", "leftColor", T::Color, "" }, { "Pixel", "rightColor", T::Color, "" }, { "Pixel", "upColor", T::Color, "" }, { "Pixel", "downColor", T::Color, "" },
             { "Pixel", "upLeftColor", T::Color, "" }, { "Pixel", "upRightColor", T::Color, "" }, { "Pixel", "downLeftColor", T::Color, "" }, { "Pixel", "downRightColor", T::Color, "" },
             { "Pixel", "periodColor", T::Color, "" }, { "Pixel", "mirrorXColor", T::Color, "" }, { "Pixel", "mirrorYColor", T::Color, "" }, { "Pixel", "halfTurnColor", T::Color, "" }, { "Pixel", "transposeColor", T::Color, "" },
             { "Pixel", "tile", T::Ref, "Pixel" }, { "Pixel", "block", T::Ref, "Pixel" }, { "Pixel", "inset", T::Ref, "Pixel" }, { "Pixel", "bounce", T::Ref, "Pixel" }, { "Pixel", "turned", T::Ref, "Pixel" }, { "Pixel", "part", T::Ref, "Panel" },
             { "Pixel", "layer0", T::Ref, "Pixel" }, { "Pixel", "layer1", T::Ref, "Pixel" }, { "Pixel", "layer2", T::Ref, "Pixel" }, { "Pixel", "layer3", T::Ref, "Pixel" },
             { "Pixel", "tileX", T::Coord, "" }, { "Pixel", "tileY", T::Coord, "" } })
        if (m_symbols->declaredType(type, slot) == SlotType::Unknown)
            m_symbols->declare(type, slot, kind, target);
    m_tPixel          = findType("Pixel");
    m_sColor          = findSlot("color");
    m_sIndex          = findSlot("index");
    m_sSceneOwner     = findSlot("sceneOwner");
    m_sBridgeColor    = findSlot("bridgeColor");
    m_sRowBridge      = findSlot("rowBridge");
    m_sColBridge      = findSlot("columnBridge");
    m_sDiagBridge     = findSlot("diagonalBridge");
    m_sAntiDiagBridge = findSlot("antiDiagonalBridge");
    m_sPixelRefs      = { internSlot("seenLeft"), internSlot("seenRight"), internSlot("seenUp"), internSlot("seenDown"), internSlot("touching"), internSlot("boxOf"), internSlot("hole"),
                          internSlot("seenUpLeft"), internSlot("seenUpRight"), internSlot("seenDownLeft"), internSlot("seenDownRight") };
    m_sPixelColors    = { internSlot("mirrorXColor"), internSlot("mirrorYColor"), internSlot("halfTurnColor"), internSlot("transposeColor"),
                          internSlot("leftColor"), internSlot("rightColor"), internSlot("upColor"), internSlot("downColor"),
                          internSlot("upLeftColor"), internSlot("upRightColor"), internSlot("downLeftColor"), internSlot("downRightColor") };
    for (size_t i = 0; i < kPixelLinks; ++i)
        m_sPixelLinks[i] = internSlot(kLinkSlots[i]);
    m_sPeriodColor = internSlot("periodColor");
    m_sSource = internSlot("source");
    m_sPixels = internSlot("pixels");
    if (m_byType->size() < m_symbols->typeNames.size()) {
        m_byType->resize(m_symbols->typeNames.size());
    }
}

const CellRecord& CellArena::record(CellId c) const
{
    return m_pages[c >> kPageShift]->records[c & kPageMask];
}

CellRecord& CellArena::mutableRecord(CellId c)
{
    size_t pageIdx = c >> kPageShift;
    if (m_pages[pageIdx].use_count() > 1) {
        m_pages[pageIdx] = std::make_shared<Page>(*m_pages[pageIdx]);
        ++m_pageDetaches;
    }
    return m_pages[pageIdx]->records[c & kPageMask];
}

CellArena::TypeBuckets& CellArena::mutableTypeBuckets()
{
    if (m_byType.use_count() > 1) {
        m_byType = std::make_shared<TypeBuckets>(*m_byType);
    }
    return *m_byType;
}

CellId CellArena::activeScene() const
{
    return get(m_env, "scene").asRef();
}

CellId CellArena::originalInputScene() const
{
    CellId inp = get(m_env, "input").asRef();
    return inp != kNullCell ? inp : activeScene();
}

size_t CellArena::sharedPageCountWith(const CellArena& other) const
{
    size_t shared = 0;
    size_t n      = std::min(m_pages.size(), other.m_pages.size());
    for (size_t i = 0; i < n; ++i) {
        if (m_pages[i].get() == other.m_pages[i].get()) ++shared;
    }
    return shared;
}

CellArena::Checkpoint CellArena::checkpoint()
{
    m_journaling = true;
    return Checkpoint { m_numCells, m_journal.size(), m_epoch };
}

void CellArena::rollback(const Checkpoint& cp)
{
    while (m_journal.size() > cp.journalPos) {
        UndoEntry e = std::move(m_journal.back());
        m_journal.pop_back();
        if (e.cell >= cp.numCells) continue;
        CellRecord& rec = mutableRecord(e.cell);
        if (e.kind == UndoEntry::AliveChange) {
            rec.alive = e.wasAlive;
            rec.slots = std::move(e.oldSlots);
        } else {
            if (e.oldVal.isEmpty()) {
                rec.slots.erase(std::remove_if(rec.slots.begin(), rec.slots.end(), [s = e.slot](const SlotEntry& se) { return se.slot == s; }), rec.slots.end());
            } else {
                bool found = false;
                for (auto& se : rec.slots) {
                    if (se.slot == e.slot) {
                        se.val = std::move(e.oldVal);
                        found  = true;
                        break;
                    }
                }
                if (!found) rec.slots.push_back(SlotEntry { e.slot, std::move(e.oldVal) });
            }
        }
    }
    if (m_numCells > cp.numCells) {
        auto& buckets = mutableTypeBuckets();
        for (size_t id = cp.numCells; id < m_numCells; ++id) {
            CellId cid      = static_cast<CellId>(id);
            CellRecord& rec = mutableRecord(cid);
            if (rec.type < buckets.size()) {
                auto& vec = buckets[rec.type];
                while (!vec.empty() && vec.back() >= cp.numCells) vec.pop_back();
                vec.erase(std::remove_if(vec.begin(), vec.end(), [ lim = static_cast<CellId>(cp.numCells) ](CellId x) { return x >= lim; }), vec.end());
            }
            rec = CellRecord {};
        }
        m_numCells      = cp.numCells;
        size_t reqPages = (m_numCells + kPageSize - 1) >> kPageShift;
        if (reqPages == 0) reqPages = 1;
        if (m_pages.size() > reqPages) m_pages.resize(reqPages);
    }
    m_epoch = cp.savedEpoch;
    if (m_journal.empty()) m_journaling = false;
}

void CellArena::clearJournal()
{
    m_journal.clear();
    m_journaling = false;
}

std::vector<SlotDecl> CellArena::declaredSlots(std::string_view type) const
{
    auto it = m_symbols->declarations.find(findType(type));
    return it == m_symbols->declarations.end() ? std::vector<SlotDecl> {} : it->second;
}

CellId CellArena::materializeSchema()
{
    static const char* kNames[] = { "Unknown", "Int", "Bool", "Color", "Nominal", "Ref", "Set", "Hidden", "Coord" };
    CellId schema = create("Schema");
    std::vector<std::pair<std::string, TypeId>> types;
    for (auto& [t, _] : m_symbols->declarations)
        types.emplace_back(typeName(t), t);
    std::sort(types.begin(), types.end());
    std::vector<CellId> typeCells;
    for (auto& [name, t] : types) {
        CellId tc = create("TypeDef");
        set(tc, "nameSym", Val::makeInt(internText(name)));
        std::vector<CellId> slotCells;
        for (auto& d : m_symbols->declarations.at(t)) {
            CellId sc = create("SlotDef");
            set(sc, "nameSym", Val::makeInt(internText(d.slot)));
            set(sc, "valueType", Val::makeInt(internText(kNames[static_cast<int>(d.type)])));
            if (!d.target.empty())
                set(sc, "targetSym", Val::makeInt(internText(d.target)));
            set(sc, "owner", Val::makeRef(tc));
            slotCells.push_back(sc);
        }
        set(tc, "slots", Val::makeSet(std::move(slotCells)));
        typeCells.push_back(tc);
    }
    set(schema, "types", Val::makeSet(std::move(typeCells)));
    return schema;
}

size_t CellArena::liveCount() const
{
    size_t n = 0;
    for (size_t i = 1; i < m_numCells; ++i) {
        if (record(static_cast<CellId>(i)).alive) ++n;
    }
    return n;
}

CellId CellArena::create(TypeId type)
{
    CellId id      = static_cast<CellId>(m_numCells++);
    size_t pageIdx = id >> kPageShift;
    while (pageIdx >= m_pages.size()) {
        m_pages.push_back(std::make_shared<Page>());
    }
    CellRecord& rec = mutableRecord(id);
    rec.type        = type;
    rec.alive       = true;
    rec.slots.clear();

    auto& buckets = mutableTypeBuckets();
    if (type >= buckets.size()) {
        buckets.resize(static_cast<size_t>(type) + 1);
    }
    buckets[type].push_back(id);
    ++m_epoch;
    return id;
}

CellId CellArena::create(std::string_view typeName)
{
    return create(internType(typeName));
}

bool CellArena::alive(CellId c) const
{
    return c > 0 && c < m_numCells && record(c).alive;
}

TypeId CellArena::typeOf(CellId c) const
{
    return alive(c) ? record(c).type : kNullType;
}

int CellArena::bridgeSlotIndex(SlotId s) const
{
    if (s == m_sBridgeColor) return 0;
    if (s == m_sRowBridge) return 1;
    if (s == m_sColBridge) return 2;
    if (s == m_sDiagBridge) return 3;
    if (s == m_sAntiDiagBridge) return 4;
    return -1;
}

void CellArena::ensureBridgeCache(CellId gridCell) const
{
    if (m_bridgeCache && m_bridgeCache->grid == gridCell && m_bridgeCache->sceneVersion == m_sceneVersion && m_bridgeCache->pixelEpoch == m_gridPixelEpoch) {
        return;
    }
    auto cache          = std::make_shared<BridgeCache>();
    cache->grid         = gridCell;
    cache->sceneVersion = m_sceneVersion;
    cache->pixelEpoch   = m_gridPixelEpoch;
    auto gOpt           = extractGrid(gridCell);
    if (gOpt && !gOpt->empty() && !(*gOpt)[0].empty()) {
        const GridData& g = *gOpt;
        int h             = static_cast<int>(g.size());
        int w             = static_cast<int>(g[0].size());
        int bg            = static_cast<int>(get(gridCell, "bg").asInt(0));
        cache->slots.assign(static_cast<size_t>(w * h), { -1, -1, -1, -1, -1 });
        auto connect = [&](int dx, int dy, int slotIdx) {
            auto inside = [=](int x, int y) { return x >= 0 && y >= 0 && x < w && y < h; };
            for (int j = 0; j < h; ++j)
                for (int i = 0; i < w; ++i) {
                    if (inside(i - dx, j - dy))
                        continue;
                    int last = bg;
                    for (int x = i, y = j; inside(x, y); x += dx, y += dy) {
                        if (g[y][x] == bg)
                            continue;
                        if (last == g[y][x]) {
                            for (int u = x - dx, v = y - dy; inside(u, v) && g[v][u] == bg; u -= dx, v -= dy) {
                                auto& entry   = cache->slots[static_cast<size_t>(v * w + u)];
                                entry[slotIdx] = static_cast<int8_t>(last);
                                if (entry[0] < 0)
                                    entry[0] = static_cast<int8_t>(last);
                            }
                        }
                        last = g[y][x];
                    }
                }
        };
        connect(1, 0, 1);
        connect(0, 1, 2);
        connect(1, 1, 3);
        connect(1, -1, 4);
    }
    m_bridgeCache = std::move(cache);
}

constexpr int kLookX[] = { -1, 1, 0, 0, -1, 1, -1, 1 };
constexpr int kLookY[] = { 0, 0, -1, 1, -1, -1, 1, 1 };

const CellArena::PixelRelations& CellArena::ensurePixelRelations(CellId gridCell) const
{
    auto current = [&](const auto& r) { return r && r->grid == gridCell && r->sceneVersion == m_sceneVersion; };
    if (current(m_pixelRelations[1]))
        std::swap(m_pixelRelations[0], m_pixelRelations[1]);
    if (current(m_pixelRelations[0]))
        return *m_pixelRelations[0];
    auto rel          = std::make_shared<PixelRelations>();
    rel->grid         = gridCell;
    rel->sceneVersion = m_sceneVersion;
    rel->width        = static_cast<int>(get(gridCell, "width").asInt(0));
    rel->pixels       = get(gridCell, "pixels").items;
    rel->refs.assign(rel->pixels.size(), {});
    int w = rel->width, h = w ? static_cast<int>(rel->pixels.size()) / w : 0;
    SlotId ownerSlot = findSlot("owner");
    std::vector<CellId> owner(rel->pixels.size(), kNullCell);
    for (size_t i = 0; i < rel->pixels.size(); ++i)
        owner[i] = get(rel->pixels[i], ownerSlot).asRef();
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            auto& refs = rel->refs[static_cast<size_t>(y * w + x)];
            CellId own = owner[static_cast<size_t>(y * w + x)];
            bool one   = true;
            for (int d = 0; d < 8; ++d)
                for (int u = x + kLookX[d], v = y + kLookY[d]; u >= 0 && v >= 0 && u < w && v < h; u += kLookX[d], v += kLookY[d]) {
                    CellId other = owner[static_cast<size_t>(v * w + u)];
                    if (other == kNullCell || other == own)
                        continue;
                    refs[static_cast<size_t>(d < 4 ? d : d + 3)] = other;
                    if (d < 4 && std::abs(u - x) + std::abs(v - y) == 1) {
                        one     = one && (refs[4] == kNullCell || refs[4] == other);
                        refs[4] = other;
                    }
                    break;
                }
            if (!one)
                refs[4] = kNullCell;
        }
    std::vector<int64_t> boxArea(rel->pixels.size(), INT64_MAX);
    for (CellId o : inScene(gridCell, "Object")) {
        int64_t l = get(o, "left").asInt(), t = get(o, "top").asInt(), r = get(o, "right").asInt(), b = get(o, "bottom").asInt();
        int64_t area = (r - l + 1) * (b - t + 1);
        for (int64_t y = std::max<int64_t>(t, 0); y <= b && y < h; ++y)
            for (int64_t x = std::max<int64_t>(l, 0); x <= r && x < w; ++x) {
                auto i = static_cast<size_t>(y * w + x);
                if (owner[i] == o || area > boxArea[i])
                    continue;
                rel->refs[i][5] = area == boxArea[i] ? kNullCell : o;
                boxArea[i]      = area;
            }
    }
    for (CellId hole : inScene(gridCell, "Hole"))
        for (CellId px : get(hole, "pixels").items)
            if (auto i = get(px, m_sIndex).asInt(-1); i >= 0 && static_cast<size_t>(i) < rel->refs.size())
                rel->refs[static_cast<size_t>(i)][6] = hole;
    m_pixelRelations[1] = std::exchange(m_pixelRelations[0], std::move(rel));
    return *m_pixelRelations[0];
}

bool CellArena::isLinkSlot(std::string_view slot)
{
    return std::find(kLinkSlots.begin(), kLinkSlots.end(), slot) != kLinkSlots.end();
}

void CellArena::linkSource(CellId source)
{
    if (source != kNullCell)
        set(activeScene(), m_sSource, Val::makeRef(source));
}

const std::vector<CellId>& CellArena::itemsOf(CellId c, SlotId s) const
{
    static const std::vector<CellId> kNone;
    for (auto& e : slotsOf(c))
        if (e.slot == s)
            return e.val.items;
    return kNone;
}

Val CellArena::pixelLink(CellId c, size_t link) const
{
    CellId grid = get(c, m_sSceneOwner).asRef(), source = sourceOf(grid);
    if (source == kNullCell)
        return Val::empty();
    SlotId sWidth = findSlot("width"), sHeight = findSlot("height");
    int w = static_cast<int>(get(grid, sWidth).asInt()), h = static_cast<int>(get(grid, sHeight).asInt());
    int sw = static_cast<int>(get(source, sWidth).asInt()), sh = static_cast<int>(get(source, sHeight).asInt());
    int index = static_cast<int>(get(c, m_sIndex).asInt());
    if (w <= 0 || h <= 0 || sw <= 0 || sh <= 0)
        return Val::empty();
    int x = index % w, y = index / w;
    auto pixel = [&](int u, int v) {
        return u < 0 || v < 0 || u >= sw || v >= sh ? Val::empty() : Val::makeRef(itemsOf(source, m_sPixels)[static_cast<size_t>(v * sw + u)]);
    };
    switch (link) {
    case 0: return pixel(x % sw, y % sh);
    case 1:
        if (w % sw == 0 && h % sh == 0)
            return pixel(x / (w / sw), y / (h / sh));
        if (sw % w == 0 && sh % h == 0)
            return pixel(x * (sw / w), y * (sh / h));
        return Val::empty();
    case 2: return (w - sw) % 2 || (h - sh) % 2 ? Val::empty() : pixel(x - (w - sw) / 2, y - (h - sh) / 2);
    case 3: {
        auto panels = inScene(source, "Panel");
        if (panels.size() != static_cast<size_t>(w * h))
            return Val::empty();
        SlotId left = findSlot("left");
        auto first  = get(panels.front(), left);
        auto rows   = std::count_if(panels.begin(), panels.end(), [&](CellId p) { return get(p, left) == first; });
        return rows == h ? Val::makeRef(panels[static_cast<size_t>(index)]) : Val::empty();
    }
    case 4: return Val::makeInt(x / sw);
    case 5: return Val::makeInt(y / sh);
    case 6: return pixel((x / sw) % 2 ? sw - 1 - x % sw : x % sw, (y / sh) % 2 ? sh - 1 - y % sh : y % sh);
    case 7: return pixel(y % sw, x % sh);
    default:
        for (int gap : { 0, 1 }) {
            int across = (sw + gap) / (w + gap), down = (sh + gap) / (h + gap), k = static_cast<int>(link) - 8;
            if (across * (w + gap) != sw + gap || down * (h + gap) != sh + gap || across * down < 2 || across * down > 4)
                continue;
            return k < across * down ? pixel(x + k % across * (w + gap), y + k / across * (h + gap)) : Val::empty();
        }
        return Val::empty();
    }
}

std::vector<int8_t> periodicPattern(const std::vector<int>& g, int w, int h)
{
    std::array<int, 10> present {};
    for (int c : g)
        if (c >= 0 && c < 10)
            ++present[static_cast<size_t>(c)];
    std::vector<int8_t> out;
    for (int mask = -1; mask < 10; ++mask) {
        if (mask >= 0 && !present[static_cast<size_t>(mask)])
            continue;
        auto periodic = [&](int period, int lines, int length, auto&& at) {
            std::vector<int> first(static_cast<size_t>(period));
            for (int line = 0; line < lines; ++line) {
                std::fill(first.begin(), first.end(), -1);
                for (int i = 0; i < length; ++i) {
                    int c = at(line, i);
                    if (c == mask)
                        continue;
                    auto& v = first[static_cast<size_t>(i % period)];
                    if (v >= 0 && v != c)
                        return false;
                    v = c;
                }
            }
            return true;
        };
        std::vector<char> across(static_cast<size_t>(w + 1)), down(static_cast<size_t>(h + 1));
        for (int pw = 1; pw <= w; ++pw)
            across[static_cast<size_t>(pw)] = periodic(pw, h, w, [&](int y, int x) { return g[static_cast<size_t>(y * w + x)]; });
        for (int ph = 1; ph <= h; ++ph)
            down[static_cast<size_t>(ph)] = periodic(ph, w, h, [&](int x, int y) { return g[static_cast<size_t>(y * w + x)]; });
        int best = INT32_MAX;
        for (int ph = 1; ph <= h; ++ph)
            for (int pw = 1; pw <= w; ++pw) {
                if (!across[static_cast<size_t>(pw)] || !down[static_cast<size_t>(ph)] || ph * pw >= best || ph * pw < 2 || 2 * ph * pw > w * h)
                    continue;
                std::vector<int8_t> cell(static_cast<size_t>(ph * pw), -1);
                bool ok = true;
                for (int y = 0; y < h && ok; ++y)
                    for (int x = 0; x < w && ok; ++x) {
                        int c = g[static_cast<size_t>(y * w + x)];
                        if (c == mask)
                            continue;
                        auto& v = cell[static_cast<size_t>(y % ph * pw + x % pw)];
                        ok      = v < 0 || v == c;
                        v       = static_cast<int8_t>(c);
                    }
                if (!ok || std::find(cell.begin(), cell.end(), -1) != cell.end() || std::all_of(cell.begin(), cell.end(), [&](int8_t v) { return v == cell.front(); }))
                    continue;
                best = ph * pw;
                out.resize(g.size());
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < w; ++x)
                        out[static_cast<size_t>(y * w + x)] = cell[static_cast<size_t>(y % ph * pw + x % pw)];
            }
        if (!out.empty())
            return out;
    }
    return out;
}

Val CellArena::pixelRelation(CellId c, SlotId s) const
{
    if (s == m_sPeriodColor) {
        CellId grid = get(c, m_sSceneOwner).asRef();
        auto index  = get(c, m_sIndex).asInt(-1);
        if (grid == kNullCell || index < 0)
            return Val::empty();
        auto& rel = ensurePixelRelations(grid);
        if (!rel.periodKnown) {
            std::vector<int> g;
            for (CellId px : rel.pixels)
                g.push_back(static_cast<int>(get(px, m_sColor).asInt()));
            int w           = rel.width;
            rel.period      = w ? periodicPattern(g, w, static_cast<int>(g.size()) / w) : std::vector<int8_t> {};
            rel.periodKnown = true;
        }
        return static_cast<size_t>(index) < rel.period.size() ? Val::makeInt(rel.period[static_cast<size_t>(index)]) : Val::empty();
    }
    auto ref   = std::find(m_sPixelRefs.begin(), m_sPixelRefs.end(), s);
    auto color = std::find(m_sPixelColors.begin(), m_sPixelColors.end(), s);
    if (ref == m_sPixelRefs.end() && color == m_sPixelColors.end()) {
        auto link = std::find(m_sPixelLinks.begin(), m_sPixelLinks.end(), s);
        return link == m_sPixelLinks.end() ? Val::empty() : pixelLink(c, static_cast<size_t>(link - m_sPixelLinks.begin()));
    }
    CellId grid = get(c, m_sSceneOwner).asRef();
    auto index  = get(c, m_sIndex).asInt(-1);
    if (grid == kNullCell || index < 0)
        return Val::empty();
    auto& rel = ensurePixelRelations(grid);
    if (static_cast<size_t>(index) >= rel.refs.size())
        return Val::empty();
    if (ref != m_sPixelRefs.end()) {
        CellId target = rel.refs[static_cast<size_t>(index)][static_cast<size_t>(ref - m_sPixelRefs.begin())];
        return target == kNullCell ? Val::empty() : Val::makeRef(target);
    }
    int w = rel.width, h = static_cast<int>(rel.pixels.size()) / w;
    int x = static_cast<int>(index) % w, y = static_cast<int>(index) / w;
    switch (color - m_sPixelColors.begin()) {
    case 0: x = w - 1 - x; break;
    case 1: y = h - 1 - y; break;
    case 2: x = w - 1 - x, y = h - 1 - y; break;
    case 3:
        if (w != h)
            return Val::empty();
        std::swap(x, y);
        break;
    default:
        x += kLookX[color - m_sPixelColors.begin() - 4];
        y += kLookY[color - m_sPixelColors.begin() - 4];
        if (x < 0 || y < 0 || x >= w || y >= h)
            return Val::empty();
    }
    return get(rel.pixels[static_cast<size_t>(y * w + x)], m_sColor);
}

bool CellArena::has(CellId c, SlotId s) const
{
    if (!alive(c) || s == kNullSlot) return false;
    for (const auto& e : record(c).slots) {
        if (e.slot == s) return !e.val.isEmpty();
    }
    int bi = bridgeSlotIndex(s);
    if (bi >= 0 && record(c).type == m_tPixel) {
        CellId gridCell = get(c, m_sSceneOwner).asRef();
        int idx         = static_cast<int>(get(c, m_sIndex).asInt(-1));
        if (gridCell != kNullCell && idx >= 0) {
            ensureBridgeCache(gridCell);
            if (static_cast<size_t>(idx) < m_bridgeCache->slots.size()) {
                return m_bridgeCache->slots[static_cast<size_t>(idx)][static_cast<size_t>(bi)] >= 0;
            }
        }
    }
    if (record(c).type == m_tPixel)
        return !pixelRelation(c, s).isEmpty();
    return false;
}

bool CellArena::has(CellId c, std::string_view slotName) const
{
    return has(c, findSlot(slotName));
}

Val CellArena::get(CellId c, SlotId s) const
{
    if (!alive(c) || s == kNullSlot) return Val::empty();
    for (const auto& e : record(c).slots) {
        if (e.slot == s) return e.val;
    }
    int bi = bridgeSlotIndex(s);
    if (bi >= 0 && record(c).type == m_tPixel) {
        CellId gridCell = get(c, m_sSceneOwner).asRef();
        int idx         = static_cast<int>(get(c, m_sIndex).asInt(-1));
        if (gridCell != kNullCell && idx >= 0) {
            ensureBridgeCache(gridCell);
            if (static_cast<size_t>(idx) < m_bridgeCache->slots.size()) {
                int8_t v = m_bridgeCache->slots[static_cast<size_t>(idx)][static_cast<size_t>(bi)];
                if (v >= 0) return Val::makeInt(v);
            }
        }
    }
    if (record(c).type == m_tPixel)
        return pixelRelation(c, s);
    return Val::empty();
}

Val CellArena::get(CellId c, std::string_view slotName) const
{
    return get(c, findSlot(slotName));
}

void CellArena::set(CellId c, SlotId s, Val v)
{
    if (!alive(c) || s == kNullSlot) return;
    if (v.isEmpty()) {
        erase(c, s);
        return;
    }
    if (m_trackWrites)
        m_writes.emplace_back(c, s);
    Val prev = get(c, s);
    if (prev == v) return;
    if (m_journaling) {
        m_journal.push_back(UndoEntry { UndoEntry::SlotChange, c, s, std::move(prev), true, {} });
    }
    auto& vec = mutableRecord(c).slots;
    if (record(c).type == m_tPixel && s == m_sColor) {
        ++m_gridPixelEpoch;
        m_perceptsStale = true;
    }
    for (auto& e : vec) {
        if (e.slot == s) {
            e.val = std::move(v);
            ++m_epoch;
            return;
        }
    }
    vec.push_back(SlotEntry { s, std::move(v) });
    ++m_epoch;
}

void CellArena::set(CellId c, std::string_view slotName, Val v)
{
    set(c, internSlot(slotName), std::move(v));
}

void CellArena::erase(CellId c, SlotId s)
{
    if (!alive(c) || s == kNullSlot) return;
    if (m_trackWrites)
        m_writes.emplace_back(c, s);
    Val prev = get(c, s);
    if (prev.isEmpty()) return;
    if (m_journaling) {
        m_journal.push_back(UndoEntry { UndoEntry::SlotChange, c, s, std::move(prev), true, {} });
    }
    auto& vec = mutableRecord(c).slots;
    if (record(c).type == m_tPixel && s == m_sColor) {
        ++m_gridPixelEpoch;
        m_perceptsStale = true;
    }
    vec.erase(std::remove_if(vec.begin(), vec.end(), [s](const SlotEntry& e) { return e.slot == s; }), vec.end());
    ++m_epoch;
}

void CellArena::erase(CellId c, std::string_view slotName)
{
    erase(c, findSlot(slotName));
}

void CellArena::eraseCell(CellId c)
{
    if (c == kNullCell || c == m_env || !alive(c)) return;
    if (m_journaling) {
        m_journal.push_back(UndoEntry { UndoEntry::AliveChange, c, kNullSlot, {}, true, record(c).slots });
    }
    CellRecord& rec = mutableRecord(c);
    rec.alive       = false;
    rec.slots.clear();
    ++m_epoch;
}

void CellArena::addToSet(CellId c, SlotId s, CellId item)
{
    if (!alive(c) || item == kNullCell) return;
    Val cur = get(c, s);
    if (cur.kind != ValKind::Set) {
        set(c, s, Val::makeSet({ item }));
        return;
    }
    if (std::find(cur.items.begin(), cur.items.end(), item) == cur.items.end()) {
        cur.items.push_back(item);
        set(c, s, std::move(cur));
    }
}

void CellArena::addToSet(CellId c, std::string_view slotName, CellId item)
{
    addToSet(c, internSlot(slotName), item);
}

void CellArena::mapPut(CellId mapCell, int64_t key, Val val)
{
    if (!alive(mapCell)) return;
    SlotId sEntries = internSlot("entries");
    SlotId sKey     = internSlot("key");
    SlotId sVal     = internSlot("value");
    Val entries     = get(mapCell, sEntries);
    if (entries.kind == ValKind::Set) {
        for (CellId e : entries.items) {
            if (alive(e) && get(e, sKey).asInt(INT64_MIN) == key) {
                set(e, sVal, std::move(val));
                return;
            }
        }
    }
    CellId entry = create("MapEntry");
    set(entry, sKey, Val::makeInt(key));
    set(entry, sVal, std::move(val));
    addToSet(mapCell, sEntries, entry);
}

bool CellArena::mapHas(CellId mapCell, int64_t key) const
{
    if (!alive(mapCell)) return false;
    SlotId sEntries = findSlot("entries");
    SlotId sKey     = findSlot("key");
    Val entries     = get(mapCell, sEntries);
    if (entries.kind != ValKind::Set) return false;
    for (CellId e : entries.items) {
        if (alive(e) && get(e, sKey).asInt(INT64_MIN) == key) return true;
    }
    return false;
}

Val CellArena::mapGet(CellId mapCell, int64_t key) const
{
    if (!alive(mapCell)) return Val::empty();
    SlotId sEntries = findSlot("entries");
    SlotId sKey     = findSlot("key");
    SlotId sVal     = findSlot("value");
    Val entries     = get(mapCell, sEntries);
    if (entries.kind != ValKind::Set) return Val::empty();
    for (CellId e : entries.items) {
        if (alive(e) && get(e, sKey).asInt(INT64_MIN) == key) return get(e, sVal);
    }
    return Val::empty();
}

std::vector<std::pair<int64_t, Val>> CellArena::mapEntries(CellId mapCell) const
{
    std::vector<std::pair<int64_t, Val>> out;
    if (!alive(mapCell)) return out;
    SlotId sEntries = findSlot("entries");
    SlotId sKey     = findSlot("key");
    SlotId sVal     = findSlot("value");
    Val entries     = get(mapCell, sEntries);
    if (entries.kind != ValKind::Set) return out;
    for (CellId e : entries.items) {
        if (alive(e)) out.push_back({ get(e, sKey).asInt(0), get(e, sVal) });
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    return out;
}

std::vector<CellId> CellArena::ofType(TypeId t) const
{
    std::vector<CellId> res;
    if (t == kNullType || t >= m_byType->size()) return res;
    const auto& bucket = (*m_byType)[t];
    res.reserve(bucket.size());
    for (CellId c : bucket) {
        if (alive(c)) res.push_back(c);
    }
    return res;
}

std::vector<CellId> CellArena::ofType(std::string_view typeName) const
{
    return ofType(findType(typeName));
}

std::vector<CellId> CellArena::inScene(CellId sceneCell, TypeId t) const
{
    if (t == kNullType) return {};
    if (sceneCell == kNullCell) return ofType(t);
    if (!alive(sceneCell)) return {};

    const std::string& tn = typeName(t);
    std::string_view listSlot;
    if (tn == "Pixel") listSlot = "pixels";
    else if (tn == "Object") listSlot = "objects";
    else if (tn == "Hole") listSlot = "holes";
    else if (tn == "Panel") listSlot = "panels";
    else if (tn == "Pair") listSlot = "pairs";
    else if (tn == "Symbol") listSlot = "symbols";

    if (!listSlot.empty()) {
        Val s = get(sceneCell, listSlot);
        std::vector<CellId> out;
        if (s.kind == ValKind::Set) {
            out.reserve(s.items.size());
            for (CellId id : s.items) {
                if (alive(id) && typeOf(id) == t) out.push_back(id);
            }
        }
        return out;
    }

    if (typeOf(sceneCell) == t) return { sceneCell };

    SlotId sOwner = findSlot("sceneOwner");
    std::vector<CellId> out;
    for (CellId c : ofType(t)) {
        CellId own = get(c, sOwner).asRef();
        if (own == sceneCell || own == kNullCell) out.push_back(c);
    }
    return out;
}

std::vector<CellId> CellArena::inScene(CellId sceneCell, std::string_view typeName) const
{
    return inScene(sceneCell, findType(typeName));
}

std::vector<CellId> CellArena::queryScoped(QueryScope scope, std::string_view typeName, std::string_view envSlot) const
{
    TypeId t = findType(typeName);
    if (t == kNullType) return {};
    switch (scope) {
    case QueryScope::ActiveScene:
        return inScene(activeScene(), t);
    case QueryScope::OriginalInput:
        return inScene(originalInputScene(), t);
    case QueryScope::AllArena:
        return ofType(t);
    case QueryScope::EnvSlot: {
        Val v = get(m_env, envSlot);
        std::vector<CellId> out;
        if (v.kind == ValKind::Ref && alive(v.asRef())) {
            CellId ref = v.asRef();
            if (typeOf(ref) == t) {
                out.push_back(ref);
            } else {
                return inScene(ref, t);
            }
        } else if (v.kind == ValKind::Set) {
            for (CellId id : v.items) {
                if (alive(id) && typeOf(id) == t) out.push_back(id);
            }
        }
        return out;
    }
    }
    return {};
}

const std::vector<SlotEntry>& CellArena::slotsOf(CellId c) const
{
    static const std::vector<SlotEntry> kEmpty;
    return alive(c) ? record(c).slots : kEmpty;
}

bool CellArena::isInputCell(CellId id) const
{
    auto input = get(env(), "input").asRef();
    return input && (input == id || get(id, "sceneOwner").asRef() == input);
}

void CellArena::preserveInput()
{
    auto scene = activeScene();
    if (!scene || scene != get(env(), "input").asRef())
        return;
    if (auto g = extractGrid()) {
        auto copy = loadGrid(*g, static_cast<ParseMode>(get(scene, "parseMode").asInt()), true,
                             static_cast<int>(get(scene, "forcedBg").asInt(-1)));
        set(env(), "input", Val::makeRef(copy));
        set(env(), "scene", Val::makeRef(scene));
    } else if (auto s = extractString()) {
        auto copy = loadString(*s);
        set(env(), "input", Val::makeRef(copy));
        set(env(), "scene", Val::makeRef(scene));
    }
}

CellId CellArena::loadGrid(const GridData& g, ParseMode mode, bool enrich, int forcedBg)
{
    CellId grid = create("Grid");
    int h       = static_cast<int>(g.size());
    int w       = h > 0 ? static_cast<int>(g[0].size()) : 0;
    int bg      = forcedBg >= 0 && forcedBg <= 9 ? forcedBg : detectBackground(g);

    set(grid, "width", Val::makeInt(w));
    set(grid, "height", Val::makeInt(h));
    set(grid, "bg", Val::makeInt(bg));
    set(grid, "parseMode", Val::makeInt(static_cast<int>(mode)));
    set(grid, "forcedBg", Val::makeInt(forcedBg));

    TypeId tPixel = internType("Pixel");
    SlotId sX     = internSlot("x");
    SlotId sY     = internSlot("y");
    SlotId sCol   = internSlot("color");
    SlotId sIdx   = internSlot("index");
    SlotId sOwn   = internSlot("sceneOwner");

    std::vector<CellId> pxIds;
    pxIds.reserve(static_cast<size_t>(w * h));
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            CellId px = create(tPixel);
            set(px, sX, Val::makeInt(x));
            set(px, sY, Val::makeInt(y));
            set(px, sCol, Val::makeInt(g[y][x]));
            set(px, sIdx, Val::makeInt(y * w + x));
            set(px, sOwn, Val::makeRef(grid));
            pxIds.push_back(px);
        }
    }
    set(grid, "pixels", Val::makeSet(std::move(pxIds)));
    set(grid, "objects", Val::makeSet({}));
    set(grid, "holes", Val::makeSet({}));
    set(grid, "panels", Val::makeSet({}));
    set(grid, "pairs", Val::makeSet({}));

    set(m_env, "scene", Val::makeRef(grid));
    if (!has(m_env, "input")) {
        set(m_env, "input", Val::makeRef(grid));
    }
    ++m_sceneVersion;
    m_perceptsStale = false;

    if (enrich && w > 0 && h > 0) {
        enrichGridPercepts(grid, mode);
    }
    return grid;
}

void CellArena::enrichGridPercepts(CellId gridCell, ParseMode mode)
{
    auto gOpt = extractGrid(gridCell);
    if (!gOpt || gOpt->empty() || (*gOpt)[0].empty()) return;
    const GridData& g = *gOpt;
    int h             = static_cast<int>(g.size());
    int w             = static_cast<int>(g[0].size());
    int bg            = static_cast<int>(get(gridCell, "bg").asInt(0));
    Val pxSet         = get(gridCell, "pixels");
    if (pxSet.kind != ValKind::Set || static_cast<int>(pxSet.items.size()) != w * h) return;

    SlotId sOwn          = internSlot("sceneOwner");
    constexpr int kDx[8] = { 1, -1, 0, 0, 1, -1, 1, -1 };
    constexpr int kDy[8] = { 0, 0, 1, -1, 1, 1, -1, -1 };
    int dirs             = (mode == ParseMode::Parts4) ? 4 : 8;
    bool multi           = (mode == ParseMode::Multi8);
    m_perceptsStale      = false;
    std::vector<int> objAt(static_cast<size_t>(w * h), -1);
    std::vector<CellId> objCells;

    if (mode == ParseMode::ByColor) {
        for (int col = 0; col < 10; ++col) {
            if (col == bg) continue;
            std::vector<CellId> pts;
            int x0 = w, y0 = h, x1 = -1, y1 = -1;
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    if (g[y][x] == col) {
                        pts.push_back(pxSet.items[static_cast<size_t>(y * w + x)]);
                        objAt[static_cast<size_t>(y * w + x)] = static_cast<int>(objCells.size());
                        x0 = std::min(x0, x);
                        y0 = std::min(y0, y);
                        x1 = std::max(x1, x);
                        y1 = std::max(y1, y);
                    }
                }
            }
            if (pts.empty()) continue;
            CellId obj = create("Object");
            int bw = x1 - x0 + 1, bh = y1 - y0 + 1;
            set(obj, sOwn, Val::makeRef(gridCell));
            set(obj, "color", Val::makeInt(col));
            set(obj, "colors", Val::makeInt(1));
            set(obj, "area", Val::makeInt(static_cast<int64_t>(pts.size())));
            set(obj, "left", Val::makeInt(x0));
            set(obj, "top", Val::makeInt(y0));
            set(obj, "right", Val::makeInt(x1));
            set(obj, "bottom", Val::makeInt(y1));
            set(obj, "width", Val::makeInt(bw));
            set(obj, "height", Val::makeInt(bh));
            set(obj, "isHollowFrame", Val::makeBool(false));
            for (CellId px : pts) set(px, "owner", Val::makeRef(obj));
            set(obj, "pixels", Val::makeSet(std::move(pts)));
            objCells.push_back(obj);
        }
    } else {
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                if (g[y][x] == bg || objAt[static_cast<size_t>(y * w + x)] >= 0) continue;
                int seedCol = g[y][x];
                int idx     = static_cast<int>(objCells.size());
                std::vector<std::pair<int, int>> q { { x, y } };
                objAt[static_cast<size_t>(y * w + x)] = idx;
                std::vector<CellId> pts;
                std::array<int, 10> colHist {};
                int x0 = x, y0 = y, x1 = x, y1 = y;
                for (size_t qi = 0; qi < q.size(); ++qi) {
                    auto [ux, uy] = q[qi];
                    pts.push_back(pxSet.items[static_cast<size_t>(uy * w + ux)]);
                    if (g[uy][ux] >= 0 && g[uy][ux] < 10) ++colHist[g[uy][ux]];
                    x0 = std::min(x0, ux);
                    y0 = std::min(y0, uy);
                    x1 = std::max(x1, ux);
                    y1 = std::max(y1, uy);
                    for (int d = 0; d < dirs; ++d) {
                        int nx = ux + kDx[d], ny = uy + kDy[d];
                        if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                        if (objAt[static_cast<size_t>(ny * w + nx)] >= 0 || g[ny][nx] == bg) continue;
                        if (!multi && g[ny][nx] != seedCol) continue;
                        objAt[static_cast<size_t>(ny * w + nx)] = idx;
                        q.push_back({ nx, ny });
                    }
                }
                int nCols = 0, majCol = seedCol, majCnt = 0;
                for (int c = 0; c < 10; ++c) {
                    if (colHist[c] > 0) ++nCols;
                    if (colHist[c] > majCnt) {
                        majCnt = colHist[c];
                        majCol = c;
                    }
                }
                int bw = x1 - x0 + 1, bh = y1 - y0 + 1;
                bool isFrame = (nCols == 1 && bw >= 3 && bh >= 3 && static_cast<int>(pts.size()) == 2 * bw + 2 * bh - 4);
                if (isFrame) {
                    for (auto [ux, uy] : q) {
                        if (ux != x0 && ux != x1 && uy != y0 && uy != y1) {
                            isFrame = false;
                            break;
                        }
                    }
                }
                CellId obj = create("Object");
                set(obj, sOwn, Val::makeRef(gridCell));
                set(obj, "color", Val::makeInt(nCols == 1 ? seedCol : majCol));
                set(obj, "colors", Val::makeInt(nCols));
                set(obj, "area", Val::makeInt(static_cast<int64_t>(pts.size())));
                set(obj, "left", Val::makeInt(x0));
                set(obj, "top", Val::makeInt(y0));
                set(obj, "right", Val::makeInt(x1));
                set(obj, "bottom", Val::makeInt(y1));
                set(obj, "width", Val::makeInt(bw));
                set(obj, "height", Val::makeInt(bh));
                set(obj, "isHollowFrame", Val::makeBool(isFrame));
                for (CellId px : pts) set(px, "owner", Val::makeRef(obj));
                set(obj, "pixels", Val::makeSet(std::move(pts)));
                objCells.push_back(obj);
            }
        }
    }
    set(gridCell, "objects", Val::makeSet(objCells));

    std::vector<CellId> holeCells;
    std::vector<char> bgVis(static_cast<size_t>(w * h), 0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (g[y][x] != bg || bgVis[static_cast<size_t>(y * w + x)]) continue;
            std::vector<std::pair<int, int>> q { { x, y } };
            bgVis[static_cast<size_t>(y * w + x)] = 1;
            bool touchesBorder                    = false;
            std::set<int> adjObjs;
            int x0 = x, y0 = y, x1 = x, y1 = y;
            for (size_t qi = 0; qi < q.size(); ++qi) {
                auto [ux, uy] = q[qi];
                if (ux == 0 || uy == 0 || ux == w - 1 || uy == h - 1) touchesBorder = true;
                x0 = std::min(x0, ux);
                y0 = std::min(y0, uy);
                x1 = std::max(x1, ux);
                y1 = std::max(y1, uy);
                for (int d = 0; d < 4; ++d) {
                    int nx = ux + kDx[d], ny = uy + kDy[d];
                    if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                    if (g[ny][nx] == bg) {
                        if (!bgVis[static_cast<size_t>(ny * w + nx)]) {
                            bgVis[static_cast<size_t>(ny * w + nx)] = 1;
                            q.push_back({ nx, ny });
                        }
                    } else if (objAt[static_cast<size_t>(ny * w + nx)] >= 0) {
                        adjObjs.insert(objAt[static_cast<size_t>(ny * w + nx)]);
                    }
                }
            }
            if (!touchesBorder && !adjObjs.empty()) {
                int containerIdx = -1;
                std::vector<CellId> islands;
                for (int oi : adjObjs) {
                    CellId cand = objCells[static_cast<size_t>(oi)];
                    int ol      = static_cast<int>(get(cand, "left").asInt());
                    int ot      = static_cast<int>(get(cand, "top").asInt());
                    int orr     = static_cast<int>(get(cand, "right").asInt());
                    int ob      = static_cast<int>(get(cand, "bottom").asInt());
                    if (ol <= x0 && orr >= x1 && ot <= y0 && ob >= y1 && (ol < x0 || orr > x1 || ot < y0 || ob > y1)) {
                        containerIdx = (containerIdx == -1) ? oi : -2;
                    } else if (ol >= x0 && orr <= x1 && ot >= y0 && ob <= y1) {
                        islands.push_back(cand);
                    }
                }
                if (containerIdx >= 0) {
                    CellId container = objCells[static_cast<size_t>(containerIdx)];
                    CellId hole      = create("Hole");
                    set(hole, sOwn, Val::makeRef(gridCell));
                    std::vector<CellId> hPts;
                    hPts.reserve(q.size());
                    for (auto [ux, uy] : q) hPts.push_back(pxSet.items[static_cast<size_t>(uy * w + ux)]);
                    set(hole, "area", Val::makeInt(static_cast<int64_t>(hPts.size())));
                    set(hole, "left", Val::makeInt(x0));
                    set(hole, "top", Val::makeInt(y0));
                    set(hole, "right", Val::makeInt(x1));
                    set(hole, "bottom", Val::makeInt(y1));
                    set(hole, "width", Val::makeInt(x1 - x0 + 1));
                    set(hole, "height", Val::makeInt(y1 - y0 + 1));
                    set(hole, "container", Val::makeRef(container));
                    set(hole, "pixels", Val::makeSet(std::move(hPts)));
                    addToSet(container, "holes", hole);
                    for (CellId isl : islands) {
                        set(isl, "inside", Val::makeRef(hole));
                        addToSet(hole, "islands", isl);
                    }
                    holeCells.push_back(hole);
                }
            }
        }
    }
    set(gridCell, "holes", Val::makeSet(std::move(holeCells)));

    std::vector<CellId> pairCells;
    std::vector<char> mVis(static_cast<size_t>(w * h), 0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (g[y][x] == bg || mVis[static_cast<size_t>(y * w + x)]) continue;
            std::vector<std::pair<int, int>> q { { x, y } };
            mVis[static_cast<size_t>(y * w + x)] = 1;
            for (size_t qi = 0; qi < q.size(); ++qi) {
                auto [ux, uy] = q[qi];
                for (int d = 0; d < 8; ++d) {
                    int nx = ux + kDx[d], ny = uy + kDy[d];
                    if (nx >= 0 && ny >= 0 && nx < w && ny < h && g[ny][nx] != bg && !mVis[static_cast<size_t>(ny * w + nx)]) {
                        mVis[static_cast<size_t>(ny * w + nx)] = 1;
                        q.push_back({ nx, ny });
                    }
                }
            }
            if (q.size() == 2) {
                auto p0 = q[0], p1 = q[1];
                if (std::tie(p1.second, p1.first) < std::tie(p0.second, p0.first)) std::swap(p0, p1);
                int c0 = g[p0.second][p0.first], c1 = g[p1.second][p1.first];
                if (c0 != c1) {
                    CellId pairCell = create("Pair");
                    set(pairCell, sOwn, Val::makeRef(gridCell));
                    set(pairCell, "from", Val::makeInt(c0));
                    set(pairCell, "to", Val::makeInt(c1));
                    set(pairCell, "dx", Val::makeInt(p1.first - p0.first));
                    set(pairCell, "dy", Val::makeInt(p1.second - p0.second));
                    set(pairCell, "pixels", Val::makeSet({ pxSet.items[static_cast<size_t>(p0.second * w + p0.first)], pxSet.items[static_cast<size_t>(p1.second * w + p1.first)] }));
                    pairCells.push_back(pairCell);
                }
            }
        }
    }
    set(gridCell, "pairs", Val::makeSet(std::move(pairCells)));

    int sepColor = -1;
    std::vector<int> sepRows, sepCols;
    for (int col = 0; col < 10; ++col) {
        if (col == bg) continue;
        std::vector<int> sr, sc;
        for (int y = 0; y < h; ++y) {
            if (std::all_of(g[y].begin(), g[y].end(), [col](int v) { return v == col; })) sr.push_back(y);
        }
        for (int x = 0; x < w; ++x) {
            bool all = true;
            for (int y = 0; y < h; ++y) {
                if (g[y][x] != col) {
                    all = false;
                    break;
                }
            }
            if (all) sc.push_back(x);
        }
        std::erase_if(sr, [h](int y) { return y == 0 || y == h - 1; });
        std::erase_if(sc, [w](int x) { return x == 0 || x == w - 1; });
        if (!sr.empty() || !sc.empty()) {
            sepColor = col;
            sepRows  = std::move(sr);
            sepCols  = std::move(sc);
            break;
        }
    }
    std::vector<CellId> panelCells;
    if (sepColor >= 0) {
        auto spans = [](int len, const std::vector<int>& cuts) {
            std::vector<std::pair<int, int>> res;
            int prev = 0;
            for (int c : cuts) {
                if (c > prev) res.push_back({ prev, c - 1 });
                prev = c + 1;
            }
            if (prev < len) res.push_back({ prev, len - 1 });
            return res;
        };
        auto ySpans = spans(h, sepRows);
        auto xSpans = spans(w, sepCols);
        if (ySpans.size() * xSpans.size() >= 2) {
            for (auto [y0, y1] : ySpans) {
                for (auto [x0, x1] : xSpans) {
                    CellId pan = create("Panel");
                    set(pan, sOwn, Val::makeRef(gridCell));
                    int pw       = x1 - x0 + 1, ph = y1 - y0 + 1;
                    int64_t area = static_cast<int64_t>(pw) * ph;
                    int fgCnt    = 0;
                    std::vector<CellId> pPxs;
                    pPxs.reserve(static_cast<size_t>(area));
                    for (int y = y0; y <= y1; ++y) {
                        for (int x = x0; x <= x1; ++x) {
                            CellId px = pxSet.items[static_cast<size_t>(y * w + x)];
                            pPxs.push_back(px);
                            if (g[y][x] != bg) ++fgCnt;
                            set(px, "panel", Val::makeRef(pan));
                            set(px, "localX", Val::makeInt(x - x0));
                            set(px, "localY", Val::makeInt(y - y0));
                        }
                    }
                    set(pan, "left", Val::makeInt(x0));
                    set(pan, "top", Val::makeInt(y0));
                    set(pan, "right", Val::makeInt(x1));
                    set(pan, "bottom", Val::makeInt(y1));
                    set(pan, "width", Val::makeInt(pw));
                    set(pan, "height", Val::makeInt(ph));
                    set(pan, "area", Val::makeInt(area));
                    set(pan, "fgArea", Val::makeInt(fgCnt));
                    set(pan, "pixels", Val::makeSet(std::move(pPxs)));
                    panelCells.push_back(pan);
                }
            }
            for (CellId pan : panelCells) {
                int mask = 0, dCols = 0, singleC = -1;
                for (CellId px : get(pan, "pixels").items) {
                    int c = static_cast<int>(get(px, "color").asInt());
                    if (c != bg && c >= 0 && c < 10) mask |= (1 << c);
                }
                for (int c = 0; c < 10; ++c)
                    if (mask & (1 << c)) {
                        ++dCols;
                        singleC = c;
                    }
                set(pan, "colorMask", Val::makeInt(mask));
                set(pan, "distinctColors", Val::makeInt(dCols));
                if (dCols == 1) set(pan, "uniqueColor", Val::makeInt(singleC));
            }
        }
    }
    set(gridCell, "panels", Val::makeSet(std::move(panelCells)));

    std::array<int, 10> fgHist {};
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            int c = g[y][x];
            if (c != bg && c >= 0 && c < 10) ++fgHist[c];
        }
    }
    int mostC = -1, mostN = 0, mostTies = 0;
    int leastC = -1, leastN = INT32_MAX, leastTies = 0;
    for (int c = 0; c < 10; ++c) {
        if (fgHist[c] <= 0) continue;
        if (fgHist[c] > mostN) {
            mostN    = fgHist[c];
            mostC    = c;
            mostTies = 1;
        } else if (fgHist[c] == mostN) {
            ++mostTies;
        }
        if (fgHist[c] < leastN) {
            leastN    = fgHist[c];
            leastC    = c;
            leastTies = 1;
        } else if (fgHist[c] == leastN) {
            ++leastTies;
        }
    }
    int uniqMost  = (mostTies == 1) ? mostC : -1;
    int uniqLeast = (leastTies == 1) ? leastC : -1;
    if (uniqMost >= 0) set(gridCell, "mostFgColor", Val::makeInt(uniqMost));
    if (uniqLeast >= 0) set(gridCell, "leastFgColor", Val::makeInt(uniqLeast));

    auto liveObjs   = inScene(gridCell, "Object");
    auto liveHoles  = inScene(gridCell, "Hole");
    auto livePanels = inScene(gridCell, "Panel");
    auto livePairs  = inScene(gridCell, "Pair");
    set(gridCell, "objectCount", Val::makeInt(static_cast<int64_t>(liveObjs.size())));
    set(gridCell, "holeCount", Val::makeInt(static_cast<int64_t>(liveHoles.size())));
    set(gridCell, "panelCount", Val::makeInt(static_cast<int64_t>(livePanels.size())));
    set(gridCell, "pairCount", Val::makeInt(static_cast<int64_t>(livePairs.size())));

    if (!liveObjs.empty()) {
        auto computeD8Hashes = [&](CellId o) -> std::pair<int64_t, int64_t> {
            Val pxs = get(o, "pixels");
            std::vector<std::pair<int, int>> pts;
            pts.reserve(pxs.items.size());
            for (CellId px : pxs.items) {
                pts.push_back({ static_cast<int>(get(px, "x").asInt()), static_cast<int>(get(px, "y").asInt()) });
            }
            auto hashTransform = [&](int t) -> uint64_t {
                std::vector<std::pair<int, int>> v;
                v.reserve(pts.size());
                int mx = INT32_MAX, my = INT32_MAX;
                for (auto [x, y] : pts) {
                    int a = x, b = y;
                    switch (t) {
                    case 0: a = x, b = y; break;
                    case 1: a = -y, b = x; break;
                    case 2: a = -x, b = -y; break;
                    case 3: a = y, b = -x; break;
                    case 4: a = -x, b = y; break;
                    case 5: a = x, b = -y; break;
                    case 6: a = y, b = x; break;
                    default: a = -y, b = -x; break;
                    }
                    mx = std::min(mx, a);
                    my = std::min(my, b);
                    v.push_back({ a, b });
                }
                for (auto& [a, b] : v) {
                    a -= mx;
                    b -= my;
                }
                std::sort(v.begin(), v.end());
                uint64_t hh = 1469598103934665603ULL;
                for (auto [a, b] : v) {
                    hh ^= static_cast<uint64_t>(a * 131 + b + 11);
                    hh *= 1099511628211ULL;
                }
                return hh & 0x7fffffffULL;
            };
            uint64_t h0   = hashTransform(0);
            uint64_t best = h0;
            for (int t = 1; t < 8; ++t) best = std::min(best, hashTransform(t));
            return { static_cast<int64_t>(h0), static_cast<int64_t>(best) };
        };

        std::vector<int64_t> d8Hashes(liveObjs.size(), 0);
        for (size_t i = 0; i < liveObjs.size(); ++i) {
            CellId o    = liveObjs[i];
            int64_t a   = get(o, "area").asInt();
            int64_t bw  = get(o, "width").asInt();
            int64_t bh  = get(o, "height").asInt();
            int64_t l   = get(o, "left").asInt();
            int64_t t   = get(o, "top").asInt();
            int64_t r   = get(o, "right").asInt();
            int64_t b   = get(o, "bottom").asInt();
            Val hs      = get(o, "holes");
            int64_t hc  = hs.kind == ValKind::Set ? static_cast<int64_t>(hs.items.size()) : 0;

            set(o, "holeCount", Val::makeInt(hc));
            set(o, "isRect", Val::makeBool(a == bw * bh));
            set(o, "isLine", Val::makeBool(a == bw * bh && (bw == 1 || bh == 1)));
            set(o, "touchesBorder", Val::makeBool(l == 0 || t == 0 || r == w - 1 || b == h - 1));

            auto [sh, dh] = computeD8Hashes(o);
            d8Hashes[i]   = dh;
            set(o, "shapeHash", Val::makeInt(sh));
            set(o, "d8ShapeHash", Val::makeInt(dh));
        }

        struct Extent
        {
            int64_t color, left, top, right, bottom;
            int64_t box() const { return (right - left + 1) * (bottom - top + 1); }
            bool holds(const Extent& o) const { return left <= o.left && right >= o.right && top <= o.top && bottom >= o.bottom && box() > o.box(); }
        };
        std::vector<Extent> extents;
        for (CellId o : liveObjs)
            extents.push_back({ get(o, "color").asInt(), get(o, "left").asInt(), get(o, "top").asInt(), get(o, "right").asInt(), get(o, "bottom").asInt() });
        for (size_t i = 0; i < liveObjs.size(); ++i) {
            CellId twin     = kNullCell;
            int64_t twinCol = -1;
            for (size_t j = 0; j < liveObjs.size() && twinCol != -2; ++j) {
                if (i == j || d8Hashes[j] != d8Hashes[i] || extents[j].color == extents[i].color) continue;
                if (twinCol == -1) {
                    twinCol = extents[j].color;
                    twin    = liveObjs[j];
                } else if (twinCol != extents[j].color) {
                    twinCol = -2;
                }
            }
            if (twinCol >= 0) set(liveObjs[i], "twin", Val::makeRef(twin));
            for (size_t j = 0; j < liveObjs.size(); ++j)
                if (i != j && extents[j].holds(extents[i])) {
                    set(liveObjs[i], "inBbox", Val::makeRef(liveObjs[j]));
                    break;
                }
        }
    }

    for (size_t i = 0; i < objCells.size() && mode != ParseMode::ByColor; ++i) {
        std::vector<std::pair<int, int>> cells;
        for (CellId px : get(objCells[i], "pixels").items)
            cells.emplace_back(static_cast<int>(get(px, "x").asInt()), static_cast<int>(get(px, "y").asInt()));
        int best = INT32_MAX, bx = 0, by = 0;
        CellId dock = kNullCell;
        bool tie    = false;
        for (int d = 0; d < 8 && (d < 4 || dock == kNullCell); ++d) {
            for (int k = 1; k < std::max(w, h); ++k) {
                int hit = -2;
                for (auto [x, y] : cells) {
                    int u = x + kDx[d] * k, v = y + kDy[d] * k;
                    if (u < 0 || v < 0 || u >= w || v >= h) {
                        hit = -1;
                        break;
                    }
                    if (int o = objAt[static_cast<size_t>(v * w + u)]; o >= 0 && o != static_cast<int>(i))
                        hit = o;
                }
                if (hit == -2)
                    continue;
                if (hit >= 0 && k - 1 <= best) {
                    tie  = k - 1 == best;
                    best = k - 1;
                    dock = objCells[static_cast<size_t>(hit)];
                    bx   = kDx[d] * best;
                    by   = kDy[d] * best;
                }
                break;
            }
        }
        if (dock == kNullCell || tie)
            continue;
        set(objCells[i], "dockDx", Val::makeInt(bx));
        set(objCells[i], "dockDy", Val::makeInt(by));
    }

    for (CellId hc : liveHoles) {
        Val isl = get(hc, "islands");
        set(hc, "islandCount", Val::makeInt(isl.kind == ValKind::Set ? static_cast<int64_t>(isl.items.size()) : 0));
    }
}

std::optional<GridData> CellArena::extractGrid(CellId gridCell) const
{
    if (gridCell == kNullCell) gridCell = activeScene();
    if (!alive(gridCell) || typeName(typeOf(gridCell)) != "Grid") return std::nullopt;
    int w = static_cast<int>(get(gridCell, "width").asInt(0));
    int h = static_cast<int>(get(gridCell, "height").asInt(0));
    if (w <= 0 || h <= 0) return std::nullopt;
    Val pxSet = get(gridCell, "pixels");
    if (pxSet.kind != ValKind::Set || static_cast<int>(pxSet.items.size()) != w * h) return std::nullopt;
    SlotId sCol = findSlot("color");
    GridData out(static_cast<size_t>(h), std::vector<int>(static_cast<size_t>(w), 0));
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            CellId px                                           = pxSet.items[static_cast<size_t>(y * w + x)];
            out[static_cast<size_t>(y)][static_cast<size_t>(x)] = static_cast<int>(get(px, sCol).asInt(0));
        }
    }
    return out;
}

CellId CellArena::loadString(std::string_view text)
{
    CellId strCell = create("String");
    SlotId sOwn    = internSlot("sceneOwner");
    std::vector<CellId> syms;
    syms.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        CellId sym = create("Symbol");
        set(sym, sOwn, Val::makeRef(strCell));
        set(sym, "ch", Val::makeInt(static_cast<unsigned char>(text[i])));
        set(sym, "index", Val::makeInt(static_cast<int64_t>(i)));
        if (!syms.empty()) {
            set(sym, "prev", Val::makeRef(syms.back()));
            set(syms.back(), "next", Val::makeRef(sym));
        }
        syms.push_back(sym);
    }
    set(strCell, "length", Val::makeInt(static_cast<int64_t>(syms.size())));
    set(strCell, "symbols", Val::makeSet(std::move(syms)));
    set(m_env, "scene", Val::makeRef(strCell));
    if (!has(m_env, "input")) {
        set(m_env, "input", Val::makeRef(strCell));
    }
    return strCell;
}

std::optional<std::string> CellArena::extractString(CellId strCell) const
{
    if (strCell == kNullCell) strCell = activeScene();
    if (!alive(strCell) || typeName(typeOf(strCell)) != "String") return std::nullopt;
    Val syms = get(strCell, "symbols");
    if (syms.kind == ValKind::Empty) return std::string {};
    if (syms.kind != ValKind::Set) return std::nullopt;
    std::string out;
    out.reserve(syms.items.size());
    SlotId sCh = findSlot("ch");
    for (CellId s : syms.items) {
        if (alive(s)) out.push_back(static_cast<char>(get(s, sCh).asInt(0)));
    }
    return out;
}

uint64_t CellArena::stateHash() const
{
    uint64_t h       = 0xcbf29ce484222325ULL;
    SlotId sInput    = findSlot("input");
    SlotId sEntries  = findSlot("entries");
    SlotId sKey      = findSlot("key");
    std::unordered_map<CellId, uint32_t> canon;
    std::queue<CellId> q;

    auto visitId = [&](CellId cid) -> uint32_t {
        if (!alive(cid)) return 0;
        auto [it, inserted] = canon.emplace(cid, static_cast<uint32_t>(canon.size() + 1));
        if (inserted) q.push(cid);
        return it->second;
    };

    visitId(m_env);
    while (!q.empty()) {
        CellId cur   = q.front();
        q.pop();
        uint32_t cid = canon[cur];
        std::string_view tName = typeName(typeOf(cur));
        h = mixHash(h, cid);
        h = mixHash(h, strHash(tName));

        std::vector<std::pair<std::string, SlotEntry>> ordered;
        const auto& rawSlots = slotsOf(cur);
        ordered.reserve(rawSlots.size());
        for (const auto& se : rawSlots) {
            if ((cur == m_env && se.slot == sInput) || se.slot == m_sSource) continue;
            ordered.push_back({ slotName(se.slot), se });
        }
        std::sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        h = mixHash(h, ordered.size());

        for (const auto& [name, se] : ordered) {
            h = mixHash(h, strHash(name));
            h = mixHash(h, static_cast<uint64_t>(se.val.kind));
            if (se.val.kind == ValKind::Int || se.val.kind == ValKind::Bool) {
                h = mixHash(h, static_cast<uint64_t>(se.val.num));
            } else if (se.val.kind == ValKind::Ref) {
                h = mixHash(h, visitId(se.val.asRef()));
            } else if (se.val.kind == ValKind::Set) {
                std::vector<CellId> items = se.val.items;
                if (tName == "Map" && se.slot == sEntries && sKey != kNullSlot) {
                    std::sort(items.begin(), items.end(), [&](CellId a, CellId b) {
                        return get(a, sKey).asInt(0) < get(b, sKey).asInt(0);
                    });
                }
                h = mixHash(h, items.size());
                for (CellId item : items) {
                    h = mixHash(h, visitId(item));
                }
            }
        }
    }
    return h;
}

bool CellArena::structurallyEqual(const CellArena& other) const
{
    SlotId aInput   = findSlot("input");
    SlotId bInput   = other.findSlot("input");
    SlotId aEntries = findSlot("entries");
    SlotId bEntries = other.findSlot("entries");
    SlotId aKey     = findSlot("key");
    SlotId bKey     = other.findSlot("key");

    std::unordered_map<CellId, CellId> aToB;
    std::unordered_map<CellId, CellId> bToA;
    std::queue<std::pair<CellId, CellId>> q;

    auto bindPair = [&](CellId ca, CellId cb) -> bool {
        bool aliveA = alive(ca);
        bool aliveB = other.alive(cb);
        if (aliveA != aliveB) return false;
        if (!aliveA) return true;
        auto itA = aToB.find(ca);
        auto itB = bToA.find(cb);
        if (itA != aToB.end() || itB != bToA.end()) {
            return itA != aToB.end() && itB != bToA.end() && itA->second == cb && itB->second == ca;
        }
        if (typeName(typeOf(ca)) != other.typeName(other.typeOf(cb))) return false;
        aToB[ca] = cb;
        bToA[cb] = ca;
        q.push({ ca, cb });
        return true;
    };

    if (!bindPair(m_env, other.m_env)) return false;

    while (!q.empty()) {
        auto [ca, cb] = q.front();
        q.pop();

        auto collect = [](const CellArena& ar, CellId c, SlotId skipEnvInput) {
            std::vector<std::pair<std::string, SlotEntry>> res;
            for (const auto& se : ar.slotsOf(c)) {
                if (c == ar.env() && se.slot == skipEnvInput) continue;
                res.push_back({ ar.slotName(se.slot), se });
            }
            std::sort(res.begin(), res.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
            return res;
        };

        auto sa = collect(*this, ca, aInput);
        auto sb = collect(other, cb, bInput);
        if (sa.size() != sb.size()) return false;

        std::string_view tName = typeName(typeOf(ca));
        for (size_t i = 0; i < sa.size(); ++i) {
            if (sa[i].first != sb[i].first) return false;
            const Val& va = sa[i].second.val;
            const Val& vb = sb[i].second.val;
            if (va.kind != vb.kind) return false;
            if (va.kind == ValKind::Int || va.kind == ValKind::Bool) {
                if (va.num != vb.num) return false;
            } else if (va.kind == ValKind::Ref) {
                if (!bindPair(va.asRef(), vb.asRef())) return false;
            } else if (va.kind == ValKind::Set) {
                if (va.items.size() != vb.items.size()) return false;
                std::vector<CellId> ia = va.items;
                std::vector<CellId> ib = vb.items;
                if (tName == "Map" && sa[i].second.slot == aEntries && sb[i].second.slot == bEntries) {
                    std::sort(ia.begin(), ia.end(), [&](CellId x, CellId y) { return get(x, aKey).asInt(0) < get(y, aKey).asInt(0); });
                    std::sort(ib.begin(), ib.end(), [&](CellId x, CellId y) { return other.get(x, bKey).asInt(0) < other.get(y, bKey).asInt(0); });
                }
                for (size_t k = 0; k < ia.size(); ++k) {
                    if (!bindPair(ia[k], ib[k])) return false;
                }
            }
        }
    }
    return true;
}

nlohmann::json CellArena::summaryJson() const
{
    CellId scn = activeScene();
    nlohmann::json j;
    j["live_cells"] = liveCount();
    j["state_hash"] = stateHash();
    j["objects"]    = inScene(scn, "Object").size();
    j["holes"]      = inScene(scn, "Hole").size();
    j["panels"]     = inScene(scn, "Panel").size();
    j["pairs"]      = inScene(scn, "Pair").size();
    nlohmann::json holeLinks = nlohmann::json::array();
    for (CellId h : inScene(scn, "Hole")) {
        CellId cont = get(h, "container").asRef();
        holeLinks.push_back({ { "hole", h }, { "area", get(h, "area").asInt() }, { "container", cont }, { "container_color", get(cont, "color").asInt(-1) } });
    }
    j["hole_links"] = std::move(holeLinks);
    return j;
}

ExprPtr ExprNode::litInt(int64_t v)
{
    auto n    = std::make_shared<ExprNode>();
    n->kind   = ExprKind::LitInt;
    n->intVal = v;
    return n;
}

ExprPtr ExprNode::litBool(bool v)
{
    auto n     = std::make_shared<ExprNode>();
    n->kind    = ExprKind::LitBool;
    n->boolVal = v;
    return n;
}

ExprPtr ExprNode::env()
{
    auto n  = std::make_shared<ExprNode>();
    n->kind = ExprKind::EnvRef;
    return n;
}

ExprPtr ExprNode::var(std::string varName)
{
    auto n  = std::make_shared<ExprNode>();
    n->kind = ExprKind::VarRef;
    n->name = std::move(varName);
    return n;
}

ExprPtr ExprNode::cellConst(CellId id)
{
    auto n     = std::make_shared<ExprNode>();
    n->kind    = ExprKind::CellConst;
    n->cellVal = id;
    return n;
}

ExprPtr ExprNode::get(ExprPtr base, std::string slotName)
{
    auto n  = std::make_shared<ExprNode>();
    n->kind = ExprKind::GetSlot;
    n->lhs  = std::move(base);
    n->name = std::move(slotName);
    return n;
}

ExprPtr ExprNode::mapGet(ExprPtr mapExpr, ExprPtr keyExpr)
{
    auto n  = std::make_shared<ExprNode>();
    n->kind = ExprKind::MapLookup;
    n->lhs  = std::move(mapExpr);
    n->rhs  = std::move(keyExpr);
    return n;
}

ExprPtr ExprNode::binary(ArithOp op, ExprPtr a, ExprPtr b)
{
    auto n   = std::make_shared<ExprNode>();
    n->kind  = ExprKind::Arith;
    n->arith = op;
    n->lhs   = std::move(a);
    n->rhs   = std::move(b);
    return n;
}

ExprPtr ExprNode::newCell(std::string typeName)
{
    auto n  = std::make_shared<ExprNode>();
    n->kind = ExprKind::NewCell;
    n->name = std::move(typeName);
    return n;
}

ExprPtr ExprNode::uniqueValue(QueryNode query, std::string slot)
{
    auto e   = std::make_shared<ExprNode>();
    e->kind  = ExprKind::UniqueValue;
    e->query = std::move(query);
    e->name  = std::move(slot);
    return e;
}

ExprPtr ExprNode::aggregate(AggOp op, QueryNode population, std::string slot, ExprPtr subject)
{
    auto n   = std::make_shared<ExprNode>();
    n->kind  = ExprKind::Aggregate;
    n->agg   = op;
    n->query = std::move(population);
    n->name  = std::move(slot);
    n->lhs   = std::move(subject);
    return n;
}

ExprPtr ExprNode::unique(std::string typeName, PredPtr where, QueryScope scope, std::string scopeSlot)
{
    auto n   = std::make_shared<ExprNode>();
    n->kind  = ExprKind::Unique;
    n->query = QueryNode { std::move(typeName), std::move(where), scope, std::move(scopeSlot) };
    return n;
}

PredPtr PredNode::lit(bool v)
{
    auto n     = std::make_shared<PredNode>();
    n->kind    = PredKind::LitBool;
    n->boolVal = v;
    return n;
}

PredPtr PredNode::has(ExprPtr cellExpr, std::string slot)
{
    auto n      = std::make_shared<PredNode>();
    n->kind     = PredKind::HasSlot;
    n->lhs      = std::move(cellExpr);
    n->slotName = std::move(slot);
    return n;
}

PredPtr PredNode::mapHas(ExprPtr mapExpr, ExprPtr keyExpr)
{
    auto n  = std::make_shared<PredNode>();
    n->kind = PredKind::MapHas;
    n->lhs  = std::move(mapExpr);
    n->rhs  = std::move(keyExpr);
    return n;
}

PredPtr PredNode::compare(CmpOp op, ExprPtr a, ExprPtr b)
{
    auto n  = std::make_shared<PredNode>();
    n->kind = PredKind::Compare;
    n->cmp  = op;
    n->lhs  = std::move(a);
    n->rhs  = std::move(b);
    return n;
}

PredPtr PredNode::and_(PredPtr a, PredPtr b)
{
    auto n  = std::make_shared<PredNode>();
    n->kind = PredKind::And;
    n->p1   = std::move(a);
    n->p2   = std::move(b);
    return n;
}

PredPtr PredNode::or_(PredPtr a, PredPtr b)
{
    auto n  = std::make_shared<PredNode>();
    n->kind = PredKind::Or;
    n->p1   = std::move(a);
    n->p2   = std::move(b);
    return n;
}

PredPtr PredNode::not_(PredPtr a)
{
    auto n  = std::make_shared<PredNode>();
    n->kind = PredKind::Not;
    n->p1   = std::move(a);
    return n;
}

PredPtr PredNode::canStep(ExprPtr objExpr, ExprPtr dxExpr, ExprPtr dyExpr, EdgePolicy edge)
{
    auto n   = std::make_shared<PredNode>();
    n->kind  = PredKind::CanStepObject;
    n->edge  = edge;
    n->lhs   = std::move(objExpr);
    n->rhs   = std::move(dxExpr);
    n->extra = std::move(dyExpr);
    return n;
}

OpPtr OpNode::seq(std::vector<OpPtr> items)
{
    auto n   = std::make_shared<OpNode>();
    n->kind  = OpKind::Seq;
    n->steps = std::move(items);
    return n;
}

OpPtr OpNode::set(ExprPtr target, std::string slot, ExprPtr val)
{
    auto n  = std::make_shared<OpNode>();
    n->kind = OpKind::SetSlot;
    n->e1   = std::move(target);
    n->name = std::move(slot);
    n->e2   = std::move(val);
    return n;
}

OpPtr OpNode::erase(ExprPtr target, std::string slot)
{
    auto n  = std::make_shared<OpNode>();
    n->kind = OpKind::EraseSlot;
    n->e1   = std::move(target);
    n->name = std::move(slot);
    return n;
}

OpPtr OpNode::mapSet(ExprPtr mapExpr, ExprPtr keyExpr, ExprPtr valExpr)
{
    auto n  = std::make_shared<OpNode>();
    n->kind = OpKind::MapSet;
    n->e1   = std::move(mapExpr);
    n->e2   = std::move(keyExpr);
    n->e3   = std::move(valExpr);
    return n;
}

OpPtr OpNode::if_(PredPtr cond, OpPtr thenOp, OpPtr elseOp)
{
    auto n  = std::make_shared<OpNode>();
    n->kind = OpKind::If;
    n->cond = std::move(cond);
    n->body = std::move(thenOp);
    n->alt  = std::move(elseOp);
    return n;
}

OpPtr OpNode::forEach(std::string varName, QueryNode q, OpPtr body, OrderSpec ord)
{
    auto n   = std::make_shared<OpNode>();
    n->kind  = OpKind::For;
    n->name  = std::move(varName);
    n->query = std::move(q);
    n->body  = std::move(body);
    n->order = std::move(ord);
    return n;
}

OpPtr OpNode::repeat(OpPtr stepOp, PredPtr guard, int maxSteps)
{
    auto n      = std::make_shared<OpNode>();
    n->kind     = OpKind::Repeat;
    n->body     = std::move(stepOp);
    n->cond     = std::move(guard);
    n->maxSteps = maxSteps;
    return n;
}

OpPtr OpNode::crop(ExprPtr boxCellExpr, ParseMode mode)
{
    auto n      = std::make_shared<OpNode>();
    n->kind     = OpKind::CropToCell;
    n->e1       = std::move(boxCellExpr);
    n->maxSteps = static_cast<int>(mode);
    return n;
}

OpPtr OpNode::stepObject(ExprPtr objExpr, ExprPtr dxExpr, ExprPtr dyExpr, EdgePolicy edge, ExprPtr stampColor)
{
    auto n  = std::make_shared<OpNode>();
    n->kind = OpKind::StepObject;
    n->e1   = std::move(objExpr);
    n->e2   = std::move(dxExpr);
    n->e3   = std::move(dyExpr);
    n->edge = edge;
    n->e4   = std::move(stampColor);
    return n;
}

OpPtr OpNode::overlayPanels(Reduction reduction, int transparentBg, int outputBg, OverlapPolicy overlap)
{
    auto op       = std::make_shared<OpNode>();
    op->kind      = OpKind::OverlayPanels;
    op->reduction = reduction;
    op->overlap   = overlap;
    op->e1        = ExprNode::litInt(transparentBg);
    op->e2        = ExprNode::litInt(outputBg);
    return op;
}

OpPtr OpNode::canvas(ExprPtr width, ExprPtr height, ExprPtr fill)
{
    auto op  = std::make_shared<OpNode>();
    op->kind = OpKind::Canvas;
    op->e1   = std::move(width);
    op->e2   = std::move(height);
    op->e3   = std::move(fill);
    return op;
}

OpPtr OpNode::stampAtAnchor(ExprPtr tmpl, ExprPtr color, bool eraseSource)
{
    auto op  = std::make_shared<OpNode>();
    op->kind = OpKind::StampAtAnchor;
    op->e1   = std::move(tmpl);
    op->e2   = std::move(color);
    op->eraseSource = eraseSource;
    return op;
}

OpPtr OpNode::fillRegionFromSeed(PredPtr wall, bool enclosedOnly)
{
    auto op  = std::make_shared<OpNode>();
    op->kind = OpKind::FillRegionFromSeed;
    op->cond = std::move(wall);
    op->enclosedOnly = enclosedOnly;
    return op;
}

OpPtr OpNode::strAppend(ExprPtr chExpr)
{
    auto n  = std::make_shared<OpNode>();
    n->kind = OpKind::StringAppend;
    n->e1   = std::move(chExpr);
    return n;
}

OpPtr OpNode::strReplace(std::string pat, std::string repl)
{
    auto n    = std::make_shared<OpNode>();
    n->kind   = OpKind::StringReplace;
    n->name   = std::move(pat);
    n->strArg = std::move(repl);
    return n;
}

namespace {

struct QueryMemo
{
    using Group = std::pair<ValKind, int64_t>;
    std::map<std::pair<const ExprNode*, CellId>, std::map<Group, std::vector<int64_t>>> ranks;
    std::map<const ExprNode*, Val> values;
    std::map<const ExprNode*, bool> closed;
};

struct BindMap : std::unordered_map<std::string, Val>
{
    ExecutionTrace* trace = nullptr;
    QueryMemo* memo       = nullptr;
};

bool closedPred(const PredPtr& p, std::string_view var);

bool closedExpr(const ExprPtr& e, std::string_view var)
{
    if (!e)
        return true;
    if (e->kind == ExprKind::NewCell || (e->kind == ExprKind::VarRef && e->name != var))
        return false;
    bool query = e->kind == ExprKind::Aggregate || e->kind == ExprKind::Unique || e->kind == ExprKind::UniqueValue;
    return closedExpr(e->lhs, var) && closedExpr(e->rhs, var) && (!query || closedPred(e->query.where, e->kind == ExprKind::Aggregate ? "$" : "_"));
}

bool closedPred(const PredPtr& p, std::string_view var)
{
    return !p || (closedExpr(p->lhs, var) && closedExpr(p->rhs, var) && closedExpr(p->extra, var) && closedPred(p->p1, var) && closedPred(p->p2, var));
}

const std::string* groupSlot(const ExprNode& e)
{
    auto& w = e.query.where;
    if (!w || w->kind != PredKind::Compare || w->cmp != CmpOp::Eq || !w->lhs || !w->rhs || w->lhs->kind != ExprKind::GetSlot || w->rhs->kind != ExprKind::GetSlot)
        return nullptr;
    auto names = [](const ExprPtr& base, const std::string& var) { return base && base->kind == ExprKind::VarRef && base->name == var; };
    bool same  = w->lhs->name == w->rhs->name && e.lhs && e.lhs->kind == ExprKind::VarRef;
    return same && names(w->lhs->lhs, "$") && names(w->rhs->lhs, e.lhs->name) ? &w->lhs->name : nullptr;
}

Val groupedRank(const CellArena& arena, const ExprNode& e, CellId subject, QueryMemo& memo)
{
    auto number      = [](const Val& v) { return v.kind == ValKind::Int || v.kind == ValKind::Bool; };
    auto* by         = groupSlot(e);
    CellId owner     = e.query.scope == QueryScope::ActiveScene ? arena.get(subject, "sceneOwner").asRef() : kNullCell;
    auto [it, fresh] = memo.ranks.try_emplace({ &e, owner });
    auto groupOf     = [&](CellId c) {
        Val v = by ? arena.get(c, *by) : Val::makeInt(0);
        return QueryMemo::Group { v.kind, v.num };
    };
    if (fresh) {
        for (CellId c : owner ? arena.inScene(owner, e.query.typeName) : arena.queryScoped(e.query.scope, e.query.typeName, e.query.scopeSlot))
            if (Val v = arena.get(c, e.name); number(v))
                if (auto group = groupOf(c); group.first != ValKind::Empty)
                    it->second[group].push_back(v.num);
        for (auto& [_, values] : it->second)
            std::sort(values.begin(), values.end());
    }
    Val own    = arena.get(subject, e.name);
    auto group = it->second.find(groupOf(subject));
    if (group == it->second.end() || !number(own))
        return Val::empty();
    auto& values     = group->second;
    auto [low, high] = std::equal_range(values.begin(), values.end(), own.num);
    return Val::makeInt(e.agg == AggOp::RankDesc ? values.end() - high : e.agg == AggOp::RankAsc ? low - values.begin() : high - low);
}

struct SnapshotCollector
{
    std::vector<std::tuple<CellId, int64_t, Val>> mapWrites;
};

bool evalPred(CellArena& arena, const PredPtr& p, const BindMap& vars);

Val evalExpr(CellArena& arena, const ExprPtr& e, const BindMap& vars)
{
    if (!e) return Val::empty();
    if (vars.memo && (e->kind == ExprKind::Aggregate || e->kind == ExprKind::Unique || e->kind == ExprKind::UniqueValue)) {
        auto [it, fresh] = vars.memo->closed.try_emplace(e.get(), false);
        if (fresh)
            it->second = closedExpr(e, "");
        if (it->second) {
            auto known = vars.memo->values.find(e.get());
            if (known == vars.memo->values.end()) {
                BindMap plain = vars;
                plain.memo    = nullptr;
                known         = vars.memo->values.emplace(e.get(), evalExpr(arena, e, plain)).first;
            }
            return known->second;
        }
        bool ranked = e->kind == ExprKind::Aggregate && (e->agg == AggOp::RankDesc || e->agg == AggOp::RankAsc || e->agg == AggOp::CountEq);
        if (ranked && !e->name.empty() && (!e->query.where || groupSlot(*e))) {
            Val subject = evalExpr(arena, e->lhs, vars);
            return subject.kind == ValKind::Ref ? groupedRank(arena, *e, subject.asRef(), *vars.memo) : Val::empty();
        }
    }
    switch (e->kind) {
    case ExprKind::LitInt:
        return Val::makeInt(e->intVal);
    case ExprKind::LitBool:
        return Val::makeBool(e->boolVal);
    case ExprKind::EnvRef:
        return Val::makeRef(arena.env());
    case ExprKind::CellConst:
        return arena.alive(e->cellVal) ? Val::makeRef(e->cellVal) : Val::empty();
    case ExprKind::VarRef: {
        auto it = vars.find(e->name);
        if (it != vars.end()) return it->second;
        return Val::empty();
    }
    case ExprKind::GetSlot: {
        Val b = evalExpr(arena, e->lhs, vars);
        if (b.kind == ValKind::Set) {
            if (e->name == "count") return Val::makeInt(static_cast<int64_t>(b.items.size()));
            if (e->name == "first") return b.items.empty() ? Val::empty() : Val::makeRef(b.items.front());
            if (e->name == "last") return b.items.empty() ? Val::empty() : Val::makeRef(b.items.back());
            return Val::empty();
        }
        if (b.isEmpty()) {
            if (e->name == "count") return Val::makeInt(0);
            return Val::empty();
        }
        if (b.kind != ValKind::Ref) return Val::empty();
        if (vars.trace && b.asRef() == arena.env() && (e->name.starts_with("reg") || e->name.starts_with("map")) && arena.has(b.asRef(), e->name))
            vars.trace->reads.push_back(e->name);
        return arena.get(b.asRef(), e->name);
    }
    case ExprKind::MapLookup: {
        Val m = evalExpr(arena, e->lhs, vars);
        Val k = evalExpr(arena, e->rhs, vars);
        if (m.kind != ValKind::Ref || (k.kind != ValKind::Int && k.kind != ValKind::Bool)) return Val::empty();
        return arena.mapGet(m.asRef(), k.asInt());
    }
    case ExprKind::Arith: {
        Val a = evalExpr(arena, e->lhs, vars);
        Val b = evalExpr(arena, e->rhs, vars);
        if (a.isEmpty() || b.isEmpty()) return Val::empty();
        int64_t x = a.asInt(), y = b.asInt();
        switch (e->arith) {
        case ArithOp::Add: return Val::makeInt(x + y);
        case ArithOp::Sub: return Val::makeInt(x - y);
        case ArithOp::Mul: return Val::makeInt(x * y);
        case ArithOp::Mod: return y == 0 ? Val::empty() : Val::makeInt(((x % y) + std::abs(y)) % std::abs(y));
        case ArithOp::Div: return y == 0 || x % y ? Val::empty() : Val::makeInt(x / y);
        }
        return Val::empty();
    }
    case ExprKind::Aggregate: {
        std::vector<int64_t> values;
        Val subject;
        std::vector<CellId> population;
        bool ranked = e->agg == AggOp::RankDesc || e->agg == AggOp::RankAsc || e->agg == AggOp::CountEq;
        if (ranked) {
            subject = evalExpr(arena, e->lhs, vars);
            if (subject.kind != ValKind::Ref)
                return Val::empty();
        }
        CellId owner = ranked && e->query.scope == QueryScope::ActiveScene ? arena.get(subject.asRef(), "sceneOwner").asRef() : kNullCell;
        population   = owner ? arena.inScene(owner, e->query.typeName) : arena.queryScoped(e->query.scope, e->query.typeName, e->query.scopeSlot);
        for (CellId c : population) {
            if (e->query.where) {
                BindMap sub = vars;
                sub["$"]    = Val::makeRef(c);
                if (!evalPred(arena, e->query.where, sub))
                    continue;
            }
            if (e->name.empty()) {
                values.push_back(0);
                continue;
            }
            Val v = arena.get(c, e->name);
            if (v.kind == ValKind::Int || v.kind == ValKind::Bool)
                values.push_back(v.num);
        }
        if (e->agg == AggOp::Count)
            return Val::makeInt(static_cast<int64_t>(values.size()));
        if (values.empty())
            return Val::empty();
        if (e->agg == AggOp::Max)
            return Val::makeInt(*std::max_element(values.begin(), values.end()));
        if (e->agg == AggOp::Min)
            return Val::makeInt(*std::min_element(values.begin(), values.end()));
        Val own = arena.get(subject.asRef(), e->name);
        if (own.kind != ValKind::Int && own.kind != ValKind::Bool)
            return Val::empty();
        int64_t s = own.num, n = 0;
        for (int64_t v : values)
            n += e->agg == AggOp::RankDesc ? v > s : e->agg == AggOp::RankAsc ? v < s : v == s;
        return Val::makeInt(n);
    }
    case ExprKind::NewCell:
        return Val::makeRef(arena.create(e->name));
    case ExprKind::UniqueValue:
    case ExprKind::Unique: {
        std::vector<CellId> found;
        for (CellId c : arena.queryScoped(e->query.scope, e->query.typeName, e->query.scopeSlot)) {
            BindMap sub = vars;
            sub["_"]    = Val::makeRef(c);
            if (!e->query.where || evalPred(arena, e->query.where, sub)) {
                found.push_back(c);
            }
        }
        if (e->kind == ExprKind::UniqueValue) {
            if (found.empty())
                return Val::empty();
            auto value = arena.get(found.front(), e->name);
            for (auto c : found)
                if (arena.get(c, e->name) != value)
                    return Val::empty();
            return value;
        }
        return found.size() == 1 ? Val::makeRef(found[0]) : Val::empty();
    }
    }
    return Val::empty();
}

bool canObjectStepInGrid(const CellArena& arena, CellId obj, int dx, int dy, EdgePolicy edge)
{
    if (!arena.alive(obj) || (dx == 0 && dy == 0)) return false;
    CellId grid = arena.activeScene();
    if (!arena.alive(grid) || arena.typeName(arena.typeOf(grid)) != "Grid") return false;
    int w    = static_cast<int>(arena.get(grid, "width").asInt(0));
    int h    = static_cast<int>(arena.get(grid, "height").asInt(0));
    int bg   = static_cast<int>(arena.get(grid, "bg").asInt(0));
    Val gPxs = arena.get(grid, "pixels");
    Val oPxs = arena.get(obj, "pixels");
    if (gPxs.kind != ValKind::Set || oPxs.kind != ValKind::Set || oPxs.items.empty()) return false;
    if (edge == EdgePolicy::Bounce) {
        if (arena.get(obj, "left").asInt() + dx < 0 || arena.get(obj, "right").asInt() + dx >= w)
            dx = -dx;
        if (arena.get(obj, "top").asInt() + dy < 0 || arena.get(obj, "bottom").asInt() + dy >= h)
            dy = -dy;
    }
    std::set<CellId> selfSet(oPxs.items.begin(), oPxs.items.end());
    for (CellId px : oPxs.items) {
        int nx = static_cast<int>(arena.get(px, "x").asInt()) + dx;
        int ny = static_cast<int>(arena.get(px, "y").asInt()) + dy;
        if (edge == EdgePolicy::Wrap) {
            nx = (nx % w + w) % w;
            ny = (ny % h + h) % h;
        }
        if (nx < 0 || ny < 0 || nx >= w || ny >= h) return false;
        CellId destPx = gPxs.items[static_cast<size_t>(ny * w + nx)];
        if (!selfSet.contains(destPx) && static_cast<int>(arena.get(destPx, "color").asInt()) != bg) {
            return false;
        }
    }
    return true;
}

bool evalPred(CellArena& arena, const PredPtr& p, const BindMap& vars)
{
    if (!p) return true;
    switch (p->kind) {
    case PredKind::LitBool:
        return p->boolVal;
    case PredKind::HasSlot: {
        Val c = evalExpr(arena, p->lhs, vars);
        if (c.kind != ValKind::Ref) return false;
        Val v = arena.get(c.asRef(), p->slotName);
        if (v.kind == ValKind::Set) return !v.items.empty();
        return !v.isEmpty();
    }
    case PredKind::MapHas: {
        Val m = evalExpr(arena, p->lhs, vars);
        Val k = evalExpr(arena, p->rhs, vars);
        if (m.kind != ValKind::Ref || (k.kind != ValKind::Int && k.kind != ValKind::Bool)) return false;
        return arena.mapHas(m.asRef(), k.asInt());
    }
    case PredKind::Compare: {
        Val a = evalExpr(arena, p->lhs, vars);
        Val b = evalExpr(arena, p->rhs, vars);
        if (a.isEmpty() || b.isEmpty()) return false;
        if (p->cmp == CmpOp::Eq) return a == b;
        if (p->cmp == CmpOp::Ne) return a != b;
        int64_t x = a.asInt(), y = b.asInt();
        switch (p->cmp) {
        case CmpOp::Lt: return x < y;
        case CmpOp::Le: return x <= y;
        case CmpOp::Gt: return x > y;
        case CmpOp::Ge: return x >= y;
        default: return false;
        }
    }
    case PredKind::And:
        return evalPred(arena, p->p1, vars) && evalPred(arena, p->p2, vars);
    case PredKind::Or:
        return evalPred(arena, p->p1, vars) || evalPred(arena, p->p2, vars);
    case PredKind::Not:
        return !evalPred(arena, p->p1, vars);
    case PredKind::CanStepObject: {
        Val o  = evalExpr(arena, p->lhs, vars);
        Val dx = evalExpr(arena, p->rhs, vars);
        Val dy = evalExpr(arena, p->extra, vars);
        if (o.kind != ValKind::Ref || dx.isEmpty() || dy.isEmpty()) return false;
        return canObjectStepInGrid(arena, o.asRef(), static_cast<int>(dx.asInt()), static_cast<int>(dy.asInt()), p->edge);
    }
    }
    return false;
}

bool setsColorOf(const OpPtr& op, const std::string& var)
{
    if (op && op->kind == OpKind::If)
        return setsColorOf(op->body, var) && (!op->alt || setsColorOf(op->alt, var));
    return op && op->kind == OpKind::SetSlot && op->name == "color" && op->e1 && op->e1->kind == ExprKind::VarRef && op->e1->name == var;
}

bool writesOwnPixel(const OpPtr& op)
{
    return op && op->kind == OpKind::For && op->query.typeName == "Pixel" && op->order.kind != OrderKind::Sequential && op->order.kind != OrderKind::SequentialDesc && setsColorOf(op->body, op->name);
}

bool reparseScene(CellArena& arena)
{
    auto g = arena.extractGrid();
    if (!g)
        return false;
    auto id = arena.activeScene();
    arena.loadGrid(*g, static_cast<ParseMode>(arena.get(id, "parseMode").asInt()), true, static_cast<int>(arena.get(id, "forcedBg").asInt(-1)));
    arena.linkSource(arena.sourceOf(id));
    return true;
}

bool containsNonSnapshotSceneReplacement(const OpPtr& op)
{
    if (!op) return false;
    if (const auto* ad = findDomainAdapter(op->kind)) {
        return !ad->snapshotSafe;
    }
    switch (op->kind) {
    case OpKind::Seq:
        for (const auto& s : op->steps) {
            if (containsNonSnapshotSceneReplacement(s)) return true;
        }
        return false;
    case OpKind::If:
        return containsNonSnapshotSceneReplacement(op->body) || containsNonSnapshotSceneReplacement(op->alt);
    case OpKind::For:
    case OpKind::Repeat:
        return containsNonSnapshotSceneReplacement(op->body);
    default:
        return false;
    }
}

void preallocateEnvMapTargets(CellArena& arena, const OpPtr& op)
{
    if (!op) return;
    if (op->kind == OpKind::MapSet && op->e1 && op->e1->kind == ExprKind::GetSlot && op->e1->lhs && op->e1->lhs->kind == ExprKind::EnvRef) {
        Val cur = arena.get(arena.env(), op->e1->name);
        if (cur.kind != ValKind::Ref || !arena.alive(cur.asRef())) {
            CellId mapId = arena.create("Map");
            arena.set(arena.env(), op->e1->name, Val::makeRef(mapId));
        }
    }
    for (const auto& s : op->steps) preallocateEnvMapTargets(arena, s);
    preallocateEnvMapTargets(arena, op->body);
    preallocateEnvMapTargets(arena, op->alt);
}

bool transformGrid(CellArena& arena, const OpPtr& op, const BindMap& vars)
{
    auto grid  = arena.activeScene();
    auto input = arena.extractGrid();
    if (!input || input->empty() || input->front().empty())
        return false;
    const auto& g = *input;
    auto get      = [&](CellId c, const char* slot) { return static_cast<int>(arena.get(c, slot).asInt(-1)); };
    int bg = get(grid, "bg"), h = static_cast<int>(g.size()), w = static_cast<int>(g[0].size());
    auto inside  = [&](int x, int y) { return x >= 0 && y >= 0 && x < w && y < h; };
    GridData out = g;
    if (op->kind == OpKind::OverlayPanels) {
        auto panels = arena.inScene(grid, "Panel");
        if (panels.size() < 2)
            return false;
        int pw = get(panels.front(), "width"), ph = get(panels.front(), "height");
        if (pw <= 0 || ph <= 0 || pw > w || ph > h)
            return false;
        int transparent = static_cast<int>(evalExpr(arena, op->e1, vars).asInt(-1));
        if (transparent < 0)
            transparent = bg;
        int outBg = static_cast<int>(evalExpr(arena, op->e2, vars).asInt(-1));
        if (outBg < 0)
            outBg = transparent;
        out.assign(ph, std::vector<int>(pw, outBg));
        for (auto p : panels) {
            if (get(p, "width") != pw || get(p, "height") != ph || !inside(get(p, "left"), get(p, "top")) || !inside(get(p, "left") + pw - 1, get(p, "top") + ph - 1))
                return false;
        }
        for (int y = 0; y < ph; ++y)
            for (int x = 0; x < pw; ++x) {
                int ink = outBg, count = 0;
                bool first = false;
                for (auto p : panels) {
                    int c = g[get(p, "top") + y][get(p, "left") + x];
                    if (c == transparent)
                        continue;
                    if (p == panels.front())
                        first = true;
                    if (count == 0) {
                        ink = c;
                    } else if (op->overlap == OverlapPolicy::Last) {
                        ink = c;
                    } else if (op->overlap == OverlapPolicy::ConflictFail && ink != c) {
                        return false;
                    }
                    ++count;
                }
                bool keep = false;
                switch (op->reduction) {
                case Reduction::Or:
                    keep = count > 0;
                    break;
                case Reduction::And:
                    keep = count == static_cast<int>(panels.size());
                    break;
                case Reduction::Xor:
                    keep = count % 2 == 1;
                    break;
                case Reduction::Diff:
                    keep = first && count == 1;
                    break;
                default:
                    return false;
                }
                if (keep)
                    out[y][x] = ink;
            }
    } else if (op->kind == OpKind::StampAtAnchor) {
        auto obj    = evalExpr(arena, op->e1, vars).asRef();
        auto anchor = evalExpr(arena, op->e2, vars);
        if (!arena.alive(obj) || anchor.kind != ValKind::Int)
            return false;
        int color   = static_cast<int>(anchor.asInt());
        auto pixels = arena.get(obj, "pixels");
        if (color == -1) {
            std::set<int> present;
            for (auto& row : g)
                for (int c : row)
                    present.insert(c);
            for (auto px : pixels.items) {
                int c = get(px, "color");
                if (!present.contains(c))
                    continue;
                if (color != -1 && color != c)
                    return false;
                color = c;
            }
        }
        std::vector<std::tuple<int, int, int>> pattern;
        int ax = -1, ay = -1;
        bool local = arena.get(obj, "sceneOwner").asRef() == grid;
        for (auto px : pixels.items) {
            int x = get(px, "x"), y = get(px, "y"), c = get(px, "color");
            if (c == color && ax < 0) {
                ax = x;
                ay = y;
            }
            pattern.emplace_back(x, y, c);
            if (local && op->eraseSource && inside(x, y))
                out[y][x] = bg;
        }
        if (ax < 0 || color == bg)
            return false;
        std::set<std::pair<int, int>> mask;
        for (auto [x, y, c] : pattern)
            if (c == color)
                mask.emplace(x - ax, y - ay);
        std::map<int, int> writes;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                if (g[y][x] != color || (local && op->eraseSource && x == ax && y == ay))
                    continue;
                bool match = true;
                for (auto [u, v, c] : pattern) {
                    int i = x + u - ax, j = y + v - ay;
                    if (!inside(i, j) || (c == color && g[j][i] != color)) {
                        match = false;
                        break;
                    }
                }
                if (!match)
                    continue;
                for (auto [u, v] : mask) {
                    for (auto [du, dv] : { std::pair { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } }) {
                        int i = x + u + du, j = y + v + dv;
                        if (inside(i, j) && g[j][i] == color && !mask.contains({ u + du, v + dv }))
                            match = false;
                    }
                }
                if (!match)
                    continue;
                for (auto [u, v, c] : pattern) {
                    int k            = (y + v - ay) * w + x + u - ax;
                    auto [it, fresh] = writes.emplace(k, c);
                    if (!fresh && it->second != c)
                        return false;
                }
            }
        if (writes.empty())
            return false;
        for (auto [k, c] : writes)
            out[k / w][k % w] = c;
    } else {
        std::vector<bool> seen(w * h);
        auto pixels = arena.get(grid, "pixels");
        if (pixels.items.size() != seen.size())
            return false;
        BindMap sub = vars;
        for (int i = 0; i < w * h; ++i) {
            sub["_"] = Val::makeRef(pixels.items[i]);
            seen[i]  = evalPred(arena, op->cond, sub);
        }
        for (int start = 0; start < w * h; ++start) {
            if (seen[start])
                continue;
            std::vector<int> region { start };
            seen[start]   = true;
            int seed      = bg;
            bool conflict = false, edge = false;
            for (size_t i = 0; i < region.size(); ++i) {
                int x = region[i] % w, y = region[i] / w, c = g[y][x];
                if (c != bg) {
                    if (seed != bg && seed != c)
                        conflict = true;
                    seed = c;
                }
                for (auto [u, v] : { std::pair { x - 1, y }, { x + 1, y }, { x, y - 1 }, { x, y + 1 } }) {
                    if (!inside(u, v)) {
                        edge = true;
                        continue;
                    }
                    int k = v * w + u;
                    if (!seen[k]) {
                        seen[k] = true;
                        region.push_back(k);
                    }
                }
            }
            if (!conflict && seed != bg && (!op->enclosedOnly || !edge))
                for (int k : region)
                    out[k / w][k % w] = seed;
        }
    }
    if (out != g) {
        arena.loadGrid(out, static_cast<ParseMode>(get(grid, "parseMode")), true, get(grid, "forcedBg"));
        if (op->kind != OpKind::OverlayPanels)
            arena.linkSource(arena.sourceOf(grid));
    }
    return true;
}

bool execCanvasAdapter(CellArena& arena, const OpPtr& op, const BindMap& vars)
{
    auto source = arena.activeScene();
    auto w = evalExpr(arena, op->e1, vars).asInt(-1), h = evalExpr(arena, op->e2, vars).asInt(-1), fill = evalExpr(arena, op->e3, vars).asInt(-1);
    if (w < 1 || h < 1 || w > 30 || h > 30 || fill < 0 || fill > 9 || !arena.has(source, "pixels"))
        return false;
    arena.loadGrid(GridData(static_cast<size_t>(h), std::vector<int>(static_cast<size_t>(w), static_cast<int>(fill))),
                   static_cast<ParseMode>(arena.get(source, "parseMode").asInt()), true, static_cast<int>(fill));
    arena.linkSource(source);
    return true;
}

bool execCropAdapter(CellArena& arena, const OpPtr& op, const BindMap& vars)
{
    Val boxV = evalExpr(arena, op->e1, vars);
    if (boxV.kind != ValKind::Ref) return false;
    CellId box = boxV.asRef();
    auto cur   = arena.extractGrid();
    if (!cur) return false;
    int x0 = static_cast<int>(arena.get(box, "left").asInt(-1));
    int y0 = static_cast<int>(arena.get(box, "top").asInt(-1));
    int x1 = static_cast<int>(arena.get(box, "right").asInt(-1));
    int y1 = static_cast<int>(arena.get(box, "bottom").asInt(-1));
    if (op->inner) {
        ++x0;
        ++y0;
        --x1;
        --y1;
    }
    int h = static_cast<int>(cur->size());
    int w = static_cast<int>((*cur)[0].size());
    if (x0 < 0 || y0 < 0 || x1 >= w || y1 >= h || x0 > x1 || y0 > y1) return false;

    GridData sub(static_cast<size_t>(y1 - y0 + 1), std::vector<int>(static_cast<size_t>(x1 - x0 + 1), 0));
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            sub[static_cast<size_t>(y - y0)][static_cast<size_t>(x - x0)] = (*cur)[static_cast<size_t>(y)][static_cast<size_t>(x)];
        }
    }
    arena.loadGrid(sub, static_cast<ParseMode>(op->maxSteps), true, static_cast<int>(arena.get(arena.activeScene(), "forcedBg").asInt(-1)));
    return true;
}

bool execStepAdapter(CellArena& arena, const OpPtr& op, const BindMap& vars)
{
    Val oV  = evalExpr(arena, op->e1, vars);
    Val dxV = evalExpr(arena, op->e2, vars);
    Val dyV = evalExpr(arena, op->e3, vars);
    if (oV.kind != ValKind::Ref || dxV.isEmpty() || dyV.isEmpty()) return false;
    CellId obj  = oV.asRef();
    CellId grid = arena.activeScene();
    if (arena.isInputCell(obj) || !arena.alive(obj) || !arena.alive(grid) || arena.typeName(arena.typeOf(grid)) != "Grid")
        return false;
    int w  = static_cast<int>(arena.get(grid, "width").asInt(0));
    int h  = static_cast<int>(arena.get(grid, "height").asInt(0));
    int bg = static_cast<int>(arena.get(grid, "bg").asInt(0));
    int dx = static_cast<int>(dxV.asInt());
    int dy = static_cast<int>(dyV.asInt());
    if (dx == 0 && dy == 0) return true;

    Val gPxs = arena.get(grid, "pixels");
    Val oPxs = arena.get(obj, "pixels");
    if (gPxs.kind != ValKind::Set || oPxs.kind != ValKind::Set || oPxs.items.empty()) return false;

    if (op->edge == EdgePolicy::Bounce) {
        bool flipX = false, flipY = false;
        for (CellId px : oPxs.items) {
            int nx = static_cast<int>(arena.get(px, "x").asInt()) + dx;
            int ny = static_cast<int>(arena.get(px, "y").asInt()) + dy;
            if (nx < 0 || nx >= w) flipX = true;
            if (ny < 0 || ny >= h) flipY = true;
        }
        if (flipX) {
            dx = -dx;
            if (arena.has(obj, "dx")) arena.set(obj, "dx", Val::makeInt(dx));
        }
        if (flipY) {
            dy = -dy;
            if (arena.has(obj, "dy")) arena.set(obj, "dy", Val::makeInt(dy));
        }
    }

    std::set<CellId> selfSet(oPxs.items.begin(), oPxs.items.end());
    struct DestPx
    {
        CellId dest;
        int x;
        int y;
        int col;
    };
    std::vector<DestPx> nextPxs;
    nextPxs.reserve(oPxs.items.size());

    int paintOverride = -1;
    if (op->e4) {
        Val sc = evalExpr(arena, op->e4, vars);
        if (!sc.isEmpty()) paintOverride = static_cast<int>(sc.asInt(-1));
    }

    for (CellId px : oPxs.items) {
        int x  = static_cast<int>(arena.get(px, "x").asInt());
        int y  = static_cast<int>(arena.get(px, "y").asInt());
        int c  = paintOverride >= 0 ? paintOverride : static_cast<int>(arena.get(px, "color").asInt());
        int nx = x + dx;
        int ny = y + dy;
        if (op->edge == EdgePolicy::Wrap) {
            nx = ((nx % w) + w) % w;
            ny = ((ny % h) + h) % h;
        } else if (nx < 0 || ny < 0 || nx >= w || ny >= h) {
            return true;
        }
        CellId dest = gPxs.items[static_cast<size_t>(ny * w + nx)];
        if (!selfSet.contains(dest) && static_cast<int>(arena.get(dest, "color").asInt()) != bg) {
            return true;
        }
        nextPxs.push_back(DestPx { dest, nx, ny, c });
    }

    bool leaveTrail = (op->e4 != nullptr);
    if (!leaveTrail) {
        for (CellId px : oPxs.items) {
            arena.set(px, "color", Val::makeInt(bg));
            arena.erase(px, "owner");
        }
    }
    std::vector<CellId> newSet;
    newSet.reserve(nextPxs.size());
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (const auto& np : nextPxs) {
        arena.set(np.dest, "color", Val::makeInt(np.col));
        arena.set(np.dest, "owner", Val::makeRef(obj));
        newSet.push_back(np.dest);
        x0 = std::min(x0, np.x);
        y0 = std::min(y0, np.y);
        x1 = std::max(x1, np.x);
        y1 = std::max(y1, np.y);
    }
    arena.set(obj, "pixels", Val::makeSet(std::move(newSet)));
    arena.set(obj, "left", Val::makeInt(x0));
    arena.set(obj, "top", Val::makeInt(y0));
    arena.set(obj, "right", Val::makeInt(x1));
    arena.set(obj, "bottom", Val::makeInt(y1));
    if (paintOverride >= 0) arena.set(obj, "color", Val::makeInt(paintOverride));
    return true;
}

bool execStringAppendAdapter(CellArena& arena, const OpPtr& op, const BindMap& vars)
{
    Val chV = evalExpr(arena, op->e1, vars);
    if (chV.isEmpty()) return false;
    CellId strCell = arena.activeScene();
    if (!arena.alive(strCell) || arena.typeName(arena.typeOf(strCell)) != "String") return false;
    Val syms                = arena.get(strCell, "symbols");
    std::vector<CellId> vec = (syms.kind == ValKind::Set) ? syms.items : std::vector<CellId> {};
    CellId sym              = arena.create("Symbol");
    arena.set(sym, "sceneOwner", Val::makeRef(strCell));
    arena.set(sym, "ch", Val::makeInt(chV.asInt()));
    arena.set(sym, "index", Val::makeInt(static_cast<int64_t>(vec.size())));
    if (!vec.empty()) {
        arena.set(sym, "prev", Val::makeRef(vec.back()));
        arena.set(vec.back(), "next", Val::makeRef(sym));
    }
    vec.push_back(sym);
    arena.set(strCell, "length", Val::makeInt(static_cast<int64_t>(vec.size())));
    arena.set(strCell, "symbols", Val::makeSet(std::move(vec)));
    return true;
}

bool execStringReplaceAdapter(CellArena& arena, const OpPtr& op, const BindMap&)
{
    auto cur = arena.extractString();
    if (!cur || op->name.empty()) return false;
    size_t pos = cur->find(op->name);
    if (pos == std::string::npos) return true;
    std::string updated = *cur;
    updated.replace(pos, op->name.size(), op->strArg);
    arena.loadString(updated);
    return true;
}

bool execDomainAdapter(CellArena& arena, const OpPtr& op, const BindMap& vars)
{
    switch (op->kind) {
    case OpKind::CropToCell:
        return execCropAdapter(arena, op, vars);
    case OpKind::StepObject:
        return execStepAdapter(arena, op, vars);
    case OpKind::OverlayPanels:
    case OpKind::StampAtAnchor:
    case OpKind::FillRegionFromSeed:
        return transformGrid(arena, op, vars);
    case OpKind::Canvas:
        return execCanvasAdapter(arena, op, vars);
    case OpKind::StringAppend:
        return execStringAppendAdapter(arena, op, vars);
    case OpKind::StringReplace:
        return execStringReplaceAdapter(arena, op, vars);
    default:
        return false;
    }
}

bool execOp(CellArena& arena, const OpPtr& op, const BindMap& vars, int& ticksLeft, SnapshotCollector* collector = nullptr)
{
    if (!op) return true;
    if (--ticksLeft <= 0) return false;

    switch (op->kind) {
    case OpKind::Seq:
        for (const auto& s : op->steps) {
            if (!execOp(arena, s, vars, ticksLeft, collector)) return false;
        }
        return true;

    case OpKind::SetSlot: {
        Val t = evalExpr(arena, op->e1, vars);
        Val v = evalExpr(arena, op->e2, vars);
        if (t.kind != ValKind::Ref || v.isEmpty()) return false;
        CellId cid = t.asRef();
        if (arena.isInputCell(cid) || (cid == arena.env() && op->name == "input"))
            return false;
        arena.set(cid, op->name, v);
        if (op->name == "color" && v.kind == ValKind::Int) {
            const std::string& tn = arena.typeName(arena.typeOf(cid));
            if (tn == "Object" || tn == "Hole" || tn == "Panel") {
                Val pxs = arena.get(cid, "pixels");
                if (pxs.kind == ValKind::Set) {
                    for (CellId px : pxs.items) arena.set(px, "color", v);
                }
            }
        }
        return true;
    }

    case OpKind::EraseSlot: {
        Val t = evalExpr(arena, op->e1, vars);
        if (t.kind != ValKind::Ref) return false;
        if (arena.isInputCell(t.asRef()) || (t.asRef() == arena.env() && op->name == "input"))
            return false;
        arena.erase(t.asRef(), op->name);
        return true;
    }

    case OpKind::MapSet: {
        CellId mapId = kNullCell;
        if (op->e1 && op->e1->kind == ExprKind::GetSlot && op->e1->lhs && op->e1->lhs->kind == ExprKind::EnvRef) {
            Val cur = arena.get(arena.env(), op->e1->name);
            if (cur.kind == ValKind::Ref && arena.alive(cur.asRef())) {
                mapId = cur.asRef();
            } else {
                mapId = arena.create("Map");
                arena.set(arena.env(), op->e1->name, Val::makeRef(mapId));
            }
        } else {
            Val m = evalExpr(arena, op->e1, vars);
            if (m.kind == ValKind::Ref) mapId = m.asRef();
        }
        Val k = evalExpr(arena, op->e2, vars);
        Val v = evalExpr(arena, op->e3, vars);
        if (!arena.alive(mapId) || (k.kind != ValKind::Int && k.kind != ValKind::Bool) || v.isEmpty()) return false;
        if (collector) {
            collector->mapWrites.push_back({ mapId, k.asInt(), v });
        }
        arena.mapPut(mapId, k.asInt(), std::move(v));
        return true;
    }

    case OpKind::If:
        if (evalPred(arena, op->cond, vars)) {
            return execOp(arena, op->body, vars, ticksLeft, collector);
        } else if (op->alt) {
            return execOp(arena, op->alt, vars, ticksLeft, collector);
        }
        return true;

    case OpKind::For: {
        std::vector<CellId> items;
        QueryMemo memo;
        BindMap sub = vars;
        sub.memo    = &memo;
        for (CellId c : arena.queryScoped(op->query.scope, op->query.typeName, op->query.scopeSlot)) {
            sub[op->name] = Val::makeRef(c);
            if (!op->query.where || evalPred(arena, op->query.where, sub)) {
                items.push_back(c);
            }
        }
        if (items.empty()) return true;
        if (vars.trace && op->query.scope == QueryScope::EnvSlot)
            vars.trace->reads.push_back(op->query.scopeSlot);
        if (vars.trace)
            vars.trace->activeLoops.push_back(op.get());

        if (op->order.kind == OrderKind::BySlotAsc || op->order.kind == OrderKind::BySlotDesc || op->order.kind == OrderKind::SequentialDesc) {
            bool asc = (op->order.kind == OrderKind::BySlotAsc);
            std::stable_sort(items.begin(), items.end(), [&](CellId a, CellId b) {
                int64_t va = arena.get(a, op->order.slotName).asInt(0);
                int64_t vb = arena.get(b, op->order.slotName).asInt(0);
                return asc ? (va < vb) : (va > vb);
            });
        }

        if (op->order.kind == OrderKind::Sequential || op->order.kind == OrderKind::SequentialDesc) {
            for (CellId c : items) {
                BindMap sub   = vars;
                sub[op->name] = Val::makeRef(c);
                if (!execOp(arena, op->body, sub, ticksLeft, collector)) return false;
            }
            return true;
        }

        if (containsNonSnapshotSceneReplacement(op->body)) {
            return false;
        }

        bool outerTrack  = arena.isTrackingWrites();
        auto outerWrites = outerTrack ? arena.takeWrites() : std::vector<std::pair<CellId, SlotId>> {};
        if (outerTrack)
            arena.stopTrackWrites();

        if (writesOwnPixel(op) && !collector) {
            SlotId slot = arena.internSlot("color");
            std::vector<std::pair<CellId, Val>> writes;
            for (CellId c : items) {
                sub[op->name]  = Val::makeRef(c);
                const auto* at = op->body.get();
                while (at && at->kind == OpKind::If)
                    at = evalPred(arena, at->cond, sub) ? at->body.get() : at->alt.get();
                bool alive = --ticksLeft > 0 && !arena.isInputCell(c);
                if (alive && at)
                    writes.emplace_back(c, evalExpr(arena, at->e2, sub));
                if (!alive || (at && writes.back().second.isEmpty())) {
                    if (outerTrack) arena.resumeTrackWrites(std::move(outerWrites));
                    return false;
                }
            }
            if (outerTrack) arena.resumeTrackWrites(std::move(outerWrites));
            for (auto& [cell, value] : writes)
                arena.set(cell, slot, std::move(value));
            return !op->refreshScene || reparseScene(arena);
        }

        CellArena snapshot = arena;
        preallocateEnvMapTargets(snapshot, op->body);
        size_t baseMax           = snapshot.cellCount();
        TypeId tMap              = snapshot.findType("Map");
        TypeId tMapEntry         = snapshot.findType("MapEntry");

        std::map<std::pair<CellId, SlotId>, Val> mergedSlots;
        std::map<std::pair<CellId, int64_t>, Val> mergedMaps;

        for (CellId c : items) {
            CellArena branch = snapshot;
            branch.trackWrites();
            BindMap sub      = vars;
            sub[op->name]    = Val::makeRef(c);
            SnapshotCollector localCol;
            if (!execOp(branch, op->body, sub, ticksLeft, &localCol)) {
                if (outerTrack) arena.resumeTrackWrites(std::move(outerWrites));
                return false;
            }

            std::map<std::pair<CellId, int64_t>, Val> iterMaps;
            for (const auto& [mId, mKey, mVal] : localCol.mapWrites) {
                iterMaps[{ mId, mKey }] = mVal;
            }
            for (const auto& [mk, mv] : iterMaps) {
                auto it = mergedMaps.find(mk);
                if (it != mergedMaps.end() && it->second != mv) {
                    if (op->order.kind == OrderKind::StrictConflictFree) {
                        if (outerTrack) arena.resumeTrackWrites(std::move(outerWrites));
                        return false;
                    }
                    it->second = mv;
                } else {
                    mergedMaps[mk] = mv;
                }
            }

            for (auto [cid, slot] : branch.writes()) {
                if (cid > baseMax || snapshot.typeOf(cid) == tMap || snapshot.typeOf(cid) == tMapEntry)
                    continue;
                auto val         = branch.get(cid, slot);
                auto [it, fresh] = mergedSlots.try_emplace({ cid, slot }, val);
                if (!fresh && it->second != val) {
                    if (op->order.kind == OrderKind::StrictConflictFree) {
                        if (outerTrack) arena.resumeTrackWrites(std::move(outerWrites));
                        return false;
                    }
                    it->second = val;
                }
            }
        }

        arena = std::move(snapshot);
        if (outerTrack)
            arena.resumeTrackWrites(std::move(outerWrites));
        for (const auto& [key, val] : mergedSlots) {
            arena.set(key.first, key.second, val);
        }
        for (const auto& [mk, mv] : mergedMaps) {
            if (collector) collector->mapWrites.push_back({ mk.first, mk.second, mv });
            arena.mapPut(mk.first, mk.second, mv);
        }
        return !op->refreshScene || collector || mergedSlots.empty() || reparseScene(arena);
    }

    case OpKind::Repeat: {
        int limit = op->maxSteps;
        if (limit <= 0) {
            CellId grid = arena.activeScene();
            int w       = static_cast<int>(arena.get(grid, "width").asInt(1));
            int h       = static_cast<int>(arena.get(grid, "height").asInt(1));
            limit       = op->body && op->body->kind == OpKind::StepObject ? std::min(256, std::max(1, std::max(w, h) * 2 + 2)) : std::max(1, w * h);
        }
        uint64_t epochAtStart = arena.mutationEpoch();
        for (int step = 0; step < limit; ++step) {
            if (!evalPred(arena, op->cond, vars)) break;
            if (vars.trace)
                vars.trace->activeLoops.push_back(op.get());
            uint64_t epochBefore   = arena.mutationEpoch();
            if (op->body && op->body->kind == OpKind::StepObject) {
                if (!execOp(arena, op->body, vars, ticksLeft, collector))
                    return false;
                if (arena.mutationEpoch() == epochBefore)
                    break;
                continue;
            }
            if (writesOwnPixel(op->body) || (op->body && op->body->kind == OpKind::Seq && std::all_of(op->body->steps.begin(), op->body->steps.end(), writesOwnPixel))) {
                if (!execOp(arena, op->body, vars, ticksLeft, collector)) return false;
                if (arena.mutationEpoch() == epochBefore) break;
                continue;
            }
            const CellArena before = arena;
            if (!execOp(arena, op->body, vars, ticksLeft, collector)) return false;
            if (arena.mutationEpoch() == epochBefore || arena.structurallyEqual(before)) break;
        }
        return !op->refreshScene || collector || arena.mutationEpoch() == epochAtStart || reparseScene(arena);
    }

    default:
        return execDomainAdapter(arena, op, vars);
    }
    return false;
}

CellId materializePred(CellArena& arena, const PredPtr& p);

CellId materializeQuery(CellArena& arena, const QueryNode& q)
{
    CellId c = arena.create("QueryAst");
    arena.set(c, "typeSym", Val::makeInt(arena.internText(q.typeName)));
    arena.set(c, "queryScope", Val::makeInt(static_cast<int64_t>(q.scope)));
    arena.set(c, "scopeSlotSym", Val::makeInt(arena.internText(q.scopeSlot)));
    if (q.where) arena.set(c, "where", Val::makeRef(materializePred(arena, q.where)));
    return c;
}

QueryNode reconstructQuery(const CellArena& arena, CellId c);

CellId materializeExpr(CellArena& arena, const ExprPtr& e)
{
    if (!e) return kNullCell;
    CellId c = arena.create("ExprAst");
    arena.set(c, "kind", Val::makeInt(static_cast<int64_t>(e->kind)));
    arena.set(c, "intVal", Val::makeInt(e->intVal));
    arena.set(c, "boolVal", Val::makeBool(e->boolVal));
    arena.set(c, "cellVal", Val::makeInt(e->cellVal));
    arena.set(c, "nameSym", Val::makeInt(arena.internText(e->name)));
    arena.set(c, "arith", Val::makeInt(static_cast<int64_t>(e->arith)));
    if (e->lhs) arena.set(c, "lhs", Val::makeRef(materializeExpr(arena, e->lhs)));
    if (e->rhs) arena.set(c, "rhs", Val::makeRef(materializeExpr(arena, e->rhs)));
    arena.set(c, "agg", Val::makeInt(static_cast<int64_t>(e->agg)));
    if (e->kind == ExprKind::Unique || e->kind == ExprKind::UniqueValue || e->kind == ExprKind::Aggregate) {
        arena.set(c, "query", Val::makeRef(materializeQuery(arena, e->query)));
    }
    return c;
}

CellId materializePred(CellArena& arena, const PredPtr& p)
{
    if (!p) return kNullCell;
    CellId c = arena.create("PredAst");
    arena.set(c, "kind", Val::makeInt(static_cast<int64_t>(p->kind)));
    arena.set(c, "boolVal", Val::makeBool(p->boolVal));
    arena.set(c, "edge", Val::makeInt(static_cast<int>(p->edge)));
    arena.set(c, "cmp", Val::makeInt(static_cast<int64_t>(p->cmp)));
    arena.set(c, "nameSym", Val::makeInt(arena.internText(p->slotName)));
    if (p->lhs) arena.set(c, "lhs", Val::makeRef(materializeExpr(arena, p->lhs)));
    if (p->rhs) arena.set(c, "rhs", Val::makeRef(materializeExpr(arena, p->rhs)));
    if (p->extra) arena.set(c, "extra", Val::makeRef(materializeExpr(arena, p->extra)));
    if (p->p1) arena.set(c, "p1", Val::makeRef(materializePred(arena, p->p1)));
    if (p->p2) arena.set(c, "p2", Val::makeRef(materializePred(arena, p->p2)));
    return c;
}

CellId materializeOp(CellArena& arena, const OpPtr& op)
{
    if (!op) return kNullCell;
    CellId c = arena.create("OpAst");
    arena.set(c, "kind", Val::makeInt(static_cast<int64_t>(op->kind)));
    arena.set(c, "nameSym", Val::makeInt(arena.internText(op->name)));
    arena.set(c, "strArgSym", Val::makeInt(arena.internText(op->strArg)));
    arena.set(c, "maxSteps", Val::makeInt(op->maxSteps));
    arena.set(c, "reduction", Val::makeInt(static_cast<int>(op->reduction)));
    arena.set(c, "overlap", Val::makeInt(static_cast<int>(op->overlap)));
    arena.set(c, "eraseSource", Val::makeBool(op->eraseSource));
    arena.set(c, "enclosedOnly", Val::makeBool(op->enclosedOnly));
    arena.set(c, "refreshScene", Val::makeBool(op->refreshScene));
    arena.set(c, "inner", Val::makeBool(op->inner));
    arena.set(c, "edge", Val::makeInt(static_cast<int64_t>(op->edge)));
    arena.set(c, "orderKind", Val::makeInt(static_cast<int64_t>(op->order.kind)));
    arena.set(c, "orderSlotSym", Val::makeInt(arena.internText(op->order.slotName)));
    if (op->kind == OpKind::For) {
        arena.set(c, "query", Val::makeRef(materializeQuery(arena, op->query)));
    }
    if (op->e1) arena.set(c, "e1", Val::makeRef(materializeExpr(arena, op->e1)));
    if (op->e2) arena.set(c, "e2", Val::makeRef(materializeExpr(arena, op->e2)));
    if (op->e3) arena.set(c, "e3", Val::makeRef(materializeExpr(arena, op->e3)));
    if (op->e4) arena.set(c, "e4", Val::makeRef(materializeExpr(arena, op->e4)));
    if (op->cond) arena.set(c, "cond", Val::makeRef(materializePred(arena, op->cond)));
    if (op->body) arena.set(c, "body", Val::makeRef(materializeOp(arena, op->body)));
    if (op->alt) arena.set(c, "alt", Val::makeRef(materializeOp(arena, op->alt)));
    if (!op->steps.empty()) {
        std::vector<CellId> sIds;
        sIds.reserve(op->steps.size());
        for (const auto& s : op->steps) sIds.push_back(materializeOp(arena, s));
        arena.set(c, "steps", Val::makeSet(std::move(sIds)));
    }
    return c;
}

PredPtr reconstructPred(const CellArena& arena, CellId c);

ExprPtr reconstructExpr(const CellArena& arena, CellId c)
{
    if (!arena.alive(c)) return nullptr;
    auto n     = std::make_shared<ExprNode>();
    n->kind    = static_cast<ExprKind>(arena.get(c, "kind").asInt());
    n->intVal  = arena.get(c, "intVal").asInt();
    n->boolVal = arena.get(c, "boolVal").asBool();
    n->cellVal = static_cast<CellId>(arena.get(c, "cellVal").asInt());
    n->name    = arena.getText(static_cast<uint32_t>(arena.get(c, "nameSym").asInt()));
    n->arith   = static_cast<ArithOp>(arena.get(c, "arith").asInt());
    n->agg     = static_cast<AggOp>(arena.get(c, "agg").asInt());
    if (arena.has(c, "lhs")) n->lhs = reconstructExpr(arena, arena.get(c, "lhs").asRef());
    if (arena.has(c, "rhs")) n->rhs = reconstructExpr(arena, arena.get(c, "rhs").asRef());
    if ((n->kind == ExprKind::Unique || n->kind == ExprKind::UniqueValue || n->kind == ExprKind::Aggregate) && arena.has(c, "query")) {
        n->query = reconstructQuery(arena, arena.get(c, "query").asRef());
    }
    return n;
}

PredPtr reconstructPred(const CellArena& arena, CellId c)
{
    if (!arena.alive(c)) return nullptr;
    auto n      = std::make_shared<PredNode>();
    n->edge     = static_cast<EdgePolicy>(arena.get(c, "edge").asInt());
    n->kind     = static_cast<PredKind>(arena.get(c, "kind").asInt());
    n->boolVal  = arena.get(c, "boolVal").asBool();
    n->cmp      = static_cast<CmpOp>(arena.get(c, "cmp").asInt());
    n->slotName = arena.getText(static_cast<uint32_t>(arena.get(c, "nameSym").asInt()));
    if (arena.has(c, "lhs")) n->lhs = reconstructExpr(arena, arena.get(c, "lhs").asRef());
    if (arena.has(c, "rhs")) n->rhs = reconstructExpr(arena, arena.get(c, "rhs").asRef());
    if (arena.has(c, "extra")) n->extra = reconstructExpr(arena, arena.get(c, "extra").asRef());
    if (arena.has(c, "p1")) n->p1 = reconstructPred(arena, arena.get(c, "p1").asRef());
    if (arena.has(c, "p2")) n->p2 = reconstructPred(arena, arena.get(c, "p2").asRef());
    return n;
}

QueryNode reconstructQuery(const CellArena& arena, CellId c)
{
    QueryNode q;
    if (!arena.alive(c)) return q;
    q.typeName  = arena.getText(static_cast<uint32_t>(arena.get(c, "typeSym").asInt()));
    q.scope     = static_cast<QueryScope>(arena.get(c, "queryScope").asInt());
    q.scopeSlot = arena.getText(static_cast<uint32_t>(arena.get(c, "scopeSlotSym").asInt()));
    if (arena.has(c, "where")) q.where = reconstructPred(arena, arena.get(c, "where").asRef());
    return q;
}

OpPtr reconstructOp(const CellArena& arena, CellId c)
{
    if (!arena.alive(c)) return nullptr;
    auto n            = std::make_shared<OpNode>();
    n->kind           = static_cast<OpKind>(arena.get(c, "kind").asInt());
    n->name           = arena.getText(static_cast<uint32_t>(arena.get(c, "nameSym").asInt()));
    n->strArg         = arena.getText(static_cast<uint32_t>(arena.get(c, "strArgSym").asInt()));
    n->maxSteps       = static_cast<int>(arena.get(c, "maxSteps").asInt());
    n->eraseSource = arena.get(c, "eraseSource").asBool();
    n->enclosedOnly = arena.get(c, "enclosedOnly").asBool();
    n->refreshScene = arena.get(c, "refreshScene").asBool();
    n->inner = arena.get(c, "inner").asBool();
    n->reduction      = static_cast<Reduction>(arena.get(c, "reduction").asInt());
    n->overlap        = static_cast<OverlapPolicy>(arena.get(c, "overlap").asInt());
    n->edge           = static_cast<EdgePolicy>(arena.get(c, "edge").asInt());
    n->order.kind     = static_cast<OrderKind>(arena.get(c, "orderKind").asInt());
    n->order.slotName = arena.getText(static_cast<uint32_t>(arena.get(c, "orderSlotSym").asInt()));
    if (arena.has(c, "query")) n->query = reconstructQuery(arena, arena.get(c, "query").asRef());
    if (arena.has(c, "e1")) n->e1 = reconstructExpr(arena, arena.get(c, "e1").asRef());
    if (arena.has(c, "e2")) n->e2 = reconstructExpr(arena, arena.get(c, "e2").asRef());
    if (arena.has(c, "e3")) n->e3 = reconstructExpr(arena, arena.get(c, "e3").asRef());
    if (arena.has(c, "e4")) n->e4 = reconstructExpr(arena, arena.get(c, "e4").asRef());
    if (arena.has(c, "cond")) n->cond = reconstructPred(arena, arena.get(c, "cond").asRef());
    if (arena.has(c, "body")) n->body = reconstructOp(arena, arena.get(c, "body").asRef());
    if (arena.has(c, "alt")) n->alt = reconstructOp(arena, arena.get(c, "alt").asRef());
    Val st = arena.get(c, "steps");
    if (st.kind == ValKind::Set) {
        for (CellId sid : st.items) n->steps.push_back(reconstructOp(arena, sid));
    }
    return n;
}

double exprCost(const ExprPtr& e);
double predCost(const PredPtr& p);

bool positionalSlot(const std::string& name)
{
    static const std::set<std::string> coords = [] {
        std::set<std::string> out;
        CellArena standard;
        for (auto type : { "Grid", "Object", "Hole", "Panel", "Pair", "Pixel" })
            for (auto& d : standard.declaredSlots(type))
                if (d.type == SlotType::Coord)
                    out.insert(d.slot);
        for (auto slot : { "mirrorXColor", "mirrorYColor", "halfTurnColor", "transposeColor", "leftColor", "rightColor", "upColor", "downColor", "upLeftColor", "upRightColor", "downLeftColor", "downRightColor" })
            out.insert(slot);
        return out;
    }();
    return coords.contains(name);
}

double exprCost(const ExprPtr& e)
{
    if (!e) return 0.0;
    switch (e->kind) {
    case ExprKind::LitInt: {
        int64_t a = std::abs(e->intVal);
        return a <= 1 ? 0.3 : (a <= 4 ? 0.8 : 1.8);
    }
    case ExprKind::LitBool: return 0.3;
    case ExprKind::EnvRef:
    case ExprKind::VarRef:
    case ExprKind::CellConst: return 0.4;
    case ExprKind::GetSlot: return 0.6 + (positionalSlot(e->name) ? 0.5 : 0.0) + exprCost(e->lhs);
    case ExprKind::MapLookup: return 0.9 + exprCost(e->lhs) + exprCost(e->rhs);
    case ExprKind::Arith: return 0.8 + exprCost(e->lhs) + exprCost(e->rhs);
    case ExprKind::NewCell: return 1.0;
    case ExprKind::UniqueValue:
    case ExprKind::Unique: return 1.2 + (e->query.scope == QueryScope::ActiveScene ? 0.0 : 0.3) + predCost(e->query.where);
    case ExprKind::Aggregate: return 0.9 + (positionalSlot(e->name) ? 0.5 : 0.0) + (e->query.scope == QueryScope::ActiveScene ? 0.0 : 0.3) + predCost(e->query.where) + exprCost(e->lhs);
    }
    return 1.0;
}

double predCost(const PredPtr& p)
{
    if (!p) return 0.0;
    switch (p->kind) {
    case PredKind::LitBool: return 0.2;
    case PredKind::HasSlot: return 0.6 + (positionalSlot(p->slotName) ? 0.5 : 0.0) + exprCost(p->lhs);
    case PredKind::MapHas: return 0.8 + exprCost(p->lhs) + exprCost(p->rhs);
    case PredKind::Compare: return (p->cmp == CmpOp::Eq ? 0.5 : 0.8) + exprCost(p->lhs) + exprCost(p->rhs);
    case PredKind::And:
    case PredKind::Or: return 0.5 + predCost(p->p1) + predCost(p->p2);
    case PredKind::Not: return 0.4 + predCost(p->p1);
    case PredKind::CanStepObject: return 0.9 + exprCost(p->lhs) + exprCost(p->rhs) + exprCost(p->extra);
    }
    return 1.0;
}

double opCost(const OpPtr& op)
{
    if (!op) return 0.0;
    switch (op->kind) {
    case OpKind::Seq: {
        double c = 0.2;
        for (const auto& s : op->steps) c += opCost(s);
        return c;
    }
    case OpKind::SetSlot: return 0.8 + exprCost(op->e1) + exprCost(op->e2);
    case OpKind::EraseSlot: return 0.7 + exprCost(op->e1);
    case OpKind::MapSet: return 1.0 + exprCost(op->e1) + exprCost(op->e2) + exprCost(op->e3);
    case OpKind::If: return 0.9 + predCost(op->cond) + opCost(op->body) + opCost(op->alt);
    case OpKind::For: return 1.1 + (op->query.scope == QueryScope::ActiveScene ? 0.0 : 0.3) + predCost(op->query.where) + opCost(op->body);
    case OpKind::Repeat: return 1.2 + predCost(op->cond) + opCost(op->body);
    default:
        if (const auto* ad = findDomainAdapter(op->kind)) {
            if (op->kind == OpKind::StringReplace) {
                return ad->baseCost + 0.2 * static_cast<double>(op->name.size() + op->strArg.size());
            }
            return ad->baseCost + exprCost(op->e1) + exprCost(op->e2) + exprCost(op->e3) + exprCost(op->e4) + predCost(op->cond);
        }
        return 1.0;
    }
}

std::string fmtScopePrefix(const QueryNode& q)
{
    switch (q.scope) {
    case QueryScope::ActiveScene: return "Scene.";
    case QueryScope::OriginalInput: return "Input.";
    case QueryScope::EnvSlot: return "Env." + q.scopeSlot + ".";
    case QueryScope::AllArena: return "Arena.";
    }
    return "";
}

std::string fmtPred(const PredPtr& p);

std::string fmtExpr(const ExprPtr& e)
{
    if (!e) return "null";
    switch (e->kind) {
    case ExprKind::LitInt: return std::to_string(e->intVal);
    case ExprKind::LitBool: return e->boolVal ? "true" : "false";
    case ExprKind::EnvRef: return "Env";
    case ExprKind::VarRef: return e->name;
    case ExprKind::CellConst: return "Cell#" + std::to_string(e->cellVal);
    case ExprKind::GetSlot: return fmtExpr(e->lhs) + "." + e->name;
    case ExprKind::MapLookup: return "MAP_GET(" + fmtExpr(e->lhs) + ", " + fmtExpr(e->rhs) + ")";
    case ExprKind::Arith: {
        static const char* kOps[] = { "+", "-", "*", "%", "/" };
        return "(" + fmtExpr(e->lhs) + " " + kOps[static_cast<int>(e->arith)] + " " + fmtExpr(e->rhs) + ")";
    }
    case ExprKind::NewCell: return "NEW(" + e->name + ")";
    case ExprKind::UniqueValue:
        return "UNIQUE_VALUE(" + fmtScopePrefix(e->query) + e->query.typeName + "." + e->name + ", " + fmtPred(e->query.where) + ")";
    case ExprKind::Unique: return "UNIQUE(" + fmtScopePrefix(e->query) + e->query.typeName + " : " + fmtPred(e->query.where) + ")";
    case ExprKind::Aggregate: {
        static const char* kAgg[] = { "RANK_DESC", "RANK_ASC", "COUNT_EQ", "MAX", "MIN", "COUNT" };
        std::string r = std::string(kAgg[static_cast<int>(e->agg)]) + "(";
        if (e->lhs)
            r += fmtExpr(e->lhs) + ".";
        r += e->name + " in " + fmtScopePrefix(e->query) + e->query.typeName;
        if (e->query.where)
            r += " where " + fmtPred(e->query.where);
        return r + ")";
    }
    }
    return "?";
}

std::string fmtPred(const PredPtr& p)
{
    if (!p) return "true";
    switch (p->kind) {
    case PredKind::LitBool: return p->boolVal ? "true" : "false";
    case PredKind::HasSlot: return "HAS(" + fmtExpr(p->lhs) + ", " + p->slotName + ")";
    case PredKind::MapHas: return "MAP_HAS(" + fmtExpr(p->lhs) + ", " + fmtExpr(p->rhs) + ")";
    case PredKind::Compare: {
        static const char* kOps[] = { "==", "!=", "<", "<=", ">", ">=" };
        return fmtExpr(p->lhs) + " " + kOps[static_cast<int>(p->cmp)] + " " + fmtExpr(p->rhs);
    }
    case PredKind::And: return "(" + fmtPred(p->p1) + " && " + fmtPred(p->p2) + ")";
    case PredKind::Or: return "(" + fmtPred(p->p1) + " || " + fmtPred(p->p2) + ")";
    case PredKind::Not: return "!(" + fmtPred(p->p1) + ")";
    case PredKind::CanStepObject: return "CAN_STEP(" + fmtExpr(p->lhs) + ", " + fmtExpr(p->rhs) + ", " + fmtExpr(p->extra) + ")";
    }
    return "?";
}

std::string fmtOp(const OpPtr& op)
{
    if (!op) return "NOP";
    switch (op->kind) {
    case OpKind::Seq: {
        std::string s = "SEQ(";
        for (size_t i = 0; i < op->steps.size(); ++i) {
            if (i) s += "; ";
            s += fmtOp(op->steps[i]);
        }
        return s + ")";
    }
    case OpKind::SetSlot: return "SET(" + fmtExpr(op->e1) + ", " + op->name + ", " + fmtExpr(op->e2) + ")";
    case OpKind::EraseSlot: return "ERASE(" + fmtExpr(op->e1) + ", " + op->name + ")";
    case OpKind::MapSet: return "MAP_SET(" + fmtExpr(op->e1) + ", " + fmtExpr(op->e2) + ", " + fmtExpr(op->e3) + ")";
    case OpKind::If: return "IF(" + fmtPred(op->cond) + ") THEN " + fmtOp(op->body) + (op->alt ? " ELSE " + fmtOp(op->alt) : "");
    case OpKind::For: return "FOR(" + op->name + " in " + fmtScopePrefix(op->query) + op->query.typeName + " where " + fmtPred(op->query.where) + ") { " + fmtOp(op->body) + " }";
    case OpKind::Repeat: return "REPEAT(max=" + std::to_string(op->maxSteps) + ", while " + fmtPred(op->cond) + ") { " + fmtOp(op->body) + " }";
    case OpKind::OverlayPanels: {
        static const char* kOv[] = { "first", "last", "conflict" };
        return "OVERLAY(" + std::to_string(static_cast<int>(op->reduction)) + ", t=" + fmtExpr(op->e1) + ", bg=" + fmtExpr(op->e2) + ", " + kOv[static_cast<int>(op->overlap)] + ")";
    }
    case OpKind::StampAtAnchor:
        return "STAMP(" + fmtExpr(op->e1) + ", " + fmtExpr(op->e2) + (op->eraseSource ? ", erase)" : ")");
    case OpKind::FillRegionFromSeed:
        return "FILL(" + fmtPred(op->cond) + (op->enclosedOnly ? ", enclosed)" : ")");
    case OpKind::Canvas:
        return "CANVAS(" + fmtExpr(op->e1) + ", " + fmtExpr(op->e2) + ", " + fmtExpr(op->e3) + ")";
    case OpKind::CropToCell:
        return (op->inner ? "CROP_INNER(" : "CROP(") + fmtExpr(op->e1) + ")";
    case OpKind::StepObject: {
        static const char* kEdge[] = { "stop", "wrap", "bounce" };
        std::string r              = "STEP(" + fmtExpr(op->e1) + ", " + fmtExpr(op->e2) + ", " + fmtExpr(op->e3) + ", edge=" + kEdge[static_cast<int>(op->edge)];
        if (op->e4) r += ", stamp=" + fmtExpr(op->e4);
        return r + ")";
    }
    case OpKind::StringAppend: return "STR_APPEND(" + fmtExpr(op->e1) + ")";
    case OpKind::StringReplace: return "STR_REPLACE(\"" + op->name + "\" -> \"" + op->strArg + "\")";
    }
    return "?";
}

nlohmann::json predToJson(const PredPtr& p);

nlohmann::json exprToJson(const ExprPtr& e)
{
    if (!e) return nullptr;
    nlohmann::json j;
    j["k"] = static_cast<int>(e->kind);
    switch (e->kind) {
    case ExprKind::LitInt: j["v"] = e->intVal; break;
    case ExprKind::LitBool: j["b"] = e->boolVal; break;
    case ExprKind::EnvRef: break;
    case ExprKind::VarRef: j["n"] = e->name; break;
    case ExprKind::CellConst: j["c"] = e->cellVal; break;
    case ExprKind::GetSlot:
        j["n"]   = e->name;
        j["lhs"] = exprToJson(e->lhs);
        break;
    case ExprKind::MapLookup:
        j["lhs"] = exprToJson(e->lhs);
        j["rhs"] = exprToJson(e->rhs);
        break;
    case ExprKind::Arith:
        j["op"]  = static_cast<int>(e->arith);
        j["lhs"] = exprToJson(e->lhs);
        j["rhs"] = exprToJson(e->rhs);
        break;
    case ExprKind::NewCell:
        j["n"] = e->name;
        break;
    case ExprKind::UniqueValue:
        j["n"] = e->name;
        [[fallthrough]];
    case ExprKind::Unique:
        j["qt"] = e->query.typeName;
        j["qs"] = static_cast<int>(e->query.scope);
        j["ql"] = e->query.scopeSlot;
        j["qw"] = predToJson(e->query.where);
        break;
    case ExprKind::Aggregate:
        j["n"]   = e->name;
        j["ag"]  = static_cast<int>(e->agg);
        j["lhs"] = exprToJson(e->lhs);
        j["qt"]  = e->query.typeName;
        j["qs"]  = static_cast<int>(e->query.scope);
        j["ql"]  = e->query.scopeSlot;
        j["qw"]  = predToJson(e->query.where);
        break;
    }
    return j;
}

PredPtr predFromJson(const nlohmann::json& j);

ExprPtr exprFromJson(const nlohmann::json& j)
{
    if (j.is_null()) return nullptr;
    auto n  = std::make_shared<ExprNode>();
    n->kind = static_cast<ExprKind>(j.at("k").get<int>());
    switch (n->kind) {
    case ExprKind::LitInt: n->intVal = j.at("v").get<int64_t>(); break;
    case ExprKind::LitBool: n->boolVal = j.at("b").get<bool>(); break;
    case ExprKind::EnvRef: break;
    case ExprKind::VarRef: n->name = j.at("n").get<std::string>(); break;
    case ExprKind::CellConst: n->cellVal = j.at("c").get<CellId>(); break;
    case ExprKind::GetSlot:
        n->name = j.at("n").get<std::string>();
        n->lhs  = exprFromJson(j.at("lhs"));
        break;
    case ExprKind::MapLookup:
        n->lhs = exprFromJson(j.at("lhs"));
        n->rhs = exprFromJson(j.at("rhs"));
        break;
    case ExprKind::Arith:
        n->arith = static_cast<ArithOp>(j.at("op").get<int>());
        n->lhs   = exprFromJson(j.at("lhs"));
        n->rhs   = exprFromJson(j.at("rhs"));
        break;
    case ExprKind::NewCell:
        n->name = j.at("n").get<std::string>();
        break;
    case ExprKind::UniqueValue:
        n->name = j.at("n").get<std::string>();
        [[fallthrough]];
    case ExprKind::Unique:
        n->query.typeName  = j.at("qt").get<std::string>();
        n->query.scope     = static_cast<QueryScope>(j.value("qs", 0));
        n->query.scopeSlot = j.value("ql", std::string {});
        n->query.where     = predFromJson(j.at("qw"));
        break;
    case ExprKind::Aggregate:
        n->name            = j.at("n").get<std::string>();
        n->agg             = static_cast<AggOp>(j.at("ag").get<int>());
        n->lhs             = exprFromJson(j.at("lhs"));
        n->query.typeName  = j.at("qt").get<std::string>();
        n->query.scope     = static_cast<QueryScope>(j.value("qs", 0));
        n->query.scopeSlot = j.value("ql", std::string {});
        n->query.where     = predFromJson(j.at("qw"));
        break;
    }
    return n;
}

nlohmann::json predToJson(const PredPtr& p)
{
    if (!p) return nullptr;
    nlohmann::json j;
    j["k"] = static_cast<int>(p->kind);
    switch (p->kind) {
    case PredKind::LitBool: j["b"] = p->boolVal; break;
    case PredKind::HasSlot:
        j["s"]   = p->slotName;
        j["lhs"] = exprToJson(p->lhs);
        break;
    case PredKind::MapHas:
        j["lhs"] = exprToJson(p->lhs);
        j["rhs"] = exprToJson(p->rhs);
        break;
    case PredKind::Compare:
        j["op"]  = static_cast<int>(p->cmp);
        j["lhs"] = exprToJson(p->lhs);
        j["rhs"] = exprToJson(p->rhs);
        break;
    case PredKind::And:
    case PredKind::Or:
        j["p1"] = predToJson(p->p1);
        j["p2"] = predToJson(p->p2);
        break;
    case PredKind::Not:
        j["p1"] = predToJson(p->p1);
        break;
    case PredKind::CanStepObject:
        j["lhs"] = exprToJson(p->lhs);
        j["rhs"] = exprToJson(p->rhs);
        j["edge"] = static_cast<int>(p->edge);
        j["ext"] = exprToJson(p->extra);
        break;
    }
    return j;
}

PredPtr predFromJson(const nlohmann::json& j)
{
    if (j.is_null()) return nullptr;
    auto n  = std::make_shared<PredNode>();
    n->kind = static_cast<PredKind>(j.at("k").get<int>());
    switch (n->kind) {
    case PredKind::LitBool: n->boolVal = j.at("b").get<bool>(); break;
    case PredKind::HasSlot:
        n->slotName = j.at("s").get<std::string>();
        n->lhs      = exprFromJson(j.at("lhs"));
        break;
    case PredKind::MapHas:
        n->lhs = exprFromJson(j.at("lhs"));
        n->rhs = exprFromJson(j.at("rhs"));
        break;
    case PredKind::Compare:
        n->cmp = static_cast<CmpOp>(j.at("op").get<int>());
        n->lhs = exprFromJson(j.at("lhs"));
        n->rhs = exprFromJson(j.at("rhs"));
        break;
    case PredKind::And:
    case PredKind::Or:
        n->p1 = predFromJson(j.at("p1"));
        n->p2 = predFromJson(j.at("p2"));
        break;
    case PredKind::Not:
        n->p1 = predFromJson(j.at("p1"));
        break;
    case PredKind::CanStepObject:
        n->lhs   = exprFromJson(j.at("lhs"));
        n->rhs   = exprFromJson(j.at("rhs"));
        n->edge  = static_cast<EdgePolicy>(j.value("edge", 0));
        n->extra = exprFromJson(j.at("ext"));
        break;
    }
    return n;
}

nlohmann::json opToJson(const OpPtr& op)
{
    if (!op) return nullptr;
    nlohmann::json j;
    j["k"] = static_cast<int>(op->kind);
    switch (op->kind) {
    case OpKind::Seq: {
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& s : op->steps) arr.push_back(opToJson(s));
        j["steps"] = std::move(arr);
        break;
    }
    case OpKind::SetSlot:
        j["n"]  = op->name;
        j["e1"] = exprToJson(op->e1);
        j["e2"] = exprToJson(op->e2);
        break;
    case OpKind::EraseSlot:
        j["n"]  = op->name;
        j["e1"] = exprToJson(op->e1);
        break;
    case OpKind::MapSet:
        j["e1"] = exprToJson(op->e1);
        j["e2"] = exprToJson(op->e2);
        j["e3"] = exprToJson(op->e3);
        break;
    case OpKind::If:
        j["cond"] = predToJson(op->cond);
        j["body"] = opToJson(op->body);
        j["alt"]  = opToJson(op->alt);
        break;
    case OpKind::For:
        j["n"]    = op->name;
        j["refreshScene"] = op->refreshScene;
        j["qt"]   = op->query.typeName;
        j["qs"]   = static_cast<int>(op->query.scope);
        j["ql"]   = op->query.scopeSlot;
        j["qw"]   = predToJson(op->query.where);
        j["ok"]   = static_cast<int>(op->order.kind);
        j["os"]   = op->order.slotName;
        j["body"] = opToJson(op->body);
        break;
    case OpKind::Repeat:
        j["max"]  = op->maxSteps;
        j["refreshScene"] = op->refreshScene;
        j["cond"] = predToJson(op->cond);
        j["body"] = opToJson(op->body);
        break;
    case OpKind::Canvas:
        j["e1"] = exprToJson(op->e1);
        j["e2"] = exprToJson(op->e2);
        j["e3"] = exprToJson(op->e3);
        break;
    case OpKind::OverlayPanels:
    case OpKind::StampAtAnchor:
    case OpKind::FillRegionFromSeed:
        j["reduction"] = static_cast<int>(op->reduction);
        j["overlap"] = static_cast<int>(op->overlap);
        j["eraseSource"] = op->eraseSource;
        j["enclosedOnly"] = op->enclosedOnly;
        j["e1"]        = exprToJson(op->e1);
        j["e2"]        = exprToJson(op->e2);
        j["cond"]      = predToJson(op->cond);
        break;
    case OpKind::CropToCell:
        j["inner"] = op->inner;
        j["e1"]  = exprToJson(op->e1);
        j["max"] = op->maxSteps;
        break;
    case OpKind::StepObject:
        j["e1"]   = exprToJson(op->e1);
        j["e2"]   = exprToJson(op->e2);
        j["e3"]   = exprToJson(op->e3);
        j["e4"]   = exprToJson(op->e4);
        j["edge"] = static_cast<int>(op->edge);
        break;
    case OpKind::StringAppend:
        j["e1"] = exprToJson(op->e1);
        break;
    case OpKind::StringReplace:
        j["n"]  = op->name;
        j["sa"] = op->strArg;
        break;
    }
    return j;
}

OpPtr opFromJson(const nlohmann::json& j)
{
    if (j.is_null()) return nullptr;
    auto n  = std::make_shared<OpNode>();
    n->kind = static_cast<OpKind>(j.at("k").get<int>());
    switch (n->kind) {
    case OpKind::Seq:
        for (const auto& el : j.at("steps")) n->steps.push_back(opFromJson(el));
        break;
    case OpKind::SetSlot:
        n->name = j.at("n").get<std::string>();
        n->e1   = exprFromJson(j.at("e1"));
        n->e2   = exprFromJson(j.at("e2"));
        break;
    case OpKind::EraseSlot:
        n->name = j.at("n").get<std::string>();
        n->e1   = exprFromJson(j.at("e1"));
        break;
    case OpKind::MapSet:
        n->e1 = exprFromJson(j.at("e1"));
        n->e2 = exprFromJson(j.at("e2"));
        n->e3 = exprFromJson(j.at("e3"));
        break;
    case OpKind::If:
        n->cond = predFromJson(j.at("cond"));
        n->body = opFromJson(j.at("body"));
        n->alt  = opFromJson(j.at("alt"));
        break;
    case OpKind::For:
        n->name             = j.at("n").get<std::string>();
        n->refreshScene = j.value("refreshScene", false);
        n->query.typeName   = j.at("qt").get<std::string>();
        n->query.scope      = static_cast<QueryScope>(j.value("qs", 0));
        n->query.scopeSlot  = j.value("ql", std::string {});
        n->query.where      = predFromJson(j.at("qw"));
        n->order.kind       = static_cast<OrderKind>(j.at("ok").get<int>());
        n->order.slotName   = j.at("os").get<std::string>();
        n->body             = opFromJson(j.at("body"));
        break;
    case OpKind::Repeat:
        n->maxSteps = j.at("max").get<int>();
        n->refreshScene = j.value("refreshScene", false);
        n->cond     = predFromJson(j.at("cond"));
        n->body     = opFromJson(j.at("body"));
        break;
    case OpKind::Canvas:
        n->e1 = exprFromJson(j.at("e1"));
        n->e2 = exprFromJson(j.at("e2"));
        n->e3 = exprFromJson(j.at("e3"));
        break;
    case OpKind::OverlayPanels:
    case OpKind::StampAtAnchor:
    case OpKind::FillRegionFromSeed:
        n->reduction    = static_cast<Reduction>(j.value("reduction", 0));
        n->overlap      = static_cast<OverlapPolicy>(j.value("overlap", 0));
        n->eraseSource  = j.value("eraseSource", false);
        n->enclosedOnly = j.value("enclosedOnly",false);
        n->e1        = exprFromJson(j.at("e1"));
        n->e2        = exprFromJson(j.at("e2"));
        n->cond      = predFromJson(j.at("cond"));
        break;
    case OpKind::CropToCell:
        n->inner = j.value("inner",false);
        n->e1       = exprFromJson(j.at("e1"));
        n->maxSteps = j.at("max").get<int>();
        break;
    case OpKind::StepObject:
        n->e1   = exprFromJson(j.at("e1"));
        n->e2   = exprFromJson(j.at("e2"));
        n->e3   = exprFromJson(j.at("e3"));
        n->e4   = exprFromJson(j.at("e4"));
        n->edge = static_cast<EdgePolicy>(j.at("edge").get<int>());
        break;
    case OpKind::StringAppend:
        n->e1 = exprFromJson(j.at("e1"));
        break;
    case OpKind::StringReplace:
        n->name   = j.at("n").get<std::string>();
        n->strArg = j.at("sa").get<std::string>();
        break;
    }
    return n;
}

bool checkExprNative(const ExprPtr& e, std::string* reason)
{
    if (!e) {
        if (reason) *reason = "NullExpr";
        return false;
    }
    switch (e->kind) {
    case ExprKind::LitInt:
    case ExprKind::LitBool:
    case ExprKind::EnvRef:
    case ExprKind::CellConst:
    case ExprKind::NewCell:
        return true;
    case ExprKind::GetSlot:
        return checkExprNative(e->lhs, reason);
    case ExprKind::Arith:
        if (e->arith == ArithOp::Mod || e->arith == ArithOp::Div) {
            if (reason) *reason = e->arith == ArithOp::Mod ? "ArithOp::Mod" : "ArithOp::Div";
            return false;
        }
        return checkExprNative(e->lhs, reason) && checkExprNative(e->rhs, reason);
    case ExprKind::VarRef:
        if (reason) *reason = "ExprKind::VarRef";
        return false;
    case ExprKind::MapLookup:
        if (reason) *reason = "ExprKind::MapLookup";
        return false;
    case ExprKind::UniqueValue:
    case ExprKind::Unique:
        if (reason) *reason = "ExprKind::Unique";
        return false;
    case ExprKind::Aggregate:
        if (reason) *reason = "ExprKind::Aggregate";
        return false;
    }
    return false;
}

bool checkPredNative(const PredPtr& p, std::string* reason)
{
    if (!p) return true;
    switch (p->kind) {
    case PredKind::LitBool:
        return true;
    case PredKind::HasSlot:
        return checkExprNative(p->lhs, reason);
    case PredKind::Compare:
        return checkExprNative(p->lhs, reason) && checkExprNative(p->rhs, reason);
    case PredKind::And:
    case PredKind::Or:
        return checkPredNative(p->p1, reason) && checkPredNative(p->p2, reason);
    case PredKind::Not:
        return checkPredNative(p->p1, reason);
    case PredKind::MapHas:
        if (reason) *reason = "PredKind::MapHas";
        return false;
    case PredKind::CanStepObject:
        if (reason) *reason = "PredKind::CanStepObject";
        return false;
    }
    return false;
}

bool checkOpNative(const OpPtr& op, std::string* reason)
{
    if (!op) {
        if (reason) *reason = "NullOp";
        return false;
    }
    switch (op->kind) {
    case OpKind::SetSlot:
        return checkExprNative(op->e1, reason) && checkExprNative(op->e2, reason);
    case OpKind::EraseSlot:
        return checkExprNative(op->e1, reason);
    case OpKind::If:
        return checkPredNative(op->cond, reason) && checkOpNative(op->body, reason) && (!op->alt || checkOpNative(op->alt, reason));
    case OpKind::Repeat:
        if (op->maxSteps <= 0) {
            if (reason) *reason = "InputDerivedRepeatBound";
            return false;
        }
        return checkPredNative(op->cond, reason) && checkOpNative(op->body, reason);
    case OpKind::Seq:
        if (op->steps.empty()) {
            if (reason) *reason = "EmptySeq";
            return false;
        }
        for (const auto& s : op->steps) {
            if (!checkOpNative(s, reason)) return false;
        }
        return true;
    case OpKind::MapSet:
        if (reason) *reason = "OpKind::MapSet";
        return false;
    case OpKind::For:
        if (reason) *reason = "OpKind::For";
        return false;
    default:
        if (const auto* ad = findDomainAdapter(op->kind)) {
            if (reason) *reason = std::string(ad->name);
            return false;
        }
        return false;
    }
    return false;
}

} // namespace

bool isKernelOp(OpKind kind)
{
    switch (kind) {
    case OpKind::Seq:
    case OpKind::SetSlot:
    case OpKind::EraseSlot:
    case OpKind::MapSet:
    case OpKind::If:
    case OpKind::For:
    case OpKind::Repeat:
        return true;
    default:
        return false;
    }
}

const std::vector<DomainAdapterSpec>& domainAdapters()
{
    static const std::vector<DomainAdapterSpec> kAdapters {
        { OpKind::CropToCell, "Crop", "grid", { "Grid", "Object|Panel|Hole" }, { "Grid" }, "box within grid bounds", "replaces active scene with subgrid", true, false, 1.1, nullptr },
        { OpKind::StepObject, "Step", "grid", { "Grid", "Object", "Int", "Int" }, { "Grid" }, "object alive in active grid", "moves object pixels in-place", false, true, 1.1, nullptr },
        { OpKind::OverlayPanels, "Overlay", "grid", { "Grid", "Panel" }, { "Grid" }, ">=2 equal-sized panels", "replaces active scene with panel reduction", true, false, 2.0, nullptr },
        { OpKind::StampAtAnchor, "Stamp", "grid", { "Grid", "Object", "Int" }, { "Grid" }, "non-conflicting anchor matches", "replaces active scene with stamped templates", true, false, 2.0, nullptr },
        { OpKind::FillRegionFromSeed, "RegionFill", "grid", { "Grid", "Pixel" }, { "Grid" }, "unambiguous single-seed region", "replaces active scene with flooded regions", true, false, 2.0, nullptr },
        { OpKind::Canvas, "Canvas", "grid", { "Grid", "Int", "Int", "Int" }, { "Grid" }, "1..30 cells per side", "replaces active scene with a filled grid linked to its source", true, false, 1.1, nullptr },
        { OpKind::StringAppend, "StringAppend", "string", { "String", "Int" }, { "String" }, "active scene is String", "appends Symbol cell", true, false, 0.8, nullptr },
        { OpKind::StringReplace, "StringReplace", "string", { "String" }, { "String" }, "non-empty pattern", "replaces active String scene", true, false, 1.0, nullptr },
    };
    return kAdapters;
}

const DomainAdapterSpec* findDomainAdapter(OpKind kind)
{
    for (const auto& ad : domainAdapters()) {
        if (ad.kind == kind) return &ad;
    }
    return nullptr;
}

CellId materializeProgramInArena(CellArena& arena, const OpProgram& prog)
{
    CellId pCell = arena.create("ProgAst");
    arena.set(pCell, "parseMode", Val::makeInt(static_cast<int64_t>(prog.parseMode)));
    arena.set(pCell, "forcedBg", Val::makeInt(prog.forcedBg));
    if (prog.root) {
        arena.set(pCell, "root", Val::makeRef(materializeOp(arena, prog.root)));
    }
    return pCell;
}

OpProgram reconstructProgramFromArena(const CellArena& arena, CellId progCell)
{
    OpProgram p;
    if (!arena.alive(progCell)) return p;
    if (arena.typeName(arena.typeOf(progCell)) == "ProgAst") {
        p.forcedBg  = static_cast<int>(arena.get(progCell, "forcedBg").asInt(-1));
        p.parseMode = static_cast<ParseMode>(arena.get(progCell, "parseMode").asInt());
        if (arena.has(progCell, "root")) {
            p.root = reconstructOp(arena, arena.get(progCell, "root").asRef());
        }
    } else {
        p.root = reconstructOp(arena, progCell);
    }
    return p;
}

bool exprContainsNewCell(const ExprPtr& e);
bool predContainsNewCell(const PredPtr& p)
{
    if (!p) return false;
    return exprContainsNewCell(p->lhs) || exprContainsNewCell(p->rhs) || exprContainsNewCell(p->extra) || predContainsNewCell(p->p1) || predContainsNewCell(p->p2);
}
bool exprContainsNewCell(const ExprPtr& e)
{
    if (!e) return false;
    if (e->kind == ExprKind::NewCell) return true;
    return exprContainsNewCell(e->lhs) || exprContainsNewCell(e->rhs) || predContainsNewCell(e->query.where);
}

bool matchesCell(const CellArena& arena, const PredPtr& pred, const std::string& var, CellId id)
{
    if (!pred)
        return true;
    BindMap vars;
    vars[var] = Val::makeRef(id);
    if (!predContainsNewCell(pred))
        return evalPred(const_cast<CellArena&>(arena), pred, vars);
    CellArena snapshot = arena;
    return evalPred(snapshot, pred, vars);
}

Val evaluateExpr(const CellArena& arena, const ExprPtr& expr, const std::string& var, CellId id)
{
    BindMap vars;
    vars[var] = Val::makeRef(id);
    if (!exprContainsNewCell(expr))
        return evalExpr(const_cast<CellArena&>(arena), expr, vars);
    CellArena snapshot = arena;
    return evalExpr(snapshot, expr, vars);
}

std::string formatExpr(const ExprPtr& expr) { return fmtExpr(expr); }
std::string formatPred(const PredPtr& pred) { return fmtPred(pred); }
double exprCostOf(const ExprPtr& expr) { return exprCost(expr); }
double predCostOf(const PredPtr& pred) { return predCost(pred); }

bool executeProgram(CellArena& arena, const OpProgram& prog, int maxTicks, ExecutionTrace* trace)
{
    if (prog.root && prog.root->kind != OpKind::CropToCell && prog.root->kind != OpKind::MapSet && !(prog.root->kind == OpKind::SetSlot && prog.root->e1 && prog.root->e1->kind == ExprKind::EnvRef))
        arena.preserveInput();
    int ticksLeft = maxTicks;
    BindMap vars;
    vars.trace = trace;
    bool ok    = execOp(arena, prog.root, vars, ticksLeft, nullptr);
    if (trace)
        trace->ticks += maxTicks - ticksLeft;
    return ok;
}

double programCost(const OpProgram& prog)
{
    return 1.0 + opCost(prog.root);
}

std::string formatProgram(const OpProgram& prog)
{
    return fmtOp(prog.root);
}

nlohmann::json programToJson(const OpProgram& prog)
{
    return { { "forcedBg", prog.forcedBg }, { "parse", static_cast<int>(prog.parseMode) }, { "root", opToJson(prog.root) } };
}

OpProgram programFromJson(const nlohmann::json& j)
{
    OpProgram p;
    p.forcedBg  = j.value("forcedBg", -1);
    p.parseMode = static_cast<ParseMode>(j.value("parse", 0));
    p.root      = opFromJson(j.at("root"));
    return p;
}

std::optional<GridData> replayGridProgramJson(const nlohmann::json& progJson, const GridData& input)
{
    OpProgram prog = programFromJson(progJson);
    CellArena arena;
    arena.loadGrid(input, prog.parseMode, true, prog.forcedBg);
    if (!executeProgram(arena, prog)) return std::nullopt;
    return arena.extractGrid();
}

std::optional<std::string> replayStringProgramJson(const nlohmann::json& progJson, std::string_view input)
{
    OpProgram prog = programFromJson(progJson);
    CellArena arena;
    arena.loadString(input);
    if (!executeProgram(arena, prog)) return std::nullopt;
    return arena.extractString();
}

NativeSupport checkNativeOpSupport(const OpProgram& prog, std::string* reason)
{
    return checkOpNative(prog.root, reason) ? NativeSupport::FullParity : NativeSupport::UnsupportedConstruct;
}

bool executeCoreOnNativeOpActivator(World& w, CellArena& arena, const OpProgram& prog)
{
    if (checkNativeOpSupport(prog) != NativeSupport::FullParity) return false;

    std::vector<std::unique_ptr<CellI>> owned;
    auto allocObj = [&](CellI& type, const std::string& lbl = "") -> Object& {
        auto ptr  = std::make_unique<Object>(w, type, lbl);
        Object& r = *ptr;
        owned.push_back(std::move(ptr));
        return r;
    };
    auto makeConst = [&](CellI& val) -> Object& {
        Object& cv = allocObj(w.std.op.ConstVar, "ConstVar");
        cv.set(w.id.state, w.std.op.State.ready);
        cv.set(w.id.value, val);
        return cv;
    };
    auto makeBlock = [&](const std::vector<CellI*>& stmts) -> Object& {
        Object& blk = allocObj(w.std.op.Block, "op.Block");
        blk.set(w.id.state, w.std.op.Block.State.ready);
        std::vector<Object*> acts;
        acts.reserve(stmts.size());
        for (CellI* sub : stmts) {
            Object& act = allocObj(w.std.op.Activate, "op.Activate");
            act.set(w.id.state, w.std.op.Activate.State.ready);
            act.set(w.id.input, *sub);
            act.set(w.id.parent, blk);
            if (!acts.empty()) acts.back()->set(w.id.next, act);
            acts.push_back(&act);
        }
        blk.set(w.id.input, *acts.front());
        return blk;
    };

    std::unordered_map<CellId, Object*> arenaToNative;
    std::unordered_map<const CellI*, CellId> nativeToArena;

    CellId maxId = static_cast<CellId>(arena.cellCount());
    for (CellId cid = 1; cid <= maxId; ++cid) {
        if (!arena.alive(cid)) continue;
        Object& obj         = allocObj(w.std.Index, arena.typeName(arena.typeOf(cid)) + "#" + std::to_string(cid));
        arenaToNative[cid]  = &obj;
        nativeToArena[&obj] = cid;
    }

    std::vector<SlotId> trackedSlots;
    for (CellId cid = 1; cid <= maxId; ++cid) {
        if (!arena.alive(cid)) continue;
        Object& nObj = *arenaToNative[cid];
        for (const auto& se : arena.slotsOf(cid)) {
            if (std::find(trackedSlots.begin(), trackedSlots.end(), se.slot) == trackedSlots.end()) {
                trackedSlots.push_back(se.slot);
            }
            CellI& key = w.name(arena.slotName(se.slot));
            if (se.val.kind == ValKind::Int) {
                nObj.set(key, w.pools.numbers.get(static_cast<int>(se.val.num)));
            } else if (se.val.kind == ValKind::Bool) {
                nObj.set(key, w.toCellBool(se.val.asBool()));
            } else if (se.val.kind == ValKind::Ref && arenaToNative.contains(se.val.asRef())) {
                nObj.set(key, *arenaToNative[se.val.asRef()]);
            }
        }
    }

    std::vector<std::pair<Object*, TypeId>> newOpNodes;

    std::function<CellI*(const ExprPtr&)> buildExpr = [&](const ExprPtr& e) -> CellI* {
        if (!e) return nullptr;
        switch (e->kind) {
        case ExprKind::LitInt:
            return &makeConst(w.pools.numbers.get(static_cast<int>(e->intVal)));
        case ExprKind::LitBool:
            return &makeConst(w.toCellBool(e->boolVal));
        case ExprKind::EnvRef:
            return &makeConst(*arenaToNative[arena.env()]);
        case ExprKind::CellConst:
            if (!arenaToNative.contains(e->cellVal)) return nullptr;
            return &makeConst(*arenaToNative[e->cellVal]);
        case ExprKind::GetSlot: {
            CellI* base = buildExpr(e->lhs);
            if (!base) return nullptr;
            SlotId sid = arena.internSlot(e->name);
            if (std::find(trackedSlots.begin(), trackedSlots.end(), sid) == trackedSlots.end()) trackedSlots.push_back(sid);
            Object& op = allocObj(w.std.op.Get, "op.Get");
            op.set(w.id.state, w.std.op.Get.State.ready);
            op.set(w.id.cell, *base);
            op.set(w.id.key, makeConst(w.name(e->name)));
            return &op;
        }
        case ExprKind::Arith: {
            if (e->arith == ArithOp::Mod) return nullptr;
            CellI* a = buildExpr(e->lhs);
            CellI* b = buildExpr(e->rhs);
            if (!a || !b) return nullptr;
            if (e->arith == ArithOp::Add) {
                Object& op = allocObj(w.std.op.Add, "op.Add");
                op.set(w.id.state, w.std.op.Add.State.ready);
                op.set(w.id.lhs, *a);
                op.set(w.id.rhs, *b);
                return &op;
            }
            if (e->arith == ArithOp::Sub) {
                Object& op = allocObj(w.std.op.Subtract, "op.Subtract");
                op.set(w.id.state, w.std.op.Subtract.State.ready);
                op.set(w.id.lhs, *a);
                op.set(w.id.rhs, *b);
                return &op;
            }
            Object& op = allocObj(w.std.op.Multiply, "op.Multiply");
            op.set(w.id.state, w.std.op.Multiply.State.ready);
            op.set(w.id.lhs, *a);
            op.set(w.id.rhs, *b);
            return &op;
        }
        case ExprKind::NewCell: {
            TypeId tid = arena.internType(e->name);
            Object& op = allocObj(w.std.op.New, "op.New");
            op.set(w.id.state, w.std.op.New.State.ready);
            op.set(w.id.objectType, makeConst(w.std.Index));
            newOpNodes.push_back({ &op, tid });
            return &op;
        }
        default:
            return nullptr;
        }
    };

    std::function<CellI*(const PredPtr&)> buildPred = [&](const PredPtr& p) -> CellI* {
        if (!p) return &makeConst(w.true_);
        switch (p->kind) {
        case PredKind::LitBool:
            return &makeConst(w.toCellBool(p->boolVal));
        case PredKind::HasSlot: {
            CellI* c = buildExpr(p->lhs);
            if (!c) return nullptr;
            SlotId sid = arena.internSlot(p->slotName);
            if (std::find(trackedSlots.begin(), trackedSlots.end(), sid) == trackedSlots.end()) trackedSlots.push_back(sid);
            Object& op = allocObj(w.std.op.Has, "op.Has");
            op.set(w.id.state, w.std.op.Has.State.ready);
            op.set(w.id.cell, *c);
            op.set(w.id.key, makeConst(w.name(p->slotName)));
            return &op;
        }
        case PredKind::Compare: {
            CellI* a = buildExpr(p->lhs);
            CellI* b = buildExpr(p->rhs);
            if (!a || !b) return nullptr;
            auto makeCmp = [&](CellI& opType, CellI& readyState) -> CellI* {
                Object& op = allocObj(opType, "op.Cmp");
                op.set(w.id.state, readyState);
                op.set(w.id.lhs, *a);
                op.set(w.id.rhs, *b);
                return &op;
            };
            switch (p->cmp) {
            case CmpOp::Eq: return makeCmp(w.std.op.Equal, w.std.op.Equal.State.ready);
            case CmpOp::Ne: return makeCmp(w.std.op.NotEqual, w.std.op.NotEqual.State.ready);
            case CmpOp::Lt: return makeCmp(w.std.op.LessThan, w.std.op.LessThan.State.ready);
            case CmpOp::Le: return makeCmp(w.std.op.LessThanOrEqual, w.std.op.LessThanOrEqual.State.ready);
            case CmpOp::Gt: return makeCmp(w.std.op.GreaterThan, w.std.op.GreaterThan.State.ready);
            case CmpOp::Ge: return makeCmp(w.std.op.GreaterThanOrEqual, w.std.op.GreaterThanOrEqual.State.ready);
            }
            return nullptr;
        }
        case PredKind::And: {
            CellI* a = buildPred(p->p1);
            CellI* b = buildPred(p->p2);
            if (!a || !b) return nullptr;
            Object& op = allocObj(w.std.op.And, "op.And");
            op.set(w.id.state, w.std.op.And.State.ready);
            op.set(w.id.lhs, *a);
            op.set(w.id.rhs, *b);
            return &op;
        }
        case PredKind::Or: {
            CellI* a = buildPred(p->p1);
            CellI* b = buildPred(p->p2);
            if (!a || !b) return nullptr;
            Object& op = allocObj(w.std.op.Or, "op.Or");
            op.set(w.id.state, w.std.op.Or.State.ready);
            op.set(w.id.lhs, *a);
            op.set(w.id.rhs, *b);
            return &op;
        }
        case PredKind::Not: {
            CellI* a = buildPred(p->p1);
            if (!a) return nullptr;
            Object& op = allocObj(w.std.op.Not, "op.Not");
            op.set(w.id.state, w.std.op.Not.State.ready);
            op.set(w.id.input, *a);
            return &op;
        }
        default:
            return nullptr;
        }
    };

    std::function<CellI*(const OpPtr&)> buildOp = [&](const OpPtr& op) -> CellI* {
        if (!op) return nullptr;
        switch (op->kind) {
        case OpKind::SetSlot: {
            CellI* t = buildExpr(op->e1);
            CellI* v = buildExpr(op->e2);
            if (!t || !v) return nullptr;
            SlotId sid = arena.internSlot(op->name);
            if (std::find(trackedSlots.begin(), trackedSlots.end(), sid) == trackedSlots.end()) trackedSlots.push_back(sid);
            Object& sOp = allocObj(w.std.op.Set, "op.Set");
            sOp.set(w.id.state, w.std.op.Set.State.ready);
            sOp.set(w.id.cell, *t);
            sOp.set(w.id.key, makeConst(w.name(op->name)));
            sOp.set(w.id.value, *v);
            return &sOp;
        }
        case OpKind::EraseSlot: {
            CellI* t = buildExpr(op->e1);
            if (!t) return nullptr;
            SlotId sid = arena.internSlot(op->name);
            if (std::find(trackedSlots.begin(), trackedSlots.end(), sid) == trackedSlots.end()) trackedSlots.push_back(sid);
            Object& eOp = allocObj(w.std.op.Erase, "op.Erase");
            eOp.set(w.id.state, w.std.op.Erase.State.ready);
            eOp.set(w.id.cell, *t);
            eOp.set(w.id.key, makeConst(w.name(op->name)));
            return &eOp;
        }
        case OpKind::If: {
            CellI* c  = buildPred(op->cond);
            CellI* th = buildOp(op->body);
            if (!c || !th) return nullptr;
            Object& ifOp = allocObj(w.std.op.If, "op.If");
            ifOp.set(w.id.state, w.std.op.If.State.ready);
            ifOp.set(w.id.condition, *c);
            ifOp.set(w.id.then, *th);
            if (op->alt) {
                CellI* el = buildOp(op->alt);
                if (!el) return nullptr;
                ifOp.set(w.id.else_, *el);
            }
            return &ifOp;
        }
        case OpKind::Repeat: {
            CellI* userCond = buildPred(op->cond);
            CellI* userBody = buildOp(op->body);
            if (!userCond || !userBody) return nullptr;

            int cap         = std::max(0, op->maxSteps);
            Object& ctrCell = allocObj(w.std.Index, "RepeatCounter");
            CellI& stepKey  = w.name("__repeatStep");

            Object& initSet = allocObj(w.std.op.Set, "op.InitStep");
            initSet.set(w.id.state, w.std.op.Set.State.ready);
            initSet.set(w.id.cell, makeConst(ctrCell));
            initSet.set(w.id.key, makeConst(stepKey));
            initSet.set(w.id.value, makeConst(w.pools.numbers.get(0)));

            Object& getStep1 = allocObj(w.std.op.Get, "op.GetStepCmp");
            getStep1.set(w.id.state, w.std.op.Get.State.ready);
            getStep1.set(w.id.cell, makeConst(ctrCell));
            getStep1.set(w.id.key, makeConst(stepKey));

            Object& ltBound = allocObj(w.std.op.LessThan, "op.StepLtMax");
            ltBound.set(w.id.state, w.std.op.LessThan.State.ready);
            ltBound.set(w.id.lhs, getStep1);
            ltBound.set(w.id.rhs, makeConst(w.pools.numbers.get(cap)));

            Object& andCond = allocObj(w.std.op.And, "op.BoundAndCond");
            andCond.set(w.id.state, w.std.op.And.State.ready);
            andCond.set(w.id.lhs, ltBound);
            andCond.set(w.id.rhs, *userCond);

            Object& getStep2 = allocObj(w.std.op.Get, "op.GetStepInc");
            getStep2.set(w.id.state, w.std.op.Get.State.ready);
            getStep2.set(w.id.cell, makeConst(ctrCell));
            getStep2.set(w.id.key, makeConst(stepKey));

            Object& incAdd = allocObj(w.std.op.Add, "op.AddStep");
            incAdd.set(w.id.state, w.std.op.Add.State.ready);
            incAdd.set(w.id.lhs, getStep2);
            incAdd.set(w.id.rhs, makeConst(w.pools.numbers.get(1)));

            Object& incSet = allocObj(w.std.op.Set, "op.IncStep");
            incSet.set(w.id.state, w.std.op.Set.State.ready);
            incSet.set(w.id.cell, makeConst(ctrCell));
            incSet.set(w.id.key, makeConst(stepKey));
            incSet.set(w.id.value, incAdd);

            Object& loopBody = makeBlock({ userBody, &incSet });

            Object& whOp = allocObj(w.std.op.While, "op.While");
            whOp.set(w.id.state, w.std.op.While.State.ready);
            whOp.set(w.id.condition, andCond);
            whOp.set(w.id.statement, loopBody);

            return &makeBlock({ &initSet, &whOp });
        }
        case OpKind::Seq: {
            if (op->steps.empty()) return nullptr;
            std::vector<CellI*> subs;
            subs.reserve(op->steps.size());
            for (const auto& s : op->steps) {
                CellI* sub = buildOp(s);
                if (!sub) return nullptr;
                subs.push_back(sub);
            }
            return &makeBlock(subs);
        }
        default:
            return nullptr;
        }
    };

    CellI* rootOp = buildOp(prog.root);
    if (!rootOp) return false;

    OpActivator activator(*rootOp);
    activator.activate();

    std::vector<CellI*> dynamicAllocations;
    for (auto [newOp, tid] : newOpNodes) {
        if (newOp->has(w.id.value)) {
            CellI& created = (*newOp)[w.id.value];
            if (!nativeToArena.contains(&created)) {
                CellId freshId          = arena.create(tid);
                nativeToArena[&created] = freshId;
                arenaToNative[freshId]  = static_cast<Object*>(&created);
                dynamicAllocations.push_back(&created);
            }
        }
    }

    for (auto& [cid, nObj] : arenaToNative) {
        if (!arena.alive(cid)) continue;
        for (SlotId sid : trackedSlots) {
            CellI& key = w.name(arena.slotName(sid));
            if (!nObj->has(key)) {
                Val prev = arena.get(cid, sid);
                if (prev.kind != ValKind::Set) {
                    arena.erase(cid, sid);
                }
                continue;
            }
            CellI& nv = (*nObj)[key];
            if (&nv == &w.true_) {
                arena.set(cid, sid, Val::makeBool(true));
            } else if (&nv == &w.false_) {
                arena.set(cid, sid, Val::makeBool(false));
            } else if (&nv.__type__() == &w.std.Number) {
                arena.set(cid, sid, Val::makeInt(static_cast<Number&>(nv).value()));
            } else if (nativeToArena.contains(&nv)) {
                arena.set(cid, sid, Val::makeRef(nativeToArena[&nv]));
            }
        }
    }

    for (CellI* dyn : dynamicAllocations) {
        delete dyn;
    }
    return true;
}

} // namespace infocell::cells::graph
