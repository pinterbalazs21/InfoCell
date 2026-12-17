#include "LoopDimensions.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <set>
#include <tuple>

namespace infocell {
namespace cli {
namespace dims {

namespace {

constexpr int kDx[] = { -1, 1, 0, 0, -1, 1, -1, 1 };
constexpr int kDy[] = { 0, 0, -1, 1, -1, -1, 1, 1 };

int H(const Grid& g) { return static_cast<int>(g.size()); }
int W(const Grid& g) { return static_cast<int>(g[0].size()); }

int backgroundOf(const Grid& g)
{
    std::array<int, 10> cnt {};
    for (auto& r : g) {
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

Grid d8Grid(const Grid& g, int t)
{
    int h     = H(g);
    int w     = W(g);
    bool swap = t >= 4;
    Grid out(swap ? w : h, std::vector<int>(swap ? h : w, 0));
    bool fx = t == 1 || t == 3 || t == 6 || t == 7;
    bool fy = t == 2 || t == 3 || t == 5 || t == 7;
    for (int y = 0; y < H(out); ++y) {
        for (int x = 0; x < W(out); ++x) {
            int sx    = swap ? y : x, sy = swap ? x : y;
            out[y][x] = g[fy ? h - 1 - sy : sy][fx ? w - 1 - sx : sx];
        }
    }
    return out;
}

std::optional<Grid> restoreMaskedGrid(const Grid& g, int maskCol, int mode)
{
    int h = H(g), w = W(g);
    bool hasMask = false;
    for (auto& r : g) {
        for (int c : r) {
            if (c == maskCol) {
                hasMask = true;
            }
        }
    }
    if (!hasMask) {
        return {};
    }

    if (mode == 0) {
        int bestArea = w * h + 1;
        std::vector<int> bestPat;
        int bestPx = 0, bestPy = 0;
        for (int area = 1; area < bestArea && area <= (w * h) * 3 / 4; ++area) {
            for (int px = 1; px <= w; ++px) {
                if (area % px || area / px > h) {
                    continue;
                }
                int py = area / px;
                if (px == w && py == h) {
                    continue;
                }
                std::vector<int> pat(px * py, -1);
                bool ok     = true;
                int covered = 0;
                for (int y = 0; y < h && ok; ++y) {
                    for (int x = 0; x < w && ok; ++x) {
                        int c = g[y][x];
                        if (c == maskCol) {
                            continue;
                        }
                        int& slot = pat[(y % py) * px + (x % px)];
                        if (slot == -1) {
                            slot = c;
                            ++covered;
                        } else if (slot != c) {
                            ok = false;
                        }
                    }
                }
                if (ok && covered == px * py) {
                    bestArea = area;
                    bestPx   = px;
                    bestPy   = py;
                    bestPat  = std::move(pat);
                    break;
                }
            }
        }
        if (bestPat.empty()) {
            return {};
        }
        Grid out = g;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                if (out[y][x] == maskCol) {
                    out[y][x] = bestPat[(y % bestPy) * bestPx + (x % bestPx)];
                }
            }
        }
        return out;
    }

    struct SymOp
    {
        std::function<std::pair<int, int>(int, int)> map;
        int agree = 0;
    };
    std::vector<SymOp> validOps;
    auto testOp = [&](std::function<std::pair<int, int>(int, int)> fn) {
        int agree = 0, disagree = 0;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                if (g[y][x] == maskCol) {
                    continue;
                }
                auto [tx, ty] = fn(x, y);
                if (tx < 0 || ty < 0 || tx >= w || ty >= h || (tx == x && ty == y) || g[ty][tx] == maskCol) {
                    continue;
                }
                if (g[ty][tx] == g[y][x]) {
                    ++agree;
                } else {
                    ++disagree;
                }
            }
        }
        if (agree >= 4 && disagree == 0) {
            validOps.push_back({ std::move(fn), agree });
        }
    };

    testOp([w](int x, int y) { return std::make_pair(w - 1 - x, y); });
    testOp([h](int x, int y) { return std::make_pair(x, h - 1 - y); });
    testOp([w, h](int x, int y) { return std::make_pair(w - 1 - x, h - 1 - y); });
    if (w == h) {
        testOp([](int x, int y) { return std::make_pair(y, x); });
        testOp([w](int x, int y) { return std::make_pair(w - 1 - y, w - 1 - x); });
        testOp([w](int x, int y) { return std::make_pair(y, w - 1 - x); });
        testOp([w](int x, int y) { return std::make_pair(w - 1 - y, x); });
    }
    if (validOps.empty()) {
        for (int sx = 2; sx <= 2 * (w - 1) - 2; ++sx) {
            if (sx != w - 1) testOp([sx](int x, int y) { return std::make_pair(sx - x, y); });
        }
        for (int sy = 2; sy <= 2 * (h - 1) - 2; ++sy) {
            if (sy != h - 1) testOp([sy](int x, int y) { return std::make_pair(x, sy - y); });
        }
    }
    if (validOps.empty()) {
        return {};
    }
    std::sort(validOps.begin(), validOps.end(), [](const SymOp& a, const SymOp& b) { return a.agree > b.agree; });

    Grid out = g;
    for (int pass = 0; pass < 3; ++pass) {
        bool left = false;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                if (out[y][x] != maskCol) {
                    continue;
                }
                for (auto& op : validOps) {
                    auto [tx, ty] = op.map(x, y);
                    if (tx >= 0 && ty >= 0 && tx < w && ty < h && out[ty][tx] != maskCol) {
                        out[y][x] = out[ty][tx];
                        break;
                    }
                }
                if (out[y][x] == maskCol) {
                    left = true;
                }
            }
        }
        if (!left) {
            return out;
        }
    }
    return {};
}

