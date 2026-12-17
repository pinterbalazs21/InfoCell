#include "LoopScript.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <map>
#include <memory>
#include <numeric>
#include <set>
#include <tuple>
#include <unordered_set>

namespace infocell {
namespace cli {
namespace script {
namespace {

int H(const Grid& g) { return static_cast<int>(g.size()); }
int W(const Grid& g) { return g.empty() ? 0 : static_cast<int>(g[0].size()); }

struct Px
{
    int x, y, c;
};

struct Shape
{
    std::vector<Px> px;
    int z        = 0;
    bool visible = true;
};

struct Scene
{
    int w = 0, h = 0, bg = 0;
    std::vector<Shape> shapes;
};

struct Config
{
    int conn   = 8;
    bool multi = false;
    bool group = false;
    int bg     = -1;
};

int bgOf(const Grid& g, const Config& cfg);

int mostCommon(const Grid& g)
{
    std::array<int, 10> n {};
    for (auto& r : g)
        for (int c : r) ++n[c];
    return static_cast<int>(std::max_element(n.begin(), n.end()) - n.begin());
}

int bgOf(const Grid& g, const Config& cfg)
{
    if (cfg.bg >= 0) return cfg.bg;
    return mostCommon(g);
}

constexpr int kDx[8] = { 0, 1, 0, -1, 1, 1, -1, -1 };
constexpr int kDy[8] = { -1, 0, 1, 0, -1, 1, 1, -1 };

Scene parse(const Grid& g, const Config& cfg, int bg)
{
    Scene s;
    s.h  = H(g);
    s.w  = W(g);
    s.bg = bg;
    std::vector<char> seen(s.w * s.h, 0);
    for (int y = 0; y < s.h; ++y) {
        for (int x = 0; x < s.w; ++x) {
            if (g[y][x] == bg || seen[y * s.w + x]) continue;
            Shape sh;
            std::vector<std::pair<int, int>> st { { x, y } };
            seen[y * s.w + x] = 1;
            while (!st.empty()) {
                auto [cx, cy] = st.back();
                st.pop_back();
                sh.px.push_back({ cx, cy, g[cy][cx] });
                for (int d = 0; d < cfg.conn; ++d) {
                    int nx = cx + kDx[d], ny = cy + kDy[d];
                    if (nx < 0 || ny < 0 || nx >= s.w || ny >= s.h || seen[ny * s.w + nx]) continue;
                    int c = g[ny][nx];
                    if (c == bg || (!cfg.multi && c != g[y][x])) continue;
                    seen[ny * s.w + nx] = 1;
                    st.push_back({ nx, ny });
                }
            }
            sh.z = static_cast<int>(s.shapes.size());
            s.shapes.push_back(std::move(sh));
        }
    }
    if (cfg.group) {
        for (bool merged = true; merged;) {
            merged = false;
            for (size_t a = 0; a < s.shapes.size() && !merged; ++a) {
                for (size_t b = a + 1; b < s.shapes.size() && !merged; ++b) {
                    auto& A = s.shapes[a].px;
                    auto& B = s.shapes[b].px;
                    if (!cfg.multi && A[0].c != B[0].c) continue;
                    int ax0 = 99, ay0 = 99, ax1 = -1, ay1 = -1, bx0 = 99, by0 = 99, bx1 = -1, by1 = -1;
                    for (auto& q : A) ax0 = std::min(ax0, q.x), ay0 = std::min(ay0, q.y), ax1 = std::max(ax1, q.x), ay1 = std::max(ay1, q.y);
                    for (auto& q : B) bx0 = std::min(bx0, q.x), by0 = std::min(by0, q.y), bx1 = std::max(bx1, q.x), by1 = std::max(by1, q.y);
                    if (ax0 > bx1 || bx0 > ax1 || ay0 > by1 || by0 > ay1) continue;
                    A.insert(A.end(), B.begin(), B.end());
                    s.shapes.erase(s.shapes.begin() + b);
                    merged = true;
                }
            }
        }
        for (size_t i = 0; i < s.shapes.size(); ++i) s.shapes[i].z = static_cast<int>(i);
    }
    for (auto& sh : s.shapes) std::sort(sh.px.begin(), sh.px.end(), [](const Px& a, const Px& b) { return a.y != b.y ? a.y < b.y : a.x < b.x; });
    return s;
}

std::vector<int> drawOrder(const Scene& s)
{
    std::vector<int> o(s.shapes.size());
    std::iota(o.begin(), o.end(), 0);
    std::stable_sort(o.begin(), o.end(), [&](int a, int b) { return s.shapes[a].z < s.shapes[b].z; });
    return o;
}

Grid render(const Scene& s)
{
    Grid g(s.h, std::vector<int>(s.w, s.bg));
    for (int i : drawOrder(s)) {
        const Shape& sh = s.shapes[i];
        if (!sh.visible) continue;
        for (auto& p : sh.px)
            if (p.x >= 0 && p.y >= 0 && p.x < s.w && p.y < s.h) g[p.y][p.x] = p.c;
    }
    return g;
}

std::vector<int> owners(const Scene& s)
{
    std::vector<int> own(s.w * s.h, -1);
    for (int i : drawOrder(s)) {
        const Shape& sh = s.shapes[i];
        if (!sh.visible) continue;
        for (auto& p : sh.px)
            if (p.x >= 0 && p.y >= 0 && p.x < s.w && p.y < s.h) own[p.y * s.w + p.x] = i;
    }
    return own;
}

enum Prop
{
    pColor,
    pArea,
    pWidth,
    pHeight,
    pTop,
    pLeft,
    pBottom,
    pRight,
    pHoles,
    pMulti,
    pRect,
    pLine,
    pBorder,
    pRankArea,
    pRankAreaAsc,
    pTwins,
    pSameColor,
    pSymm,
    pColors,
    pTouch,
    pCx2,
    pCy2,
    pShape,
    pColorRank,
    pInside,
    pContains,
    pAdjacent,
    pCount
};

const char* kPropName[pCount] = { "color", "area", "width", "height", "top", "left", "bottom", "right", "holes", "multicolor", "rect", "line", "border", "rankArea", "rankAreaAsc", "twins", "sameColor", "symmetry", "colors", "touchColor", "cx2", "cy2", "shape", "colorRank", "inside", "contains", "adjacent" };
const double kPropCost[pCount] = { 1.0, 1.2, 1.4, 1.4, 2.0, 2.0, 2.0, 2.0, 1.2, 1.0, 1.0, 1.0, 1.2, 1.2, 1.4, 1.2, 1.4, 1.4, 1.4, 1.2, 2.2, 2.2, 1.6, 1.4, 1.0, 1.2, 1.2 };

using Props = std::array<int, pCount>;

std::vector<std::pair<int, int>> normCells(const std::vector<Px>& px, int t)
{
    std::vector<std::pair<int, int>> v;
    v.reserve(px.size());
    for (auto& p : px) {
        int x = p.x, y = p.y;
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
        v.push_back({ a, b });
    }
    int mx = 1 << 30, my = 1 << 30;
    for (auto& [a, b] : v) mx = std::min(mx, a), my = std::min(my, b);
    for (auto& [a, b] : v) a -= mx, b -= my;
    std::sort(v.begin(), v.end(), [](auto& l, auto& r) { return l.second != r.second ? l.second < r.second : l.first < r.first; });
    return v;
}

uint64_t hashCells(const std::vector<std::pair<int, int>>& v)
{
    uint64_t h = 1469598103934665603ull;
    for (auto& [a, b] : v) {
        h ^= static_cast<uint64_t>(a * 64 + b + 7);
        h *= 1099511628211ull;
    }
    return h;
}

struct ShapeGeom
{
    int x0 = 0, y0 = 0, x1 = -1, y1 = -1;
};

ShapeGeom geom(const Shape& s)
{
    ShapeGeom g { 1 << 30, 1 << 30, -(1 << 30), -(1 << 30) };
    for (auto& p : s.px) g.x0 = std::min(g.x0, p.x), g.y0 = std::min(g.y0, p.y), g.x1 = std::max(g.x1, p.x), g.y1 = std::max(g.y1, p.y);
    return g;
}

std::vector<std::pair<int, int>> holeCells(const Shape& s, int* count)
{
    ShapeGeom g = geom(s);
    int w = g.x1 - g.x0 + 3, h = g.y1 - g.y0 + 3;
    std::vector<char> m(w * h, 0);
    for (auto& p : s.px) m[(p.y - g.y0 + 1) * w + (p.x - g.x0 + 1)] = 1;
    std::vector<std::pair<int, int>> st { { 0, 0 } };
    m[0] = 2;
    while (!st.empty()) {
        auto [x, y] = st.back();
        st.pop_back();
        for (int d = 0; d < 4; ++d) {
            int nx = x + kDx[d], ny = y + kDy[d];
            if (nx < 0 || ny < 0 || nx >= w || ny >= h || m[ny * w + nx]) continue;
            m[ny * w + nx] = 2;
            st.push_back({ nx, ny });
        }
    }
    std::vector<std::pair<int, int>> out;
    int comps = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (m[y * w + x]) continue;
            ++comps;
            std::vector<std::pair<int, int>> q { { x, y } };
            m[y * w + x] = 3;
            while (!q.empty()) {
                auto [cx, cy] = q.back();
                q.pop_back();
                out.push_back({ cx + g.x0 - 1, cy + g.y0 - 1 });
                for (int d = 0; d < 4; ++d) {
                    int nx = cx + kDx[d], ny = cy + kDy[d];
                    if (nx < 0 || ny < 0 || nx >= w || ny >= h || m[ny * w + nx]) continue;
                    m[ny * w + nx] = 3;
                    q.push_back({ nx, ny });
                }
            }
        }
    }
    if (count) *count = comps;
    return out;
}

struct SceneInfo
{
    std::vector<int> vis;
    std::vector<Props> props;
    std::vector<ShapeGeom> geo;
    Grid grid;
    std::vector<int> own;
    std::array<int, 4> sceneProps {};
};

SceneInfo analyze(const Scene& s)
{
    SceneInfo in;
    in.grid = render(s);
    in.own  = owners(s);
    in.props.assign(s.shapes.size(), Props {});
    in.geo.assign(s.shapes.size(), ShapeGeom {});
    std::vector<uint64_t> canon(s.shapes.size(), 0);
    for (size_t i = 0; i < s.shapes.size(); ++i) {
        const Shape& sh = s.shapes[i];
        if (!sh.visible || sh.px.empty()) continue;
        in.vis.push_back(static_cast<int>(i));
        ShapeGeom g = geom(sh);
        in.geo[i]   = g;
        Props& p    = in.props[i];
        std::set<int> cols;
        for (auto& q : sh.px) cols.insert(q.c);
        p[pColor]  = cols.size() == 1 ? *cols.begin() : 10;
        p[pColors] = static_cast<int>(cols.size());
        p[pMulti]  = cols.size() > 1;
        p[pArea]   = static_cast<int>(sh.px.size());
        p[pWidth]  = g.x1 - g.x0 + 1;
        p[pHeight] = g.y1 - g.y0 + 1;
        p[pTop]    = g.y0;
        p[pLeft]   = g.x0;
        p[pBottom] = g.y1;
        p[pRight]  = g.x1;
        p[pCx2]    = g.x0 + g.x1;
        p[pCy2]    = g.y0 + g.y1;
        int holes  = 0;
        holeCells(sh, &holes);
        p[pHoles]  = holes;
        p[pRect]   = p[pArea] == p[pWidth] * p[pHeight];
        p[pLine]   = (p[pWidth] == 1 || p[pHeight] == 1) && p[pRect];
        p[pBorder] = g.x0 <= 0 || g.y0 <= 0 || g.x1 >= s.w - 1 || g.y1 >= s.h - 1;
        auto n0    = normCells(sh.px, 0);
        p[pShape]  = static_cast<int>(hashCells(n0) & 0x7fffffff);
        uint64_t best = ~0ull;
        for (int t = 0; t < 8; ++t) best = std::min(best, hashCells(normCells(sh.px, t)));
        canon[i]    = best;
        int sym     = 0;
        auto fh     = normCells(sh.px, 4);
        auto fv     = normCells(sh.px, 5);
        if (fh == n0) sym |= 1;
        if (fv == n0) sym |= 2;
        p[pSymm]    = sym;
        std::array<int, 11> tc {};
        std::set<int> own;
        for (auto& q : sh.px) own.insert(q.y * s.w + q.x);
        for (auto& q : sh.px) {
            for (int d = 0; d < 4; ++d) {
                int nx = q.x + kDx[d], ny = q.y + kDy[d];
                if (nx < 0 || ny < 0 || nx >= s.w || ny >= s.h || own.count(ny * s.w + nx)) continue;
                int c = in.grid[ny][nx];
                if (c != s.bg) ++tc[c];
            }
        }
        int bc = 10, bn = 0;
        for (int c = 0; c < 10; ++c)
            if (tc[c] > bn) bn = tc[c], bc = c;
        p[pTouch] = bc;
    }
    std::vector<int> areas;
    for (int i : in.vis) areas.push_back(in.props[i][pArea]);
    std::sort(areas.begin(), areas.end());
    areas.erase(std::unique(areas.begin(), areas.end()), areas.end());
    std::array<int, 11> colorShapes {};
    for (int i : in.vis) ++colorShapes[in.props[i][pColor]];
    std::vector<int> cnts;
    for (int c = 0; c < 11; ++c)
        if (colorShapes[c]) cnts.push_back(colorShapes[c]);
    std::sort(cnts.rbegin(), cnts.rend());
    cnts.erase(std::unique(cnts.begin(), cnts.end()), cnts.end());
    for (int i : in.vis) {
        Props& p          = in.props[i];
        int r             = static_cast<int>(std::lower_bound(areas.begin(), areas.end(), p[pArea]) - areas.begin());
        p[pRankAreaAsc]   = r;
        p[pRankArea]      = static_cast<int>(areas.size()) - 1 - r;
        p[pSameColor]     = colorShapes[p[pColor]] - 1;
        p[pColorRank]     = static_cast<int>(std::find(cnts.begin(), cnts.end(), colorShapes[p[pColor]]) - cnts.begin());
        int tw            = 0;
        for (int j : in.vis)
            if (j != i && canon[j] == canon[i]) ++tw;
        p[pTwins] = tw;
        const auto& g = in.geo[i];
        int inside = 0, contains = 0;
        for (int j : in.vis) {
            if (j == i) continue;
            const auto& o = in.geo[j];
            if (g.x0 >= o.x0 && g.x1 <= o.x1 && g.y0 >= o.y0 && g.y1 <= o.y1 && in.props[j][pArea] > p[pArea]) inside = 1;
            if (o.x0 >= g.x0 && o.x1 <= g.x1 && o.y0 >= g.y0 && o.y1 <= g.y1 && in.props[j][pArea] < p[pArea]) ++contains;
        }
        p[pInside]   = inside;
        p[pContains] = contains;
        std::set<int> adj;
        for (auto& q : s.shapes[i].px)
            for (int d = 0; d < 8; ++d) {
                int nx = q.x + kDx[d], ny = q.y + kDy[d];
                if (nx < 0 || ny < 0 || nx >= s.w || ny >= s.h) continue;
                int o = in.own[ny * s.w + nx];
                if (o >= 0 && o != i) adj.insert(o);
            }
        p[pAdjacent] = static_cast<int>(adj.size());
    }
    std::array<int, 10> pc {};
    for (auto& r : in.grid)
        for (int c : r)
            if (c != s.bg) ++pc[c];
    int mc = -1, lc = -1;
    for (int c = 0; c < 10; ++c) {
        if (!pc[c]) continue;
        if (mc < 0 || pc[c] > pc[mc]) mc = c;
        if (lc < 0 || pc[c] < pc[lc]) lc = c;
    }
    in.sceneProps = { s.w, s.h, mc, lc };
    return in;
}

enum Op
{
    opEq,
    opNe,
    opLe,
    opGe
};

struct Term
{
    int prop, op, val;
    bool operator==(const Term&) const = default;
};

struct Selector
{
    std::vector<Term> terms;
    bool operator==(const Selector&) const = default;
};

bool matches(const Selector& s, const Props& p)
{
    for (auto& t : s.terms) {
        int v = p[t.prop];
        if ((t.op == opEq && v != t.val) || (t.op == opNe && v == t.val) || (t.op == opLe && v > t.val) || (t.op == opGe && v < t.val)) return false;
    }
    return true;
}

bool isPosProp(int p)
{
    return p == pTop || p == pLeft || p == pBottom || p == pRight || p == pCx2 || p == pCy2;
}

double litCost(int v, bool color)
{
    if (color) return 1.0;
    int av = std::abs(v);
    if (av <= 1) return 0.3;
    if (av <= 4) return 1.2;
    return 2.8;
}

double termCost(const Term& t)
{
    return kPropCost[t.prop] + (t.op == opEq ? 0.0 : 0.5) + litCost(t.val, t.prop == pColor || t.prop == pTouch) + (isPosProp(t.prop) && std::abs(t.val) >= 4 ? 3.5 : 0.0);
}

double selCost(const Selector& s)
{
    double c = 0;
    for (auto& t : s.terms) c += termCost(t);
    return c;
}

std::string selText(const Selector& s)
{
    if (s.terms.empty()) return "all";
    std::string r;
    static const char* ops[] = { "=", "!=", "<=", ">=" };
    for (auto& t : s.terms) r += (r.empty() ? "" : ",") + std::string(kPropName[t.prop]) + ops[t.op] + std::to_string(t.val);
    return r;
}

enum ValKind
{
    vLit,
    vSelf,
    vOther,
    vJoin,
    vScene
};

enum JoinKind
{
    jRows = pCount,
    jCols,
    jNear
};

struct Val
{
    int kind = vLit;
    int lit  = 0;
    int prop = 0;
    int join = 0;
    int neg  = 0;
    int add  = 0;
    Selector sel;
    bool operator==(const Val&) const = default;
};

double valCostCore(const Val& v, bool color)
{
    switch (v.kind) {
    case vLit: return litCost(v.lit, color);
    case vSelf: return 0.8 + kPropCost[v.prop] * 0.5;
    case vOther: return 1.5 + selCost(v.sel);
    case vJoin: return 2.0 + selCost(v.sel);
    default: return 1.2;
    }
}

double valCost(const Val& v, bool color) { return valCostCore(v, color) + (v.add ? 0.6 : 0.0); }

std::string valTextCore(const Val& v)
{
    static const char* scn[] = { "scene.width", "scene.height", "scene.mostColor", "scene.leastColor" };
    std::string sign = v.neg ? "-" : "";
    switch (v.kind) {
    case vLit: return std::to_string(v.lit);
    case vSelf: return sign + "shape." + kPropName[v.prop];
    case vOther: return sign + "one(" + selText(v.sel) + ")." + kPropName[v.prop];
    case vJoin: {
        std::string j = v.join == jRows ? "sameRows" : v.join == jCols ? "sameCols" : v.join == jNear ? "nearest" : std::string("same ") + kPropName[v.join];
        return sign + "partner(" + j + (v.sel.terms.empty() ? "" : "," + selText(v.sel)) + ")." + kPropName[v.prop];
    }
    default: return scn[v.prop];
    }
}

std::string valText(const Val& v)
{
    std::string s = valTextCore(v);
    if (v.add) s += (v.add > 0 ? "+" : "") + std::to_string(v.add);
    return s;
}

bool joined(const SceneInfo& in, int a, int b, int join)
{
    const auto& ga = in.geo[a];
    const auto& gb = in.geo[b];
    if (join == jRows) return ga.y0 <= gb.y1 && gb.y0 <= ga.y1;
    if (join == jCols) return ga.x0 <= gb.x1 && gb.x0 <= ga.x1;
    return in.props[a][join] == in.props[b][join];
}

std::optional<int> resolve(const Val& v, const SceneInfo& in, int self)
{
    int r = 0;
    switch (v.kind) {
    case vLit: return v.lit;
    case vSelf: r = in.props[self][v.prop]; break;
    case vScene: return in.sceneProps[v.prop];
    case vOther: {
        int found = -1;
        for (int i : in.vis) {
            if (!matches(v.sel, in.props[i])) continue;
            if (found >= 0) return {};
            found = i;
        }
        if (found < 0) return {};
        r = in.props[found][v.prop];
        break;
    }
    case vJoin: {
        int found = -1;
        if (v.join == jNear) {
            int bd = 1 << 30;
            bool tie = false;
            for (int i : in.vis) {
                if (i == self || !matches(v.sel, in.props[i])) continue;
                const auto& a = in.geo[self];
                const auto& b = in.geo[i];
                int dx = std::max({ 0, b.x0 - a.x1, a.x0 - b.x1 });
                int dy = std::max({ 0, b.y0 - a.y1, a.y0 - b.y1 });
                int d  = dx + dy;
                if (d < bd) bd = d, found = i, tie = false;
                else if (d == bd) tie = true;
            }
            if (tie) return {};
        } else {
            for (int i : in.vis) {
                if (i == self || !matches(v.sel, in.props[i]) || !joined(in, self, i, v.join)) continue;
                if (found >= 0) return {};
                found = i;
            }
        }
        if (found < 0) return {};
        r = in.props[found][v.prop];
        break;
    }
    }
    return (v.neg ? -r : r) + v.add;
}

enum Kind
{
    kPaint,
    kHide,
    kMove,
    kPlace,
    kFall,
    kXform,
    kRay,
    kOutline,
    kFillHoles,
    kCopy,
    kCopyTo,
    kBg,
    kCrop,
    kConnect,
    kFront,
    kFallTo,
    kFit,
    kStamp
};

struct Block
{
    int kind = kPaint;
    Selector sel;
    Val a, b;
    int i0 = 0, i1 = 0;
    Selector target;
    std::vector<std::array<int, 3>> patch;
    bool operator==(const Block&) const = default;
};

double blockCost(const Block& b)
{
    double c = 2.0 + selCost(b.sel);
    switch (b.kind) {
    case kPaint:
    case kOutline:
    case kFillHoles: c += valCost(b.a, true); break;
    case kMove:
    case kCopy: c += valCost(b.a, false) + valCost(b.b, false); break;
    case kPlace: c += 0.5 + valCost(b.a, false); break;
    case kRay: c += valCost(b.a, true) + 0.4 * std::popcount(static_cast<unsigned>(b.i0)) + 0.5 * b.i1; break;
    case kXform: c += (b.i0 == 4 || b.i0 == 5 ? 1.0 : 1.3) + (b.i1 ? 0.8 : 0.0); break;
    case kFall: c += 1.0 + 0.5 * b.i1; break;
    case kCopyTo: c += 1.0 + selCost(b.target); break;
    case kFallTo: c += 1.5 + selCost(b.target); break;
    case kFit: c += 2.0 + selCost(b.target); break;
    case kStamp: c += 1.0 + 0.6 * static_cast<double>(b.patch.size()); break;
    case kBg: c += 1.0; break;
    case kCrop: c += 1.0 + std::abs(b.i0) * 0.5 + b.i1 * 0.5; break;
    case kConnect: c += 1.0 + valCost(b.a, true) + (b.i1 ? 0.5 : 0.0); break;
    default: break;
    }
    return c;
}

std::string blockText(const Block& b)
{
    static const char* dirs[] = { "up", "right", "down", "left", "upRight", "downRight", "downLeft", "upLeft" };
    std::string s = "for " + selText(b.sel) + ": ";
    switch (b.kind) {
    case kPaint: return s + "paint(" + valText(b.a) + ")";
    case kHide: return s + "hide";
    case kMove: return s + "move(" + valText(b.a) + "," + valText(b.b) + ")";
    case kPlace: {
        static const char* e[] = { "left", "right", "top", "bottom" };
        return s + "place(" + e[b.i0] + "=" + valText(b.a) + ")";
    }
    case kFall: return s + std::string(b.i1 ? "slide(" : "fall(") + dirs[b.i0] + ")";
    case kXform: return s + "transform(" + std::to_string(b.i0) + (b.i1 == 11 ? std::string(",center") : b.i1 ? ",pivot=" + std::to_string(b.i1 - 1) : "") + ")";
    case kRay: {
        std::string d;
        for (int k = 0; k < 8; ++k)
            if (b.i0 & (1 << k)) d += (d.empty() ? "" : "|") + std::string(dirs[k]);
        return s + "ray(" + d + "," + valText(b.a) + (b.i1 ? ",through" : "") + ")";
    }
    case kOutline: return s + "outline(" + valText(b.a) + (b.i0 ? ",diag" : "") + ")";
    case kFillHoles: return s + "fillHoles(" + valText(b.a) + ")";
    case kCopy: return s + "copy(" + valText(b.a) + "," + valText(b.b) + ")";
    case kCopyTo: return s + "copyTo(" + selText(b.target) + ")";
    case kBg: return "background(" + std::to_string(b.i0) + ")";
    case kCrop: return "crop(" + selText(b.sel) + ",pad=" + std::to_string(b.i0) + (b.i1 ? ",hideOthers" : "") + ")";
    case kConnect: return "connect(" + selText(b.sel) + "," + valText(b.a) + (b.i0 == 2 ? ",diag" : b.i0 == 3 ? ",any" : "") + (b.i1 == 1 ? ",withSelf" : b.i1 == 2 ? ",selfOnly" : "") + ")";
    case kFront: return s + "toFront";
    case kFallTo: return s + (b.i1 ? "fallAway(" : "fallTo(") + selText(b.target) + ")";
    case kFit: return s + "fitInto(" + selText(b.target) + ")";
    case kStamp: {
        std::string t;
        for (auto& q : b.patch) t += (t.empty() ? "" : " ") + std::to_string(q[0]) + "," + std::to_string(q[1]) + ":" + std::to_string(q[2]);
        return s + "stamp(" + t + ")";
    }
    default: return s + "?";
    }
}

std::optional<Px> pivotOf(const Shape& sh, int color)
{
    std::optional<Px> r;
    for (auto& p : sh.px)
        if (p.c == color) {
            if (r) return {};
            r = p;
        }
    if (r && sh.px.size() < 2) return {};
    return r;
}

void xformShape(Shape& sh, int t, int pivot = 0)
{
    auto pv     = pivot ? pivotOf(sh, pivot - 1) : std::optional<Px> {};
    ShapeGeom g = geom(sh);
    std::vector<Px> out;
    int mx = 1 << 30, my = 1 << 30;
    for (auto& p : sh.px) {
        int x = p.x - g.x0, y = p.y - g.y0, a = x, b = y;
        switch (t) {
        case 1: a = -y, b = x; break;
        case 2: a = -x, b = -y; break;
        case 3: a = y, b = -x; break;
        case 4: a = -x, b = y; break;
        case 5: a = x, b = -y; break;
        case 6: a = y, b = x; break;
        case 7: a = -y, b = -x; break;
        default: break;
        }
        out.push_back({ a, b, p.c });
        mx = std::min(mx, a), my = std::min(my, b);
    }
    for (auto& p : out) p.x += g.x0 - mx, p.y += g.y0 - my;
    if (pv) {
        for (auto& p : out)
            if (p.c == pv->c) {
                int dx = pv->x - p.x, dy = pv->y - p.y;
                for (auto& q : out) q.x += dx, q.y += dy;
                break;
            }
    }
    std::sort(out.begin(), out.end(), [](const Px& a, const Px& b) { return a.y != b.y ? a.y < b.y : a.x < b.x; });
    sh.px = std::move(out);
}

bool centerXform(Shape& sh, int t, int pivot)
{
    if (pivot != 11) {
        xformShape(sh, t, pivot);
        return true;
    }
    auto g = geom(sh);
    xformShape(sh, t);
    auto ng = geom(sh);
    int dx2 = (g.x0 + g.x1) - (ng.x0 + ng.x1), dy2 = (g.y0 + g.y1) - (ng.y0 + ng.y1);
    if (dx2 % 2 || dy2 % 2) return false;
    for (auto& q : sh.px) q.x += dx2 / 2, q.y += dy2 / 2;
    return true;
}

int topZ(const Scene& s)
{
    int z = 0;
    for (auto& sh : s.shapes) z = std::max(z, sh.z);
    return z + 1;
}

void addShape(Scene& s, std::vector<Px> px, bool under = false)
{
    if (px.empty()) return;
    Shape sh;
    sh.px = std::move(px);
    if (under) {
        int z = 0;
        for (auto& o : s.shapes) z = std::min(z, o.z);
        sh.z = z - 1;
    } else {
        sh.z = topZ(s);
    }
    s.shapes.push_back(std::move(sh));
}

int apply(Scene& s, const SceneInfo& in, const Block& b)
{
    if (b.kind == kBg) {
        s.bg = b.i0;
        return 1;
    }
    std::vector<int> sel;
    for (int i : in.vis)
        if (matches(b.sel, in.props[i])) sel.push_back(i);
    if (b.kind == kCrop) {
        if (sel.empty()) return -1;
        int x0 = 1 << 30, y0 = 1 << 30, x1 = -(1 << 30), y1 = -(1 << 30);
        for (int i : sel) x0 = std::min(x0, in.geo[i].x0), y0 = std::min(y0, in.geo[i].y0), x1 = std::max(x1, in.geo[i].x1), y1 = std::max(y1, in.geo[i].y1);
        x0 -= b.i0, y0 -= b.i0, x1 += b.i0, y1 += b.i0;
        if (x1 < x0 || y1 < y0 || x1 - x0 >= 30 || y1 - y0 >= 30) return -1;
        std::set<int> keep(sel.begin(), sel.end());
        for (size_t i = 0; i < s.shapes.size(); ++i) {
            if (b.i1 && !keep.count(static_cast<int>(i))) s.shapes[i].visible = false;
            for (auto& p : s.shapes[i].px) p.x -= x0, p.y -= y0;
        }
        s.w = x1 - x0 + 1;
        s.h = y1 - y0 + 1;
        return 1;
    }
    if (b.kind == kConnect) {
        std::set<int> selSet(sel.begin(), sel.end());
        std::vector<Px> line;
        std::set<int> used;
        for (int i : sel) {
            auto col = resolve(b.a, in, i);
            if (!col || *col < 0 || *col > 9) return -1;
            for (auto& p : s.shapes[i].px) {
                for (int d = 0; d < 8; ++d) {
                    if ((d < 4 && !(b.i0 & 1)) || (d >= 4 && !(b.i0 & 2))) continue;
                    int x = p.x + kDx[d], y = p.y + kDy[d];
                    std::vector<std::pair<int, int>> walk;
                    while (x >= 0 && y >= 0 && x < s.w && y < s.h && in.own[y * s.w + x] < 0) {
                        walk.push_back({ x, y });
                        x += kDx[d], y += kDy[d];
                    }
                    if (walk.empty() || x < 0 || y < 0 || x >= s.w || y >= s.h) continue;
                    int o = in.own[y * s.w + x];
                    if ((o == i && !b.i1) || (o != i && b.i1 == 2) || !selSet.count(o)) continue;
                    for (auto [wx, wy] : walk)
                        if (used.insert(wy * s.w + wx).second) line.push_back({ wx, wy, *col });
                }
            }
        }
        if (line.empty()) return 0;
        addShape(s, std::move(line), true);
        return 1;
    }
    if (sel.empty()) return 0;
    if (b.kind == kFit) {
        std::vector<int> occ(s.w * s.h, -1);
        for (int i : in.vis)
            for (auto& p : s.shapes[i].px)
                if (p.x >= 0 && p.y >= 0 && p.x < s.w && p.y < s.h) occ[p.y * s.w + p.x] = i;
        bool moved = false;
        for (int i : sel) {
            Shape& sh = s.shapes[i];
            for (auto& p : sh.px)
                if (p.x >= 0 && p.y >= 0 && p.x < s.w && p.y < s.h && occ[p.y * s.w + p.x] == i) occ[p.y * s.w + p.x] = -1;
            int best = 0, bx = 0, by = 0, ties = 0;
            for (int dy = -s.h; dy <= s.h; ++dy)
                for (int dx = -s.w; dx <= s.w; ++dx) {
                    int contact = 0;
                    bool ok     = true;
                    for (auto& p : sh.px) {
                        int x = p.x + dx, y = p.y + dy;
                        if (x < 0 || y < 0 || x >= s.w || y >= s.h || occ[y * s.w + x] >= 0) {
                            ok = false;
                            break;
                        }
                        for (int d = 0; d < 4; ++d) {
                            int nx = x + kDx[d], ny = y + kDy[d];
                            if (nx < 0 || ny < 0 || nx >= s.w || ny >= s.h) continue;
                            int o = occ[ny * s.w + nx];
                            if (o >= 0 && matches(b.target, in.props[o])) ++contact;
                        }
                    }
                    if (!ok || !contact) continue;
                    if (contact > best) best = contact, bx = dx, by = dy, ties = 0;
                    else if (contact == best) ++ties;
                }
            if (best && !ties && (bx || by)) {
                for (auto& p : sh.px) p.x += bx, p.y += by;
                moved = true;
            }
            for (auto& p : sh.px)
                if (p.x >= 0 && p.y >= 0 && p.x < s.w && p.y < s.h) occ[p.y * s.w + p.x] = i;
        }
        return moved ? 1 : 0;
    }
    if (b.kind == kFallTo) {
        std::vector<int> occ(s.w * s.h, -1);
        for (int i : in.vis)
            for (auto& p : s.shapes[i].px)
                if (p.x >= 0 && p.y >= 0 && p.x < s.w && p.y < s.h) occ[p.y * s.w + p.x] = i;
        bool moved = false;
        for (int i : sel) {
            const auto& g = in.geo[i];
            int bestD = 1 << 30, dir = -1;
            for (int t : in.vis) {
                if (t == i || !matches(b.target, in.props[t])) continue;
                const auto& o = in.geo[t];
                bool rows = g.y0 <= o.y1 && o.y0 <= g.y1, cols = g.x0 <= o.x1 && o.x0 <= g.x1;
                int d = 1 << 30, dd = -1;
                if (rows && o.x0 > g.x1) d = o.x0 - g.x1, dd = 1;
                else if (rows && o.x1 < g.x0) d = g.x0 - o.x1, dd = 3;
                else if (cols && o.y0 > g.y1) d = o.y0 - g.y1, dd = 2;
                else if (cols && o.y1 < g.y0) d = g.y0 - o.y1, dd = 0;
                    if (dd >= 0 && d < bestD) bestD = d, dir = dd;
            }
            if (dir < 0) continue;
            if (b.i1) dir = (dir + 2) % 4;
            Shape& sh = s.shapes[i];
            for (auto& p : sh.px)
                if (p.x >= 0 && p.y >= 0 && p.x < s.w && p.y < s.h && occ[p.y * s.w + p.x] == i) occ[p.y * s.w + p.x] = -1;
            int k = 0;
            for (;; ++k) {
                bool ok = true;
                for (auto& p : sh.px) {
                    int x = p.x + kDx[dir] * (k + 1), y = p.y + kDy[dir] * (k + 1);
                    if (x < 0 || y < 0 || x >= s.w || y >= s.h || occ[y * s.w + x] >= 0) {
                        ok = false;
                        break;
                    }
                }
                if (!ok) break;
            }
            for (auto& p : sh.px) p.x += kDx[dir] * k, p.y += kDy[dir] * k;
            if (k) moved = true;
            for (auto& p : sh.px)
                if (p.x >= 0 && p.y >= 0 && p.x < s.w && p.y < s.h) occ[p.y * s.w + p.x] = i;
        }
        return moved ? 1 : 0;
    }
    if (b.kind == kFall) {
        int dx = kDx[b.i0], dy = kDy[b.i0];
        std::vector<int> order = sel;
        std::sort(order.begin(), order.end(), [&](int p, int q) {
            int kp = dx * in.geo[p].x1 + dy * in.geo[p].y1 - (dx < 0 ? dx * (in.geo[p].x0 - in.geo[p].x1) : 0) - (dy < 0 ? dy * (in.geo[p].y0 - in.geo[p].y1) : 0);
            int kq = dx * in.geo[q].x1 + dy * in.geo[q].y1 - (dx < 0 ? dx * (in.geo[q].x0 - in.geo[q].x1) : 0) - (dy < 0 ? dy * (in.geo[q].y0 - in.geo[q].y1) : 0);
            return kp > kq;
        });
        std::vector<int> occ(s.w * s.h, -1);
        for (int i : in.vis)
            for (auto& p : s.shapes[i].px)
                if (p.x >= 0 && p.y >= 0 && p.x < s.w && p.y < s.h) occ[p.y * s.w + p.x] = i;
        bool moved = false;
        for (int i : order) {
            Shape& sh = s.shapes[i];
            for (auto& p : sh.px)
                if (p.x >= 0 && p.y >= 0 && p.x < s.w && p.y < s.h && occ[p.y * s.w + p.x] == i) occ[p.y * s.w + p.x] = -1;
            int k = 0;
            for (;; ++k) {
                bool ok = true;
                for (auto& p : sh.px) {
                    int x = p.x + dx * (k + 1), y = p.y + dy * (k + 1);
                    if (x < 0 || y < 0 || x >= s.w || y >= s.h || (!b.i1 && occ[y * s.w + x] >= 0)) {
                        ok = false;
                        break;
                    }
                }
                if (!ok) break;
            }
            for (auto& p : sh.px) p.x += dx * k, p.y += dy * k;
            if (k) moved = true;
            for (auto& p : sh.px)
                if (p.x >= 0 && p.y >= 0 && p.x < s.w && p.y < s.h) occ[p.y * s.w + p.x] = i;
        }
        return moved ? 1 : 0;
    }
    std::vector<std::vector<Px>> adds;
    std::vector<std::vector<Px>> addsUnder;
    for (int i : sel) {
        Shape& sh = s.shapes[i];
        switch (b.kind) {
        case kPaint: {
            auto c = resolve(b.a, in, i);
            if (!c || *c < 0 || *c > 9) return -1;
            for (auto& p : sh.px) p.c = *c;
            break;
        }
        case kHide: sh.visible = false; break;
        case kFront: sh.z = topZ(s); break;
        case kMove:
        case kCopy: {
            auto dx = resolve(b.a, in, i), dy = resolve(b.b, in, i);
            if (!dx || !dy || std::abs(*dx) > 30 || std::abs(*dy) > 30) return -1;
            std::vector<Px> px = sh.px;
            for (auto& p : px) p.x += *dx, p.y += *dy;
            if (b.kind == kMove) sh.px = std::move(px);
            else adds.push_back(std::move(px));
            break;
        }
        case kPlace: {
            auto v = resolve(b.a, in, i);
            if (!v || std::abs(*v) > 60) return -1;
            const auto& g = in.geo[i];
            int dx = 0, dy = 0;
            if (b.i0 == 0) dx = *v - g.x0;
            else if (b.i0 == 1) dx = *v - g.x1;
            else if (b.i0 == 2) dy = *v - g.y0;
            else dy = *v - g.y1;
            for (auto& p : sh.px) p.x += dx, p.y += dy;
            break;
        }
        case kStamp: {
            const auto& g = in.geo[i];
            std::vector<Px> px;
            for (auto& q : b.patch) {
                int x = g.x0 + q[0], y = g.y0 + q[1];
                if (x >= 0 && y >= 0 && x < s.w && y < s.h) px.push_back({ x, y, q[2] });
            }
            adds.push_back(std::move(px));
            break;
        }
        case kXform:
            if (b.i1 == 11) {
                const auto& g = in.geo[i];
                xformShape(sh, b.i0);
                auto ng = geom(sh);
                int dx2 = (g.x0 + g.x1) - (ng.x0 + ng.x1), dy2 = (g.y0 + g.y1) - (ng.y0 + ng.y1);
                if (dx2 % 2 || dy2 % 2) return -1;
                for (auto& q : sh.px) q.x += dx2 / 2, q.y += dy2 / 2;
                break;
            }
            if (b.i1 && !pivotOf(sh, b.i1 - 1)) break;
            xformShape(sh, b.i0, b.i1);
            break;
        case kRay: {
            auto c = resolve(b.a, in, i);
            if (!c || *c < 0 || *c > 9) return -1;
            std::set<int> own;
            for (auto& p : sh.px) own.insert(p.y * s.w + p.x);
            std::vector<Px> ray;
            std::set<int> got;
            for (int d = 0; d < 8; ++d) {
                if (!(b.i0 & (1 << d))) continue;
                for (auto& p : sh.px) {
                    int x = p.x + kDx[d], y = p.y + kDy[d];
                    if (x >= 0 && y >= 0 && x < s.w && y < s.h && own.count(y * s.w + x)) continue;
                    while (x >= 0 && y >= 0 && x < s.w && y < s.h) {
                        int o = in.own[y * s.w + x];
                        if (o >= 0 && o != i) {
                            if (!b.i1) break;
                        } else if (o < 0 && got.insert(y * s.w + x).second) {
                            ray.push_back({ x, y, *c });
                        }
                        x += kDx[d], y += kDy[d];
                    }
                }
            }
            adds.push_back(std::move(ray));
            break;
        }
        case kOutline: {
            auto c = resolve(b.a, in, i);
            if (!c || *c < 0 || *c > 9) return -1;
            std::set<int> own, got;
            for (auto& p : sh.px) own.insert(p.y * s.w + p.x);
            std::vector<Px> ring;
            for (auto& p : sh.px) {
                for (int d = 0; d < (b.i0 ? 8 : 4); ++d) {
                    int x = p.x + kDx[d], y = p.y + kDy[d];
                    if (x < 0 || y < 0 || x >= s.w || y >= s.h || own.count(y * s.w + x) || in.own[y * s.w + x] >= 0) continue;
                    if (got.insert(y * s.w + x).second) ring.push_back({ x, y, *c });
                }
            }
            addsUnder.push_back(std::move(ring));
            break;
        }
        case kFillHoles: {
            auto c = resolve(b.a, in, i);
            if (!c || *c < 0 || *c > 9) return -1;
            std::vector<Px> fill;
            for (auto [x, y] : holeCells(sh, nullptr))
                if (x >= 0 && y >= 0 && x < s.w && y < s.h && in.own[y * s.w + x] < 0) fill.push_back({ x, y, *c });
            adds.push_back(std::move(fill));
            break;
        }
        case kCopyTo: {
            for (int t : in.vis) {
                if (t == i || !matches(b.target, in.props[t])) continue;
                const Shape& ts = s.shapes[t];
                std::optional<std::pair<int, int>> off;
                const Px& tp = ts.px.front();
                for (auto& q : sh.px) {
                    if (q.c != tp.c) continue;
                    int dx = tp.x - q.x, dy = tp.y - q.y;
                    std::map<std::pair<int, int>, int> cells;
                    for (auto& r : sh.px) cells[{ r.x + dx, r.y + dy }] = r.c;
                    bool ok = true;
                    for (auto& r : ts.px) {
                        auto it = cells.find({ r.x, r.y });
                        if (it == cells.end() || it->second != r.c) {
                            ok = false;
                            break;
                        }
                    }
                    if (ok) {
                        off = std::make_pair(dx, dy);
                        break;
                    }
                }
                if (!off) {
                    const auto& gs = in.geo[i];
                    const auto& gt = in.geo[t];
                    int ddx = (gt.x0 + gt.x1) - (gs.x0 + gs.x1), ddy = (gt.y0 + gt.y1) - (gs.y0 + gs.y1);
                    if (ddx % 2 || ddy % 2) continue;
                    off = std::make_pair(ddx / 2, ddy / 2);
                }
                std::vector<Px> px = sh.px;
                for (auto& p : px) p.x += off->first, p.y += off->second;
                adds.push_back(std::move(px));
            }
            break;
        }
        default: return -1;
        }
    }
    for (auto& a : addsUnder) addShape(s, std::move(a), true);
    for (auto& a : adds) addShape(s, std::move(a));
    return 1;
}

} // namespace

namespace {

struct Bits
{
    std::vector<uint64_t> w;
    explicit Bits(size_t n = 0)
        : w((n + 63) / 64, 0)
    {
    }
    void set(size_t i) { w[i >> 6] |= 1ull << (i & 63); }
    size_t count() const
    {
        size_t c = 0;
        for (auto x : w) c += std::popcount(x);
        return c;
    }
    size_t orCount(const Bits& o) const
    {
        size_t c = 0;
        for (size_t k = 0; k < w.size(); ++k) c += std::popcount(w[k] | o.w[k]);
        return c;
    }
};

bool categorical(int p) { return p == pColor || p == pTouch || p == pShape || p == pSymm; }

std::vector<Selector> bongard(const std::vector<const Props*>& in, const std::vector<const Props*>& out, int limit)
{
    std::vector<Selector> res;
    if (in.empty()) return res;
    if (out.empty()) {
        res.push_back({});
        return res;
    }
    struct T
    {
        Term t;
        double c;
        Bits ex;
    };
    std::vector<T> terms;
    auto addTerm = [&](Term t) {
        if (isPosProp(t.prop) && std::abs(t.val) > 2) return;
        T x { t, termCost(t), Bits(out.size()) };
        bool any = false;
        Selector one { { t } };
        for (size_t j = 0; j < out.size(); ++j)
            if (!matches(one, *out[j])) x.ex.set(j), any = true;
        if (any) terms.push_back(std::move(x));
    };
    for (int p = 0; p < pCount; ++p) {
        std::set<int> vals;
        int mn = 1 << 30, mx = -(1 << 30);
        for (auto* q : in) {
            int v = (*q)[p];
            vals.insert(v);
            mn = std::min(mn, v), mx = std::max(mx, v);
        }
        if (vals.size() == 1) addTerm({ p, opEq, *vals.begin() });
        if (!categorical(p)) {
            addTerm({ p, opLe, mx });
            addTerm({ p, opGe, mn });
        }
        if (p != pShape) {
            std::set<int> ov;
            for (auto* q : out) ov.insert((*q)[p]);
            if (ov.size() == 1 && !vals.count(*ov.begin())) addTerm({ p, opNe, *ov.begin() });
        }
    }
    std::vector<std::pair<double, Selector>> cands;
    size_t n = out.size();
    for (auto& t : terms)
        if (t.ex.count() == n) cands.push_back({ t.c, Selector { { t.t } } });
    std::stable_sort(terms.begin(), terms.end(), [](const T& a, const T& b) { return a.c < b.c; });
    for (size_t i = 0; i < terms.size(); ++i) {
        if (terms[i].ex.count() == n) continue;
        for (size_t j = i + 1; j < terms.size(); ++j) {
            if (terms[j].ex.count() == n || terms[i].t.prop == terms[j].t.prop) continue;
            if (terms[i].ex.orCount(terms[j].ex) == n) cands.push_back({ terms[i].c + terms[j].c, Selector { { terms[i].t, terms[j].t } } });
        }
    }
    std::stable_sort(cands.begin(), cands.end(), [](auto& a, auto& b) { return a.first < b.first; });
    for (auto& [c, s] : cands) {
        if (static_cast<int>(res.size()) >= limit) break;
        res.push_back(s);
    }
    return res;
}

struct Ctx
{
    const std::vector<Grid>& T;
    const std::vector<Scene>& S;
    const std::vector<SceneInfo>& I;
    std::vector<std::vector<char>> correct;
    std::vector<char> same;
};

Ctx makeCtx(const std::vector<Grid>& T, const std::vector<Scene>& S, const std::vector<SceneInfo>& I)
{
    Ctx c { T, S, I, {}, {} };
    for (size_t p = 0; p < S.size(); ++p) {
        bool same = H(T[p]) == S[p].h && W(T[p]) == S[p].w;
        c.same.push_back(same);
        std::vector<char> ok(S[p].shapes.size(), 0);
        if (same) {
            for (int i : I[p].vis) {
                bool good = true, seen = false;
                for (auto& q : S[p].shapes[i].px) {
                    if (q.x < 0 || q.y < 0 || q.x >= S[p].w || q.y >= S[p].h || I[p].own[q.y * S[p].w + q.x] != i) continue;
                    seen = true;
                    if (T[p][q.y][q.x] != q.c) {
                        good = false;
                        break;
                    }
                }
                ok[i] = good && seen;
            }
        }
        c.correct.push_back(std::move(ok));
    }
    return c;
}

struct Ev
{
    int pair, shape, v;
};

using Item = std::pair<int, int>;

std::vector<const Props*> propsOf(const Ctx& c, const std::vector<Item>& items)
{
    std::vector<const Props*> r;
    for (auto [p, i] : items) r.push_back(&c.I[p].props[i]);
    return r;
}

std::vector<Item> correctExcept(const Ctx& c, const std::set<Item>& ex)
{
    std::vector<Item> r;
    for (size_t p = 0; p < c.S.size(); ++p)
        for (int i : c.I[p].vis)
            if (c.correct[p][i] && !ex.count({ static_cast<int>(p), i })) r.push_back({ static_cast<int>(p), i });
    return r;
}

std::vector<Item> visibleExcept(const Ctx& c, const std::set<Item>& ex)
{
    std::vector<Item> r;
    for (size_t p = 0; p < c.S.size(); ++p)
        for (int i : c.I[p].vis)
            if (!ex.count({ static_cast<int>(p), i })) r.push_back({ static_cast<int>(p), i });
    return r;
}

bool valOk(const Ctx& c, const std::vector<Ev>& evs, const Val& v)
{
    for (auto& e : evs) {
        auto r = resolve(v, c.I[e.pair], e.shape);
        if (!r || *r != e.v) return false;
    }
    return true;
}

const std::vector<int>& numProps()
{
    static const std::vector<int> v { pWidth, pHeight, pArea, pLeft, pTop, pRight, pBottom, pHoles, pColors };
    return v;
}

std::vector<Val> valueSources(const Ctx& c, const std::vector<Ev>& evs, bool color, int limit)
{
    std::vector<std::pair<double, Val>> r;
    auto add = [&](Val v) {
        if (valOk(c, evs, v)) r.push_back({ valCost(v, color), v });
    };
    bool allSame = std::all_of(evs.begin(), evs.end(), [&](const Ev& e) { return e.v == evs[0].v; });
    if (allSame) {
        Val v;
        v.lit = evs[0].v;
        r.push_back({ valCost(v, color), v });
    }
    std::vector<int> selfProps = color ? std::vector<int> { pTouch } : numProps();
    for (int p : selfProps) {
        for (int ng = 0; ng < (color ? 1 : 2); ++ng) {
            for (int ad = (color ? 0 : -1); ad <= (color ? 0 : 1); ++ad) {
                Val v;
                v.kind = vSelf, v.prop = p, v.neg = ng, v.add = ad;
                add(v);
            }
        }
    }
    for (int k = color ? 2 : 0; k < (color ? 4 : 2); ++k) {
        Val v;
        v.kind = vScene, v.prop = k;
        add(v);
    }
    std::vector<int> refProps = color ? std::vector<int> { pColor } : numProps();
    std::set<Item> evSet;
    for (auto& e : evs) evSet.insert({ e.pair, e.shape });
    for (int p : refProps) {
        std::map<int, int> need;
        bool constant = true;
        for (auto& e : evs) {
            auto it = need.find(e.pair);
            if (it == need.end()) need[e.pair] = e.v;
            else if (it->second != e.v) constant = false;
        }
        if (!constant || allSame) continue;
        std::vector<Item> inItems, outItems;
        bool every = true;
        for (auto [pr, v] : need) {
            int cnt = 0;
            for (int i : c.I[pr].vis) {
                if (evSet.count({ pr, i })) continue;
                if (c.I[pr].props[i][p] == v) inItems.push_back({ pr, i }), ++cnt;
                else outItems.push_back({ pr, i });
            }
            if (!cnt) every = false;
        }
        if (!every) continue;
        for (auto& e : evs) outItems.push_back({ e.pair, e.shape });
        for (auto& s : bongard(propsOf(c, inItems), propsOf(c, outItems), 3)) {
            Val v;
            v.kind = vOther, v.prop = p, v.sel = s;
            add(v);
        }
    }
    static const std::vector<int> joins { jRows, jCols, jNear, pShape, pColor, pArea, pHoles, pTop, pLeft };
    for (int j : joins) {
        for (int p : refProps) {
            if (j == p) continue;
            Val v;
            v.kind = vJoin, v.prop = p, v.join = j;
            if (valOk(c, evs, v)) {
                r.push_back({ valCost(v, color), v });
                continue;
            }
            std::vector<Item> inItems, outItems;
            bool every = true;
            for (auto& e : evs) {
                const SceneInfo& in = c.I[e.pair];
                int cnt = 0;
                for (int i : in.vis) {
                    if (i == e.shape) continue;
                    bool jn = j == jNear || joined(in, e.shape, i, j);
                    if (!jn) continue;
                    if (in.props[i][p] == e.v) inItems.push_back({ e.pair, i }), ++cnt;
                    else outItems.push_back({ e.pair, i });
                }
                if (!cnt) {
                    every = false;
                    break;
                }
            }
            if (!every || inItems.empty()) continue;
            for (auto& s : bongard(propsOf(c, inItems), propsOf(c, outItems), 2)) {
                v.sel = s;
                add(v);
            }
        }
    }
    std::stable_sort(r.begin(), r.end(), [](auto& a, auto& b) { return a.first < b.first; });
    std::vector<Val> out;
    for (auto& [cost, v] : r) {
        if (static_cast<int>(out.size()) >= limit) break;
        if (std::find(out.begin(), out.end(), v) == out.end()) out.push_back(v);
    }
    return out;
}

void emitGroup(const Ctx& c, const std::vector<Ev>& evs, const std::vector<Item>& outItems, Block proto, bool color, std::vector<Block>& out, int selLimit = 3, int valLimit = 3)
{
    if (evs.empty()) return;
    std::vector<Item> inItems;
    for (auto& e : evs) inItems.push_back({ e.pair, e.shape });
    auto sels = bongard(propsOf(c, inItems), propsOf(c, outItems), selLimit);
    auto vals = valueSources(c, evs, color, valLimit);
    for (auto& s : sels) {
        for (auto& v : vals) {
            Block b = proto;
            b.sel   = s;
            b.a     = v;
            out.push_back(b);
        }
    }
    if (!vals.empty() && vals[0].kind == vLit) return;
    std::map<int, std::vector<Ev>> byV;
    for (auto& e : evs) byV[e.v].push_back(e);
    if (byV.size() < 2 || byV.size() > 6) return;
    for (auto& [v, g] : byV) {
        std::vector<Item> gi, go = outItems;
        for (auto& e : g) gi.push_back({ e.pair, e.shape });
        for (auto& e : evs)
            if (e.v != v) go.push_back({ e.pair, e.shape });
        for (auto& s : bongard(propsOf(c, gi), propsOf(c, go), 2)) {
            Block b = proto;
            b.sel   = s;
            b.a     = Val {};
            b.a.lit = v;
            out.push_back(b);
        }
    }
}

std::set<Item> keysOf(const std::vector<Ev>& evs)
{
    std::set<Item> s;
    for (auto& e : evs) s.insert({ e.pair, e.shape });
    return s;
}

template <class F>
void forVisiblePx(const Ctx& c, int p, int i, F f)
{
    const Scene& s = c.S[p];
    for (auto& q : s.shapes[i].px) {
        if (q.x < 0 || q.y < 0 || q.x >= s.w || q.y >= s.h || c.I[p].own[q.y * s.w + q.x] != i) continue;
        f(q);
    }
}

void mRepaint(const Ctx& c, std::vector<Block>& out)
{
    std::vector<Ev> evs;
    for (size_t p = 0; p < c.S.size(); ++p) {
        if (!c.same[p]) continue;
        for (int i : c.I[p].vis) {
            std::set<int> cols, own;
            forVisiblePx(c, static_cast<int>(p), i, [&](const Px& q) { cols.insert(c.T[p][q.y][q.x]), own.insert(q.c); });
            if (cols.size() != 1) continue;
            int t = *cols.begin();
            if (t == c.S[p].bg || (own.size() == 1 && *own.begin() == t)) continue;
            evs.push_back({ static_cast<int>(p), i, t });
        }
    }
    Block b;
    b.kind = kPaint;
    auto outItems = correctExcept(c, keysOf(evs));
    emitGroup(c, evs, outItems, b, true, out);
    if (evs.empty() || !std::all_of(evs.begin(), evs.end(), [&](const Ev& e) { return e.v == evs[0].v; })) return;
    std::vector<Item> changed;
    for (auto [p, i] : outItems)
        if (c.I[p].props[i][pColor] != evs[0].v) changed.push_back({ p, i });
    if (changed.size() < outItems.size()) emitGroup(c, evs, changed, b, true, out, 2, 1);
}

void mHide(const Ctx& c, std::vector<Block>& out)
{
    std::vector<Ev> evs;
    for (size_t p = 0; p < c.S.size(); ++p) {
        if (!c.same[p]) continue;
        for (int i : c.I[p].vis) {
            bool any = false, hit = false;
            forVisiblePx(c, static_cast<int>(p), i, [&](const Px& q) { any = true, hit = hit || c.T[p][q.y][q.x] == q.c; });
            if (any && !hit) evs.push_back({ static_cast<int>(p), i, 0 });
        }
    }
    if (evs.empty()) return;
    std::vector<Item> inItems;
    for (auto& e : evs) inItems.push_back({ e.pair, e.shape });
    for (auto& s : bongard(propsOf(c, inItems), propsOf(c, correctExcept(c, keysOf(evs))), 4)) {
        Block b;
        b.kind = kHide;
        b.sel  = s;
        out.push_back(b);
    }
}

void mFront(const Ctx& c, std::vector<Block>& out)
{
    std::vector<Item> inItems;
    for (size_t p = 0; p < c.S.size(); ++p) {
        if (!c.same[p]) continue;
        const Scene& s = c.S[p];
        for (int i : c.I[p].vis) {
            int fix = 0, bad = 0;
            for (auto& q : s.shapes[i].px) {
                if (q.x < 0 || q.y < 0 || q.x >= s.w || q.y >= s.h) continue;
                int o = c.I[p].own[q.y * s.w + q.x];
                if (o == i) continue;
                if (c.T[p][q.y][q.x] == q.c) ++fix;
                else ++bad;
            }
            if (fix > 0 && bad == 0) inItems.push_back({ static_cast<int>(p), i });
        }
    }
    if (inItems.empty()) return;
    std::set<Item> ex(inItems.begin(), inItems.end());
    for (auto& s : bongard(propsOf(c, inItems), propsOf(c, visibleExcept(c, ex)), 3)) {
        Block b;
        b.kind = kFront;
        b.sel  = s;
        out.push_back(b);
    }
}

struct MoveEv
{
    int pair, shape;
    std::vector<std::pair<int, int>> offs;
};

std::vector<std::pair<int, int>> fittingOffsets(const Ctx& c, int p, int i, bool needFix)
{
    const Scene& s = c.S[p];
    const Grid& T  = c.T[p];
    const Grid& P  = c.I[p].grid;
    const auto& px = s.shapes[i].px;
    std::vector<std::pair<int, int>> r;
    const auto& g = c.I[p].geo[i];
    for (int dy = -g.y1; dy < s.h - g.y0; ++dy) {
        for (int dx = -g.x1; dx < s.w - g.x0; ++dx) {
            if (!dx && !dy) continue;
            bool ok = true, fix = false;
            for (auto& q : px) {
                int x = q.x + dx, y = q.y + dy;
                if (x < 0 || y < 0 || x >= s.w || y >= s.h || T[y][x] != q.c) {
                    ok = false;
                    break;
                }
                if (P[y][x] != T[y][x]) fix = true;
            }
            if (ok && (fix || !needFix)) r.push_back({ dx, dy });
        }
    }
    std::sort(r.begin(), r.end(), [](auto& a, auto& b) { return std::abs(a.first) + std::abs(a.second) < std::abs(b.first) + std::abs(b.second); });
    if (r.size() > 40) r.resize(40);
    return r;
}

std::vector<Val> axisSources(const Ctx& c, const std::vector<MoveEv>& evs, bool xAxis)
{
    std::vector<Val> r;
    std::set<int> lits;
    for (auto& o : evs[0].offs) lits.insert(xAxis ? o.first : o.second);
    for (int l : lits) {
        Val v;
        v.lit = l;
        r.push_back(v);
        if (r.size() >= 6) break;
    }
    for (int p : { pWidth, pHeight, pArea }) {
        for (int ng = 0; ng < 2; ++ng) {
            for (int ad = -1; ad <= 1; ++ad) {
                Val v;
                v.kind = vSelf, v.prop = p, v.neg = ng, v.add = ad;
                auto val = resolve(v, c.I[evs[0].pair], evs[0].shape);
                if (val && lits.count(*val)) r.push_back(v);
            }
        }
    }
    return r;
}

void emitMoves(const Ctx& c, const std::vector<MoveEv>& evs, bool copy, std::vector<Block>& out)
{
    if (evs.empty()) return;
    std::set<Item> keys;
    std::vector<Item> inItems;
    for (auto& e : evs) keys.insert({ e.pair, e.shape }), inItems.push_back({ e.pair, e.shape });
    auto sels = bongard(propsOf(c, inItems), propsOf(c, correctExcept(c, keys)), 3);
    if (sels.empty()) return;
    auto xs     = axisSources(c, evs, true);
    auto ys     = axisSources(c, evs, false);
    int emitted = 0;
    for (auto& vx : xs) {
        for (auto& vy : ys) {
            if (emitted >= 4) break;
            bool ok = true;
            for (auto& e : evs) {
                auto rx = resolve(vx, c.I[e.pair], e.shape), ry = resolve(vy, c.I[e.pair], e.shape);
                if (!rx || !ry || std::find(e.offs.begin(), e.offs.end(), std::make_pair(*rx, *ry)) == e.offs.end()) {
                    ok = false;
                    break;
                }
            }
            if (!ok) continue;
            for (auto& s : sels) {
                Block b;
                b.kind = copy ? kCopy : kMove;
                b.sel  = s;
                b.a = vx, b.b = vy;
                out.push_back(b);
            }
            ++emitted;
        }
    }
    if (copy) return;
    std::set<Item> targets;
    for (auto& e : evs) {
        const Scene& s = c.S[e.pair];
        for (auto [dx, dy] : e.offs) {
            std::set<int> touch;
            for (auto& q : s.shapes[e.shape].px)
                for (int d = 0; d < 4; ++d) {
                    int x = q.x + dx + kDx[d], y = q.y + dy + kDy[d];
                    if (x < 0 || y < 0 || x >= s.w || y >= s.h) continue;
                    int o = c.I[e.pair].own[y * s.w + x];
                    if (o >= 0 && o != e.shape && !keys.count({ e.pair, o })) touch.insert(o);
                }
            for (int o : touch) targets.insert({ e.pair, o });
            if (!touch.empty()) break;
        }
    }
    std::set<Item> away;
    for (auto& e : evs) {
        const Scene& s = c.S[e.pair];
        for (auto& q : s.shapes[e.shape].px)
            for (int d = 0; d < 4; ++d) {
                int x = q.x + kDx[d], y = q.y + kDy[d];
                if (x < 0 || y < 0 || x >= s.w || y >= s.h) continue;
                int o = c.I[e.pair].own[y * s.w + x];
                if (o >= 0 && o != e.shape && !keys.count({ e.pair, o })) away.insert({ e.pair, o });
            }
    }
    if (!away.empty()) {
        std::set<Item> both = away;
        both.insert(keys.begin(), keys.end());
        std::vector<Item> ai(away.begin(), away.end());
        for (auto& ts : bongard(propsOf(c, ai), propsOf(c, visibleExcept(c, both)), 2))
            for (auto& s : sels) {
                Block b;
                b.kind   = kFallTo;
                b.sel    = s;
                b.target = ts;
                b.i1     = 1;
                out.push_back(b);
            }
    }
    if (!targets.empty()) {
        std::set<Item> both = targets;
        both.insert(keys.begin(), keys.end());
        std::vector<Item> ti(targets.begin(), targets.end());
        for (auto& ts : bongard(propsOf(c, ti), propsOf(c, visibleExcept(c, both)), 2))
            for (auto& s : sels) {
                Block b;
                b.kind   = kFallTo;
                b.sel    = s;
                b.target = ts;
                out.push_back(b);
                b.kind = kFit;
                out.push_back(b);
            }
    }
    for (int d = 0; d < 8; ++d) {
        bool ok = true;
        for (auto& e : evs) {
            bool any = false;
            for (auto [dx, dy] : e.offs) {
                int k = kDx[d] ? dx / kDx[d] : dy / kDy[d];
                if (k > 0 && dx == k * kDx[d] && dy == k * kDy[d]) any = true;
            }
            if (!any) {
                ok = false;
                break;
            }
        }
        if (!ok) continue;
        for (auto& s : sels) {
            for (int mode = 0; mode < 2; ++mode) {
                Block b;
                b.kind = kFall;
                b.sel  = s;
                b.i0 = d, b.i1 = mode;
                out.push_back(b);
            }
        }
    }
    for (int edge = 0; edge < 4; ++edge) {
        std::vector<Ev> pe;
        bool ok = true;
        for (auto& e : evs) {
            std::set<int> vals;
            const auto& g = c.I[e.pair].geo[e.shape];
            for (auto [dx, dy] : e.offs) {
                if ((edge < 2 && dy) || (edge >= 2 && dx)) continue;
                vals.insert(edge == 0 ? g.x0 + dx : edge == 1 ? g.x1 + dx : edge == 2 ? g.y0 + dy : g.y1 + dy);
            }
            if (vals.size() != 1) {
                ok = false;
                break;
            }
            pe.push_back({ e.pair, e.shape, *vals.begin() });
        }
        if (!ok) continue;
        Block proto;
        proto.kind = kPlace;
        proto.i0   = edge;
        std::vector<Block> tmp;
        emitGroup(c, pe, correctExcept(c, keys), proto, false, tmp, 2, 4);
        for (auto& b : tmp)
            if (b.a.kind != vLit || evs.size() == 1) out.push_back(b);
    }
}

void mMove(const Ctx& c, std::vector<Block>& out)
{
    std::vector<MoveEv> moves, copies;
    for (size_t p = 0; p < c.S.size(); ++p) {
        if (!c.same[p]) continue;
        for (int i : c.I[p].vis) {
            if (c.I[p].props[i][pArea] > 300) continue;
            auto offs = fittingOffsets(c, static_cast<int>(p), i, true);
            if (offs.empty()) continue;
            (c.correct[p][i] ? copies : moves).push_back({ static_cast<int>(p), i, std::move(offs) });
        }
    }
    emitMoves(c, moves, false, out);
    emitMoves(c, copies, true, out);
}

bool samePx(const std::vector<Px>& a, const std::vector<Px>& b)
{
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].x != b[i].x || a[i].y != b[i].y || a[i].c != b[i].c) return false;
    return true;
}

