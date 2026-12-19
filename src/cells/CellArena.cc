#include "CellArena.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <queue>
#include <set>
#include <sstream>
#include <tuple>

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

CellArena::CellArena()
    : m_symbols(std::make_shared<SymbolTable>())
{
    m_cells.push_back(CellRecord { kNullType, false, {} });
    initStandardSymbols();
    m_env = create("Env");
}

CellArena::CellArena(std::shared_ptr<SymbolTable> symbols)
    : m_symbols(symbols ? std::move(symbols) : std::make_shared<SymbolTable>())
{
    m_cells.push_back(CellRecord { kNullType, false, {} });
    initStandardSymbols();
    m_env = create("Env");
}

void CellArena::initStandardSymbols()
{
    for (std::string_view t : { "Env", "Grid", "Pixel", "Object", "Hole", "Panel", "Pair", "Map", "MapEntry", "String", "Symbol", "OpAst", "ExprAst", "PredAst", "QueryAst" }) {
        internType(t);
    }
    for (std::string_view s : { "scene", "out", "reg0", "reg1", "map0", "x", "y", "color", "width", "height", "bg", "area", "colors", "left", "top", "right", "bottom", "pixels", "owner", "owners", "holes", "container", "panel", "localX", "localY", "from", "to", "dx", "dy", "entries", "key", "value", "symbols", "length", "ch", "index", "next", "prev", "isHollowFrame", "fgArea", "isLargest", "kind", "name", "children" }) {
        internSlot(s);
    }
    if (m_byType.size() < m_symbols->typeNames.size()) {
        m_byType.resize(m_symbols->typeNames.size());
    }
}

size_t CellArena::liveCount() const
{
    size_t n = 0;
    for (size_t i = 1; i < m_cells.size(); ++i) {
        if (m_cells[i].alive) ++n;
    }
    return n;
}

CellId CellArena::create(TypeId type)
{
    CellId id = static_cast<CellId>(m_cells.size());
    m_cells.push_back(CellRecord { type, true, {} });
    if (type >= m_byType.size()) {
        m_byType.resize(static_cast<size_t>(type) + 1);
    }
    m_byType[type].push_back(id);
    return id;
}

CellId CellArena::create(std::string_view typeName)
{
    return create(internType(typeName));
}

bool CellArena::alive(CellId c) const
{
    return c > 0 && c < m_cells.size() && m_cells[c].alive;
}

TypeId CellArena::typeOf(CellId c) const
{
    return alive(c) ? m_cells[c].type : kNullType;
}

bool CellArena::has(CellId c, SlotId s) const
{
    if (!alive(c) || s == kNullSlot) return false;
    for (const auto& e : m_cells[c].slots) {
        if (e.slot == s) return !e.val.isEmpty();
    }
    return false;
}

bool CellArena::has(CellId c, std::string_view slotName) const
{
    return has(c, findSlot(slotName));
}

Val CellArena::get(CellId c, SlotId s) const
{
    if (!alive(c) || s == kNullSlot) return Val::empty();
    for (const auto& e : m_cells[c].slots) {
        if (e.slot == s) return e.val;
    }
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
    auto& vec = m_cells[c].slots;
    for (auto& e : vec) {
        if (e.slot == s) {
            e.val = std::move(v);
            return;
        }
    }
    vec.push_back(SlotEntry { s, std::move(v) });
}

void CellArena::set(CellId c, std::string_view slotName, Val v)
{
    set(c, internSlot(slotName), std::move(v));
}

void CellArena::erase(CellId c, SlotId s)
{
    if (!alive(c) || s == kNullSlot) return;
    auto& vec = m_cells[c].slots;
    vec.erase(std::remove_if(vec.begin(), vec.end(), [s](const SlotEntry& e) { return e.slot == s; }), vec.end());
}

void CellArena::erase(CellId c, std::string_view slotName)
{
    erase(c, findSlot(slotName));
}