std::optional<std::array<int, 4>> findMaskBox(const Grid& g, int maskCol)
{
    int h = H(g), w = W(g);
    std::array<int, 4> bx { w, h, -1, -1 };
    int cnt = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (g[y][x] == maskCol) {
                bx = { std::min(bx[0], x), std::min(bx[1], y), std::max(bx[2], x), std::max(bx[3], y) };
                ++cnt;
            }
        }
    }
    if (cnt == 0 || cnt != (bx[2] - bx[0] + 1) * (bx[3] - bx[1] + 1)) {
        return {};
    }
    return bx;
}

int detectMaskColor(const Grid& g, int rule)
{
    int h = H(g), w = W(g), bg = backgroundOf(g);
    std::array<int, 10> cnt {};
    for (auto& r : g) {
        for (int c : r) {
            ++cnt[c];
        }
    }
    if (rule >= 0 && rule <= 9) {
        return cnt[rule] ? rule : -1;
    }
    int best = -1;
    for (int c = 0; c < 10; ++c) {
        if (!cnt[c]) {
            continue;
        }
        if (rule == 10 && c != bg) {
            auto bx = findMaskBox(g, c);
            if (bx && cnt[c] >= 2) {
                if (best < 0 || cnt[c] < cnt[best]) {
                    best = c;
                }
            }
        } else if (rule == 11) {
            auto bx = findMaskBox(g, c);
            if (bx && cnt[c] >= 2 && cnt[c] * 2 < w * h) {
                if (best < 0 || cnt[c] < cnt[best]) {
                    best = c;
                }
            }
        }
    }
    return best;
}

void solveOccludedPatches(const Pairs& train, std::vector<CandidateProgram>& out)
{
    bool sameSize = std::all_of(train.begin(), train.end(), [](auto& p) {
        return H(p.first) == H(p.second) && W(p.first) == W(p.second);
    });

    std::vector<int> rules { 10, 11 };
    for (int c = 0; c < 10; ++c) {
        if (std::all_of(train.begin(), train.end(), [c](auto& p) {
                bool inHas = false, outHas = false;
                for (auto& r : p.first)
                    for (int v : r) inHas = inHas || (v == c);
                for (auto& r : p.second)
                    for (int v : r) outHas = outHas || (v == c);
                return inHas && !outHas;
            })) {
            rules.push_back(c);
        }
    }

    for (int mode = 0; mode <= 1; ++mode) {
        for (int rule : rules) {
            if (sameSize) {
                bool ok = std::all_of(train.begin(), train.end(), [&](auto& p) {
                    int mc = detectMaskColor(p.first, rule);
                    if (mc < 0) return false;
                    auto r = restoreMaskedGrid(p.first, mc, mode);
                    return r && *r == p.second;
                });
                if (ok) {
                    std::string desc = std::string("restore occluded patch by ") + (mode == 0 ? "periodicity" : "symmetry");
                    out.push_back({ desc, 2.0 + (rule < 10 ? 0.25 : 0.0), [mode, rule](const Grid& in, const TableLoop&) -> std::optional<Grid> {
                                       int mc = detectMaskColor(in, rule);
                                       if (mc < 0) return {};
                                       return restoreMaskedGrid(in, mc, mode);
                                   } });
                }
            } else {
                bool ok = std::all_of(train.begin(), train.end(), [&](auto& p) {
                    int mc = detectMaskColor(p.first, rule);
                    if (mc < 0) return false;
                    auto bx = findMaskBox(p.first, mc);
                    if (!bx || (*bx)[2] - (*bx)[0] + 1 != W(p.second) || (*bx)[3] - (*bx)[1] + 1 != H(p.second)) {
                        return false;
                    }
                    auto r = restoreMaskedGrid(p.first, mc, mode);
                    if (!r) return false;
                    for (int y = (*bx)[1]; y <= (*bx)[3]; ++y) {
                        for (int x = (*bx)[0]; x <= (*bx)[2]; ++x) {
                            if ((*r)[y][x] != p.second[y - (*bx)[1]][x - (*bx)[0]]) {
                                return false;
                            }
                        }
                    }
                    return true;
                });
                if (ok) {
                    std::string desc = std::string("crop occluded patch restored by ") + (mode == 0 ? "periodicity" : "symmetry");
                    out.push_back({ desc, 2.0 + (rule < 10 ? 0.25 : 0.0), [mode, rule](const Grid& in, const TableLoop&) -> std::optional<Grid> {
                                       int mc = detectMaskColor(in, rule);
                                       if (mc < 0) return {};
                                       auto bx = findMaskBox(in, mc);
                                       auto r  = restoreMaskedGrid(in, mc, mode);
                                       if (!bx || !r) return {};
                                       Grid sub;
                                       for (int y = (*bx)[1]; y <= (*bx)[3]; ++y) {
                                           sub.emplace_back((*r)[y].begin() + (*bx)[0], (*r)[y].begin() + (*bx)[2] + 1);
                                       }
                                       return sub;
                                   } });
                }
            }
        }
    }
}

Grid collapseGrid(const Grid& in, int mode)
{
    int h = H(in), w = W(in), bg = backgroundOf(in);
    std::vector<int> keepY, keepX;
    for (int y = 0; y < h; ++y) {
        bool empty   = std::all_of(in[y].begin(), in[y].end(), [&](int c) { return c == bg; });
        bool uniform = std::all_of(in[y].begin(), in[y].end(), [&](int c) { return c == in[y][0]; });
        bool dup     = (y > 0 && in[y] == in[y - 1]);
        if (mode == 0 && !empty) keepY.push_back(y);
        if (mode == 1 && !uniform) keepY.push_back(y);
        if (mode == 2 && !dup) keepY.push_back(y);
        if (mode == 3 && !empty && (keepY.empty() || in[y] != in[keepY.back()])) keepY.push_back(y);
    }
    for (int x = 0; x < w; ++x) {
        bool empty = true, uniform = true, dup = (x > 0);
        for (int y = 0; y < h; ++y) {
            empty   = empty && (in[y][x] == bg);
            uniform = uniform && (in[y][x] == in[0][x]);
            if (x > 0) dup = dup && (in[y][x] == in[y][x - 1]);
        }
        auto sameCol = [&](int x1, int x2) {
            for (int y = 0; y < h; ++y)
                if (in[y][x1] != in[y][x2]) return false;
            return true;
        };
        if (mode == 0 && !empty) keepX.push_back(x);
        if (mode == 1 && !uniform) keepX.push_back(x);
        if (mode == 2 && !dup) keepX.push_back(x);
        if (mode == 3 && !empty && (keepX.empty() || !sameCol(x, keepX.back()))) keepX.push_back(x);
    }
    if (keepY.empty() || keepX.empty()) {
        return {};
    }
    Grid out(keepY.size(), std::vector<int>(keepX.size(), 0));
    for (size_t iy = 0; iy < keepY.size(); ++iy) {
        for (size_t ix = 0; ix < keepX.size(); ++ix) {
            out[iy][ix] = in[keepY[iy]][keepX[ix]];
        }
    }
    return out;
}