void mXform(const Ctx& c, std::vector<Block>& out)
{
  for (int pivot = 0; pivot < 12; ++pivot) {
    std::map<int, std::vector<Item>> byT;
    for (size_t p = 0; p < c.S.size(); ++p) {
        if (!c.same[p]) continue;
        for (int i : c.I[p].vis) {
            if (c.correct[p][i]) continue;
            if (pivot && pivot < 11 && !pivotOf(c.S[p].shapes[i], pivot - 1)) continue;
            for (int t = 1; t < 8; ++t) {
                Shape sh = c.S[p].shapes[i];
                if (!centerXform(sh, t, pivot)) continue;
                bool ok = true;
                for (auto& q : sh.px)
                    if (q.x < 0 || q.y < 0 || q.x >= c.S[p].w || q.y >= c.S[p].h || c.T[p][q.y][q.x] != q.c) {
                        ok = false;
                        break;
                    }
                if (ok) byT[t].push_back({ static_cast<int>(p), i });
            }
        }
    }
    for (auto& [t, items] : byT) {
        std::set<Item> ex(items.begin(), items.end());
        std::vector<Item> outItems;
        for (auto [p, i] : correctExcept(c, ex)) {
            Shape sh = c.S[p].shapes[i];
            if (pivot && pivot < 11 && !pivotOf(sh, pivot - 1)) continue;
            if (!centerXform(sh, t, pivot)) continue;
            if (!samePx(sh.px, c.S[p].shapes[i].px)) outItems.push_back({ p, i });
        }
        for (auto& s : bongard(propsOf(c, items), propsOf(c, outItems), 3)) {
            Block b;
            b.kind = kXform;
            b.sel  = s;
            b.i0   = t;
            b.i1   = pivot;
            out.push_back(b);
        }
    }
  }
}