void CellArena::eraseCell(CellId c)
{
    if (c == kNullCell || c == m_env || c >= m_cells.size()) return;
    m_cells[c].alive = false;
    m_cells[c].slots.clear();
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

std::vector<CellId> CellArena::ofType(TypeId t) const
{
    std::vector<CellId> res;
    if (t == kNullType || t >= m_byType.size()) return res;
    res.reserve(m_byType[t].size());
    for (CellId c : m_byType[t]) {
        if (alive(c)) res.push_back(c);
    }
    return res;
}

std::vector<CellId> CellArena::ofType(std::string_view typeName) const
{
    return ofType(findType(typeName));
}

const std::vector<SlotEntry>& CellArena::slotsOf(CellId c) const
{
    static const std::vector<SlotEntry> kEmpty;
    return alive(c) ? m_cells[c].slots : kEmpty;
}

CellId CellArena::loadGrid(const GridData& g, ParseMode mode, bool enrich)
{
    CellId grid = create("Grid");
    int h       = static_cast<int>(g.size());
    int w       = h > 0 ? static_cast<int>(g[0].size()) : 0;
    int bg      = detectBackground(g);

    set(grid, "width", Val::makeInt(w));
    set(grid, "height", Val::makeInt(h));
    set(grid, "bg", Val::makeInt(bg));

    TypeId tPixel = internType("Pixel");
    SlotId sX     = internSlot("x");
    SlotId sY     = internSlot("y");
    SlotId sCol   = internSlot("color");
    SlotId sIdx   = internSlot("index");

    std::vector<CellId> pxIds;
    pxIds.reserve(static_cast<size_t>(w * h));
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            CellId px = create(tPixel);
            set(px, sX, Val::makeInt(x));
            set(px, sY, Val::makeInt(y));
            set(px, sCol, Val::makeInt(g[y][x]));
            set(px, sIdx, Val::makeInt(y * w + x));
            pxIds.push_back(px);
        }
    }
    set(grid, "pixels", Val::makeSet(std::move(pxIds)));
    set(m_env, "scene", Val::makeRef(grid));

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

    constexpr int kDx[8] = { 1, -1, 0, 0, 1, -1, 1, -1 };
    constexpr int kDy[8] = { 0, 0, 1, -1, 1, 1, -1, -1 };
    int dirs             = (mode == ParseMode::Parts4) ? 4 : 8;
    bool multi           = (mode == ParseMode::Multi8);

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
                }
            }
        }
    }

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
                    set(pairCell, "from", Val::makeInt(c0));
                    set(pairCell, "to", Val::makeInt(c1));
                    set(pairCell, "dx", Val::makeInt(p1.first - p0.first));
                    set(pairCell, "dy", Val::makeInt(p1.second - p0.second));
                    set(pairCell, "pixels", Val::makeSet({ pxSet.items[static_cast<size_t>(p0.second * w + p0.first)], pxSet.items[static_cast<size_t>(p1.second * w + p1.first)] }));
                }
            }
        }
    }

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
        if (!sr.empty() || !sc.empty()) {
            sepColor = col;
            sepRows  = std::move(sr);
            sepCols  = std::move(sc);
            break;
        }
    }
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
            std::vector<CellId> panels;
            int64_t maxArea = -1;
            for (auto [y0, y1] : ySpans) {
                for (auto [x0, x1] : xSpans) {
                    CellId pan = create("Panel");
                    int pw = x1 - x0 + 1, ph = y1 - y0 + 1;
                    int64_t area = static_cast<int64_t>(pw) * ph;
                    maxArea      = std::max(maxArea, area);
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
                    panels.push_back(pan);
                }
            }
            int maxCount = 0;
            for (CellId pan : panels) {
                if (get(pan, "area").asInt() == maxArea) ++maxCount;
            }
            for (CellId pan : panels) {
                set(pan, "isLargest", Val::makeBool(maxCount == 1 && get(pan, "area").asInt() == maxArea));
            }
        }
    }
}

std::optional<GridData> CellArena::extractGrid(CellId gridCell) const
{
    if (gridCell == kNullCell) gridCell = get(m_env, "scene").asRef();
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
            CellId px = pxSet.items[static_cast<size_t>(y * w + x)];
            out[static_cast<size_t>(y)][static_cast<size_t>(x)] = static_cast<int>(get(px, sCol).asInt(0));
        }
    }
    return out;
}