void solveRowColCollapse(const Pairs& train, std::vector<CandidateProgram>& out)
{
    const char* names[] = { "non-empty rows and columns", "non-uniform rows and columns", "deduplicated rows and columns", "non-empty deduplicated rows and columns" };
    for (int m = 0; m < 4; ++m) {
        if (std::all_of(train.begin(), train.end(), [m](auto& p) {
                Grid g = collapseGrid(p.first, m);
                return !g.empty() && g == p.second;
            })) {
            out.push_back({ std::string("project to ") + names[m], 2.0 + 0.05 * m, [m](const Grid& in, const TableLoop&) -> std::optional<Grid> {
                               Grid g = collapseGrid(in, m);
                               return g.empty() ? std::optional<Grid> {} : std::optional<Grid>(g);
                           } });
        }
    }
}

std::optional<Grid> extractHalfOrQuad(const Grid& in, bool cropContent, int part)
{
    Grid base = in;
    if (cropContent) {
        int bg = backgroundOf(in);
        int x0 = W(in), y0 = H(in), x1 = -1, y1 = -1;
        for (int y = 0; y < H(in); ++y) {
            for (int x = 0; x < W(in); ++x) {
                if (in[y][x] != bg) {
                    x0 = std::min(x0, x);
                    y0 = std::min(y0, y);
                    x1 = std::max(x1, x);
                    y1 = std::max(y1, y);
                }
            }
        }
        if (x1 < 0) return {};
        base.clear();
        for (int y = y0; y <= y1; ++y) {
            base.emplace_back(in[y].begin() + x0, in[y].begin() + x1 + 1);
        }
    }
    int h = H(base), w = W(base);
    int rx0 = 0, ry0 = 0, rw = w, rh = h;
    if (part < 4) {
        if (w < 2 || h < 2) return {};
        rw  = w / 2;
        rh  = h / 2;
        rx0 = (part & 1) ? (w - rw) : 0;
        ry0 = (part & 2) ? (h - rh) : 0;
    } else if (part == 4 || part == 5) {
        if (w < 2) return {};
        rw  = w / 2;
        rx0 = (part == 5) ? (w - rw) : 0;
    } else {
        if (h < 2) return {};
        rh  = h / 2;
        ry0 = (part == 7) ? (h - rh) : 0;
    }
    if (rw < 1 || rh < 1) return {};
    Grid sub;
    for (int y = ry0; y < ry0 + rh; ++y) {
        sub.emplace_back(base[y].begin() + rx0, base[y].begin() + rx0 + rw);
    }
    return sub;
}

void solveQuadrantsAndMarkerCrops(const Pairs& train, std::vector<CandidateProgram>& out)
{
    const char* pNames[] = { "top-left quadrant", "top-right quadrant", "bottom-left quadrant", "bottom-right quadrant", "left half", "right half", "top half", "bottom half" };
    for (int cc = 0; cc <= 1; ++cc) {
        for (int pt = 0; pt < 8; ++pt) {
            if (std::all_of(train.begin(), train.end(), [cc, pt](auto& p) {
                    auto g = extractHalfOrQuad(p.first, cc == 1, pt);
                    return g && *g == p.second;
                })) {
                std::string desc = std::string(cc ? "crop content, then " : "take ") + pNames[pt];
                out.push_back({ desc, 2.2 + 0.1 * cc, [cc, pt](const Grid& in, const TableLoop&) {
                                   return extractHalfOrQuad(in, cc == 1, pt);
                               } });
            }
        }
    }

    for (int inner = 0; inner <= 1; ++inner) {
        for (int clean = 0; clean <= 1; ++clean) {
            auto runMarkerCrop = [inner, clean](const Grid& in) -> std::optional<Grid> {
                int h = H(in), w = W(in), bg = backgroundOf(in);
                std::array<int, 10> cnt {};
                for (auto& r : in)
                    for (int c : r) ++cnt[c];
                int mc = -1;
                for (int c = 0; c < 10; ++c) {
                    if (c != bg && cnt[c] >= 2 && cnt[c] <= 4 && (mc < 0 || cnt[c] < cnt[mc])) {
                        mc = c;
                    }
                }
                if (mc < 0) return {};
                int x0 = w, y0 = h, x1 = -1, y1 = -1;
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < w; ++x)
                        if (in[y][x] == mc) {
                            x0 = std::min(x0, x);
                            y0 = std::min(y0, y);
                            x1 = std::max(x1, x);
                            y1 = std::max(y1, y);
                        }
                if (inner) {
                    ++x0;
                    ++y0;
                    --x1;
                    --y1;
                }
                if (x0 > x1 || y0 > y1) return {};
                Grid sub;
                for (int y = y0; y <= y1; ++y) {
                    std::vector<int> row(in[y].begin() + x0, in[y].begin() + x1 + 1);
                    if (clean) {
                        for (int& v : row)
                            if (v == mc) v = bg;
                    }
                    sub.push_back(std::move(row));
                }
                return sub;
            };
            if (std::all_of(train.begin(), train.end(), [&](auto& p) {
                    auto g = runMarkerCrop(p.first);
                    return g && *g == p.second;
                })) {
                std::string desc = std::string("crop marker-delimited box") + (inner ? " (inner)" : "") + (clean ? ", erase markers" : "");
                out.push_back({ desc, 2.25 + 0.1 * inner + 0.1 * clean, [runMarkerCrop](const Grid& in, const TableLoop&) {
                                   return runMarkerCrop(in);
                               } });
            }
        }
    }
}