std::vector<std::pair<int, int>> rayCells(const Scene& s, const SceneInfo& in, int i, int d, bool through)
{
    std::set<int> own, got;
    for (auto& p : s.shapes[i].px) own.insert(p.y * s.w + p.x);
    std::vector<std::pair<int, int>> r;
    for (auto& p : s.shapes[i].px) {
        int x = p.x + kDx[d], y = p.y + kDy[d];
        if (x >= 0 && y >= 0 && x < s.w && y < s.h && own.count(y * s.w + x)) continue;
        while (x >= 0 && y >= 0 && x < s.w && y < s.h) {
            int o = in.own[y * s.w + x];
            if (o >= 0 && o != i) {
                if (!through) break;
            } else if (o < 0 && got.insert(y * s.w + x).second) {
                r.push_back({ x, y });
            }
            x += kDx[d], y += kDy[d];
        }
    }
    return r;
}

void mRay(const Ctx& c, std::vector<Block>& out)
{
    for (int through = 0; through < 2; ++through) {
        std::map<int, std::vector<Ev>> byMask;
        std::set<Item> any;
        for (size_t p = 0; p < c.S.size(); ++p) {
            if (!c.same[p]) continue;
            for (int i : c.I[p].vis) {
                int mask = 0, col = -1;
                bool clash = false;
                for (int d = 0; d < 8; ++d) {
                    auto cells = rayCells(c.S[p], c.I[p], i, d, through);
                    if (cells.empty()) continue;
                    int t = c.T[p][cells[0].second][cells[0].first];
                    if (t == c.S[p].bg) continue;
                    bool ok = true;
                    for (auto [x, y] : cells)
                        if (c.T[p][y][x] != t) {
                            ok = false;
                            break;
                        }
                    if (!ok) continue;
                    if (col >= 0 && col != t) clash = true;
                    col = t;
                    mask |= 1 << d;
                }
                if (!mask || clash) continue;
                byMask[mask].push_back({ static_cast<int>(p), i, col });
                any.insert({ static_cast<int>(p), i });
            }
        }
        for (auto& [mask, evs] : byMask) {
            Block b;
            b.kind = kRay;
            b.i0   = mask;
            b.i1   = through;
            emitGroup(c, evs, correctExcept(c, any), b, true, out, 2, 2);
        }
    }
}