CellId CellArena::loadString(std::string_view text)
{
    CellId strCell = create("String");
    std::vector<CellId> syms;
    syms.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        CellId sym = create("Symbol");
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
    return strCell;
}

std::optional<std::string> CellArena::extractString(CellId strCell) const
{
    if (strCell == kNullCell) strCell = get(m_env, "scene").asRef();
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

uint64_t CellArena::hashValStructural(const Val& v, int depth) const
{
    uint64_t h = mixHash(0x517cc1b727220a95ULL, static_cast<uint64_t>(v.kind));
    if (v.kind == ValKind::Int || v.kind == ValKind::Bool) {
        return mixHash(h, static_cast<uint64_t>(v.num));
    }
    if (v.kind == ValKind::Set) {
        h = mixHash(h, v.items.size());
        if (depth > 0) {
            for (CellId item : v.items) {
                h = mixHash(h, hashValStructural(Val::makeRef(item), depth - 1));
            }
        }
        return h;
    }
    if (v.kind == ValKind::Ref) {
        CellId c = v.asRef();
        if (!alive(c)) return mixHash(h, 0);
        h = mixHash(h, strHash(typeName(typeOf(c))));
        if (depth <= 0) return h;
        std::vector<std::pair<std::string, SlotEntry>> ordered;
        ordered.reserve(m_cells[c].slots.size());
        for (const auto& se : m_cells[c].slots) {
            ordered.push_back({ slotName(se.slot), se });
        }
        std::sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (const auto& [name, se] : ordered) {
            h = mixHash(h, strHash(name));
            h = mixHash(h, hashValStructural(se.val, depth - 1));
        }
    }
    return h;
}

uint64_t CellArena::stateHash() const
{
    uint64_t h = 0xcbf29ce484222325ULL;
    if (auto g = extractGrid()) {
        h = mixHash(h, 1);
        h = mixHash(h, g->size());
        h = mixHash(h, g->empty() ? 0 : (*g)[0].size());
        for (const auto& row : *g) {
            for (int v : row) h = mixHash(h, static_cast<uint64_t>(v + 17));
        }
    } else if (auto s = extractString()) {
        h = mixHash(h, 2);
        h = mixHash(h, strHash(*s));
    }

    SlotId sScene = findSlot("scene");
    std::vector<std::pair<std::string, SlotEntry>> envSlots;
    for (const auto& se : slotsOf(m_env)) {
        if (se.slot == sScene) continue;
        envSlots.push_back({ slotName(se.slot), se });
    }
    std::sort(envSlots.begin(), envSlots.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    h = mixHash(h, envSlots.size());
    for (const auto& [name, se] : envSlots) {
        h = mixHash(h, strHash(name));
        h = mixHash(h, hashValStructural(se.val, 4));
    }
    return h;
}

nlohmann::json CellArena::summaryJson() const
{
    nlohmann::json j;
    j["live_cells"] = liveCount();
    j["state_hash"] = stateHash();
    j["objects"]    = ofType("Object").size();
    j["holes"]      = ofType("Hole").size();
    j["panels"]     = ofType("Panel").size();
    j["pairs"]      = ofType("Pair").size();
    nlohmann::json holeLinks = nlohmann::json::array();
    for (CellId h : ofType("Hole")) {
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

ExprPtr ExprNode::unique(std::string typeName, PredPtr where)
{
    auto n  = std::make_shared<ExprNode>();
    n->kind = ExprKind::Unique;
    n->query = QueryNode { std::move(typeName), std::move(where) };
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

PredPtr PredNode::canStep(ExprPtr objExpr, ExprPtr dxExpr, ExprPtr dyExpr)
{
    auto n   = std::make_shared<PredNode>();
    n->kind  = PredKind::CanStepObject;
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

using BindMap = std::unordered_map<std::string, Val>;

bool evalPred(CellArena& arena, const PredPtr& p, const BindMap& vars);

std::vector<CellId> evalQuery(CellArena& arena, const QueryNode& q, const BindMap& vars)
{
    std::vector<CellId> out;
    for (CellId c : arena.ofType(q.typeName)) {
        BindMap sub = vars;
        sub["$cand"] = Val::makeRef(c);
        if (!q.where || evalPred(arena, q.where, sub)) {
            out.push_back(c);
        }
    }
    return out;
}

Val evalExpr(CellArena& arena, const ExprPtr& e, const BindMap& vars)
{
    if (!e) return Val::empty();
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
        auto cand = vars.find("$cand");
        if (e->name == "_" && cand != vars.end()) return cand->second;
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
        }
        return Val::empty();
    }
    case ExprKind::NewCell:
        return Val::makeRef(arena.create(e->name));
    case ExprKind::Unique: {
        std::vector<CellId> found;
        for (CellId c : arena.ofType(e->query.typeName)) {
            BindMap sub = vars;
            sub["_"]    = Val::makeRef(c);
            if (!e->query.where || evalPred(arena, e->query.where, sub)) {
                found.push_back(c);
            }
        }
        return found.size() == 1 ? Val::makeRef(found[0]) : Val::empty();
    }
    }
    return Val::empty();
}

bool canObjectStepInGrid(const CellArena& arena, CellId obj, int dx, int dy)
{
    if (!arena.alive(obj) || (dx == 0 && dy == 0)) return false;
    CellId grid = arena.get(arena.env(), "scene").asRef();
    if (!arena.alive(grid) || arena.typeName(arena.typeOf(grid)) != "Grid") return false;
    int w     = static_cast<int>(arena.get(grid, "width").asInt(0));
    int h     = static_cast<int>(arena.get(grid, "height").asInt(0));
    int bg    = static_cast<int>(arena.get(grid, "bg").asInt(0));
    Val gPxs  = arena.get(grid, "pixels");
    Val oPxs  = arena.get(obj, "pixels");
    if (gPxs.kind != ValKind::Set || oPxs.kind != ValKind::Set || oPxs.items.empty()) return false;
    std::set<CellId> selfSet(oPxs.items.begin(), oPxs.items.end());
    for (CellId px : oPxs.items) {
        int nx = static_cast<int>(arena.get(px, "x").asInt()) + dx;
        int ny = static_cast<int>(arena.get(px, "y").asInt()) + dy;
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
        return canObjectStepInGrid(arena, o.asRef(), static_cast<int>(dx.asInt()), static_cast<int>(dy.asInt()));
    }
    }
    return false;
}

void collectReachableFromBindings(const CellArena& arena, std::set<CellId>& keep)
{
    SlotId sScene = arena.findSlot("scene");
    std::queue<CellId> q;
    keep.insert(arena.env());
    for (const auto& se : arena.slotsOf(arena.env())) {
        if (se.slot == sScene) continue;
        if (se.val.kind == ValKind::Ref && keep.insert(se.val.asRef()).second) {
            q.push(se.val.asRef());
        } else if (se.val.kind == ValKind::Set) {
            for (CellId id : se.val.items) {
                if (keep.insert(id).second) q.push(id);
            }
        }
    }
    while (!q.empty()) {
        CellId cur = q.front();
        q.pop();
        for (const auto& se : arena.slotsOf(cur)) {
            if (se.val.kind == ValKind::Ref && keep.insert(se.val.asRef()).second) {
                q.push(se.val.asRef());
            } else if (se.val.kind == ValKind::Set) {
                for (CellId id : se.val.items) {
                    if (keep.insert(id).second) q.push(id);
                }
            }
        }
    }
}

bool containsStructuralMutation(const OpPtr& op)
{
    if (!op) return false;
    switch (op->kind) {
    case OpKind::CropToCell:
    case OpKind::StepObject:
    case OpKind::StringAppend:
    case OpKind::StringReplace:
    case OpKind::MapSet:
        return true;
    case OpKind::Seq:
        for (const auto& s : op->steps) {
            if (containsStructuralMutation(s)) return true;
        }
        return false;
    case OpKind::If:
        return containsStructuralMutation(op->body) || containsStructuralMutation(op->alt);
    case OpKind::For:
    case OpKind::Repeat:
        return true;
    default:
        return false;
    }
}

bool execOp(CellArena& arena, const OpPtr& op, const BindMap& vars, int& ticksLeft)
{
    if (!op) return true;
    if (--ticksLeft <= 0) return false;

    switch (op->kind) {
    case OpKind::Seq:
        for (const auto& s : op->steps) {
            if (!execOp(arena, s, vars, ticksLeft)) return false;
        }
        return true;

    case OpKind::SetSlot: {
        Val t = evalExpr(arena, op->e1, vars);
        Val v = evalExpr(arena, op->e2, vars);
        if (t.kind != ValKind::Ref || v.isEmpty()) return false;
        CellId cid = t.asRef();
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
        arena.mapPut(mapId, k.asInt(), std::move(v));
        return true;
    }

    case OpKind::If:
        if (evalPred(arena, op->cond, vars)) {
            return execOp(arena, op->body, vars, ticksLeft);
        } else if (op->alt) {
            return execOp(arena, op->alt, vars, ticksLeft);
        }
        return true;

    case OpKind::For: {
        std::vector<CellId> items;
        for (CellId c : arena.ofType(op->query.typeName)) {
            BindMap sub    = vars;
            sub[op->name]  = Val::makeRef(c);
            if (!op->query.where || evalPred(arena, op->query.where, sub)) {
                items.push_back(c);
            }
        }
        if (items.empty()) return true;

        if (op->order.kind == OrderKind::BySlotAsc || op->order.kind == OrderKind::BySlotDesc) {
            bool asc = (op->order.kind == OrderKind::BySlotAsc);
            std::stable_sort(items.begin(), items.end(), [&](CellId a, CellId b) {
                int64_t va = arena.get(a, op->order.slotName).asInt(0);
                int64_t vb = arena.get(b, op->order.slotName).asInt(0);
                return asc ? (va < vb) : (va > vb);
            });
        }

        if (op->order.kind == OrderKind::Sequential || containsStructuralMutation(op->body)) {
            for (CellId c : items) {
                BindMap sub   = vars;
                sub[op->name] = Val::makeRef(c);
                if (!execOp(arena, op->body, sub, ticksLeft)) return false;
            }
            return true;
        }

        const CellArena snapshot = arena;
        size_t baseMax           = snapshot.cellCount();
        std::map<std::pair<CellId, SlotId>, Val> mergedWrites;

        for (CellId c : items) {
            CellArena branch = snapshot;
            BindMap sub      = vars;
            sub[op->name]    = Val::makeRef(c);
            if (!execOp(branch, op->body, sub, ticksLeft)) return false;
            if (branch.cellCount() != baseMax) {
                arena = snapshot;
                for (CellId sc : items) {
                    BindMap s2   = vars;
                    s2[op->name] = Val::makeRef(sc);
                    if (!execOp(arena, op->body, s2, ticksLeft)) return false;
                }
                return true;
            }
            for (CellId cid = 1; cid <= static_cast<CellId>(baseMax); ++cid) {
                if (!snapshot.alive(cid) || !branch.alive(cid)) continue;
                for (const auto& se : branch.slotsOf(cid)) {
                    if (snapshot.get(cid, se.slot) != se.val) {
                        auto key = std::make_pair(cid, se.slot);
                        auto it  = mergedWrites.find(key);
                        if (it != mergedWrites.end() && it->second != se.val) {
                            if (op->order.kind == OrderKind::StrictConflictFree) return false;
                            it->second = se.val;
                        } else {
                            mergedWrites[key] = se.val;
                        }
                    }
                }
                for (const auto& se : snapshot.slotsOf(cid)) {
                    if (!branch.has(cid, se.slot)) {
                        auto key = std::make_pair(cid, se.slot);
                        auto it  = mergedWrites.find(key);
                        if (it != mergedWrites.end() && !it->second.isEmpty()) {
                            if (op->order.kind == OrderKind::StrictConflictFree) return false;
                        }
                        mergedWrites[key] = Val::empty();
                    }
                }
            }
        }
        for (const auto& [key, val] : mergedWrites) {
            arena.set(key.first, key.second, val);
        }
        return true;
    }

    case OpKind::Repeat: {
        int limit = std::max(0, op->maxSteps);
        for (int step = 0; step < limit; ++step) {
            if (!evalPred(arena, op->cond, vars)) break;
            uint64_t before = arena.stateHash();
            if (!execOp(arena, op->body, vars, ticksLeft)) return false;
            if (arena.stateHash() == before) break;
        }
        return true;
    }

    case OpKind::CropToCell: {
        Val boxV = evalExpr(arena, op->e1, vars);
        if (boxV.kind != ValKind::Ref) return false;
        CellId box = boxV.asRef();
        auto cur   = arena.extractGrid();
        if (!cur) return false;
        int x0 = static_cast<int>(arena.get(box, "left").asInt(-1));
        int y0 = static_cast<int>(arena.get(box, "top").asInt(-1));
        int x1 = static_cast<int>(arena.get(box, "right").asInt(-1));
        int y1 = static_cast<int>(arena.get(box, "bottom").asInt(-1));
        int h  = static_cast<int>(cur->size());
        int w  = static_cast<int>((*cur)[0].size());
        if (x0 < 0 || y0 < 0 || x1 >= w || y1 >= h || x0 > x1 || y0 > y1) return false;

        GridData sub(static_cast<size_t>(y1 - y0 + 1), std::vector<int>(static_cast<size_t>(x1 - x0 + 1), 0));
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                sub[static_cast<size_t>(y - y0)][static_cast<size_t>(x - x0)] = (*cur)[static_cast<size_t>(y)][static_cast<size_t>(x)];
            }
        }

        std::set<CellId> keep;
        collectReachableFromBindings(arena, keep);
        CellId maxId = static_cast<CellId>(arena.cellCount());
        for (CellId cid = 1; cid <= maxId; ++cid) {
            if (arena.alive(cid) && !keep.contains(cid)) {
                std::string_view tn = arena.typeName(arena.typeOf(cid));
                if (tn == "Grid" || tn == "Pixel" || tn == "Object" || tn == "Hole" || tn == "Panel" || tn == "Pair") {
                    arena.eraseCell(cid);
                }
            }
        }
        arena.loadGrid(sub, static_cast<ParseMode>(op->maxSteps), true);
        return true;
    }

    case OpKind::StepObject: {
        Val oV  = evalExpr(arena, op->e1, vars);
        Val dxV = evalExpr(arena, op->e2, vars);
        Val dyV = evalExpr(arena, op->e3, vars);
        if (oV.kind != ValKind::Ref || dxV.isEmpty() || dyV.isEmpty()) return false;
        CellId obj  = oV.asRef();
        CellId grid = arena.get(arena.env(), "scene").asRef();
        if (!arena.alive(obj) || !arena.alive(grid) || arena.typeName(arena.typeOf(grid)) != "Grid") return false;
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

    case OpKind::StringAppend: {
        Val chV = evalExpr(arena, op->e1, vars);
        if (chV.isEmpty()) return false;
        CellId strCell = arena.get(arena.env(), "scene").asRef();
        if (!arena.alive(strCell) || arena.typeName(arena.typeOf(strCell)) != "String") return false;
        Val syms = arena.get(strCell, "symbols");
        std::vector<CellId> vec = (syms.kind == ValKind::Set) ? syms.items : std::vector<CellId> {};
        CellId sym              = arena.create("Symbol");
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

    case OpKind::StringReplace: {
        auto cur = arena.extractString();
        if (!cur || op->name.empty()) return false;
        size_t pos = cur->find(op->name);
        if (pos == std::string::npos) return true;
        std::string updated = *cur;
        updated.replace(pos, op->name.size(), op->strArg);
        CellId oldScene = arena.get(arena.env(), "scene").asRef();
        if (arena.alive(oldScene)) {
            Val syms = arena.get(oldScene, "symbols");
            if (syms.kind == ValKind::Set) {
                for (CellId s : syms.items) arena.eraseCell(s);
            }
            arena.eraseCell(oldScene);
        }
        arena.loadString(updated);
        return true;
    }
    }
    return false;
}

CellId materializeExpr(CellArena& arena, const ExprPtr& e)
{
    if (!e) return kNullCell;
    CellId c = arena.create("ExprAst");
    arena.set(c, "kind", Val::makeInt(static_cast<int64_t>(e->kind)));
    if (!e->name.empty()) arena.set(c, "name", Val::makeInt(static_cast<int64_t>(strHash(e->name))));
    if (e->kind == ExprKind::LitInt) arena.set(c, "value", Val::makeInt(e->intVal));
    if (e->kind == ExprKind::LitBool) arena.set(c, "value", Val::makeBool(e->boolVal));
    if (e->lhs) arena.addToSet(c, "children", materializeExpr(arena, e->lhs));
    if (e->rhs) arena.addToSet(c, "children", materializeExpr(arena, e->rhs));
    return c;
}

CellId materializePred(CellArena& arena, const PredPtr& p)
{
    if (!p) return kNullCell;
    CellId c = arena.create("PredAst");
    arena.set(c, "kind", Val::makeInt(static_cast<int64_t>(p->kind)));
    if (p->lhs) arena.addToSet(c, "children", materializeExpr(arena, p->lhs));
    if (p->rhs) arena.addToSet(c, "children", materializeExpr(arena, p->rhs));
    if (p->extra) arena.addToSet(c, "children", materializeExpr(arena, p->extra));
    if (p->p1) arena.addToSet(c, "children", materializePred(arena, p->p1));
    if (p->p2) arena.addToSet(c, "children", materializePred(arena, p->p2));
    return c;
}

CellId materializeOp(CellArena& arena, const OpPtr& op)
{
    if (!op) return kNullCell;
    CellId c = arena.create("OpAst");
    arena.set(c, "kind", Val::makeInt(static_cast<int64_t>(op->kind)));
    if (op->e1) arena.addToSet(c, "children", materializeExpr(arena, op->e1));
    if (op->e2) arena.addToSet(c, "children", materializeExpr(arena, op->e2));
    if (op->e3) arena.addToSet(c, "children", materializeExpr(arena, op->e3));
    if (op->e4) arena.addToSet(c, "children", materializeExpr(arena, op->e4));
    if (op->cond) arena.addToSet(c, "children", materializePred(arena, op->cond));
    if (op->body) arena.addToSet(c, "children", materializeOp(arena, op->body));
    if (op->alt) arena.addToSet(c, "children", materializeOp(arena, op->alt));
    for (const auto& s : op->steps) {
        if (s) arena.addToSet(c, "children", materializeOp(arena, s));
    }
    return c;
}

double exprCost(const ExprPtr& e);
double predCost(const PredPtr& p);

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
    case ExprKind::GetSlot: return 0.6 + exprCost(e->lhs);
    case ExprKind::MapLookup: return 0.9 + exprCost(e->lhs) + exprCost(e->rhs);
    case ExprKind::Arith: return 0.8 + exprCost(e->lhs) + exprCost(e->rhs);
    case ExprKind::NewCell: return 1.0;
    case ExprKind::Unique: return 1.2 + predCost(e->query.where);
    }
    return 1.0;
}