struct PackItem
{
    int color  = 0;
    int size   = 0;
    int x0     = 0;
    int y0     = 0;
    int isSym  = 0;
    int holes  = 0;
};

bool verticalStripes(const Grid& g)
{
    int h = H(g), w = W(g);
    int hTrans = 0, vTrans = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 1; x < w; ++x) {
            hTrans += (g[y][x] != g[y][x - 1]);
        }
    }
    for (int y = 1; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            vTrans += (g[y][x] != g[y - 1][x]);
        }
    }
    if (hTrans != vTrans) {
        return hTrans > vTrans;
    }
    return w >= h;
}

std::vector<PackItem> extractPackItems(const Grid& g, int parseMode)
{
    int h = H(g), w = W(g), bg = backgroundOf(g);
    std::vector<PackItem> items;
    if (parseMode == 3 || parseMode == 6) {
        std::array<int, 10> cnt {};
        std::array<int, 10> fx {}, fy {};
        fx.fill(w);
        fy.fill(h);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                int c = g[y][x];
                ++cnt[c];
                fx[c] = std::min(fx[c], x);
                fy[c] = std::min(fy[c], y);
            }
        }
        int majorFg = -1;
        for (int c = 0; c < 10; ++c) {
            if (c != bg && cnt[c] > 0 && (majorFg < 0 || cnt[c] > cnt[majorFg])) {
                majorFg = c;
            }
        }
        for (int c = 0; c < 10; ++c) {
            if (c != bg && cnt[c] > 0 && (parseMode == 3 || c != majorFg)) {
                items.push_back({ c, cnt[c], fx[c], fy[c], 0, 0 });
            }
        }
        return items;
    }

    if (parseMode == 5) {
        bool hasZero = false;
        for (auto& r : g) {
            for (int c : r) {
                hasZero = hasZero || (c == 0);
            }
        }
        bool vStripes = verticalStripes(g);
        int lastC     = -1;
        if (vStripes) {
            for (int x = 0; x < w; ++x) {
                std::array<int, 10> cnt {};
                for (int y = 0; y < h; ++y) {
                    if (!hasZero || g[y][x] != bg) {
                        ++cnt[g[y][x]];
                    }
                }
                int best = -1;
                for (int c = 0; c < 10; ++c) {
                    if (cnt[c] && (best < 0 || cnt[c] > cnt[best])) {
                        best = c;
                    }
                }
                if (best >= 0 && best != lastC) {
                    items.push_back({ best, cnt[best], x, 0, 0, 0 });
                    lastC = best;
                }
            }
        } else {
            for (int y = 0; y < h; ++y) {
                std::array<int, 10> cnt {};
                for (int x = 0; x < w; ++x) {
                    if (!hasZero || g[y][x] != bg) {
                        ++cnt[g[y][x]];
                    }
                }
                int best = -1;
                for (int c = 0; c < 10; ++c) {
                    if (cnt[c] && (best < 0 || cnt[c] > cnt[best])) {
                        best = c;
                    }
                }
                if (best >= 0 && best != lastC) {
                    items.push_back({ best, cnt[best], 0, y, 0, 0 });
                    lastC = best;
                }
            }
        }
        return items;
    }

    bool eight = (parseMode == 1 || parseMode == 2);
    std::vector<char> seen(w * h, 0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            int idx   = y * w + x;
            bool want = (parseMode == 4) ? (g[y][x] == bg) : (g[y][x] != bg);
            if (seen[idx] || !want) {
                continue;
            }
            int seed = g[y][x];
            std::vector<int> st { idx };
            seen[idx] = 1;
            std::vector<std::pair<int, int>> px;
            std::array<int, 10> oc {};
            int x0 = w, y0 = h, x1 = -1, y1 = -1;
            while (!st.empty()) {
                int u = st.back();
                st.pop_back();
                int ux = u % w, uy = u / w;
                px.push_back({ ux, uy });
                ++oc[g[uy][ux]];
                x0 = std::min(x0, ux);
                y0 = std::min(y0, uy);
                x1 = std::max(x1, ux);
                y1 = std::max(y1, uy);
                for (int d = 0; d < (eight ? 8 : 4); ++d) {
                    int nx = ux + kDx[d], ny = uy + kDy[d];
                    if (nx >= 0 && ny >= 0 && nx < w && ny < h && !seen[ny * w + nx]) {
                        bool m = (parseMode == 2) ? (g[ny][nx] != bg) : (g[ny][nx] == seed);
                        if (m) {
                            seen[ny * w + nx] = 1;
                            st.push_back(ny * w + nx);
                        }
                    }
                }
            }
            int maj = seed;
            for (int c = 0; c < 10; ++c) {
                if (oc[c] > oc[maj]) maj = c;
            }
            int bw = x1 - x0 + 1, bh = y1 - y0 + 1;
            std::vector<std::vector<char>> mask(bh, std::vector<char>(bw, 0));
            for (auto [ux, uy] : px) mask[uy - y0][ux - x0] = 1;
            bool sx = true, sy = true;
            for (int yy = 0; yy < bh; ++yy)
                for (int xx = 0; xx < bw; ++xx) {
                    sx = sx && (mask[yy][xx] == mask[yy][bw - 1 - xx]);
                    sy = sy && (mask[yy][xx] == mask[bh - 1 - yy][xx]);
                }
            items.push_back({ maj, static_cast<int>(px.size()), x0, y0, (sx || sy) ? 1 : 0, 0 });
        }
    }
    return items;
}