void mOutlineFill(const Ctx& c, std::vector<Block>& out)
{
    for (int mode = 0; mode < 3; ++mode) {
        std::vector<Ev> evs;
        for (size_t p = 0; p < c.S.size(); ++p) {
            if (!c.same[p]) continue;
            const Scene& s = c.S[p];
            for (int i : c.I[p].vis) {
                std::vector<std::pair<int, int>> cells;
                if (mode == 2) {
                    for (auto [x, y] : holeCells(s.shapes[i], nullptr))
                        if (x >= 0 && y >= 0 && x < s.w && y < s.h && c.I[p].own[y * s.w + x] < 0) cells.push_back({ x, y });
                } else {
                    std::set<int> own, got;
                    for (auto& q : s.shapes[i].px) own.insert(q.y * s.w + q.x);
                    for (auto& q : s.shapes[i].px)
                        for (int d = 0; d < (mode ? 8 : 4); ++d) {
                            int x = q.x + kDx[d], y = q.y + kDy[d];
                            if (x < 0 || y < 0 || x >= s.w || y >= s.h || own.count(y * s.w + x) || c.I[p].own[y * s.w + x] >= 0) continue;
                            if (got.insert(y * s.w + x).second) cells.push_back({ x, y });
                        }
                }
                if (cells.empty()) continue;
                int t   = c.T[p][cells[0].second][cells[0].first];
                bool ok = t != s.bg;
                for (auto [x, y] : cells) ok = ok && c.T[p][y][x] == t;
                if (ok) evs.push_back({ static_cast<int>(p), i, t });
            }
        }
        Block b;
        b.kind = mode == 2 ? kFillHoles : kOutline;
        b.i0   = mode == 1;
        emitGroup(c, evs, correctExcept(c, keysOf(evs)), b, true, out, 2, 2);
    }
}

