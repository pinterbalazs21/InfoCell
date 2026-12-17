#include "LoopEmerge.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <map>
#include <queue>
#include <set>
#include <unordered_set>
#include <vector>

namespace infocell {
namespace cli {
namespace emerge {

namespace {

constexpr int kDx[] = { -1, 1, 0, 0, -1, 1, -1, 1 };
constexpr int kDy[] = { 0, 0, -1, 1, -1, -1, 1, 1 };

int H(const Grid& g) { return static_cast<int>(g.size()); }
int W(const Grid& g) { return static_cast<int>(g[0].size()); }

int backgroundOf(const Grid& g)
{
    std::array<int, 10> cnt {};
    for (const auto& r : g) {
        for (int c : r) {
            if (c >= 0 && c < 10) {
                ++cnt[c];
            }
        }
    }
    int most = static_cast<int>(std::max_element(cnt.begin(), cnt.end()) - cnt.begin());
    int area = H(g) * W(g);
    if (!cnt[0] || (most != 0 && cnt[most] * 2 > area && cnt[most] >= 4 * cnt[0])) {
        return most;
    }
    return 0;
}

struct Bits
{
    std::array<uint64_t, 15> w {};

    void set(int i) { w[i >> 6] |= (uint64_t(1) << (i & 63)); }
    bool test(int i) const { return ((w[i >> 6] >> (i & 63)) & 1ULL) != 0; }
    int count() const
    {
        int s = 0;
        for (uint64_t v : w) s += std::popcount(v);
        return s;
    }
    bool any() const
    {
        for (uint64_t v : w) {
            if (v) return true;
        }
        return false;
    }
    bool operator==(const Bits& o) const { return w == o.w; }
    Bits operator|(const Bits& o) const
    {
        Bits r;
        for (int i = 0; i < 15; ++i) r.w[i] = w[i] | o.w[i];
        return r;
    }
    Bits operator&(const Bits& o) const
    {
        Bits r;
        for (int i = 0; i < 15; ++i) r.w[i] = w[i] & o.w[i];
        return r;
    }
    Bits andNot(const Bits& o) const
    {
        Bits r;
        for (int i = 0; i < 15; ++i) r.w[i] = w[i] & ~o.w[i];
        return r;
    }
};

struct GridCtx
{
    Grid g;
    int h = 0;
    int w = 0;
    int n = 0;
    int bg = 0;
    int mostFg = -1;
    int leastFg = -1;
    Bits all;
    Bits bgMask;
    Bits fgMask;
    Bits edgeMask;
    Bits outsideMask;
    Bits holeMask;
    Bits largestObj;
    Bits smallestObj;
    Bits singlePx;
    Bits nonSingle;
    std::array<Bits, 10> colMask;
};

Bits step4(const GridCtx& c, const Bits& m)
{
    Bits r;
    for (int y = 0; y < c.h; ++y) {
        for (int x = 0; x < c.w; ++x) {
            int i = y * c.w + x;
            if (!m.test(i)) continue;
            if (x > 0) r.set(i - 1);
            if (x + 1 < c.w) r.set(i + 1);
            if (y > 0) r.set(i - c.w);
            if (y + 1 < c.h) r.set(i + c.w);
        }
    }
    return r;
}

Bits stepDiag(const GridCtx& c, const Bits& m)
{
    Bits r;
    for (int y = 0; y < c.h; ++y) {
        for (int x = 0; x < c.w; ++x) {
            int i = y * c.w + x;
            if (!m.test(i)) continue;
            if (x > 0 && y > 0) r.set(i - c.w - 1);
            if (x + 1 < c.w && y > 0) r.set(i - c.w + 1);
            if (x > 0 && y + 1 < c.h) r.set(i + c.w - 1);
            if (x + 1 < c.w && y + 1 < c.h) r.set(i + c.w + 1);
        }
    }
    return r;
}

Bits flood4(const GridCtx& c, const Bits& seed, const Bits& allowed)
{
    Bits cur = seed & allowed;
    std::queue<int> q;
    for (int i = 0; i < c.n; ++i) {
        if (cur.test(i)) q.push(i);
    }
    while (!q.empty()) {
        int u = q.front();
        q.pop();
        int ux = u % c.w, uy = u / c.w;
        for (int d = 0; d < 4; ++d) {
            int nx = ux + kDx[d], ny = uy + kDy[d];
            if (nx >= 0 && ny >= 0 && nx < c.w && ny < c.h) {
                int v = ny * c.w + nx;
                if (allowed.test(v) && !cur.test(v)) {
                    cur.set(v);
                    q.push(v);
                }
            }
        }
    }
    return cur;
}

GridCtx buildCtx(const Grid& g)
{
    GridCtx c;
    c.g  = g;
    c.h  = H(g);
    c.w  = W(g);
    c.n  = c.h * c.w;
    c.bg = backgroundOf(g);
    std::array<int, 10> cnt {};
    for (int y = 0; y < c.h; ++y) {
        for (int x = 0; x < c.w; ++x) {
            int i = y * c.w + x;
            int v = g[y][x];
            c.all.set(i);
            if (v >= 0 && v < 10) {
                ++cnt[v];
                c.colMask[v].set(i);
            }
            if (v == c.bg) c.bgMask.set(i);
            else c.fgMask.set(i);
            if (x == 0 || y == 0 || x == c.w - 1 || y == c.h - 1) c.edgeMask.set(i);
        }
    }
    for (int col = 0; col < 10; ++col) {
        if (col == c.bg || !cnt[col]) continue;
        if (c.mostFg < 0 || cnt[col] > cnt[c.mostFg]) c.mostFg = col;
        if (c.leastFg < 0 || cnt[col] < cnt[c.leastFg]) c.leastFg = col;
    }
    c.outsideMask = flood4(c, c.edgeMask & c.bgMask, c.bgMask);
    c.holeMask    = c.bgMask.andNot(c.outsideMask);

    std::vector<char> vis(c.n, 0);
    int maxSz = -1, minSz = 1e9;
    std::vector<std::vector<int>> comps;
    for (int i = 0; i < c.n; ++i) {
        if (vis[i] || !c.fgMask.test(i)) continue;
        int col = g[i / c.w][i % c.w];
        std::vector<int> comp;
        std::queue<int> q;
        vis[i] = 1;
        q.push(i);
        while (!q.empty()) {
            int u = q.front();
            q.pop();
            comp.push_back(u);
            int ux = u % c.w, uy = u / c.w;
            for (int d = 0; d < 4; ++d) {
                int nx = ux + kDx[d], ny = uy + kDy[d];
                if (nx >= 0 && ny >= 0 && nx < c.w && ny < c.h) {
                    int v = ny * c.w + nx;
                    if (!vis[v] && g[ny][nx] == col) {
                        vis[v] = 1;
                        q.push(v);
                    }
                }
            }
        }
        int sz = static_cast<int>(comp.size());
        if (sz > maxSz) maxSz = sz;
        if (sz < minSz) minSz = sz;
        if (sz == 1) c.singlePx.set(comp[0]);
        else {
            for (int u : comp) c.nonSingle.set(u);
        }
        comps.push_back(std::move(comp));
    }
    for (const auto& comp : comps) {
        int sz = static_cast<int>(comp.size());
        if (sz == maxSz) {
            for (int u : comp) c.largestObj.set(u);
        }
        if (sz == minSz) {
            for (int u : comp) c.smallestObj.set(u);
        }
    }
    return c;
}

Bits evalAtom(const GridCtx& c, int atomKind)
{
    switch (atomKind) {
    case 0: return c.bgMask;
    case 1: return c.fgMask;
    case 2: return c.edgeMask;
    case 3: return c.outsideMask;
    case 4: return c.holeMask;
    case 5: return c.mostFg >= 0 ? c.colMask[c.mostFg] : Bits {};
    case 6: return c.leastFg >= 0 ? c.colMask[c.leastFg] : Bits {};
    case 7: return c.largestObj;
    case 8: return c.smallestObj;
    case 9: return c.singlePx;
    case 10: return c.nonSingle;
    default:
        if (atomKind >= 11 && atomKind < 21) return c.colMask[atomKind - 11];
        return Bits {};
    }
}

std::string atomName(int atomKind)
{
    static const char* kNames[] = {
        "BG", "FG", "EDGE", "OUTSIDE", "HOLE", "MOST_FG", "LEAST_FG",
        "LARGEST", "SMALLEST", "SINGLE_PX", "NON_SINGLE"
    };
    if (atomKind >= 0 && atomKind < 11) return kNames[atomKind];
    return "COL(" + std::to_string(atomKind - 11) + ")";
}

Bits rayThroughBg(const GridCtx& c, const Bits& m, int dStart, int dEnd)
{
    Bits r;
    for (int y = 0; y < c.h; ++y) {
        for (int x = 0; x < c.w; ++x) {
            if (!m.test(y * c.w + x)) continue;
            for (int d = dStart; d < dEnd; ++d) {
                for (int nx = x + kDx[d], ny = y + kDy[d]; nx >= 0 && ny >= 0 && nx < c.w && ny < c.h; nx += kDx[d], ny += kDy[d]) {
                    int idx = ny * c.w + nx;
                    if (!c.bgMask.test(idx)) break;
                    r.set(idx);
                }
            }
        }
    }
    return r;
}

Bits betweenInDir(const GridCtx& c, const Bits& m, int dStart, int dEnd)
{
    Bits r;
    for (int y = 0; y < c.h; ++y) {
        for (int x = 0; x < c.w; ++x) {
            if (!m.test(y * c.w + x)) continue;
            for (int d = dStart; d < dEnd; ++d) {
                std::vector<int> seg;
                bool hit = false;
                for (int nx = x + kDx[d], ny = y + kDy[d]; nx >= 0 && ny >= 0 && nx < c.w && ny < c.h; nx += kDx[d], ny += kDy[d]) {
                    int idx = ny * c.w + nx;
                    if (m.test(idx)) {
                        hit = true;
                        break;
                    }
                    if (!c.bgMask.test(idx)) break;
                    seg.push_back(idx);
                }
                if (hit) {
                    for (int idx : seg) r.set(idx);
                }
            }
        }
    }
    return r;
}

Bits evalUnary(const GridCtx& c, const Bits& m, int op)
{
    switch (op) {
    case 0: return m;
    case 1: return step4(c, m).andNot(m);
    case 2: return (step4(c, m) | stepDiag(c, m)).andNot(m);
    case 3: return stepDiag(c, m).andNot(m);
    case 4: {
        Bits interior;
        for (int y = 0; y < c.h; ++y) {
            for (int x = 0; x < c.w; ++x) {
                int i = y * c.w + x;
                if (!m.test(i)) continue;
                if (x > 0 && x + 1 < c.w && y > 0 && y + 1 < c.h && m.test(i - 1) && m.test(i + 1) && m.test(i - c.w) && m.test(i + c.w)) {
                    interior.set(i);
                }
            }
        }
        return m.andNot(interior);
    }
    case 5: return flood4(c, step4(c, m) & c.bgMask, c.bgMask);
    case 6: return flood4(c, step4(c, m) & c.holeMask, c.holeMask);
    case 7: return rayThroughBg(c, m, 0, 4);
    case 8: return rayThroughBg(c, m, 0, 2);
    case 9: return rayThroughBg(c, m, 2, 4);
    case 10: return rayThroughBg(c, m, 4, 8);
    case 11: return betweenInDir(c, m, 0, 2);
    case 12: return betweenInDir(c, m, 2, 4);
    case 13: return betweenInDir(c, m, 4, 8);
    case 14: {
        Bits r;
        int x0 = c.w, y0 = c.h, x1 = -1, y1 = -1;
        for (int y = 0; y < c.h; ++y) {
            for (int x = 0; x < c.w; ++x) {
                if (m.test(y * c.w + x)) {
                    x0 = std::min(x0, x);
                    y0 = std::min(y0, y);
                    x1 = std::max(x1, x);
                    y1 = std::max(y1, y);
                }
            }
        }
        if (x1 >= x0) {
            for (int y = y0; y <= y1; ++y) {
                for (int x = x0; x <= x1; ++x) r.set(y * c.w + x);
            }
        }
        return r;
    }
    default: return m;
    }
}

std::string unaryName(int op, const std::string& arg)
{
    static const char* kOps[] = {
        "", "N4", "N8", "DIAG", "BORDER", "FLOOD_BG", "FLOOD_HOLE",
        "RAY4", "RAYH", "RAYV", "RAYD", "BETWEEN_H", "BETWEEN_V", "BETWEEN_D", "BBOX"
    };
    if (op == 0) return arg;
    return std::string(kOps[op]) + "(" + arg + ")";
}

struct MaskExpr
{
    int atom1 = 0;
    int op1   = 0;
    int binOp = 0;
    int atom2 = -1;
    int op2   = 0;