void solveObjectPacking(const Pairs& train, std::vector<CandidateProgram>& out)
{
    if (!std::all_of(train.begin(), train.end(), [](auto& p) {
            return W(p.second) * H(p.second) <= 36 && (W(p.second) < W(p.first) || H(p.second) < H(p.first));
        })) {
        return;
    }

    int fw = W(train[0].second), fh = H(train[0].second);
    bool constSize = std::all_of(train.begin(), train.end(), [fw, fh](auto& p) {
        return W(p.second) == fw && H(p.second) == fh;
    });

    const char* pNames[] = { "parts4", "figs8", "multi8", "colors", "bgRegions", "bands", "minorityColors" };
    const char* sNames[] = { "left", "top", "size desc", "size asc", "color asc", "color desc" };

    for (int pm = 0; pm < 7; ++pm) {
        std::vector<std::vector<PackItem>> allItems;
        bool okItems = true;
        for (auto& [in, o] : train) {
            auto it = extractPackItems(in, pm);
            if (it.empty() || it.size() > 36) {
                okItems = false;
                break;
            }
            allItems.push_back(std::move(it));
        }
        if (!okItems) continue;

        for (int sm = 0; sm < 6; ++sm) {
            auto sortVec = [sm](std::vector<PackItem> v) {
                std::stable_sort(v.begin(), v.end(), [sm](const PackItem& a, const PackItem& b) {
                    if (sm == 0 && a.x0 != b.x0) return a.x0 < b.x0;
                    if (sm == 1 && a.y0 != b.y0) return a.y0 < b.y0;
                    if (sm == 2 && a.size != b.size) return a.size > b.size;
                    if (sm == 3 && a.size != b.size) return a.size < b.size;
                    if (sm == 4 && a.color != b.color) return a.color < b.color;
                    if (sm == 5 && a.color != b.color) return a.color > b.color;
                    return a.y0 != b.y0 ? a.y0 < b.y0 : a.x0 < b.x0;
                });
                return v;
            };

            std::vector<int> sizeModes;
            if (std::all_of(train.begin(), train.end(), [&](auto& p) {
                    size_t idx = &p - &train[0];
                    return W(p.second) == static_cast<int>(allItems[idx].size()) && H(p.second) == 1;
                })) {
                sizeModes.push_back(0);
            }
            if (std::all_of(train.begin(), train.end(), [&](auto& p) {
                    size_t idx = &p - &train[0];
                    return H(p.second) == static_cast<int>(allItems[idx].size()) && W(p.second) == 1;
                })) {
                sizeModes.push_back(1);
            }
            if (pm == 5 && std::all_of(train.begin(), train.end(), [&](auto& p) {
                    size_t idx = &p - &train[0];
                    int n      = static_cast<int>(allItems[idx].size());
                    bool vSt   = verticalStripes(p.first);
                    return vSt ? (W(p.second) == n && H(p.second) == 1) : (H(p.second) == n && W(p.second) == 1);
                })) {
                sizeModes.push_back(3);
            }
            if (constSize) {
                sizeModes.push_back(2);
            }

            for (int szm : sizeModes) {
                for (int lay = 0; lay < (szm == 2 ? 3 : 1); ++lay) {
                    auto buildGrid = [szm, lay, fw, fh](const Grid& in, const std::vector<PackItem>& sorted) -> std::optional<Grid> {
                        int n    = static_cast<int>(sorted.size());
                        bool vSt = verticalStripes(in);
                        int ow   = (szm == 0) ? n : (szm == 1 ? 1 : (szm == 3 ? (vSt ? n : 1) : fw));
                        int oh   = (szm == 0) ? 1 : (szm == 1 ? n : (szm == 3 ? (vSt ? 1 : n) : fh));
                        if (ow < 1 || oh < 1 || n > ow * oh) return {};
                        Grid g(oh, std::vector<int>(ow, 0));
                        for (int i = 0; i < n; ++i) {
                            int x = 0, y = 0;
                            if (lay == 0) {
                                y = i / ow;
                                x = i % ow;
                            } else if (lay == 1) {
                                x = i / oh;
                                y = i % oh;
                            } else {
                                y = i / ow;
                                x = (y % 2 == 0) ? (i % ow) : (ow - 1 - (i % ow));
                            }
                            g[y][x] = sorted[i].color;
                        }
                        return g;
                    };

                    bool ok = true;
                    for (size_t pi = 0; pi < train.size() && ok; ++pi) {
                        auto g = buildGrid(train[pi].first, sortVec(allItems[pi]));
                        ok     = g && *g == train[pi].second;
                    }
                    if (ok) {
                        std::string desc = std::string("pack ") + pNames[pm] + " sorted by " + sNames[sm];
                        out.push_back({ desc, 2.3 + 0.05 * lay + 0.05 * pm, [pm, sortVec, buildGrid](const Grid& in, const TableLoop&) -> std::optional<Grid> {
                                           auto it = extractPackItems(in, pm);
                                           if (it.empty()) return {};
                                           return buildGrid(in, sortVec(std::move(it)));
                                       } });
                        break;
                    }
                }
            }
        }
    }

    for (int horiz = 0; horiz <= 1; ++horiz) {
        auto runCountBar = [horiz](const Grid& in) -> std::optional<Grid> {
            int bg = backgroundOf(in);
            int n  = 0, col = -1;
            for (auto& r : in) {
                for (int c : r) {
                    if (c != bg) {
                        ++n;
                        if (col < 0) col = c;
                        else if (col != c) return {};
                    }
                }
            }
            if (n < 1 || n > 30) return {};
            return horiz ? Grid(1, std::vector<int>(n, col)) : Grid(n, std::vector<int>(1, col));
        };
        if (std::all_of(train.begin(), train.end(), [&](auto& p) {
                auto g = runCountBar(p.first);
                return g && *g == p.second;
            })) {
            out.push_back({ std::string("pack foreground count as ") + (horiz ? "1xN row" : "Nx1 column"), 2.1,
                            [runCountBar](const Grid& in, const TableLoop&) { return runCountBar(in); } });
        }
    }
}