void mBackground(const Ctx& c, std::vector<Block>& out)
{
    int want = -1;
    for (size_t p = 0; p < c.S.size(); ++p) {
        if (!c.same[p]) return;
        std::array<int, 10> n {};
        int tot = 0;
        for (int y = 0; y < c.S[p].h; ++y)
            for (int x = 0; x < c.S[p].w; ++x)
                if (c.I[p].own[y * c.S[p].w + x] < 0) ++n[c.T[p][y][x]], ++tot;
        int best = static_cast<int>(std::max_element(n.begin(), n.end()) - n.begin());
        if (best == c.S[p].bg || n[best] * 2 < tot) return;
        if (want >= 0 && want != best) return;
        want = best;
    }
    if (want < 0) return;
    Block b;
    b.kind = kBg;
    b.i0   = want;
    out.push_back(b);
}

void mCrop(const Ctx& c, std::vector<Block>& out)
{
    bool anyDiff = false;
    for (size_t p = 0; p < c.S.size(); ++p) {
        if (H(c.T[p]) > c.S[p].h || W(c.T[p]) > c.S[p].w) return;
        if (!c.same[p]) anyDiff = true;
    }
    if (!anyDiff) return;
    for (int pad = -1; pad <= 1; ++pad) {
        std::vector<Item> inItems, outItems;
        bool every = true;
        for (size_t p = 0; p < c.S.size(); ++p) {
            int cnt = 0;
            for (int i : c.I[p].vis) {
                const auto& pr = c.I[p].props[i];
                if (pr[pWidth] + 2 * pad == W(c.T[p]) && pr[pHeight] + 2 * pad == H(c.T[p])) inItems.push_back({ static_cast<int>(p), i }), ++cnt;
                else outItems.push_back({ static_cast<int>(p), i });
            }
            if (!cnt) every = false;
        }
        if (!every) continue;
        for (auto& s : bongard(propsOf(c, inItems), propsOf(c, outItems), 3)) {
            for (int hide = 0; hide < 2; ++hide) {
                Block b;
                b.kind = kCrop;
                b.sel  = s;
                b.i0 = pad, b.i1 = hide;
                out.push_back(b);
            }
        }
    }
    std::vector<Item> inItems, outItems;
    int pad = -100;
    for (size_t p = 0; p < c.S.size(); ++p) {
        const Grid& P = c.I[p].grid;
        int th = H(c.T[p]), tw = W(c.T[p]);
        int found = 0, fx = 0, fy = 0;
        for (int oy = 0; oy + th <= c.S[p].h && found < 2; ++oy)
            for (int ox = 0; ox + tw <= c.S[p].w && found < 2; ++ox) {
                bool ok = true;
                for (int y = 0; y < th && ok; ++y)
                    for (int x = 0; x < tw; ++x)
                        if (P[oy + y][ox + x] != c.T[p][y][x]) {
                            ok = false;
                            break;
                        }
                if (ok) ++found, fx = ox, fy = oy;
            }
        if (found != 1) return;
        int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1, cnt = 0;
        for (int i : c.I[p].vis) {
            const auto& g = c.I[p].geo[i];
            bool inside   = g.x0 >= fx && g.y0 >= fy && g.x1 < fx + tw && g.y1 < fy + th;
            bool outside  = g.x1 < fx || g.y1 < fy || g.x0 >= fx + tw || g.y0 >= fy + th;
            if (inside) {
                inItems.push_back({ static_cast<int>(p), i }), ++cnt;
                x0 = std::min(x0, g.x0), y0 = std::min(y0, g.y0), x1 = std::max(x1, g.x1), y1 = std::max(y1, g.y1);
            } else if (outside) {
                outItems.push_back({ static_cast<int>(p), i });
            }
        }
        if (!cnt) return;
        int l = x0 - fx, t = y0 - fy, r = fx + tw - 1 - x1, bt = fy + th - 1 - y1;
        if (l != t || l != r || l != bt) return;
        if (pad != -100 && pad != l) return;
        pad = l;
    }
    for (auto& s : bongard(propsOf(c, inItems), propsOf(c, outItems), 3)) {
        Block b;
        b.kind = kCrop;
        b.sel  = s;
        b.i0   = pad;
        out.push_back(b);
    }
}