double predCost(const PredPtr& p)
{
    if (!p) return 0.0;
    switch (p->kind) {
    case PredKind::LitBool: return 0.2;
    case PredKind::HasSlot: return 0.6 + exprCost(p->lhs);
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
    case OpKind::For: return 1.1 + predCost(op->query.where) + opCost(op->body);
    case OpKind::Repeat: return 1.2 + predCost(op->cond) + opCost(op->body);
    case OpKind::CropToCell: return 1.1 + exprCost(op->e1);
    case OpKind::StepObject: return 1.1 + exprCost(op->e1) + exprCost(op->e2) + exprCost(op->e3) + exprCost(op->e4);
    case OpKind::StringAppend: return 0.8 + exprCost(op->e1);
    case OpKind::StringReplace: return 1.0 + 0.2 * static_cast<double>(op->name.size() + op->strArg.size());
    }
    return 1.0;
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
        static const char* kOps[] = { "+", "-", "*", "%" };
        return "(" + fmtExpr(e->lhs) + " " + kOps[static_cast<int>(e->arith)] + " " + fmtExpr(e->rhs) + ")";
    }
    case ExprKind::NewCell: return "NEW(" + e->name + ")";
    case ExprKind::Unique: return "UNIQUE(" + e->query.typeName + " : " + fmtPred(e->query.where) + ")";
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
    case OpKind::For: return "FOR(" + op->name + " in " + op->query.typeName + " where " + fmtPred(op->query.where) + ") { " + fmtOp(op->body) + " }";
    case OpKind::Repeat: return "REPEAT(max=" + std::to_string(op->maxSteps) + ", while " + fmtPred(op->cond) + ") { " + fmtOp(op->body) + " }";
    case OpKind::CropToCell: return "CROP(" + fmtExpr(op->e1) + ")";
    case OpKind::StepObject: {
        static const char* kEdge[] = { "stop", "wrap", "bounce" };
        std::string r = "STEP(" + fmtExpr(op->e1) + ", " + fmtExpr(op->e2) + ", " + fmtExpr(op->e3) + ", edge=" + kEdge[static_cast<int>(op->edge)];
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
    case ExprKind::Unique:
        j["qt"] = e->query.typeName;
        j["qw"] = predToJson(e->query.where);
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
    case ExprKind::Unique:
        n->query.typeName = j.at("qt").get<std::string>();
        n->query.where    = predFromJson(j.at("qw"));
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
        j["qt"]   = op->query.typeName;
        j["qw"]   = predToJson(op->query.where);
        j["ok"]   = static_cast<int>(op->order.kind);
        j["os"]   = op->order.slotName;
        j["body"] = opToJson(op->body);
        break;
    case OpKind::Repeat:
        j["max"]  = op->maxSteps;
        j["cond"] = predToJson(op->cond);
        j["body"] = opToJson(op->body);
        break;
    case OpKind::CropToCell:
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
        n->name           = j.at("n").get<std::string>();
        n->query.typeName = j.at("qt").get<std::string>();
        n->query.where    = predFromJson(j.at("qw"));
        n->order.kind     = static_cast<OrderKind>(j.at("ok").get<int>());
        n->order.slotName = j.at("os").get<std::string>();
        n->body           = opFromJson(j.at("body"));
        break;
    case OpKind::Repeat:
        n->maxSteps = j.at("max").get<int>();
        n->cond     = predFromJson(j.at("cond"));
        n->body     = opFromJson(j.at("body"));
        break;
    case OpKind::CropToCell:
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

} // namespace