    Bits eval(const GridCtx& c) const
    {
        Bits a = evalUnary(c, evalAtom(c, atom1), op1);
        if (binOp == 0) return a;
        Bits b = evalUnary(c, evalAtom(c, atom2), op2);
        if (binOp == 1) return a & b;
        if (binOp == 2) return a | b;
        return a.andNot(b);
    }

    std::string text() const
    {
        std::string s = unaryName(op1, atomName(atom1));
        if (binOp == 0) return s;
        const char* sym = (binOp == 1) ? " & " : (binOp == 2 ? " | " : " - ");
        return "(" + s + sym + unaryName(op2, atomName(atom2)) + ")";
    }

    double cost() const
    {
        double c = 2.2 + (op1 > 0 ? 0.45 : 0.0) + (op1 == 14 ? 0.65 : 0.0) + (atom1 >= 11 ? 0.25 : 0.0);
        if (binOp > 0) {
            c += 0.95 + (op2 > 0 ? 0.45 : 0.0) + (op2 == 14 ? 0.65 : 0.0) + (atom2 >= 11 ? 0.25 : 0.0);
        }
        return c;
    }
};

std::optional<Grid> applyColorRule(const GridCtx& c, const Bits& mask, int colorMode, int constCol)
{
    Grid out = c.g;
    if (colorMode == 0) {
        for (int i = 0; i < c.n; ++i) {
            if (mask.test(i)) out[i / c.w][i % c.w] = constCol;
        }
        return out;
    }
    if (colorMode == 1) {
        for (int i = 0; i < c.n; ++i) {
            if (mask.test(i)) out[i / c.w][i % c.w] = c.bg;
        }
        return out;
    }
    if (colorMode == 2) {
        if (c.mostFg < 0) return {};
        for (int i = 0; i < c.n; ++i) {
            if (mask.test(i)) out[i / c.w][i % c.w] = c.mostFg;
        }
        return out;
    }
    if (colorMode == 3) {
        if (c.leastFg < 0) return {};
        for (int i = 0; i < c.n; ++i) {
            if (mask.test(i)) out[i / c.w][i % c.w] = c.leastFg;
        }
        return out;
    }
    if (colorMode == 4) {
        std::vector<char> vis(c.n, 0);
        for (int i = 0; i < c.n; ++i) {
            if (vis[i] || !mask.test(i)) continue;
            std::vector<int> comp;
            std::queue<int> q;
            vis[i] = 1;
            q.push(i);
            int seedCol = -1;
            bool multi  = false;
            while (!q.empty()) {
                int u = q.front();
                q.pop();
                comp.push_back(u);
                int ux = u % c.w, uy = u / c.w;
                for (int d = 0; d < 4; ++d) {
                    int nx = ux + kDx[d], ny = uy + kDy[d];
                    if (nx >= 0 && ny >= 0 && nx < c.w && ny < c.h) {
                        int v = ny * c.w + nx;
                        if (mask.test(v)) {
                            if (!vis[v]) {
                                vis[v] = 1;
                                q.push(v);
                            }
                        } else if (c.g[ny][nx] != c.bg) {
                            int nc = c.g[ny][nx];
                            if (seedCol < 0) seedCol = nc;
                            else if (seedCol != nc) multi = true;
                        }
                    }
                }
            }
            if (seedCol < 0 || multi) return {};
            for (int u : comp) out[u / c.w][u % c.w] = seedCol;
        }
        return out;
    }
    if (colorMode == 5) {
        for (int i = 0; i < c.n; ++i) {
            if (!mask.test(i)) continue;
            int x = i % c.w, y = i / c.w;
            int bestD = 1e9, bestC = -1;
            bool tie = false;
            for (int d = 0; d < 4; ++d) {
                for (int step = 1;; ++step) {
                    int nx = x + kDx[d] * step, ny = y + kDy[d] * step;
                    if (nx < 0 || ny < 0 || nx >= c.w || ny >= c.h) break;
                    if (c.g[ny][nx] != c.bg) {
                        if (step < bestD) {
                            bestD = step;
                            bestC = c.g[ny][nx];
                            tie   = false;
                        } else if (step == bestD && bestC != c.g[ny][nx]) {
                            tie = true;
                        }
                        break;
                    }
                }
            }
            if (bestC < 0 || tie) return {};
            out[y][x] = bestC;
        }
        return out;
    }
    return {};
}

std::string colorModeName(int colorMode, int constCol)
{
    if (colorMode == 0) return std::to_string(constCol);
    if (colorMode == 1) return "bg";
    if (colorMode == 2) return "mostFg";
    if (colorMode == 3) return "leastFg";
    if (colorMode == 4) return "seedColor";
    return "nearestRay4";
}

uint64_t hashBitsVec(const std::vector<Bits>& v)
{
    uint64_t h = 1469598103934665603ULL;
    for (const auto& b : v) {
        for (uint64_t x : b.w) {
            h ^= x;
            h *= 1099511628211ULL;
        }
    }
    return h;
}

struct SearchResult
{
    std::vector<CandidateProgram> exact;
    std::vector<CandidateProgram> partial;
};

SearchResult runSearch(const Pairs& train, bool wantPartial, int partialLimit)
{
    SearchResult res;
    if (train.empty()) return res;
    for (const auto& [in, out] : train) {
        if (H(in) != H(out) || W(in) != W(out) || H(in) > 30 || W(in) > 30) return res;
    }

    size_t nPairs = train.size();
    std::vector<GridCtx> ctxs;
    std::vector<Bits> diffMasks(nPairs);
    std::vector<int> pairDiff(nPairs, 0);
    int totalDiff = 0;
    std::array<int, 10> colInAll {};
    for (size_t p = 0; p < nPairs; ++p) {
        ctxs.push_back(buildCtx(train[p].first));
        std::array<bool, 10> hasC {};
        for (int y = 0; y < ctxs[p].h; ++y) {
            for (int x = 0; x < ctxs[p].w; ++x) {
                int iv = train[p].first[y][x];
                if (iv >= 0 && iv < 10) hasC[iv] = true;
                if (iv != train[p].second[y][x]) {
                    diffMasks[p].set(y * ctxs[p].w + x);
                    ++pairDiff[p];
                    ++totalDiff;
                }
            }
        }
        for (int c = 0; c < 10; ++c) {
            if (hasC[c]) ++colInAll[c];
        }
    }
    if (totalDiff == 0) return res;

    std::vector<int> atoms { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 };
    for (int c = 0; c < 10; ++c) {
        if (colInAll[c] == static_cast<int>(nPairs)) atoms.push_back(11 + c);
    }

    struct MaskCand
    {
        MaskExpr expr;
        std::vector<Bits> masks;
        int hit  = 0;
        int fp   = 0;
        int area = 0;
    };

    std::vector<MaskCand> unaryPool;
    std::unordered_set<uint64_t> seenHash;

    auto evalCand = [&](const MaskExpr& ex, std::vector<Bits> masks) -> std::optional<MaskCand> {
        uint64_t h = hashBitsVec(masks);
        if (!seenHash.insert(h).second) return {};
        int hit = 0, fp = 0, area = 0;
        for (size_t p = 0; p < nPairs; ++p) {
            int a = masks[p].count();
            int hi = (masks[p] & diffMasks[p]).count();
            area += a;
            hit += hi;
            fp += (a - hi);
        }
        if (area == 0 || hit == 0) return {};
        return MaskCand { ex, std::move(masks), hit, fp, area };
    };

    struct ScoredPartial
    {
        double score;
        CandidateProgram prog;
    };
    std::vector<ScoredPartial> partialCands;
    std::set<std::vector<Grid>> seenPartialMids;

    auto tryEmitMask = [&](const MaskCand& mc) {
        bool isExactMask = (mc.hit == totalDiff && mc.fp == 0);
        bool isPureSub   = (mc.fp == 0 && mc.hit >= std::max(1, totalDiff / 10) && mc.hit < totalDiff);
        if (!isExactMask && (!wantPartial || !isPureSub)) return;

        int pairsHit = 0;
        for (size_t p = 0; p < nPairs; ++p) {
            int ph = (mc.masks[p] & diffMasks[p]).count();
            if (ph > 0) ++pairsHit;
            if (isPureSub && pairDiff[p] > 0 && ph == 0) return;
        }
        if (nPairs >= 2 && pairsHit < 2) return;

        int uniqueOutCol = -1;
        bool singleConst = true;
        for (size_t p = 0; p < nPairs && singleConst; ++p) {
            for (int i = 0; i < ctxs[p].n; ++i) {
                if (!mc.masks[p].test(i)) continue;
                int oc = train[p].second[i / ctxs[p].w][i % ctxs[p].w];
                if (uniqueOutCol < 0) uniqueOutCol = oc;
                else if (uniqueOutCol != oc) singleConst = false;
            }
        }

        std::vector<std::pair<int, int>> colorModes;
        if (singleConst && uniqueOutCol >= 0) colorModes.push_back({ 0, uniqueOutCol });
        colorModes.push_back({ 1, 0 });
        colorModes.push_back({ 2, 0 });
        colorModes.push_back({ 3, 0 });
        colorModes.push_back({ 4, 0 });
        colorModes.push_back({ 5, 0 });

        for (auto [cm, cc] : colorModes) {
            std::vector<Grid> preds;
            preds.reserve(nPairs);
            bool ok = true;
            for (size_t p = 0; p < nPairs; ++p) {
                auto g = applyColorRule(ctxs[p], mc.masks[p], cm, cc);
                if (!g) {
                    ok = false;
                    break;
                }
                for (int i = 0; i < ctxs[p].n; ++i) {
                    if (mc.masks[p].test(i)) {
                        int y = i / ctxs[p].w, x = i % ctxs[p].w;
                        if ((*g)[y][x] != train[p].second[y][x]) {
                            ok = false;
                            break;
                        }
                    }
                }
                if (!ok) break;
                preds.push_back(std::move(*g));
            }
            if (!ok) continue;

            MaskExpr expr = mc.expr;
            double cost   = expr.cost() + (cm == 0 ? 0.25 : 0.15);
            std::string desc = "emerge[" + expr.text() + "] := " + colorModeName(cm, cc);
            auto predFn      = [expr, cm, cc](const Grid& in, const TableLoop&) -> std::optional<Grid> {
                if (H(in) > 30 || W(in) > 30) return {};
                GridCtx c = buildCtx(in);
                return applyColorRule(c, expr.eval(c), cm, cc);
            };

            if (isExactMask) {
                res.exact.push_back({ desc, cost, predFn });
                return;
            }
            if (wantPartial && seenPartialMids.insert(preds).second) {
                double score = -static_cast<double>(mc.hit) / static_cast<double>(totalDiff) + 0.04 * cost;
                partialCands.push_back({ score, CandidateProgram { "partial " + desc, cost, predFn } });
                return;
            }
        }
    };

    for (int a : atoms) {
        std::vector<Bits> base(nPairs);
        for (size_t p = 0; p < nPairs; ++p) base[p] = evalAtom(ctxs[p], a);
        for (int op = 0; op <= 14; ++op) {
            std::vector<Bits> m(nPairs);
            for (size_t p = 0; p < nPairs; ++p) m[p] = evalUnary(ctxs[p], base[p], op);
            if (auto mc = evalCand(MaskExpr { a, op, 0, -1, 0 }, std::move(m))) {
                tryEmitMask(*mc);
                unaryPool.push_back(std::move(*mc));
            }
        }
    }

    if (res.exact.empty()) {
        std::vector<int> topIdx(unaryPool.size());
        for (size_t i = 0; i < unaryPool.size(); ++i) topIdx[i] = static_cast<int>(i);
        std::sort(topIdx.begin(), topIdx.end(), [&](int a, int b) {
            double sa = static_cast<double>(unaryPool[a].hit) / static_cast<double>(unaryPool[a].area + 2);
            double sb = static_cast<double>(unaryPool[b].hit) / static_cast<double>(unaryPool[b].area + 2);
            if (std::abs(sa - sb) > 1e-6) return sa > sb;
            return unaryPool[a].hit > unaryPool[b].hit;
        });
        if (topIdx.size() > 28) topIdx.resize(28);

        for (size_t ii = 0; ii < topIdx.size(); ++ii) {
            const auto& A = unaryPool[topIdx[ii]];
            for (size_t jj = ii + 1; jj < topIdx.size(); ++jj) {
                const auto& B = unaryPool[topIdx[jj]];
                for (int binOp : { 1, 2, 3 }) {
                    std::vector<Bits> m(nPairs);
                    for (size_t p = 0; p < nPairs; ++p) {
                        if (binOp == 1) m[p] = A.masks[p] & B.masks[p];
                        else if (binOp == 2) m[p] = A.masks[p] | B.masks[p];
                        else m[p] = A.masks[p].andNot(B.masks[p]);
                    }
                    MaskExpr ex { A.expr.atom1, A.expr.op1, binOp, B.expr.atom1, B.expr.op1 };
                    if (auto mc = evalCand(ex, std::move(m))) {
                        tryEmitMask(*mc);
                    }
                    if (binOp == 3) {
                        std::vector<Bits> m2(nPairs);
                        for (size_t p = 0; p < nPairs; ++p) m2[p] = B.masks[p].andNot(A.masks[p]);
                        MaskExpr ex2 { B.expr.atom1, B.expr.op1, 3, A.expr.atom1, A.expr.op1 };
                        if (auto mc2 = evalCand(ex2, std::move(m2))) {
                            tryEmitMask(*mc2);
                        }
                    }
                }
            }
        }
    }

    std::stable_sort(res.exact.begin(), res.exact.end(), [](const CandidateProgram& a, const CandidateProgram& b) { return a.cost < b.cost; });
    if (res.exact.size() > 4) res.exact.resize(4);

    std::stable_sort(partialCands.begin(), partialCands.end(), [](const ScoredPartial& a, const ScoredPartial& b) { return a.score < b.score; });
    for (int i = 0; i < static_cast<int>(partialCands.size()) && i < partialLimit; ++i) {
        res.partial.push_back(std::move(partialCands[i].prog));
    }
    return res;
}

} // namespace

std::vector<CandidateProgram> solveAll(const Pairs& train)
{
    return runSearch(train, false, 0).exact;
}

std::vector<CandidateProgram> proposePartial(const Pairs& train, int limit)
{
    return runSearch(train, true, limit).partial;
}

} // namespace emerge
} // namespace cli
} // namespace infocell