void mConnect(const Ctx& c, std::vector<Block>& out)
{
    for (int mode = 0; mode < 6; ++mode) {
        int dirs = 1 + mode % 2, self = mode / 2;
        std::vector<Ev> evs;
        std::set<Item> part;
        for (size_t p = 0; p < c.S.size(); ++p) {
            if (!c.same[p]) continue;
            const Scene& s = c.S[p];
            for (int i : c.I[p].vis) {
                for (auto& q : s.shapes[i].px) {
                    for (int d = dirs == 1 ? 0 : 4; d < (dirs == 1 ? 4 : 8); ++d) {
                        int x = q.x + kDx[d], y = q.y + kDy[d];
                        std::vector<std::pair<int, int>> walk;
                        while (x >= 0 && y >= 0 && x < s.w && y < s.h && c.I[p].own[y * s.w + x] < 0) walk.push_back({ x, y }), x += kDx[d], y += kDy[d];
                        if (walk.empty() || x < 0 || y < 0 || x >= s.w || y >= s.h) continue;
                        int o = c.I[p].own[y * s.w + x];
                        if ((o == i && !self) || (o != i && self == 2)) continue;
                        int t   = c.T[p][walk[0].second][walk[0].first];
                        bool ok = t != s.bg;
                        for (auto [wx, wy] : walk) ok = ok && c.T[p][wy][wx] == t;
                        if (!ok) continue;
                        if (part.insert({ static_cast<int>(p), i }).second) evs.push_back({ static_cast<int>(p), i, t });
                        if (part.insert({ static_cast<int>(p), o }).second) evs.push_back({ static_cast<int>(p), o, t });
                    }
                }
            }
        }
        if (evs.empty()) continue;
        Block b;
        b.kind = kConnect;
        b.i0   = dirs;
        b.i1   = self;
        emitGroup(c, evs, visibleExcept(c, part), b, true, out, 3, 2);
    }
}