CellId materializeProgramInArena(CellArena& arena, const OpProgram& prog)
{
    return materializeOp(arena, prog.root);
}

bool executeProgram(CellArena& arena, const OpProgram& prog, int maxTicks)
{
    int ticksLeft = maxTicks;
    BindMap vars;
    return execOp(arena, prog.root, vars, ticksLeft);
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
    return { { "parse", static_cast<int>(prog.parseMode) }, { "root", opToJson(prog.root) } };
}

OpProgram programFromJson(const nlohmann::json& j)
{
    OpProgram p;
    p.parseMode = static_cast<ParseMode>(j.value("parse", 0));
    p.root      = opFromJson(j.at("root"));
    return p;
}

std::optional<GridData> replayGridProgramJson(const nlohmann::json& progJson, const GridData& input)
{
    OpProgram prog = programFromJson(progJson);
    CellArena arena;
    arena.loadGrid(input, prog.parseMode, true);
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

bool executeCoreOnNativeOpActivator(World& w, CellArena& arena, const OpProgram& prog)
{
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
            CellI* c = buildPred(op->cond);
            CellI* b = buildOp(op->body);
            if (!c || !b) return nullptr;
            Object& whOp = allocObj(w.std.op.While, "op.While");
            whOp.set(w.id.state, w.std.op.While.State.ready);
            whOp.set(w.id.condition, *c);
            whOp.set(w.id.statement, *b);
            return &whOp;
        }
        case OpKind::Seq: {
            if (op->steps.empty()) return nullptr;
            Object& blk = allocObj(w.std.op.Block, "op.Block");
            blk.set(w.id.state, w.std.op.Block.State.ready);
            std::vector<Object*> acts;
            acts.reserve(op->steps.size());
            for (const auto& s : op->steps) {
                CellI* sub = buildOp(s);
                if (!sub) return nullptr;
                Object& act = allocObj(w.std.op.Activate, "op.Activate");
                act.set(w.id.state, w.std.op.Activate.State.ready);
                act.set(w.id.input, *sub);
                act.set(w.id.parent, blk);
                if (!acts.empty()) acts.back()->set(w.id.next, act);
                acts.push_back(&act);
            }
            blk.set(w.id.input, *acts.front());
            return &blk;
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