void solveAnchorAssemblyAndOverlay(const Pairs& train, std::vector<CandidateProgram>& out)
{
    int fw = W(train[0].second), fh = H(train[0].second);
    bool constSmall = fw <= 9 && fh <= 9 && std::all_of(train.begin(), train.end(), [fw, fh](auto& p) {
        return W(p.second) == fw && H(p.second) == fh && (fw < W(p.first) || fh < H(p.first));
    });

    if (constSmall) {
        for (int ax = 0; ax < fw; ++ax) {
            for (int ay = 0; ay < fh; ++ay) {
                auto runAnchor = [fw, fh, ax, ay](const Grid& in) -> std::optional<Grid> {
                    int h = H(in), w = W(in), bg = backgroundOf(in);
                    std::vector<char> seen(w * h, 0);
                    std::vector<std::vector<std::array<int, 3>>> comps;
                    for (int y = 0; y < h; ++y) {
                        for (int x = 0; x < w; ++x) {
                            int i = y * w + x;
                            if (seen[i] || in[y][x] == bg) continue;
                            std::vector<int> st { i };
                            seen[i] = 1;
                            std::vector<std::array<int, 3>> px;
                            while (!st.empty()) {
                                int u = st.back();
                                st.pop_back();
                                int ux = u % w, uy = u / w;
                                px.push_back({ ux, uy, in[uy][ux] });
                                for (int d = 0; d < 8; ++d) {
                                    int nx = ux + kDx[d], ny = uy + kDy[d];
                                    if (nx >= 0 && ny >= 0 && nx < w && ny < h && !seen[ny * w + nx] && in[ny][nx] != bg) {
                                        seen[ny * w + nx] = 1;
                                        st.push_back(ny * w + nx);
                                    }
                                }
                            }
                            comps.push_back(std::move(px));
                        }
                    }
                    if (comps.size() < 2) return {};
                    int anchorCol = -1;
                    for (int c = 0; c < 10; ++c) {
                        if (c == bg) continue;
                        bool inEvery = true;
                        for (auto& cp : comps) {
                            int k = 0;
                            for (auto& p : cp) k += (p[2] == c);
                            if (k != 1) {
                                inEvery = false;
                                break;
                            }
                        }
                        if (inEvery) {
                            anchorCol = c;
                            break;
                        }
                    }
                    if (anchorCol < 0) return {};
                    Grid canvas(fh, std::vector<int>(fw, bg));
                    canvas[ay][ax] = anchorCol;
                    for (auto& cp : comps) {
                        int cx = 0, cy = 0;
                        for (auto& p : cp) {
                            if (p[2] == anchorCol) {
                                cx = p[0];
                                cy = p[1];
                            }
                        }
                        for (auto& p : cp) {
                            int tx = ax + (p[0] - cx), ty = ay + (p[1] - cy);
                            if (tx < 0 || ty < 0 || tx >= fw || ty >= fh) return {};
                            if (p[2] != anchorCol) {
                                if (canvas[ty][tx] != bg && canvas[ty][tx] != p[2]) return {};
                                canvas[ty][tx] = p[2];
                            }
                        }
                    }
                    return canvas;
                };
                if (std::all_of(train.begin(), train.end(), [&](auto& p) {
                        auto g = runAnchor(p.first);
                        return g && *g == p.second;
                    })) {
                    out.push_back({ "assemble objects on shared anchor pixel", 2.15,
                                    [runAnchor](const Grid& in, const TableLoop&) { return runAnchor(in); } });
                    break;
                }
            }
        }
    }

    for (int eight = 0; eight <= 1; ++eight) {
        auto runEqualBoxOverlay = [eight](const Grid& in) -> std::optional<Grid> {
            int h = H(in), w = W(in), bg = backgroundOf(in);
            std::vector<char> seen(w * h, 0);
            struct BoxObj
            {
                int x0, y0, bw, bh, size;
                std::vector<std::array<int, 3>> px;
            };
            std::vector<BoxObj> bos;
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    int i = y * w + x;
                    if (seen[i] || in[y][x] == bg) continue;
                    std::vector<int> st { i };
                    seen[i] = 1;
                    int x0 = w, y0 = h, x1 = -1, y1 = -1;
                    std::vector<std::array<int, 3>> px;
                    while (!st.empty()) {
                        int u = st.back();
                        st.pop_back();
                        int ux = u % w, uy = u / w;
                        px.push_back({ ux, uy, in[uy][ux] });
                        x0 = std::min(x0, ux);
                        y0 = std::min(y0, uy);
                        x1 = std::max(x1, ux);
                        y1 = std::max(y1, uy);
                        for (int d = 0; d < (eight ? 8 : 4); ++d) {
                            int nx = ux + kDx[d], ny = uy + kDy[d];
                            if (nx >= 0 && ny >= 0 && nx < w && ny < h && !seen[ny * w + nx] && in[ny][nx] != bg) {
                                seen[ny * w + nx] = 1;
                                st.push_back(ny * w + nx);
                            }
                        }
                    }
                    bos.push_back({ x0, y0, x1 - x0 + 1, y1 - y0 + 1, static_cast<int>(px.size()), std::move(px) });
                }
            }
            if (bos.size() < 2) return {};
            int bw = bos[0].bw, bh = bos[0].bh;
            for (auto& bo : bos) {
                if (bo.bw != bw || bo.bh != bh) return {};
            }
            std::stable_sort(bos.begin(), bos.end(), [](const BoxObj& a, const BoxObj& b) { return a.size > b.size; });
            Grid canvas(bh, std::vector<int>(bw, bg));
            for (auto& bo : bos) {
                for (auto& p : bo.px) {
                    canvas[p[1] - bo.y0][p[0] - bo.x0] = p[2];
                }
            }
            return canvas;
        };
        if (std::all_of(train.begin(), train.end(), [&](auto& p) {
                auto g = runEqualBoxOverlay(p.first);
                return g && *g == p.second;
            })) {
            out.push_back({ "overlay equal-box objects", 2.2 + 0.05 * eight,
                            [runEqualBoxOverlay](const Grid& in, const TableLoop&) { return runEqualBoxOverlay(in); } });
        }
    }
}