void mCopyTo(const Ctx& c, std::vector<Block>& out)
{
    std::vector<Item> tmpl, targ;
    for (size_t p = 0; p < c.S.size(); ++p) {
        if (!c.same[p]) continue;
        const Scene& s = c.S[p];
        for (int i : c.I[p].vis) {
            if (s.shapes[i].px.size() < 2 || s.shapes[i].px.size() > 100) continue;
            for (int t : c.I[p].vis) {
                if (t == i || s.shapes[t].px.size() >= s.shapes[i].px.size()) continue;
                const Px& tp = s.shapes[t].px.front();
                for (auto& q : s.shapes[i].px) {
                    if (q.c != tp.c) continue;
                    int dx = tp.x - q.x, dy = tp.y - q.y;
                    if (!dx && !dy) continue;
                    bool ok = true, fix = false;
                    std::set<std::pair<int, int>> cells;
                    for (auto& r : s.shapes[i].px) {
                        int x = r.x + dx, y = r.y + dy;
                        cells.insert({ x, y });
                        if (x < 0 || y < 0 || x >= s.w || y >= s.h || c.T[p][y][x] != r.c) {
                            ok = false;
                            break;
                        }
                        if (c.I[p].grid[y][x] != r.c) fix = true;
                    }
                    for (auto& r : s.shapes[t].px) ok = ok && cells.count({ r.x, r.y });
                    if (ok && fix) {
                        tmpl.push_back({ static_cast<int>(p), i });
                        targ.push_back({ static_cast<int>(p), t });
                        break;
                    }
                }
            }
        }
    }
    if (tmpl.empty()) return;
    std::set<Item> ts(tmpl.begin(), tmpl.end()), gs(targ.begin(), targ.end());
    std::vector<Item> ti(ts.begin(), ts.end()), gi(gs.begin(), gs.end());
    std::set<Item> both = ts;
    both.insert(gs.begin(), gs.end());
    auto tsel = bongard(propsOf(c, ti), propsOf(c, visibleExcept(c, ts)), 2);
    auto gsel = bongard(propsOf(c, gi), propsOf(c, visibleExcept(c, both)), 2);
    for (auto& a : tsel)
        for (auto& g : gsel) {
            Block b;
            b.kind   = kCopyTo;
            b.sel    = a;
            b.target = g;
            out.push_back(b);
        }
}

int gridErr(const Grid& a, const Grid& b)
{
    if (H(a) != H(b) || W(a) != W(b)) return std::max(H(a), H(b)) * std::max(W(a), W(b)) + 10;
    int e = 0;
    for (int y = 0; y < H(a); ++y)
        for (int x = 0; x < W(a); ++x) e += a[y][x] != b[y][x];
    return e;
}

uint64_t hashGrids(const std::vector<Grid>& gs)
{
    uint64_t h = 1469598103934665603ull;
    for (auto& g : gs) {
        h = (h ^ static_cast<uint64_t>(H(g) * 31 + W(g))) * 1099511628211ull;
        for (auto& r : g)
            for (int v : r) h = (h ^ static_cast<uint64_t>(v + 1)) * 1099511628211ull;
    }
    return h;
}

struct Node
{
    std::vector<Block> prog;
    std::vector<Scene> S;
    std::vector<Grid> P;
    std::vector<int> pairErr;
    int err     = 0;
    double cost = 0;
    double score() const { return err * 10.0 + cost; }
};

void evaluate(Node& n, const std::vector<Grid>& T)
{
    n.P.clear();
    n.pairErr.clear();
    n.err = 0;
    for (size_t p = 0; p < n.S.size(); ++p) {
        n.P.push_back(render(n.S[p]));
        n.pairErr.push_back(gridErr(n.P.back(), T[p]));
        n.err += n.pairErr.back();
    }
}

std::optional<Scene> runProgram(const std::vector<Block>& prog, const Grid& in, const Config& cfg)
{
    Scene s = parse(in, cfg, bgOf(in, cfg));
    for (auto& b : prog) {
        SceneInfo info = analyze(s);
        if (apply(s, info, b) < 0) return {};
    }
    return s;
}

int traceLevel()
{
    static int t = [] {
        const char* e = std::getenv("INFOCELL_SCRIPT_TRACE");
        return e ? std::atoi(e) : 0;
    }();
    return t;
}

struct Found
{
    std::vector<Block> prog;
    double cost;
    int minActive = 0;
};

int minActivity(const std::vector<Block>& prog, const Pairs& train, const Config& cfg)
{
    std::map<std::tuple<int, int, int, int>, std::set<int>> fam;
    for (size_t p = 0; p < train.size(); ++p) {
        Scene s     = parse(train[p].first, cfg, bgOf(train[p].first, cfg));
        Grid before = render(s);
        for (auto& b : prog) {
            SceneInfo info = analyze(s);
            if (apply(s, info, b) < 0) return 0;
            Grid after = render(s);
            int sub    = b.kind == kRay || b.kind == kXform || b.kind == kFall ? b.i0 : 0;
            if (b.kind == kStamp) sub = static_cast<int>(std::hash<std::string>()(blockText(b)) & 0xffffff);
            auto& f    = fam[{ b.kind, sub, b.i1, b.a.kind }];
            if (after != before) f.insert(static_cast<int>(p));
            before = std::move(after);
        }
    }
    int m = 1 << 30;
    for (auto& [k, f] : fam) m = std::min(m, static_cast<int>(f.size()));
    return prog.empty() ? 0 : m;
}

using Clock = std::chrono::steady_clock;

std::vector<Found> search(const Pairs& train, const Config& cfg, Clock::time_point deadline, std::vector<Found>* partial = nullptr)
{
    std::vector<Grid> T;
    Node root;
    for (auto& [in, o] : train) {
        T.push_back(o);
        root.S.push_back(parse(in, cfg, bgOf(in, cfg)));
    }
    for (auto& s : root.S)
        if (s.shapes.size() > 120) return {};
    evaluate(root, T);
    std::vector<Found> found;
    std::map<uint64_t, double> seen;
    seen[hashGrids(root.P)] = 0;
    std::vector<Node> frontier { root };
    double bestScore = root.score();
    Node best        = root;
    int stale        = 0;
    using Monkey     = void (*)(const Ctx&, std::vector<Block>&);
    static const Monkey monkeys[] = { mRepaint, mHide, mFront, mMove, mXform, mRay, mOutlineFill, mBackground, mCrop, mConnect, mCopyTo };
    for (int round = 0; round < 10 && !frontier.empty(); ++round) {
        std::vector<Node> kids;
        for (auto& par : frontier) {
            if (Clock::now() > deadline) break;
            std::vector<SceneInfo> infos;
            for (auto& s : par.S) infos.push_back(analyze(s));
            Ctx ctx = makeCtx(T, par.S, infos);
            std::vector<Block> blocks;
            for (auto m : monkeys) m(ctx, blocks);
            std::vector<Block> uniq;
            for (auto& b : blocks)
                if (std::find(uniq.begin(), uniq.end(), b) == uniq.end()) uniq.push_back(b);
            for (auto& b : uniq) {
                Node k;
                k.prog = par.prog;
                k.prog.push_back(b);
                k.S     = par.S;
                bool ok = true, any = false;
                for (size_t p = 0; p < k.S.size() && ok; ++p) {
                    int r = apply(k.S[p], infos[p], b);
                    ok    = r >= 0;
                    any   = any || r > 0;
                }
                if (!ok || !any) continue;
                k.cost = par.cost + blockCost(b);
                evaluate(k, T);
                if (traceLevel() > 1) std::cerr << "    r" << round << " err=" << k.err << "/" << par.err << " " << blockText(b) << "\n";
                if (k.err >= par.err) continue;
                if (k.err == 0) {
                    if (found.size() < 24) found.push_back({ k.prog, k.cost });
                    continue;
                }
                uint64_t h = hashGrids(k.P);
                auto it    = seen.find(h);
                if (it != seen.end() && it->second <= k.cost) continue;
                seen[h] = k.cost;
                kids.push_back(std::move(k));
            }
        }
        if (!found.empty() || kids.empty() || Clock::now() > deadline) break;
        std::stable_sort(kids.begin(), kids.end(), [](const Node& a, const Node& b) { return a.score() < b.score(); });
        std::vector<Node> next;
        std::vector<char> taken(kids.size(), 0);
        for (size_t i = 0; i < kids.size() && next.size() < 6; ++i) next.push_back(kids[i]), taken[i] = 1;
        for (size_t p = 0; p < T.size(); ++p) {
            size_t bi = kids.size();
            for (size_t i = 0; i < kids.size(); ++i) {
                if (taken[i]) continue;
                if (bi == kids.size() || kids[i].pairErr[p] * 10.0 + kids[i].cost < kids[bi].pairErr[p] * 10.0 + kids[bi].cost) bi = i;
            }
            if (bi < kids.size() && kids[bi].pairErr[p] < next[0].pairErr[p]) next.push_back(kids[bi]), taken[bi] = 1;
        }
        if (partial)
            for (auto& n : next) partial->push_back({ n.prog, n.score() });
        if (next[0].score() < bestScore) bestScore = next[0].score(), best = next[0], stale = 0;
        else if (++stale >= 2) break;
        frontier = std::move(next);
    }
    for (auto& f : found) {
        for (size_t k = 0; k + 1 < f.prog.size();) {
            auto shorter = f.prog;
            shorter.erase(shorter.begin() + k);
            bool ok = true;
            for (size_t p = 0; p < train.size() && ok; ++p) {
                auto s = runProgram(shorter, train[p].first, cfg);
                ok     = s && render(*s) == T[p];
            }
            if (ok) {
                f.prog = shorter;
                f.cost = 0;
                for (auto& b : f.prog) f.cost += blockCost(b);
            } else {
                ++k;
            }
        }
    }
    if (std::getenv("INFOCELL_SCRIPT_TRACE")) {
        std::cerr << "trace cfg=" << cfg.conn << (cfg.multi ? "m" : "") << (cfg.group ? "g" : "") << " root=" << root.err << " best=" << best.err << " found=" << found.size() << " :";
        for (auto& b : best.prog) std::cerr << " " << blockText(b) << ";";
        std::cerr << "\n";
    }
    int need = std::min<int>(2, static_cast<int>(train.size()));
    std::vector<Found> general;
    std::vector<std::vector<Block>> seenProgs;
    for (auto& f : found) {
        if (std::find(seenProgs.begin(), seenProgs.end(), f.prog) != seenProgs.end()) continue;
        seenProgs.push_back(f.prog);
        f.minActive = minActivity(f.prog, train, cfg);
        if (std::getenv("INFOCELL_SCRIPT_TRACE")) {
            std::cerr << "  found active=" << f.minActive << " cost=" << f.cost << " :";
            for (auto& b : f.prog) std::cerr << " " << blockText(b) << ";";
            std::cerr << "\n";
        }
        if (f.minActive >= need) general.push_back(f);
    }
    found = std::move(general);
    std::stable_sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.cost < b.cost; });
    if (found.size() > 6) found.resize(6);
    return found;
}

int taskBackground(const Pairs& train)
{
    std::array<double, 10> freq {};
    for (auto& [in, o] : train)
        for (auto& r : in)
            for (int v : r) freq[v] += 1.0 / (H(in) * W(in));
    return static_cast<int>(std::max_element(freq.begin(), freq.end()) - freq.begin());
}

CandidateProgram toCandidate(const Found& f, const Config& cfg, double cost)
{
    std::string text = "script[" + std::to_string(cfg.conn) + (cfg.multi ? "m" : "") + (cfg.group ? "g" : "") + (cfg.bg < 0 ? "p" : "") + "]";
    for (auto& b : f.prog) text += " " + blockText(b) + ";";
    auto prog = f.prog;
    return { text, cost, [prog, cfg](const Grid& in) -> std::optional<Grid> {
                auto s = runProgram(prog, in, cfg);
                if (!s) return {};
                Grid g = render(*s);
                if (g.empty() || g[0].empty()) return {};
                return g;
            } };
}

} // namespace

std::vector<CandidateProgram> proposePartial(const Pairs& train, int limit)
{
    std::vector<CandidateProgram> out;
    if (train.empty()) return out;
    for (auto& [in, o] : train)
        if (H(in) > 30 || W(in) > 30 || H(o) > 30 || W(o) > 30 || in.empty() || o.empty()) return out;
    int bg   = taskBackground(train);
    int need = std::min<int>(2, static_cast<int>(train.size()));
    std::vector<std::pair<double, CandidateProgram>> all;
    for (Config cfg : { Config { 8, false, false, bg }, Config { 8, false, true, bg } }) {
        std::vector<Found> partial;
        search(train, cfg, Clock::now() + std::chrono::milliseconds(250), &partial);
        std::stable_sort(partial.begin(), partial.end(), [](const Found& a, const Found& b) { return a.cost < b.cost; });
        std::vector<std::vector<Block>> seenProgs;
        int n = 0;
        for (auto& f : partial) {
            if (f.prog.empty() || f.prog.size() > 3) continue;
            if (std::find(seenProgs.begin(), seenProgs.end(), f.prog) != seenProgs.end()) continue;
            seenProgs.push_back(f.prog);
            if (minActivity(f.prog, train, cfg) < need) continue;
            double c = 0;
            for (auto& b : f.prog) c += blockCost(b);
            all.push_back({ f.cost, toCandidate(f, cfg, 2.2 + 0.7 * c) });
            if (++n >= limit) break;
        }
    }
    std::stable_sort(all.begin(), all.end(), [](auto& a, auto& b) { return a.first < b.first; });
    for (auto& [sc, cp] : all) {
        if (static_cast<int>(out.size()) >= limit) break;
        out.push_back(std::move(cp));
    }
    return out;
}

std::vector<CandidateProgram> solveAll(const Pairs& train)
{
    std::vector<CandidateProgram> out;
    if (train.empty()) return out;
    for (auto& [in, o] : train)
        if (H(in) > 30 || W(in) > 30 || H(o) > 30 || W(o) > 30 || in.empty() || o.empty()) return out;
    std::array<double, 10> freq {};
    for (auto& [in, o] : train)
        for (auto& r : in)
            for (int v : r) freq[v] += 1.0 / (H(in) * W(in));
    int taskBg = static_cast<int>(std::max_element(freq.begin(), freq.end()) - freq.begin());
    bool perGrid = false;
    for (auto& [in, o] : train) perGrid = perGrid || mostCommon(in) != taskBg;
    std::vector<Config> cfgs = { { 8, false, false }, { 4, false, false }, { 8, true, false }, { 4, true, false }, { 8, false, true }, { 8, true, true } };
    for (auto& c : cfgs) c.bg = taskBg;
    if (perGrid) cfgs.push_back({ 8, false, false, -1 });
    auto start = Clock::now();
    for (size_t ci = 0; ci < cfgs.size(); ++ci) {
        const Config cfg = cfgs[ci];
        auto deadline    = start + std::chrono::milliseconds(900 * static_cast<int>(ci + 1));
        auto found = search(train, cfg, deadline);
        int misses = 0;
        if (!found.empty() && train.size() >= 2) {
            for (size_t k = 0; k < train.size(); ++k) {
                Pairs rest;
                for (size_t j = 0; j < train.size(); ++j)
                    if (j != k) rest.push_back(train[j]);
                bool hit = false;
                for (auto& f : search(rest, cfg, Clock::now() + std::chrono::milliseconds(300))) {
                    auto s = runProgram(f.prog, train[k].first, cfg);
                    if (s && render(*s) == train[k].second) {
                        hit = true;
                        break;
                    }
                }
                misses += !hit;
            }
            if (misses * 2 > static_cast<int>(train.size()) || (train.size() == 2 && misses == 2)) {
                continue;
            }
        }
        for (auto& f : found) {
            std::string text = "script[" + std::to_string(cfg.conn) + (cfg.multi ? "m" : "") + (cfg.group ? "g" : "") + (cfg.bg < 0 ? "p" : "") + "]";
            if (misses) text += " lopoMiss=" + std::to_string(misses);
            f.cost += 4.0 * misses;
            for (auto& b : f.prog) text += " " + blockText(b) + ";";
            auto prog = f.prog;
            static const double scale = std::getenv("INFOCELL_SCRIPT_SCALE") ? std::atof(std::getenv("INFOCELL_SCRIPT_SCALE")) : 0.7;
            static const double base  = std::getenv("INFOCELL_SCRIPT_BASE") ? std::atof(std::getenv("INFOCELL_SCRIPT_BASE")) : 3.0;
            out.push_back({ text, base + scale * f.cost, [prog, cfg](const Grid& in) -> std::optional<Grid> {
                               auto s = runProgram(prog, in, cfg);
                               if (!s) return {};
                               Grid g = render(*s);
                               if (g.empty() || g[0].empty()) return {};
                               return g;
                           } });
        }
    }
    return out;
}

} // namespace script
} // namespace cli
} // namespace infocell