void solvePeriodicExtensionAndFgScale(const Pairs& train, std::vector<CandidateProgram>& out)
{
    bool sameW = std::all_of(train.begin(), train.end(), [](auto& p) { return W(p.first) == W(p.second) && H(p.second) > H(p.first); });
    if (sameW) {
        int addH  = H(train[0].second) - H(train[0].first);
        int numH  = H(train[0].second), denH = H(train[0].first);
        bool isAdd = std::all_of(train.begin(), train.end(), [addH](auto& p) { return H(p.second) == H(p.first) + addH; });
        bool isRat = std::all_of(train.begin(), train.end(), [numH, denH](auto& p) { return H(p.second) * denH == H(p.first) * numH; });
        for (int mode = 0; mode < 2; ++mode) {
            if ((mode == 0 && !isAdd) || (mode == 1 && !isRat)) continue;
            auto runExtY = [mode, addH, numH, denH](const Grid& in) -> std::optional<Grid> {
                int h = H(in), w = W(in);
                int oh = (mode == 0) ? (h + addH) : (h * numH / denH);
                if (oh < 1 || oh > 30) return {};
                int py = h;
                for (int p = 1; p < h; ++p) {
                    bool ok = true;
                    for (int y = p; y < h && ok; ++y) ok = (in[y] == in[y % p]);
                    if (ok) {
                        py = p;
                        break;
                    }
                }
                Grid res(oh, std::vector<int>(w, 0));
                for (int y = 0; y < oh; ++y) res[y] = in[y % py];
                return res;
            };
            if (std::all_of(train.begin(), train.end(), [&](auto& p) {
                    auto g = runExtY(p.first);
                    return g && *g == p.second;
                })) {
                out.push_back({ "extend vertical period to target height", 2.1 + 0.05 * mode,
                                [runExtY](const Grid& in, const TableLoop&) { return runExtY(in); } });
                break;
            }
        }
    }

    auto fgCount = [](const Grid& g) {
        int bg = backgroundOf(g), n = 0;
        for (auto& r : g)
            for (int c : r) n += (c != bg);
        return n;
    };
    if (std::all_of(train.begin(), train.end(), [&](auto& p) {
            int k = fgCount(p.first);
            return k > 1 && W(p.second) == W(p.first) * k && H(p.second) == H(p.first) * k && W(p.second) <= 30 && H(p.second) <= 30;
        })) {
        auto runFgScale = [fgCount](const Grid& in) -> std::optional<Grid> {
            int k = fgCount(in);
            if (k < 1 || W(in) * k > 30 || H(in) * k > 30) return {};
            Grid res(H(in) * k, std::vector<int>(W(in) * k, 0));
            for (int y = 0; y < H(res); ++y)
                for (int x = 0; x < W(res); ++x) res[y][x] = in[y / k][x / k];
            return res;
        };
        if (std::all_of(train.begin(), train.end(), [&](auto& p) {
                auto g = runFgScale(p.first);
                return g && *g == p.second;
            })) {
            out.push_back({ "scale grid by foreground pixel count", 1.9,
                            [runFgScale](const Grid& in, const TableLoop&) { return runFgScale(in); } });
        }
    }

    auto extractPeriodTile = [](const Grid& in) -> std::optional<Grid> {
        int h = H(in), w = W(in);
        for (int area = 1; area < w * h; ++area) {
            for (int py = 1; py <= h; ++py) {
                if (area % py || area / py > w) continue;
                int px = area / py;
                if (w % px != 0 || h % py != 0) continue;
                bool ok = true;
                for (int y = 0; y < h && ok; ++y) {
                    for (int x = 0; x < w && ok; ++x) {
                        ok = (in[y][x] == in[y % py][x % px]);
                    }
                }
                if (ok) {
                    Grid sub(py, std::vector<int>(px, 0));
                    for (int y = 0; y < py; ++y) {
                        for (int x = 0; x < px; ++x) {
                            sub[y][x] = in[y][x];
                        }
                    }
                    return sub;
                }
            }
        }
        return {};
    };
    if (std::all_of(train.begin(), train.end(), [&](auto& p) {
            auto g = extractPeriodTile(p.first);
            return g && *g == p.second;
        })) {
        out.push_back({ "extract fundamental repeating period tile", 1.9,
                        [extractPeriodTile](const Grid& in, const TableLoop&) { return extractPeriodTile(in); } });
    }

    int fw = W(train[0].second), fh = H(train[0].second);
    bool constFixed = fw <= 15 && fh <= 15 && std::all_of(train.begin(), train.end(), [fw, fh](auto& p) {
        return W(p.second) == fw && H(p.second) == fh && fw < W(p.first) && fh < H(p.first);
    });
    if (constFixed) {
        for (int op = 0; op < 3; ++op) {
            auto runCornerOverlay = [fw, fh, op](const Grid& in) -> std::optional<Grid> {
                int h = H(in), w = W(in), bg = backgroundOf(in);
                if (w < fw || h < fh) return {};
                const std::pair<int, int> offs[4] = { { 0, 0 }, { w - fw, 0 }, { 0, h - fh }, { w - fw, h - fh } };
                Grid res(fh, std::vector<int>(fw, bg));
                for (int y = 0; y < fh; ++y) {
                    for (int x = 0; x < fw; ++x) {
                        int nonBg = 0, col = bg;
                        for (auto [ox, oy] : offs) {
                            int v = in[oy + y][ox + x];
                            if (v != bg) {
                                ++nonBg;
                                if (col == bg) col = v;
                            }
                        }
                        if (op == 0 && nonBg >= 1) res[y][x] = col;
                        if (op == 1 && nonBg == 4) res[y][x] = col;
                        if (op == 2 && (nonBg % 2 == 1)) res[y][x] = col;
                    }
                }
                return res;
            };
            if (std::all_of(train.begin(), train.end(), [&](auto& p) {
                    auto g = runCornerOverlay(p.first);
                    return g && *g == p.second;
                })) {
                const char* opNames[] = { "OR", "AND", "XOR" };
                out.push_back({ std::string("overlay 4 corner subgrids (") + opNames[op] + ")", 1.95 + 0.05 * op,
                                [runCornerOverlay](const Grid& in, const TableLoop&) { return runCornerOverlay(in); } });
            }
        }
    }

    for (int pm = 0; pm <= 2; ++pm) {
        for (int diagMode = 0; diagMode <= 1; ++diagMode) {
            int outCol = -1;
            bool okMat = true;
            for (auto& [in, o] : train) {
                auto items = extractPackItems(in, pm);
                int n      = static_cast<int>(items.size());
                if (n < 1 || n > 20 || W(o) != n || H(o) != n) {
                    okMat = false;
                    break;
                }
                int bg = backgroundOf(in);
                int c  = -1;
                for (int y = 0; y < n && okMat; ++y) {
                    for (int x = 0; x < n && okMat; ++x) {
                        bool onD = (diagMode == 0) ? (x == y) : (x == n - 1 - y);
                        if (!onD) {
                            okMat = (o[y][x] == bg);
                        } else {
                            if (o[y][x] == bg) okMat = false;
                            else if (c < 0) c = o[y][x];
                            else if (c != o[y][x]) okMat = false;
                        }
                    }
                }
                if (!okMat || c < 0) {
                    okMat = false;
                    break;
                }
                if (outCol < 0) outCol = c;
                else if (outCol != c) okMat = false;
            }
            if (okMat && outCol >= 0) {
                const char* pNames[] = { "parts4", "figs8", "multi8" };
                out.push_back({ std::string("object-count ") + (diagMode == 0 ? "diagonal" : "anti-diagonal") + " matrix (" + pNames[pm] + ")", 2.0 + 0.05 * pm,
                                [pm, diagMode, outCol](const Grid& in, const TableLoop&) -> std::optional<Grid> {
                                    int bg     = backgroundOf(in);
                                    auto items = extractPackItems(in, pm);
                                    int n      = static_cast<int>(items.size());
                                    if (n < 1 || n > 30) return {};
                                    Grid res(n, std::vector<int>(n, bg));
                                    for (int i = 0; i < n; ++i) {
                                        res[i][diagMode == 0 ? i : (n - 1 - i)] = outCol;
                                    }
                                    return res;
                                } });
            }
        }
    }

    if ((fh == 1 || fw == 1) && std::all_of(train.begin(), train.end(), [fw, fh](auto& p) { return W(p.second) == fw && H(p.second) == fh; })) {
        int barLen = std::max(fw, fh);
        bool horiz = (fh == 1);
        for (int col = 1; col < 10; ++col) {
            for (int kind = 0; kind <= 1; ++kind) {
                auto countMotif = [col, kind](const Grid& in) {
                    int h = H(in), w = W(in);
                    if (kind == 0) {
                        std::vector<char> used(w * h, 0);
                        int cnt = 0;
                        for (int y = 0; y + 1 < h; ++y) {
                            for (int x = 0; x + 1 < w; ++x) {
                                if (!used[y * w + x] && !used[y * w + x + 1] && !used[(y + 1) * w + x] && !used[(y + 1) * w + x + 1]
                                    && in[y][x] == col && in[y][x + 1] == col && in[y + 1][x] == col && in[y + 1][x + 1] == col) {
                                    bool isolated = true;
                                    for (int dy = -1; dy <= 2 && isolated; ++dy) {
                                        for (int dx = -1; dx <= 2 && isolated; ++dx) {
                                            if (dx >= 0 && dx <= 1 && dy >= 0 && dy <= 1) continue;
                                            int nx = x + dx, ny = y + dy;
                                            if ((dx == -1 || dx == 2) && (dy == -1 || dy == 2)) continue;
                                            if (nx >= 0 && ny >= 0 && nx < w && ny < h && in[ny][nx] == col) isolated = false;
                                        }
                                    }
                                    if (isolated) {
                                        used[y * w + x] = used[y * w + x + 1] = used[(y + 1) * w + x] = used[(y + 1) * w + x + 1] = 1;
                                        ++cnt;
                                    }
                                }
                            }
                        }
                        return cnt;
                    }
                    auto items = extractPackItems(in, 0);
                    int cnt    = 0;
                    for (auto& it : items) cnt += (it.color == col);
                    return cnt;
                };
                auto runFixedHist = [barLen, horiz, col, countMotif](const Grid& in) -> std::optional<Grid> {
                    int bg = backgroundOf(in);
                    int k  = countMotif(in);
                    if (k < 0 || k > barLen) return {};
                    Grid res(horiz ? 1 : barLen, std::vector<int>(horiz ? barLen : 1, bg));
                    for (int i = 0; i < k; ++i) {
                        if (horiz) res[0][i] = col;
                        else res[i][0] = col;
                    }
                    return res;
                };
                if (std::all_of(train.begin(), train.end(), [&](auto& p) {
                        auto g = runFixedHist(p.first);
                        return g && *g == p.second;
                    })) {
                    out.push_back({ std::string("count ") + (kind == 0 ? "2x2 squares" : "parts") + " of color " + std::to_string(col) + " into fixed bar", 1.95 + 0.05 * kind,
                                    [runFixedHist](const Grid& in, const TableLoop&) { return runFixedHist(in); } });
                }
            }
        }
    }
}

} // namespace

std::vector<CandidateProgram> solveAll(const Pairs& train)
{
    std::vector<CandidateProgram> ret;
    solveOccludedPatches(train, ret);
    solveRowColCollapse(train, ret);
    solveQuadrantsAndMarkerCrops(train, ret);
    solveObjectPacking(train, ret);
    solveAnchorAssemblyAndOverlay(train, ret);
    solvePeriodicExtensionAndFgScale(train, ret);
    std::stable_sort(ret.begin(), ret.end(), [](const CandidateProgram& a, const CandidateProgram& b) { return a.cost < b.cost; });
    return ret;
}

} // namespace dims
} // namespace cli
} // namespace infocell
