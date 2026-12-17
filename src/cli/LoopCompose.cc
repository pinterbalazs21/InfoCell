#include "LoopCompose.h"
#include "LoopCorrespondence.h"
#include "LoopDimensions.h"
#include "LoopEmerge.h"
#include "LoopFeatures.h"
#include "LoopInduction.h"
#include "LoopObjects.h"
#include "LoopRelational.h"
#include "LoopScript.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <set>
#include <tuple>
#include <unordered_set>

namespace infocell {
namespace cli {
namespace compose {

namespace {

bool gUseCorrespondence = false;
bool gUseInduction      = false;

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

int pickColorByRule(const Grid& g, int rule)
{
    int bg = backgroundOf(g);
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
        if (!cnt[c]) continue;
        if (rule == 10 && c != bg) {
            if (best < 0 || cnt[c] < cnt[best]) best = c;
        } else if (rule == 11) {
            if (best < 0 || cnt[c] < cnt[best]) best = c;
        }
    }
    if (best >= 0) {
        int ties = 0;
        for (int c = 0; c < 10; ++c) {
            if (cnt[c] == cnt[best] && (rule == 11 || c != bg)) ++ties;
        }
        if (ties > 1) return -1;
    }
    return best;
}

int uniqueDiffColor(const Pairs& train)
{
    int col = -1;
    for (auto& [in, out] : train) {
        if (H(in) != H(out) || W(in) != W(out)) return -1;
        for (int y = 0; y < H(in); ++y) {
            for (int x = 0; x < W(in); ++x) {
                if (in[y][x] != out[y][x]) {
                    if (col < 0) col = out[y][x];
                    else if (col != out[y][x]) return -1;
                }
            }
        }
    }
    return col;
}

void solveSeedAndBouncingRays(const Pairs& train, std::vector<CandidateProgram>& out)
{
    if (!std::all_of(train.begin(), train.end(), [](auto& p) { return H(p.first) == H(p.second) && W(p.first) == W(p.second); })) {
        return;
    }
    int diffCol = uniqueDiffColor(train);

    const std::vector<std::vector<int>> dirSets = {
        { 4, 5, 6, 7 },
        { 4, 5 },
        { 6, 7 },
        { 0, 1, 2, 3 },
        { 0, 1, 2, 3, 4, 5, 6, 7 }
    };
    const char* dsNames[] = { "4 diagonals", "upper diagonals", "lower diagonals", "4 orthogonals", "8 rays" };

    for (int rule : { 10, 11 }) {
        for (int ds = 0; ds < static_cast<int>(dirSets.size()); ++ds) {
            for (int yOff : { 0, -1, 1 }) {
                if (yOff != 0 && ds != 1 && ds != 2) continue;
                for (int writeMode = 0; writeMode < 3; ++writeMode) {
                    for (int useDiffCol = 0; useDiffCol <= (diffCol >= 0 ? 1 : 0); ++useDiffCol) {
                        auto runSeedRay = [rule, dirs = dirSets[ds], yOff, writeMode, useDiffCol, diffCol](const Grid& in) -> std::optional<Grid> {
                            int h = H(in), w = W(in), bg = backgroundOf(in);
                            int sc = pickColorByRule(in, rule);
                            if (sc < 0) return {};
                            int paintCol = useDiffCol ? diffCol : sc;
                            Grid res     = in;
                            int seeds    = 0;
                            for (int y = 0; y < h; ++y) {
                                for (int x = 0; x < w; ++x) {
                                    if (in[y][x] != sc) continue;
                                    ++seeds;
                                    int sy = y + yOff;
                                    if (sy < 0 || sy >= h) continue;
                                    if (yOff != 0 && (writeMode == 1 || in[sy][x] == bg)) {
                                        res[sy][x] = paintCol;
                                    }
                                    for (int d : dirs) {
                                        int cx = x + kDx[d], cy = sy + kDy[d];
                                        while (cx >= 0 && cy >= 0 && cx < w && cy < h) {
                                            if (writeMode == 2 && in[cy][cx] != bg) {
                                                break;
                                            }
                                            if (writeMode == 1 || in[cy][cx] == bg) {
                                                res[cy][cx] = paintCol;
                                            }
                                            cx += kDx[d];
                                            cy += kDy[d];
                                        }
                                    }
                                }
                            }
                            return (seeds > 0 && seeds <= 12) ? std::optional<Grid>(res) : std::nullopt;
                        };
                        if (std::all_of(train.begin(), train.end(), [&](auto& p) {
                                auto g = runSeedRay(p.first);
                                return g && *g == p.second;
                            })) {
                            std::string desc = std::string("while in bounds: shoot ") + dsNames[ds] + " from seed pixels";
                            out.push_back({ desc, 1.9 + 0.05 * ds + (yOff != 0 ? 0.1 : 0.0) + 0.05 * useDiffCol,
                                            [runSeedRay](const Grid& in, const TableLoop&) { return runSeedRay(in); } });
                        }
                    }
                }
            }
        }
    }

    auto runArrowRay = [](const Grid& in) -> std::optional<Grid> {
        int h = H(in), w = W(in), bg = backgroundOf(in);
        std::vector<char> seen(w * h, 0);
        Grid res  = in;
        int fired = 0;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                int idx = y * w + x;
                if (seen[idx] || in[y][x] == bg) continue;
                std::vector<int> st { idx };
                seen[idx] = 1;
                std::vector<std::array<int, 3>> px;
                std::array<int, 10> cnt {};
                while (!st.empty()) {
                    int u = st.back();
                    st.pop_back();
                    int ux = u % w, uy = u / w;
                    px.push_back({ ux, uy, in[uy][ux] });
                    ++cnt[in[uy][ux]];
                    for (int d = 0; d < 8; ++d) {
                        int nx = ux + kDx[d], ny = uy + kDy[d];
                        if (nx >= 0 && ny >= 0 && nx < w && ny < h && !seen[ny * w + nx] && in[ny][nx] != bg) {
                            seen[ny * w + nx] = 1;
                            st.push_back(ny * w + nx);
                        }
                    }
                }
                int cols = 0, tipCol = -1, bodyCol = -1;
                for (int c = 0; c < 10; ++c) {
                    if (!cnt[c]) continue;
                    ++cols;
                    if (cnt[c] == 1) tipCol = c;
                    else if (cnt[c] >= 3) bodyCol = c;
                }
                if (cols != 2 || tipCol < 0 || bodyCol < 0) continue;
                int tx = 0, ty = 0;
                double bx = 0, by = 0;
                int bn = 0;
                for (auto& p : px) {
                    if (p[2] == tipCol) {
                        tx = p[0];
                        ty = p[1];
                    } else {
                        bx += p[0];
                        by += p[1];
                        ++bn;
                    }
                }
                bx /= bn;
                by /= bn;
                double vx = tx - bx, vy = ty - by;
                int dx = 0, dy = 0;
                if (std::abs(vx) > std::abs(vy)) dx = (vx > 0) ? 1 : -1;
                else dy = (vy > 0) ? 1 : -1;
                int cx = tx + dx, cy = ty + dy;
                while (cx >= 0 && cy >= 0 && cx < w && cy < h) {
                    if (res[cy][cx] == bg) res[cy][cx] = tipCol;
                    cx += dx;
                    cy += dy;
                }
                ++fired;
            }
        }
        return fired > 0 ? std::optional<Grid>(res) : std::nullopt;
    };
    if (std::all_of(train.begin(), train.end(), [&](auto& p) {
            auto g = runArrowRay(p.first);
            return g && *g == p.second;
        })) {
        out.push_back({ "while in bounds: shoot ray from arrow tip away from body", 1.9,
                        [runArrowRay](const Grid& in, const TableLoop&) { return runArrowRay(in); } });
    }

    for (int bounce = 0; bounce <= 1; ++bounce) {
        for (int useDiff = 0; useDiff <= (diffCol >= 0 ? 1 : 0); ++useDiff) {
            auto runDiagPointer = [bounce, useDiff, diffCol](const Grid& in) -> std::optional<Grid> {
                int h = H(in), w = W(in), bg = backgroundOf(in);
                std::vector<char> seen(w * h, 0);
                int ptrCol = -1;
                std::vector<std::pair<int, int>> ptrPx;
                for (int y = 0; y < h; ++y) {
                    for (int x = 0; x < w; ++x) {
                        int idx = y * w + x;
                        if (seen[idx] || in[y][x] == bg) continue;
                        int col = in[y][x];
                        std::vector<int> st { idx };
                        seen[idx] = 1;
                        std::vector<std::pair<int, int>> px;
                        int x0 = w, y0 = h, x1 = -1, y1 = -1;
                        while (!st.empty()) {
                            int u = st.back();
                            st.pop_back();
                            int ux = u % w, uy = u / w;
                            px.push_back({ ux, uy });
                            x0 = std::min(x0, ux);
                            y0 = std::min(y0, uy);
                            x1 = std::max(x1, ux);
                            y1 = std::max(y1, uy);
                            for (int d = 0; d < 8; ++d) {
                                int nx = ux + kDx[d], ny = uy + kDy[d];
                                if (nx >= 0 && ny >= 0 && nx < w && ny < h && !seen[ny * w + nx] && in[ny][nx] == col) {
                                    seen[ny * w + nx] = 1;
                                    st.push_back(ny * w + nx);
                                }
                            }
                        }
                        int sz = static_cast<int>(px.size());
                        if (sz >= 2 && sz <= 4 && x1 - x0 == sz - 1 && y1 - y0 == sz - 1) {
                            std::sort(px.begin(), px.end());
                            bool diag1 = true, diag2 = true;
                            for (int i = 0; i < sz; ++i) {
                                diag1 = diag1 && (px[i].first == x0 + i && px[i].second == y0 + i);
                                diag2 = diag2 && (px[i].first == x0 + i && px[i].second == y1 - i);
                            }
                            if (diag1 || diag2) {
                                ptrCol = col;
                                ptrPx  = std::move(px);
                            }
                        }
                    }
                }
                if (ptrCol < 0) return {};
                auto a  = ptrPx.front();
                auto b  = ptrPx.back();
                int sdx = (b.first > a.first) ? 1 : -1;
                int sdy = (b.second > a.second) ? 1 : -1;
                int sx = -1, sy = -1, dx = 0, dy = 0;
                int nx1 = b.first + sdx, ny1 = b.second + sdy;
                int nx0 = a.first - sdx, ny0 = a.second - sdy;
                bool open1 = (nx1 >= 0 && ny1 >= 0 && nx1 < w && ny1 < h && in[ny1][nx1] == bg);
                bool open0 = (nx0 >= 0 && ny0 >= 0 && nx0 < w && ny0 < h && in[ny0][nx0] == bg);
                if (open1 && !open0) {
                    sx = b.first;
                    sy = b.second;
                    dx = sdx;
                    dy = sdy;
                } else if (open0 && !open1) {
                    sx = a.first;
                    sy = a.second;
                    dx = -sdx;
                    dy = -sdy;
                } else {
                    return {};
                }
                int rayCol = useDiff ? diffCol : ptrCol;
                Grid res   = in;
                int cx = sx, cy = sy;
                for (int step = 0; step < 200; ++step) {
                    auto blocked = [&](int tx, int ty) {
                        return tx >= 0 && ty >= 0 && tx < w && ty < h && in[ty][tx] != bg;
                    };
                    auto oob = [&](int tx, int ty) {
                        return tx < 0 || ty < 0 || tx >= w || ty >= h;
                    };
                    int nx = cx + dx, ny = cy + dy;
                    if (oob(nx, ny)) break;
                    if (blocked(nx, ny)) {
                        if (!bounce) break;
                        bool bx = !oob(cx + dx, cy) && blocked(cx + dx, cy);
                        bool by = !oob(cx, cy + dy) && blocked(cx, cy + dy);
                        if (bx && !by) dx = -dx;
                        else if (by && !bx) dy = -dy;
                        else {
                            dx = -dx;
                            dy = -dy;
                        }
                        nx = cx + dx;
                        ny = cy + dy;
                        if (oob(nx, ny) || blocked(nx, ny)) break;
                    }
                    cx = nx;
                    cy = ny;
                    if (res[cy][cx] == bg) {
                        res[cy][cx] = rayCol;
                    }
                }
                return res;
            };
            if (std::all_of(train.begin(), train.end(), [&](auto& p) {
                    auto g = runDiagPointer(p.first);
                    return g && *g == p.second;
                })) {
                std::string desc = std::string("while in bounds: shoot diagonal pointer ray") + (bounce ? " with wall reflection" : "");
                out.push_back({ desc, 1.95 + 0.05 * bounce + 0.05 * useDiff,
                                [runDiagPointer](const Grid& in, const TableLoop&) { return runDiagPointer(in); } });
            }
        }
    }

    if (diffCol >= 0) {
        auto runConcaveLeak = [diffCol](const Grid& in) -> std::optional<Grid> {
            int h = H(in), w = W(in), bg = backgroundOf(in);
            int x0 = w, y0 = h, x1 = -1, y1 = -1, wallCol = -1;
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    if (in[y][x] != bg) {
                        if (wallCol < 0) wallCol = in[y][x];
                        else if (wallCol != in[y][x]) return {};
                        x0 = std::min(x0, x);
                        y0 = std::min(y0, y);
                        x1 = std::max(x1, x);
                        y1 = std::max(y1, y);
                    }
                }
            }
            if (wallCol < 0 || x1 - x0 < 3 || y1 - y0 < 3) return {};
            Grid res = in;
            for (int y = y0 + 1; y < y1; ++y) {
                for (int x = x0 + 1; x < x1; ++x) {
                    if (res[y][x] == bg) res[y][x] = diffCol;
                }
            }
            int gaps = 0;
            auto shoot = [&](int gx, int gy, int dx, int dy) {
                ++gaps;
                int cx = gx, cy = gy;
                while (cx >= 0 && cy >= 0 && cx < w && cy < h && res[cy][cx] == bg) {
                    res[cy][cx] = diffCol;
                    cx += dx;
                    cy += dy;
                }
            };
            for (int x = x0 + 1; x < x1; ++x) {
                if (in[y0][x] == bg) shoot(x, y0, 0, -1);
                if (in[y1][x] == bg) shoot(x, y1, 0, 1);
            }
            for (int y = y0 + 1; y < y1; ++y) {
                if (in[y][x0] == bg) shoot(x0, y, -1, 0);
                if (in[y][x1] == bg) shoot(x1, y, 1, 0);
            }
            return (gaps >= 1 && gaps <= 4) ? std::optional<Grid>(res) : std::nullopt;
        };
        if (std::all_of(train.begin(), train.end(), [&](auto& p) {
                auto g = runConcaveLeak(p.first);
                return g && *g == p.second;
            })) {
            out.push_back({ "fill open container box and shoot ray through gap", 1.9,
                            [runConcaveLeak](const Grid& in, const TableLoop&) { return runConcaveLeak(in); } });
        }
    }
}

struct SepGrid
{
    int sep = -1;
    int bg  = 0;
    std::vector<std::pair<int, int>> xs;
    std::vector<std::pair<int, int>> ys;
};

std::optional<SepGrid> detectSepGrid(const Grid& g)
{
    int h = H(g), w = W(g), bg = backgroundOf(g);
    std::array<int, 10> cnt {};
    for (auto& r : g)
        for (int c : r) ++cnt[c];
    for (int s = 0; s < 10; ++s) {
        if (s == bg || !cnt[s]) continue;
        std::vector<char> rSep(h, 0), cSep(w, 0);
        int lines = 0;
        for (int y = 0; y < h; ++y) {
            rSep[y] = std::all_of(g[y].begin(), g[y].end(), [s](int c) { return c == s; });
            lines += rSep[y];
        }
        for (int x = 0; x < w; ++x) {
            bool all = true;
            for (int y = 0; y < h && all; ++y) all = (g[y][x] == s);
            cSep[x] = all;
            lines += all;
        }
        if (!lines) continue;
        auto buildRanges = [](const std::vector<char>& sepLine) {
            std::vector<std::pair<int, int>> r;
            int st = -1;
            for (int i = 0; i <= static_cast<int>(sepLine.size()); ++i) {
                bool isS = (i == static_cast<int>(sepLine.size())) || sepLine[i];
                if (!isS && st < 0) st = i;
                if (isS && st >= 0) {
                    r.push_back({ st, i - 1 });
                    st = -1;
                }
            }
            return r;
        };
        auto xs = buildRanges(cSep), ys = buildRanges(rSep);
        if (xs.size() >= 2 && ys.size() >= 2) {
            return SepGrid { s, bg, std::move(xs), std::move(ys) };
        }
    }
    return {};
}

void solveCellAndLatticeLoops(const Pairs& train, std::vector<CandidateProgram>& out)
{
    if (!std::all_of(train.begin(), train.end(), [](auto& p) { return H(p.first) == H(p.second) && W(p.first) == W(p.second); })) {
        return;
    }

    for (int axisMode = 0; axisMode < 3; ++axisMode) {
        auto runCellBridge = [axisMode](const Grid& in) -> std::optional<Grid> {
            auto sg = detectSepGrid(in);
            if (!sg) return {};
            int nx = static_cast<int>(sg->xs.size()), ny = static_cast<int>(sg->ys.size());
            std::vector<int> cellCol(nx * ny, sg->bg);
            for (int cy = 0; cy < ny; ++cy) {
                for (int cx = 0; cx < nx; ++cx) {
                    int found = sg->bg;
                    for (int y = sg->ys[cy].first; y <= sg->ys[cy].second; ++y) {
                        for (int x = sg->xs[cx].first; x <= sg->xs[cx].second; ++x) {
                            int v = in[y][x];
                            if (v != sg->bg && v != sg->sep) {
                                if (found == sg->bg) found = v;
                                else if (found != v) return {};
                            }
                        }
                    }
                    cellCol[cy * nx + cx] = found;
                }
            }
            Grid res    = in;
            int bridged = 0;
            auto fillCell = [&](int cx, int cy, int col) {
                ++bridged;
                for (int y = sg->ys[cy].first; y <= sg->ys[cy].second; ++y) {
                    for (int x = sg->xs[cx].first; x <= sg->xs[cx].second; ++x) {
                        res[y][x] = col;
                    }
                }
            };
            if (axisMode != 2) {
                for (int cy = 0; cy < ny; ++cy) {
                    for (int x1 = 0; x1 < nx; ++x1) {
                        int c = cellCol[cy * nx + x1];
                        if (c == sg->bg) continue;
                        for (int x2 = x1 + 2; x2 < nx; ++x2) {
                            if (cellCol[cy * nx + x2] == c) {
                                bool clear = true;
                                for (int xm = x1 + 1; xm < x2; ++xm) {
                                    if (cellCol[cy * nx + xm] != sg->bg && cellCol[cy * nx + xm] != c) clear = false;
                                }
                                if (clear) {
                                    for (int xm = x1 + 1; xm < x2; ++xm) fillCell(xm, cy, c);
                                }
                            }
                        }
                    }
                }
            }
            if (axisMode != 1) {
                for (int cx = 0; cx < nx; ++cx) {
                    for (int y1 = 0; y1 < ny; ++y1) {
                        int c = cellCol[y1 * nx + cx];
                        if (c == sg->bg) continue;
                        for (int y2 = y1 + 2; y2 < ny; ++y2) {
                            if (cellCol[y2 * nx + cx] == c) {
                                bool clear = true;
                                for (int ym = y1 + 1; ym < y2; ++ym) {
                                    if (cellCol[ym * nx + cx] != sg->bg && cellCol[ym * nx + cx] != c) clear = false;
                                }
                                if (clear) {
                                    for (int ym = y1 + 1; ym < y2; ++ym) fillCell(cx, ym, c);
                                }
                            }
                        }
                    }
                }
            }
            return bridged > 0 ? std::optional<Grid>(res) : std::nullopt;
        };
        if (std::all_of(train.begin(), train.end(), [&](auto& p) {
                auto g = runCellBridge(p.first);
                return g && *g == p.second;
            })) {
            out.push_back({ "for each separator cell between matching-color cells: bridge color", 1.9 + 0.05 * axisMode,
                            [runCellBridge](const Grid& in, const TableLoop&) { return runCellBridge(in); } });
            break;
        }
    }

    for (int pick = 0; pick < 3; ++pick) {
        auto runCellZoom = [pick](const Grid& in) -> std::optional<Grid> {
            auto sg = detectSepGrid(in);
            if (!sg) return {};
            int nx = static_cast<int>(sg->xs.size()), ny = static_cast<int>(sg->ys.size());
            for (auto& rx : sg->xs)
                if (rx.second - rx.first + 1 != nx) return {};
            for (auto& ry : sg->ys)
                if (ry.second - ry.first + 1 != ny) return {};
            std::vector<int> counts(nx * ny, 0);
            for (int cy = 0; cy < ny; ++cy) {
                for (int cx = 0; cx < nx; ++cx) {
                    int n = 0;
                    for (int y = sg->ys[cy].first; y <= sg->ys[cy].second; ++y) {
                        for (int x = sg->xs[cx].first; x <= sg->xs[cx].second; ++x) {
                            n += (in[y][x] != sg->bg && in[y][x] != sg->sep);
                        }
                    }
                    counts[cy * nx + cx] = n;
                }
            }
            int hit = -1;
            for (int i = 0; i < nx * ny; ++i) {
                if (counts[i] == 0) continue;
                bool ok = false;
                if (pick == 0) {
                    ok = true;
                    for (int j = 0; j < nx * ny; ++j)
                        if (counts[j] > 0 && counts[j] < counts[i]) ok = false;
                } else if (pick == 1) {
                    ok = true;
                    for (int j = 0; j < nx * ny; ++j)
                        if (counts[j] > counts[i]) ok = false;
                } else {
                    int same = 0;
                    for (int j = 0; j < nx * ny; ++j) same += (counts[j] == counts[i]);
                    ok = (same == 1);
                }
                if (ok) hit = (hit == -1) ? i : -2;
            }
            if (hit < 0) return {};
            int kx = hit % nx, ky = hit / nx;
            Grid res = in;
            for (int cy = 0; cy < ny; ++cy) {
                for (int cx = 0; cx < nx; ++cx) {
                    int col = in[sg->ys[ky].first + cy][sg->xs[kx].first + cx];
                    for (int y = sg->ys[cy].first; y <= sg->ys[cy].second; ++y) {
                        for (int x = sg->xs[cx].first; x <= sg->xs[cx].second; ++x) {
                            res[y][x] = col;
                        }
                    }
                }
            }
            return res;
        };
        if (std::all_of(train.begin(), train.end(), [&](auto& p) {
                auto g = runCellZoom(p.first);
                return g && *g == p.second;
            })) {
            const char* pNames[] = { "sparsest", "densest", "unique-count" };
            out.push_back({ std::string("zoom ") + pNames[pick] + " separator cell into cell grid", 1.9 + 0.05 * pick,
                            [runCellZoom](const Grid& in, const TableLoop&) { return runCellZoom(in); } });
            break;
        }
    }

    auto runTwoMarkerStripes = [](const Grid& in) -> std::optional<Grid> {
        int h = H(in), w = W(in), bg = backgroundOf(in);
        std::vector<std::array<int, 3>> pts;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                if (in[y][x] != bg) {
                    pts.push_back({ x, y, in[y][x] });
                    if (pts.size() > 2) return {};
                }
            }
        }
        if (pts.size() != 2) return {};
        bool topBot   = (pts[0][1] == 0 || pts[0][1] == h - 1) && (pts[1][1] == 0 || pts[1][1] == h - 1) && pts[0][0] != pts[1][0];
        bool leftRgt  = (pts[0][0] == 0 || pts[0][0] == w - 1) && (pts[1][0] == 0 || pts[1][0] == w - 1) && pts[0][1] != pts[1][1];
        bool vertical = topBot || (!leftRgt && w >= h && pts[0][0] != pts[1][0]);
        Grid res(h, std::vector<int>(w, bg));
        if (vertical) {
            if (pts[0][0] > pts[1][0]) std::swap(pts[0], pts[1]);
            int step = pts[1][0] - pts[0][0];
            if (step <= 0) return {};
            for (int k = 0; pts[0][0] + k * step < w; ++k) {
                int x = pts[0][0] + k * step;
                int c = pts[k % 2][2];
                for (int y = 0; y < h; ++y) res[y][x] = c;
            }
        } else {
            if (pts[0][1] > pts[1][1]) std::swap(pts[0], pts[1]);
            int step = pts[1][1] - pts[0][1];
            if (step <= 0) return {};
            for (int k = 0; pts[0][1] + k * step < h; ++k) {
                int y = pts[0][1] + k * step;
                int c = pts[k % 2][2];
                for (int x = 0; x < w; ++x) res[y][x] = c;
            }
        }
        return res;
    };
    if (std::all_of(train.begin(), train.end(), [&](auto& p) {
            auto g = runTwoMarkerStripes(p.first);
            return g && *g == p.second;
        })) {
        out.push_back({ "while in bounds: repeat alternating two-marker stripe lattice", 1.9,
                        [runTwoMarkerStripes](const Grid& in, const TableLoop&) { return runTwoMarkerStripes(in); } });
    }
}

void solveLocalMotifStamps(const Pairs& train, std::vector<CandidateProgram>& out)
{
    if (!std::all_of(train.begin(), train.end(), [](auto& p) { return H(p.first) == H(p.second) && W(p.first) == W(p.second); })) {
        return;
    }

    for (int rad : { 1, 2 }) {
        int seedCol = -1;
        bool okSeed = true;
        std::map<int, int> offsetTable;
        for (auto& [in, o] : train) {
            int h = H(in), w = W(in), bg = backgroundOf(in);
            std::vector<std::pair<int, int>> seeds;
            for (int y = 0; y < h && okSeed; ++y) {
                for (int x = 0; x < w && okSeed; ++x) {
                    if (in[y][x] == bg) continue;
                    if (seedCol < 0) seedCol = in[y][x];
                    else if (in[y][x] != seedCol) okSeed = false;
                    for (int d = 0; d < 8; ++d) {
                        int nx = x + kDx[d], ny = y + kDy[d];
                        if (nx >= 0 && ny >= 0 && nx < w && ny < h && in[ny][nx] != bg) okSeed = false;
                    }
                    seeds.push_back({ x, y });
                }
            }
            if (!okSeed || seeds.empty()) {
                okSeed = false;
                break;
            }
            for (auto [sx, sy] : seeds) {
                for (int dy = -rad; dy <= rad && okSeed; ++dy) {
                    for (int dx = -rad; dx <= rad && okSeed; ++dx) {
                        int nx = sx + dx, ny = sy + dy;
                        if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                        bool nearOther = false;
                        for (auto [ox, oy] : seeds) {
                            if ((ox != sx || oy != sy) && std::abs(nx - ox) <= rad && std::abs(ny - oy) <= rad) {
                                nearOther = true;
                                break;
                            }
                        }
                        if (nearOther) continue;
                        int key = (dy + rad) * (2 * rad + 1) + (dx + rad);
                        auto it = offsetTable.find(key);
                        if (it == offsetTable.end()) offsetTable[key] = o[ny][nx];
                        else if (it->second != o[ny][nx]) okSeed = false;
                    }
                }
            }
        }
        if (okSeed && seedCol >= 0 && !offsetTable.empty()) {
            auto runSeedStamp = [rad, seedCol, offsetTable](const Grid& in, const TableLoop* exec) -> std::optional<Grid> {
                int h = H(in), w = W(in), bg = backgroundOf(in);
                std::set<int> q;
                for (auto& [k, v] : offsetTable) q.insert(k);
                auto resolved = exec ? (*exec)(offsetTable, q) : offsetTable;
                Grid res      = in;
                int cnt       = 0;
                for (int y = 0; y < h; ++y) {
                    for (int x = 0; x < w; ++x) {
                        if (in[y][x] != seedCol) continue;
                        ++cnt;
                        for (int dy = -rad; dy <= rad; ++dy) {
                            for (int dx = -rad; dx <= rad; ++dx) {
                                int nx = x + dx, ny = y + dy;
                                if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                                int key = (dy + rad) * (2 * rad + 1) + (dx + rad);
                                auto it = resolved.find(key);
                                if (it != resolved.end() && it->second != bg) {
                                    res[ny][nx] = it->second;
                                }
                            }
                        }
                    }
                }
                return cnt > 0 ? std::optional<Grid>(res) : std::nullopt;
            };
            if (std::all_of(train.begin(), train.end(), [&](auto& p) {
                    auto g = runSeedStamp(p.first, nullptr);
                    return g && *g == p.second;
                })) {
                int side = 2 * rad + 1;
                out.push_back({ "for each seed pixel: stamp " + std::to_string(side) + "x" + std::to_string(side) + " neighborhood table", 1.85 + 0.1 * rad,
                                [runSeedStamp](const Grid& in, const TableLoop& cellExec) { return runSeedStamp(in, &cellExec); } });
                break;
            }
        }
    }

    for (int rDiag1 = 0; rDiag1 < 3; ++rDiag1) {
        for (int rOrtho2 = 0; rOrtho2 < 3; ++rOrtho2) {
            for (int rDiag2 = 0; rDiag2 < 3; ++rDiag2) {
                if (rDiag1 == 0 && rOrtho2 == 0 && rDiag2 == 0) continue;
                auto runFlowerGrow = [rDiag1, rOrtho2, rDiag2](const Grid& in, const TableLoop* exec) -> std::optional<Grid> {
                    int h = H(in), w = W(in), bg = backgroundOf(in);
                    std::map<int, int> roleTbl { { 1, rDiag1 }, { 2, rOrtho2 }, { 3, rDiag2 } };
                    std::set<int> q { 1, 2, 3 };
                    auto resolved = exec ? (*exec)(roleTbl, q) : roleTbl;
                    Grid res      = in;
                    int flowers   = 0;
                    for (int y = 1; y + 1 < h; ++y) {
                        for (int x = 1; x + 1 < w; ++x) {
                            int c2 = in[y][x];
                            int c1 = in[y - 1][x];
                            if (c2 == bg || c1 == bg || c1 == c2) continue;
                            if (in[y + 1][x] != c1 || in[y][x - 1] != c1 || in[y][x + 1] != c1) continue;
                            if (in[y - 1][x - 1] != bg || in[y - 1][x + 1] != bg || in[y + 1][x - 1] != bg || in[y + 1][x + 1] != bg) continue;
                            ++flowers;
                            int cols[3] = { bg, c1, c2 };
                            for (int dy = -2; dy <= 2; ++dy) {
                                for (int dx = -2; dx <= 2; ++dx) {
                                    int nx = x + dx, ny = y + dy;
                                    if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                                    int ax = std::abs(dx), ay = std::abs(dy);
                                    int role = 0;
                                    if (ax == 1 && ay == 1) role = resolved[1];
                                    else if ((ax == 2 && ay == 0) || (ax == 0 && ay == 2)) role = resolved[2];
                                    else if (ax == 2 && ay == 2) role = resolved[3];
                                    else continue;
                                    if (role > 0 && res[ny][nx] == bg) {
                                        res[ny][nx] = cols[role];
                                    }
                                }
                            }
                        }
                    }
                    return flowers > 0 ? std::optional<Grid>(res) : std::nullopt;
                };
                if (std::all_of(train.begin(), train.end(), [&](auto& p) {
                        auto g = runFlowerGrow(p.first, nullptr);
                        return g && *g == p.second;
                    })) {
                    out.push_back({ "for each 3x3 cross motif: expand symmetric 5x5 flower", 1.95,
                                    [runFlowerGrow](const Grid& in, const TableLoop& cellExec) { return runFlowerGrow(in, &cellExec); } });
                }
            }
        }
    }
}

struct Comp
{
    int x0 = 0;
    int y0 = 0;
    int x1 = 0;
    int y1 = 0;
    std::vector<std::pair<int, int>> px;
};

std::vector<Comp> extractComponents(const Grid& g, int bg)
{
    int h = H(g), w = W(g);
    std::vector<char> seen(w * h, 0);
    std::vector<Comp> comps;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            int idx = y * w + x;
            if (seen[idx] || g[y][x] == bg) continue;
            Comp c;
            c.x0 = x;
            c.y0 = y;
            c.x1 = x;
            c.y1 = y;
            std::vector<int> st { idx };
            seen[idx] = 1;
            while (!st.empty()) {
                int u = st.back();
                st.pop_back();
                int ux = u % w, uy = u / w;
                c.px.push_back({ ux, uy });
                c.x0 = std::min(c.x0, ux);
                c.y0 = std::min(c.y0, uy);
                c.x1 = std::max(c.x1, ux);
                c.y1 = std::max(c.y1, uy);
                for (int d = 0; d < 8; ++d) {
                    int nx = ux + kDx[d], ny = uy + kDy[d];
                    if (nx >= 0 && ny >= 0 && nx < w && ny < h && !seen[ny * w + nx] && g[ny][nx] != bg) {
                        seen[ny * w + nx] = 1;
                        st.push_back(ny * w + nx);
                    }
                }
            }
            comps.push_back(std::move(c));
        }
    }
    return comps;
}

struct SceneSummary
{
    int h     = 0;
    int w     = 0;
    int nObj  = 0;
    int fgPx  = 0;
    int bbW   = 0;
    int bbH   = 0;
    int nCols = 0;
};

SceneSummary summarizeScene(const Grid& g)
{
    SceneSummary s;
    s.h = H(g);
    s.w = W(g);
    int bg = backgroundOf(g);
    std::array<int, 10> cnt {};
    int x0 = s.w, y0 = s.h, x1 = -1, y1 = -1;
    for (int y = 0; y < s.h; ++y) {
        for (int x = 0; x < s.w; ++x) {
            int c = g[y][x];
            if (c >= 0 && c < 10) ++cnt[c];
            if (c != bg) {
                ++s.fgPx;
                x0 = std::min(x0, x);
                y0 = std::min(y0, y);
                x1 = std::max(x1, x);
                y1 = std::max(y1, y);
            }
        }
    }
    for (int c = 0; c < 10; ++c) s.nCols += (cnt[c] > 0);
    if (x1 >= 0) {
        s.bbW = x1 - x0 + 1;
        s.bbH = y1 - y0 + 1;
    }
    s.nObj = static_cast<int>(extractComponents(g, bg).size());
    return s;
}

uint64_t hashGrids(const std::vector<Grid>& gs)
{
    uint64_t h = 14695981039346656037ULL;
    auto mix   = [&](uint64_t v) {
        h ^= v;
        h *= 1099511628211ULL;
    };
    mix(gs.size());
    for (const auto& g : gs) {
        mix(static_cast<uint64_t>(H(g)));
        mix(static_cast<uint64_t>(W(g)));
        for (const auto& r : g) {
            for (int c : r) mix(static_cast<uint64_t>(c + 1));
        }
    }
    return h;
}

double dimDiff(const Grid& m, const Grid& tgt)
{
    int hm = H(m), wm = W(m), ht = H(tgt), wt = W(tgt);
    if (hm == ht && wm == wt) return 0.0;
    double d = static_cast<double>(std::abs(hm - ht) + std::abs(wm - wt)) / static_cast<double>(std::max(hm, ht) + std::max(wm, wt));
    if (hm > 0 && wm > 0 && ht % hm == 0 && wt % wm == 0 && ht / hm == wt / wm && ht / hm <= 3) {
        d *= 0.35;
    } else if (hm >= ht && wm >= wt) {
        d *= 0.7;
    }
    return d;
}

double pixelDiff(const Grid& m, const Grid& tgt)
{
    int hm = H(m), wm = W(m), ht = H(tgt), wt = W(tgt);
    int oh = std::min(hm, ht), ow = std::min(wm, wt);
    int maxArea = std::max(hm * wm, ht * wt);
    int matches = 0;
    for (int y = 0; y < oh; ++y) {
        for (int x = 0; x < ow; ++x) {
            matches += (m[y][x] == tgt[y][x]);
        }
    }
    return 1.0 - static_cast<double>(matches) / static_cast<double>(std::max(1, maxArea));
}

double shapeDiff(const SceneSummary& sm, const SceneSummary& st, double dErr)
{
    double objErr = static_cast<double>(std::abs(sm.nObj - st.nObj)) / static_cast<double>(std::max(1, std::max(sm.nObj, st.nObj)));
    double fgErr  = static_cast<double>(std::abs(sm.fgPx - st.fgPx)) / static_cast<double>(std::max(1, std::max(sm.fgPx, st.fgPx)));
    double bbErr  = static_cast<double>(std::abs(sm.bbW - st.bbW) + std::abs(sm.bbH - st.bbH)) / static_cast<double>(std::max(1, sm.bbW + sm.bbH + st.bbW + st.bbH));
    double colErr = static_cast<double>(std::abs(sm.nCols - st.nCols)) / 10.0;
    return 0.35 * objErr + 0.25 * fgErr + 0.25 * bbErr + 0.15 * colErr + 0.5 * dErr;
}

std::vector<char> computeInHole(const Grid& g, int bg)
{
    int h = H(g), w = W(g);
    std::vector<char> ext(w * h, 0);
    std::vector<int> st;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if ((x == 0 || y == 0 || x == w - 1 || y == h - 1) && g[y][x] == bg) {
                ext[y * w + x] = 1;
                st.push_back(y * w + x);
            }
        }
    }
    while (!st.empty()) {
        int u = st.back();
        st.pop_back();
        int ux = u % w, uy = u / w;
        for (int d = 0; d < 4; ++d) {
            int nx = ux + kDx[d], ny = uy + kDy[d];
            if (nx >= 0 && ny >= 0 && nx < w && ny < h && !ext[ny * w + nx] && g[ny][nx] == bg) {
                ext[ny * w + nx] = 1;
                st.push_back(ny * w + nx);
            }
        }
    }
    std::vector<char> hole(w * h, 0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            hole[y * w + x] = (g[y][x] == bg && !ext[y * w + x]) ? 1 : 0;
        }
    }
    return hole;
}

std::vector<int> computeRayMasks(const Grid& g, int bg)
{
    int h = H(g), w = W(g);
    std::vector<int> mask(w * h, 0);
    for (int y = 0; y < h; ++y) {
        bool seen = false;
        for (int x = 0; x < w; ++x) {
            if (seen) mask[y * w + x] |= 1;
            if (g[y][x] != bg) seen = true;
        }
        seen = false;
        for (int x = w - 1; x >= 0; --x) {
            if (seen) mask[y * w + x] |= 2;
            if (g[y][x] != bg) seen = true;
        }
    }
    for (int x = 0; x < w; ++x) {
        bool seen = false;
        for (int y = 0; y < h; ++y) {
            if (seen) mask[y * w + x] |= 4;
            if (g[y][x] != bg) seen = true;
        }
        seen = false;
        for (int y = h - 1; y >= 0; --y) {
            if (seen) mask[y * w + x] |= 8;
            if (g[y][x] != bg) seen = true;
        }
    }
    return mask;
}

int mostCommonFg(const Grid& g, int bg)
{
    std::array<int, 10> cnt {};
    for (const auto& r : g) {
        for (int c : r) {
            if (c >= 0 && c < 10 && c != bg) ++cnt[c];
        }
    }
    int best = 1, bestC = 0;
    for (int c = 0; c < 10; ++c) {
        if (c != bg && cnt[c] > bestC) {
            bestC = cnt[c];
            best  = c;
        }
    }
    return best;
}

struct Step1Op
{
    std::string name;
    double cost;
    bool isD8;
    std::function<std::optional<Grid>(const Grid&)> fn;
};

std::vector<Step1Op> buildStep1Ops()
{
    std::vector<Step1Op> ops;

    for (int t = 1; t < 8; ++t) {
        ops.push_back({ "D8(" + std::to_string(t) + ")", 0.95, true, [t](const Grid& in) -> std::optional<Grid> {
                           return d8Grid(in, t);
                       } });
    }

    ops.push_back({ "tile 2x2", 1.1, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in);
                       if (h * 2 > 30 || w * 2 > 30) return {};
                       Grid out(h * 2, std::vector<int>(w * 2, 0));
                       for (int y = 0; y < h * 2; ++y)
                           for (int x = 0; x < w * 2; ++x) out[y][x] = in[y % h][x % w];
                       return out;
                   } });
    ops.push_back({ "scale 2x", 1.1, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in);
                       if (h * 2 > 30 || w * 2 > 30) return {};
                       Grid out(h * 2, std::vector<int>(w * 2, 0));
                       for (int y = 0; y < h * 2; ++y)
                           for (int x = 0; x < w * 2; ++x) out[y][x] = in[y / 2][x / 2];
                       return out;
                   } });
    ops.push_back({ "scale 3x", 1.15, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in);
                       if (h * 3 > 30 || w * 3 > 30) return {};
                       Grid out(h * 3, std::vector<int>(w * 3, 0));
                       for (int y = 0; y < h * 3; ++y)
                           for (int x = 0; x < w * 3; ++x) out[y][x] = in[y / 3][x / 3];
                       return out;
                   } });
    ops.push_back({ "append mirror right", 1.2, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in);
                       if (w * 2 > 30) return {};
                       Grid out(h, std::vector<int>(w * 2, 0));
                       for (int y = 0; y < h; ++y)
                           for (int x = 0; x < w; ++x) {
                               out[y][x]             = in[y][x];
                               out[y][2 * w - 1 - x] = in[y][x];
                           }
                       return out;
                   } });
    ops.push_back({ "append mirror down", 1.2, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in);
                       if (h * 2 > 30) return {};
                       Grid out(h * 2, std::vector<int>(w, 0));
                       for (int y = 0; y < h; ++y) {
                           out[y]             = in[y];
                           out[2 * h - 1 - y] = in[y];
                       }
                       return out;
                   } });
    ops.push_back({ "append 4-way mirror", 1.25, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in);
                       if (h * 2 > 30 || w * 2 > 30) return {};
                       Grid out(h * 2, std::vector<int>(w * 2, 0));
                       for (int y = 0; y < h; ++y)
                           for (int x = 0; x < w; ++x) {
                               out[y][x]                         = in[y][x];
                               out[y][2 * w - 1 - x]             = in[y][x];
                               out[2 * h - 1 - y][x]             = in[y][x];
                               out[2 * h - 1 - y][2 * w - 1 - x] = in[y][x];
                           }
                       return out;
                   } });
    ops.push_back({ "extend vertical period 1.5x", 1.2, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in);
                       if (h % 2 != 0 || h + h / 2 > 30) return {};
                       int oh = h + h / 2;
                       int py = h;
                       for (int p = 1; p < h; ++p) {
                           bool ok = true;
                           for (int y = p; y < h && ok; ++y) ok = (in[y] == in[y % p]);
                           if (ok) {
                               py = p;
                               break;
                           }
                       }
                       Grid out(oh, std::vector<int>(w, 0));
                       for (int y = 0; y < oh; ++y) out[y] = in[y % py];
                       return out;
                   } });
    ops.push_back({ "crop content", 1.05, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in), bg = backgroundOf(in);
                       int x0 = w, y0 = h, x1 = -1, y1 = -1;
                       for (int y = 0; y < h; ++y)
                           for (int x = 0; x < w; ++x)
                               if (in[y][x] != bg) {
                                   x0 = std::min(x0, x);
                                   y0 = std::min(y0, y);
                                   x1 = std::max(x1, x);
                                   y1 = std::max(y1, y);
                               }
                       if (x1 < 0 || (x0 == 0 && y0 == 0 && x1 == w - 1 && y1 == h - 1)) return {};
                       Grid out;
                       for (int y = y0; y <= y1; ++y) out.emplace_back(in[y].begin() + x0, in[y].begin() + x1 + 1);
                       return out;
                   } });
    ops.push_back({ "crop largest object", 1.1, false, [](const Grid& in) -> std::optional<Grid> {
                       int bg = backgroundOf(in);
                       auto comps = extractComponents(in, bg);
                       if (comps.size() < 2) return {};
                       int best = -1, bestSz = -1, ties = 0;
                       for (int i = 0; i < static_cast<int>(comps.size()); ++i) {
                           int sz = static_cast<int>(comps[i].px.size());
                           if (sz > bestSz) {
                               bestSz = sz;
                               best   = i;
                               ties   = 1;
                           } else if (sz == bestSz) {
                               ++ties;
                           }
                       }
                       if (best < 0 || ties > 1) return {};
                       const auto& c = comps[best];
                       Grid out;
                       for (int y = c.y0; y <= c.y1; ++y) out.emplace_back(in[y].begin() + c.x0, in[y].begin() + c.x1 + 1);
                       return out;
                   } });
    ops.push_back({ "crop smallest object", 1.1, false, [](const Grid& in) -> std::optional<Grid> {
                       int bg = backgroundOf(in);
                       auto comps = extractComponents(in, bg);
                       if (comps.size() < 2) return {};
                       int best = -1, bestSz = 1000000, ties = 0;
                       for (int i = 0; i < static_cast<int>(comps.size()); ++i) {
                           int sz = static_cast<int>(comps[i].px.size());
                           if (sz < bestSz) {
                               bestSz = sz;
                               best   = i;
                               ties   = 1;
                           } else if (sz == bestSz) {
                               ++ties;
                           }
                       }
                       if (best < 0 || ties > 1) return {};
                       const auto& c = comps[best];
                       Grid out;
                       for (int y = c.y0; y <= c.y1; ++y) out.emplace_back(in[y].begin() + c.x0, in[y].begin() + c.x1 + 1);
                       return out;
                   } });
    ops.push_back({ "crop unique color object", 1.1, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in);
                       int col = pickColorByRule(in, 10);
                       if (col < 0) return {};
                       int x0 = w, y0 = h, x1 = -1, y1 = -1;
                       for (int y = 0; y < h; ++y)
                           for (int x = 0; x < w; ++x)
                               if (in[y][x] == col) {
                                   x0 = std::min(x0, x);
                                   y0 = std::min(y0, y);
                                   x1 = std::max(x1, x);
                                   y1 = std::max(y1, y);
                               }
                       if (x1 < 0 || (x0 == 0 && y0 == 0 && x1 == w - 1 && y1 == h - 1)) return {};
                       Grid out;
                       for (int y = y0; y <= y1; ++y) out.emplace_back(in[y].begin() + x0, in[y].begin() + x1 + 1);
                       return out;
                   } });
    ops.push_back({ "remove empty rows and columns", 1.15, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in), bg = backgroundOf(in);
                       std::vector<int> ky, kx;
                       for (int y = 0; y < h; ++y)
                           if (std::any_of(in[y].begin(), in[y].end(), [bg](int c) { return c != bg; })) ky.push_back(y);
                       for (int x = 0; x < w; ++x) {
                           bool any = false;
                           for (int y = 0; y < h && !any; ++y) any = (in[y][x] != bg);
                           if (any) kx.push_back(x);
                       }
                       if (ky.empty() || kx.empty() || (static_cast<int>(ky.size()) == h && static_cast<int>(kx.size()) == w)) return {};
                       Grid out(ky.size(), std::vector<int>(kx.size(), 0));
                       for (size_t iy = 0; iy < ky.size(); ++iy)
                           for (size_t ix = 0; ix < kx.size(); ++ix) out[iy][ix] = in[ky[iy]][kx[ix]];
                       return out;
                   } });
    ops.push_back({ "remove uniform rows and columns", 1.15, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in);
                       std::vector<int> ky, kx;
                       for (int y = 0; y < h; ++y) {
                           bool diff = false;
                           for (int x = 1; x < w && !diff; ++x) diff = (in[y][x] != in[y][0]);
                           if (diff) ky.push_back(y);
                       }
                       for (int x = 0; x < w; ++x) {
                           bool diff = false;
                           for (int y = 1; y < h && !diff; ++y) diff = (in[y][x] != in[0][x]);
                           if (diff) kx.push_back(x);
                       }
                       if (ky.empty() || kx.empty() || (static_cast<int>(ky.size()) == h && static_cast<int>(kx.size()) == w)) return {};
                       Grid out(ky.size(), std::vector<int>(kx.size(), 0));
                       for (size_t iy = 0; iy < ky.size(); ++iy)
                           for (size_t ix = 0; ix < kx.size(); ++ix) out[iy][ix] = in[ky[iy]][kx[ix]];
                       return out;
                   } });
    ops.push_back({ "dedup rows and columns", 1.15, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in);
                       std::vector<int> ky, kx;
                       for (int y = 0; y < h; ++y)
                           if (y == 0 || in[y] != in[y - 1]) ky.push_back(y);
                       for (int x = 0; x < w; ++x) {
                           bool same = (x > 0);
                           for (int y = 0; y < h && same; ++y) same = (in[y][x] == in[y][x - 1]);
                           if (!same) kx.push_back(x);
                       }
                       if (static_cast<int>(ky.size()) == h && static_cast<int>(kx.size()) == w) return {};
                       Grid out(ky.size(), std::vector<int>(kx.size(), 0));
                       for (size_t iy = 0; iy < ky.size(); ++iy)
                           for (size_t ix = 0; ix < kx.size(); ++ix) out[iy][ix] = in[ky[iy]][kx[ix]];
                       return out;
                   } });

    ops.push_back({ "left half", 1.05, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in);
                       int sep = w % 2, bw = (w - sep) / 2;
                       if (bw < 1) return {};
                       if (sep == 1) {
                           for (int y = 1; y < h; ++y)
                               if (in[y][bw] != in[0][bw]) return {};
                       }
                       Grid out(h, std::vector<int>(bw, 0));
                       for (int y = 0; y < h; ++y)
                           for (int x = 0; x < bw; ++x) out[y][x] = in[y][x];
                       return out;
                   } });
    ops.push_back({ "right half", 1.05, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in);
                       int sep = w % 2, bw = (w - sep) / 2;
                       if (bw < 1) return {};
                       if (sep == 1) {
                           for (int y = 1; y < h; ++y)
                               if (in[y][bw] != in[0][bw]) return {};
                       }
                       Grid out(h, std::vector<int>(bw, 0));
                       for (int y = 0; y < h; ++y)
                           for (int x = 0; x < bw; ++x) out[y][x] = in[y][bw + sep + x];
                       return out;
                   } });
    ops.push_back({ "top half", 1.05, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in);
                       int sep = h % 2, bh = (h - sep) / 2;
                       if (bh < 1) return {};
                       if (sep == 1) {
                           for (int x = 1; x < w; ++x)
                               if (in[bh][x] != in[bh][0]) return {};
                       }
                       Grid out(bh, std::vector<int>(w, 0));
                       for (int y = 0; y < bh; ++y) out[y] = in[y];
                       return out;
                   } });
    ops.push_back({ "bottom half", 1.05, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in);
                       int sep = h % 2, bh = (h - sep) / 2;
                       if (bh < 1) return {};
                       if (sep == 1) {
                           for (int x = 1; x < w; ++x)
                               if (in[bh][x] != in[bh][0]) return {};
                       }
                       Grid out(bh, std::vector<int>(w, 0));
                       for (int y = 0; y < bh; ++y) out[y] = in[bh + sep + y];
                       return out;
                   } });

    ops.push_back({ "fill enclosed holes", 1.15, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in), bg = backgroundOf(in);
                       auto hole = computeInHole(in, bg);
                       std::vector<char> vis(w * h, 0);
                       Grid out    = in;
                       bool anyHit = false;
                       for (int y = 0; y < h; ++y) {
                           for (int x = 0; x < w; ++x) {
                               int idx = y * w + x;
                               if (!hole[idx] || vis[idx]) continue;
                               std::vector<int> comp { idx };
                               vis[idx]      = 1;
                               int borderCol = -1;
                               for (size_t head = 0; head < comp.size(); ++head) {
                                   int cx = comp[head] % w, cy = comp[head] / w;
                                   for (int d = 0; d < 4; ++d) {
                                       int nx = cx + kDx[d], ny = cy + kDy[d];
                                       if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                                       int ni = ny * w + nx;
                                       if (hole[ni] && !vis[ni]) {
                                           vis[ni] = 1;
                                           comp.push_back(ni);
                                       } else if (in[ny][nx] != bg) {
                                           if (borderCol < 0) borderCol = in[ny][nx];
                                       }
                                   }
                               }
                               if (borderCol >= 0) {
                                   anyHit = true;
                                   for (int u : comp) out[u / w][u % w] = borderCol;
                               }
                           }
                       }
                       return anyHit ? std::optional<Grid>(out) : std::nullopt;
                   } });

    const char* dirNames[] = { "left", "right", "up", "down" };
    for (int d = 0; d < 4; ++d) {
        ops.push_back({ std::string("pixel gravity ") + dirNames[d], 1.15, false, [d](const Grid& in) -> std::optional<Grid> {
                           int h = H(in), w = W(in), bg = backgroundOf(in);
                           Grid out(h, std::vector<int>(w, bg));
                           if (d == 0 || d == 1) {
                               for (int y = 0; y < h; ++y) {
                                   std::vector<int> vals;
                                   for (int x = 0; x < w; ++x)
                                       if (in[y][x] != bg) vals.push_back(in[y][x]);
                                   int n = static_cast<int>(vals.size());
                                   for (int i = 0; i < n; ++i) {
                                       int tx = (d == 0) ? i : (w - n + i);
                                       out[y][tx] = vals[i];
                                   }
                               }
                           } else {
                               for (int x = 0; x < w; ++x) {
                                   std::vector<int> vals;
                                   for (int y = 0; y < h; ++y)
                                       if (in[y][x] != bg) vals.push_back(in[y][x]);
                                   int n = static_cast<int>(vals.size());
                                   for (int i = 0; i < n; ++i) {
                                       int ty = (d == 2) ? i : (h - n + i);
                                       out[ty][x] = vals[i];
                                   }
                               }
                           }
                           return out == in ? std::nullopt : std::optional<Grid>(out);
                       } });
    }

    for (int d = 0; d < 4; ++d) {
        ops.push_back({ std::string("rigid object gravity ") + dirNames[d], 1.2, false, [d](const Grid& in) -> std::optional<Grid> {
                           int h = H(in), w = W(in), bg = backgroundOf(in);
                           auto comps = extractComponents(in, bg);
                           if (comps.empty()) return {};
                           int dx = kDx[d], dy = kDy[d];
                           std::sort(comps.begin(), comps.end(), [d](const Comp& a, const Comp& b) {
                               if (d == 0) return a.x0 < b.x0;
                               if (d == 1) return a.x1 > b.x1;
                               if (d == 2) return a.y0 < b.y0;
                               return a.y1 > b.y1;
                           });
                           Grid out(h, std::vector<int>(w, bg));
                           for (const auto& c : comps) {
                               int shift = 0;
                               while (true) {
                                   int ns = shift + 1;
                                   bool ok = true;
                                   for (auto [px, py] : c.px) {
                                       int nx = px + dx * ns, ny = py + dy * ns;
                                       if (nx < 0 || ny < 0 || nx >= w || ny >= h || out[ny][nx] != bg) {
                                           ok = false;
                                           break;
                                       }
                                   }
                                   if (!ok) break;
                                   shift = ns;
                               }
                               for (auto [px, py] : c.px) {
                                   out[py + dy * shift][px + dx * shift] = in[py][px];
                               }
                           }
                           return out == in ? std::nullopt : std::optional<Grid>(out);
                       } });
    }

    ops.push_back({ "connect collinear same color", 1.15, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in), bg = backgroundOf(in);
                       Grid out = in;
                       for (int y = 0; y < h; ++y) {
                           int lx = -1, lc = -1;
                           for (int x = 0; x < w; ++x) {
                               if (in[y][x] == bg) continue;
                               if (lx >= 0 && in[y][x] == lc && x > lx + 1) {
                                   for (int mx = lx + 1; mx < x; ++mx) out[y][mx] = lc;
                               }
                               lx = x;
                               lc = in[y][x];
                           }
                       }
                       for (int x = 0; x < w; ++x) {
                           int ly = -1, lc = -1;
                           for (int y = 0; y < h; ++y) {
                               if (in[y][x] == bg) continue;
                               if (ly >= 0 && in[y][x] == lc && y > ly + 1) {
                                   for (int my = ly + 1; my < y; ++my) out[my][x] = lc;
                               }
                               ly = y;
                               lc = in[y][x];
                           }
                       }
                       return out == in ? std::nullopt : std::optional<Grid>(out);
                   } });

    ops.push_back({ "keep largest object", 1.1, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in), bg = backgroundOf(in);
                       auto comps = extractComponents(in, bg);
                       if (comps.size() < 2) return {};
                       int best = -1, bestSz = -1, ties = 0;
                       for (int i = 0; i < static_cast<int>(comps.size()); ++i) {
                           int sz = static_cast<int>(comps[i].px.size());
                           if (sz > bestSz) {
                               bestSz = sz;
                               best   = i;
                               ties   = 1;
                           } else if (sz == bestSz) {
                               ++ties;
                           }
                       }
                       if (best < 0 || ties > 1) return {};
                       Grid out(h, std::vector<int>(w, bg));
                       for (auto [px, py] : comps[best].px) out[py][px] = in[py][px];
                       return out;
                   } });

    ops.push_back({ "erase smallest objects", 1.1, false, [](const Grid& in) -> std::optional<Grid> {
                       int bg = backgroundOf(in);
                       auto comps = extractComponents(in, bg);
                       if (comps.size() < 2) return {};
                       int minSz = 1000000, maxSz = -1;
                       for (const auto& c : comps) {
                           int sz = static_cast<int>(c.px.size());
                           minSz  = std::min(minSz, sz);
                           maxSz  = std::max(maxSz, sz);
                       }
                       if (minSz >= maxSz) return {};
                       Grid out = in;
                       for (const auto& c : comps) {
                           if (static_cast<int>(c.px.size()) == minSz) {
                               for (auto [px, py] : c.px) out[py][px] = bg;
                           }
                       }
                       return out;
                   } });

    ops.push_back({ "outline 4", 1.15, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in), bg = backgroundOf(in);
                       Grid out = in;
                       bool chg = false;
                       for (int y = 0; y < h; ++y) {
                           for (int x = 0; x < w; ++x) {
                               if (in[y][x] == bg) continue;
                               bool interior = true;
                               for (int d = 0; d < 4 && interior; ++d) {
                                   int nx = x + kDx[d], ny = y + kDy[d];
                                   if (nx < 0 || ny < 0 || nx >= w || ny >= h || in[ny][nx] == bg) interior = false;
                               }
                               if (interior) {
                                   out[y][x] = bg;
                                   chg       = true;
                               }
                           }
                       }
                       return chg ? std::optional<Grid>(out) : std::nullopt;
                   } });

    ops.push_back({ "outline 8", 1.15, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in), bg = backgroundOf(in);
                       Grid out = in;
                       bool chg = false;
                       for (int y = 0; y < h; ++y) {
                           for (int x = 0; x < w; ++x) {
                               if (in[y][x] == bg) continue;
                               bool interior = true;
                               for (int d = 0; d < 8 && interior; ++d) {
                                   int nx = x + kDx[d], ny = y + kDy[d];
                                   if (nx < 0 || ny < 0 || nx >= w || ny >= h || in[ny][nx] == bg) interior = false;
                               }
                               if (interior) {
                                   out[y][x] = bg;
                                   chg       = true;
                               }
                           }
                       }
                       return chg ? std::optional<Grid>(out) : std::nullopt;
                   } });

    const char* symNames[] = { "horizontal", "vertical", "4-way" };
    for (int sm = 0; sm < 3; ++sm) {
        ops.push_back({ std::string("sym complete ") + symNames[sm], 1.15, false, [sm](const Grid& in) -> std::optional<Grid> {
                           int h = H(in), w = W(in), bg = backgroundOf(in);
                           Grid out = in;
                           bool chg = false;
                           for (int y = 0; y < h; ++y) {
                               for (int x = 0; x < w; ++x) {
                                   if (out[y][x] != bg) continue;
                                   int c = bg;
                                   if ((sm == 0 || sm == 2) && in[y][w - 1 - x] != bg) c = in[y][w - 1 - x];
                                   else if ((sm == 1 || sm == 2) && in[h - 1 - y][x] != bg) c = in[h - 1 - y][x];
                                   else if (sm == 2 && in[h - 1 - y][w - 1 - x] != bg) c = in[h - 1 - y][w - 1 - x];
                                   if (c != bg) {
                                       out[y][x] = c;
                                       chg       = true;
                                   }
                               }
                           }
                           return chg ? std::optional<Grid>(out) : std::nullopt;
                       } });
    }

    for (int axis = 0; axis <= 1; ++axis) {
        for (int mirror = 0; mirror <= 1; ++mirror) {
            for (int logic = 0; logic < 4; ++logic) {
                const char* lNames[] = { "OR", "AND", "XOR", "NOR" };
                std::string name     = std::string("fold ") + (axis == 0 ? "left-right" : "top-bottom") + (mirror ? " mirrored " : " ") + lNames[logic];
                ops.push_back({ name, 1.2 + 0.05 * mirror + 0.05 * logic, false, [axis, mirror, logic](const Grid& in) -> std::optional<Grid> {
                                   int h = H(in), w = W(in), bg = backgroundOf(in);
                                   int norCol = (logic == 3) ? mostCommonFg(in, bg) : 1;
                                   if (axis == 0) {
                                       int sep = w % 2;
                                       int bw  = (w - sep) / 2;
                                       if (bw < 1) return {};
                                       if (sep == 1) {
                                           for (int y = 1; y < h; ++y)
                                               if (in[y][bw] != in[0][bw]) return {};
                                       }
                                       Grid out(h, std::vector<int>(bw, bg));
                                       for (int y = 0; y < h; ++y) {
                                           for (int x = 0; x < bw; ++x) {
                                               int a   = in[y][x];
                                               int rx  = mirror ? (w - 1 - x) : (bw + sep + x);
                                               int b   = in[y][rx];
                                               bool fa = (a != bg), fb = (b != bg);
                                               if (logic == 0 && (fa || fb)) out[y][x] = fa ? a : b;
                                               if (logic == 1 && (fa && fb)) out[y][x] = a;
                                               if (logic == 2 && (fa != fb)) out[y][x] = fa ? a : b;
                                               if (logic == 3 && (!fa && !fb)) out[y][x] = norCol;
                                           }
                                       }
                                       return out;
                                   }
                                   int sep = h % 2;
                                   int bh  = (h - sep) / 2;
                                   if (bh < 1) return {};
                                   if (sep == 1) {
                                       for (int x = 1; x < w; ++x)
                                           if (in[bh][x] != in[bh][0]) return {};
                                   }
                                   Grid out(bh, std::vector<int>(w, bg));
                                   for (int y = 0; y < bh; ++y) {
                                       for (int x = 0; x < w; ++x) {
                                           int a   = in[y][x];
                                           int ry  = mirror ? (h - 1 - y) : (bh + sep + y);
                                           int b   = in[ry][x];
                                           bool fa = (a != bg), fb = (b != bg);
                                           if (logic == 0 && (fa || fb)) out[y][x] = fa ? a : b;
                                           if (logic == 1 && (fa && fb)) out[y][x] = a;
                                           if (logic == 2 && (fa != fb)) out[y][x] = fa ? a : b;
                                           if (logic == 3 && (!fa && !fb)) out[y][x] = norCol;
                                       }
                                   }
                                   return out;
                               } });
            }
        }
    }

    ops.push_back({ "erase smallest color", 1.1, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in), bg = backgroundOf(in);
                       std::array<int, 10> cnt {};
                       int distinct = 0;
                       for (const auto& r : in)
                           for (int c : r)
                               if (c >= 0 && c < 10 && c != bg) {
                                   if (!cnt[c]) ++distinct;
                                   ++cnt[c];
                               }
                       if (distinct < 2) return {};
                       int col = pickColorByRule(in, 10);
                       if (col < 0) return {};
                       Grid out = in;
                       for (int y = 0; y < h; ++y)
                           for (int x = 0; x < w; ++x)
                               if (out[y][x] == col) out[y][x] = bg;
                       return out;
                   } });

    ops.push_back({ "keep most color", 1.1, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in), bg = backgroundOf(in);
                       std::array<int, 10> cnt {};
                       int distinct = 0, best = -1, bestC = 0, ties = 0;
                       for (const auto& r : in)
                           for (int c : r)
                               if (c >= 0 && c < 10 && c != bg) {
                                   if (!cnt[c]) ++distinct;
                                   ++cnt[c];
                               }
                       if (distinct < 2) return {};
                       for (int c = 0; c < 10; ++c) {
                           if (c == bg || !cnt[c]) continue;
                           if (cnt[c] > bestC) {
                               bestC = cnt[c];
                               best  = c;
                               ties  = 1;
                           } else if (cnt[c] == bestC) {
                               ++ties;
                           }
                       }
                       if (best < 0 || ties > 1) return {};
                       Grid out(h, std::vector<int>(w, bg));
                       for (int y = 0; y < h; ++y)
                           for (int x = 0; x < w; ++x)
                               if (in[y][x] == best) out[y][x] = best;
                       return out;
                   } });

    ops.push_back({ "keep least color", 1.1, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in), bg = backgroundOf(in);
                       std::array<int, 10> cnt {};
                       int distinct = 0;
                       for (const auto& r : in)
                           for (int c : r)
                               if (c >= 0 && c < 10 && c != bg) {
                                   if (!cnt[c]) ++distinct;
                                   ++cnt[c];
                               }
                       if (distinct < 2) return {};
                       int col = pickColorByRule(in, 10);
                       if (col < 0) return {};
                       Grid out(h, std::vector<int>(w, bg));
                       for (int y = 0; y < h; ++y)
                           for (int x = 0; x < w; ++x)
                               if (in[y][x] == col) out[y][x] = col;
                       return out;
                   } });

    ops.push_back({ "crop non-bg frame inner", 1.15, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in), bg = backgroundOf(in);
                       int bestArea = -1, bx0 = 0, by0 = 0, bx1 = -1, by1 = -1;
                       for (int col = 0; col < 10; ++col) {
                           if (col == bg) continue;
                           int x0 = w, y0 = h, x1 = -1, y1 = -1;
                           for (int y = 0; y < h; ++y)
                               for (int x = 0; x < w; ++x)
                                   if (in[y][x] == col) {
                                       x0 = std::min(x0, x);
                                       y0 = std::min(y0, y);
                                       x1 = std::max(x1, x);
                                       y1 = std::max(y1, y);
                                   }
                           if (x1 - x0 < 2 || y1 - y0 < 2) continue;
                           bool ok = true;
                           for (int x = x0; x <= x1 && ok; ++x) ok = (in[y0][x] == col && in[y1][x] == col);
                           for (int y = y0; y <= y1 && ok; ++y) ok = (in[y][x0] == col && in[y][x1] == col);
                           if (!ok) continue;
                           int area = (x1 - x0 - 1) * (y1 - y0 - 1);
                           if (area > bestArea) {
                               bestArea = area;
                               bx0      = x0 + 1;
                               by0      = y0 + 1;
                               bx1      = x1 - 1;
                               by1      = y1 - 1;
                           }
                       }
                       if (bestArea <= 0) return {};
                       Grid out;
                       for (int y = by0; y <= by1; ++y) out.emplace_back(in[y].begin() + bx0, in[y].begin() + bx1 + 1);
                       return out;
                   } });

    ops.push_back({ "pick unique subgrid tile", 1.2, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in);
                       auto findUnique = [](const std::vector<Grid>& tiles) -> std::optional<Grid> {
                           int n = static_cast<int>(tiles.size());
                           if (n < 3) return {};
                           int hit = -1;
                           for (int i = 0; i < n; ++i) {
                               int same = 0;
                               for (int j = 0; j < n; ++j) same += (tiles[i] == tiles[j]);
                               if (same == 1) {
                                   if (hit >= 0) return {};
                                   hit = i;
                               }
                           }
                           if (hit < 0) return {};
                           return tiles[hit];
                       };
                       for (int sep : { 0, 1 }) {
                           for (int k : { 3, 4 }) {
                               if ((w - (k - 1) * sep) > 0 && (w - (k - 1) * sep) % k == 0) {
                                   int bw  = (w - (k - 1) * sep) / k;
                                   bool ok = (bw >= 2);
                                   if (ok && sep == 1) {
                                       int sc = in[0][bw];
                                       for (int t = 1; t < k && ok; ++t) {
                                           int sx = t * (bw + 1) - 1;
                                           for (int y = 0; y < h && ok; ++y) ok = (in[y][sx] == sc);
                                       }
                                   }
                                   if (ok) {
                                       std::vector<Grid> tiles(k, Grid(h, std::vector<int>(bw, 0)));
                                       for (int t = 0; t < k; ++t)
                                           for (int y = 0; y < h; ++y)
                                               for (int x = 0; x < bw; ++x) tiles[t][y][x] = in[y][t * (bw + sep) + x];
                                       if (auto u = findUnique(tiles)) return u;
                                   }
                               }
                               if ((h - (k - 1) * sep) > 0 && (h - (k - 1) * sep) % k == 0) {
                                   int bh  = (h - (k - 1) * sep) / k;
                                   bool ok = (bh >= 2);
                                   if (ok && sep == 1) {
                                       int sc = in[bh][0];
                                       for (int t = 1; t < k && ok; ++t) {
                                           int sy = t * (bh + 1) - 1;
                                           for (int x = 0; x < w && ok; ++x) ok = (in[sy][x] == sc);
                                       }
                                   }
                                   if (ok) {
                                       std::vector<Grid> tiles(k, Grid(bh, std::vector<int>(w, 0)));
                                       for (int t = 0; t < k; ++t)
                                           for (int y = 0; y < bh; ++y) tiles[t][y] = in[t * (bh + sep) + y];
                                       if (auto u = findUnique(tiles)) return u;
                                   }
                               }
                           }
                       }
                       return {};
                   } });

    ops.push_back({ "overlay 3 subgrid tiles", 1.2, false, [](const Grid& in) -> std::optional<Grid> {
                       int h = H(in), w = W(in), bg = backgroundOf(in);
                       for (int sep : { 0, 1 }) {
                           if ((w - 2 * sep) >= 6 && (w - 2 * sep) % 3 == 0) {
                               int bw  = (w - 2 * sep) / 3;
                               bool ok = true;
                               if (sep == 1) {
                                   int sc = in[0][bw];
                                   for (int t : { 1, 2 }) {
                                       int sx = t * (bw + 1) - 1;
                                       for (int y = 0; y < h && ok; ++y) ok = (in[y][sx] == sc);
                                   }
                               }
                               if (ok) {
                                   Grid out(h, std::vector<int>(bw, bg));
                                   for (int t = 0; t < 3; ++t)
                                       for (int y = 0; y < h; ++y)
                                           for (int x = 0; x < bw; ++x)
                                               if (in[y][t * (bw + sep) + x] != bg && out[y][x] == bg)
                                                   out[y][x] = in[y][t * (bw + sep) + x];
                                   return out;
                               }
                           }
                           if ((h - 2 * sep) >= 6 && (h - 2 * sep) % 3 == 0) {
                               int bh  = (h - 2 * sep) / 3;
                               bool ok = true;
                               if (sep == 1) {
                                   int sc = in[bh][0];
                                   for (int t : { 1, 2 }) {
                                       int sy = t * (bh + 1) - 1;
                                       for (int x = 0; x < w && ok; ++x) ok = (in[sy][x] == sc);
                                   }
                               }
                               if (ok) {
                                   Grid out(bh, std::vector<int>(w, bg));
                                   for (int t = 0; t < 3; ++t)
                                       for (int y = 0; y < bh; ++y)
                                           for (int x = 0; x < w; ++x)
                                               if (in[t * (bh + sep) + y][x] != bg && out[y][x] == bg)
                                                   out[y][x] = in[t * (bh + sep) + y][x];
                                   return out;
                               }
                           }
                       }
                       return {};
                   } });

    auto addObjCrop = [&](const std::string& name, int pickMode) {
        ops.push_back({ name, 1.15, false, [pickMode](const Grid& in) -> std::optional<Grid> {
                           int h = H(in), w = W(in), bg = backgroundOf(in);
                           std::vector<char> vis(w * h, 0);
                           struct Comp
                           {
                               int x0, y0, x1, y1, sz, col;
                               uint64_t sh;
                           };
                           std::vector<Comp> comps;
                           for (int y = 0; y < h; ++y) {
                               for (int x = 0; x < w; ++x) {
                                   if (vis[y * w + x] || in[y][x] == bg) continue;
                                   std::vector<std::pair<int, int>> pts;
                                   std::vector<int> st { y * w + x };
                                   vis[y * w + x] = 1;
                                   int x0 = x, y0 = y, x1 = x, y1 = y, col = in[y][x];
                                   while (!st.empty()) {
                                       int u = st.back();
                                       st.pop_back();
                                       int ux = u % w, uy = u / w;
                                       pts.push_back({ ux, uy });
                                       x0 = std::min(x0, ux);
                                       y0 = std::min(y0, uy);
                                       x1 = std::max(x1, ux);
                                       y1 = std::max(y1, uy);
                                       for (int d = 0; d < 8; ++d) {
                                           int nx = ux + kDx[d], ny = uy + kDy[d];
                                           if (nx >= 0 && ny >= 0 && nx < w && ny < h && !vis[ny * w + nx] && in[ny][nx] != bg) {
                                               vis[ny * w + nx] = 1;
                                               st.push_back(ny * w + nx);
                                           }
                                       }
                                   }
                                   uint64_t sh = 1469598103934665603ULL;
                                   sh ^= static_cast<uint64_t>(x1 - x0 + 1);
                                   sh *= 1099511628211ULL;
                                   sh ^= static_cast<uint64_t>(y1 - y0 + 1);
                                   sh *= 1099511628211ULL;
                                   for (int py = y0; py <= y1; ++py) {
                                       for (int px = x0; px <= x1; ++px) {
                                           sh ^= (in[py][px] != bg ? 2ULL : 1ULL);
                                           sh *= 1099511628211ULL;
                                       }
                                   }
                                   comps.push_back({ x0, y0, x1, y1, static_cast<int>(pts.size()), col, sh });
                               }
                           }
                           if (comps.size() < 2) return {};
                           int pick = -1;
                           if (pickMode == 0 || pickMode == 1) {
                               int best = comps[0].sz, ties = 0;
                               for (size_t i = 0; i < comps.size(); ++i) {
                                   bool better = (pickMode == 0) ? (comps[i].sz > best) : (comps[i].sz < best);
                                   if (i == 0 || better) {
                                       best = comps[i].sz;
                                       pick = static_cast<int>(i);
                                       ties = 1;
                                   } else if (comps[i].sz == best) {
                                       ++ties;
                                   }
                               }
                               if (ties != 1) return {};
                           } else if (pickMode == 2) {
                               for (size_t i = 0; i < comps.size(); ++i) {
                                   int same = 0;
                                   for (size_t j = 0; j < comps.size(); ++j) same += (comps[i].sh == comps[j].sh);
                                   if (same == 1) {
                                       if (pick >= 0) return {};
                                       pick = static_cast<int>(i);
                                   }
                               }
                               if (pick < 0) return {};
                           }
                           const auto& c = comps[pick];
                           if (c.x1 - c.x0 + 1 == w && c.y1 - c.y0 + 1 == h) return {};
                           Grid out;
                           for (int y = c.y0; y <= c.y1; ++y) out.emplace_back(in[y].begin() + c.x0, in[y].begin() + c.x1 + 1);
                           return out;
                       } });
    };
    addObjCrop("crop largest object", 0);
    addObjCrop("crop smallest object", 1);
    addObjCrop("crop unique-shape object", 2);

    return ops;
}

int localPixelKey(const Grid& g, int bg, int x, int y, int kind)
{
    int h = H(g), w = W(g), c = g[y][x];
    if (kind == 0) {
        bool any = false;
        for (int d = 0; d < 4; ++d) {
            int nx = x + kDx[d], ny = y + kDy[d];
            if (nx >= 0 && ny >= 0 && nx < w && ny < h && g[ny][nx] != bg) any = true;
        }
        return (c == bg ? 1 : 0) * 2 + (any ? 1 : 0);
    }
    if (kind == 1) {
        bool any = false;
        for (int d = 4; d < 8; ++d) {
            int nx = x + kDx[d], ny = y + kDy[d];
            if (nx >= 0 && ny >= 0 && nx < w && ny < h && g[ny][nx] != bg) any = true;
        }
        return (c == bg ? 1 : 0) * 2 + (any ? 1 : 0);
    }
    if (kind == 2) {
        bool any = false;
        for (int d = 0; d < 8; ++d) {
            int nx = x + kDx[d], ny = y + kDy[d];
            if (nx >= 0 && ny >= 0 && nx < w && ny < h && g[ny][nx] != bg) any = true;
        }
        return (c == bg ? 1 : 0) * 2 + (any ? 1 : 0);
    }
    int n4 = 0;
    for (int d = 0; d < 4; ++d) {
        int nx = x + kDx[d], ny = y + kDy[d];
        if (nx >= 0 && ny >= 0 && nx < w && ny < h && g[ny][nx] != bg) ++n4;
    }
    return (c == bg ? 1 : 0) * 8 + n4;
}

int uniqueNeighborColor(const Grid& g, int bg, int x, int y, int dStart, int dEnd)
{
    int h = H(g), w = W(g);
    int found = 10;
    for (int d = dStart; d < dEnd; ++d) {
        int nx = x + kDx[d], ny = y + kDy[d];
        if (nx >= 0 && ny >= 0 && nx < w && ny < h) {
            int c = g[ny][nx];
            if (c != bg) {
                if (found == 10) found = c;
                else if (found != c) return 11;
            }
        }
    }
    return found;
}

int iterLocalKey(const Grid& g, int bg, const std::vector<char>& hole, const std::vector<int>& rays, int x, int y, int family, int auxCol)
{
    int h = H(g), w = W(g);
    if (family == 0) {
        for (int d = 0; d < 4; ++d) {
            int nx = x + kDx[d], ny = y + kDy[d];
            if (nx >= 0 && ny >= 0 && nx < w && ny < h && g[ny][nx] == auxCol) return 1;
        }
        return 0;
    }
    if (family == 1) {
        return uniqueNeighborColor(g, bg, x, y, 0, 4);
    }
    if (family == 2) {
        int n = 0;
        for (int d = 0; d < 4; ++d) {
            int nx = x + kDx[d], ny = y + kDy[d];
            if (nx >= 0 && ny >= 0 && nx < w && ny < h && g[ny][nx] != bg) ++n;
        }
        return n;
    }
    if (family == 3) {
        int oc = uniqueNeighborColor(g, bg, x, y, 0, 4);
        int dc = uniqueNeighborColor(g, bg, x, y, 4, 8);
        return oc * 12 + dc;
    }
    if (family == 4) {
        int m = 0;
        for (int d = 0; d < 4; ++d) {
            int nx = x + kDx[d], ny = y + kDy[d];
            if (nx >= 0 && ny >= 0 && nx < w && ny < h && g[ny][nx] != bg) m |= (1 << d);
        }
        return m;
    }
    if (family == 5) {
        return rays[y * w + x];
    }
    if (family == 6) {
        int hasO = 0;
        for (int d = 0; d < 4; ++d) {
            int nx = x + kDx[d], ny = y + kDy[d];
            if (nx >= 0 && ny >= 0 && nx < w && ny < h && g[ny][nx] != bg) hasO = 1;
        }
        return hole[y * w + x] * 2 + hasO;
    }
    if (family == 7) {
        return hole[y * w + x] * 12 + uniqueNeighborColor(g, bg, x, y, 0, 4);
    }
    int same = 0, cur = g[y][x];
    for (int d = 0; d < 4; ++d) {
        int nx = x + kDx[d], ny = y + kDy[d];
        if (nx >= 0 && ny >= 0 && nx < w && ny < h && g[ny][nx] == cur) ++same;
    }
    return same;
}

std::optional<Grid> rolloutGrowth(const Grid& in, bool srcIsBg, int fixedSrc, int family, int auxCol, int actionMode, const std::map<int, int>& tbl)
{
    int h = H(in), w = W(in), bg = backgroundOf(in);
    int srcCol  = srcIsBg ? bg : fixedSrc;
    int maxIter = std::max(h, w) * 2;
    Grid cur    = in;
    bool conv   = false;
    for (int it = 0; it < maxIter; ++it) {
        std::vector<char> hole;
        std::vector<int> rays;
        if (family == 6 || family == 7) hole = computeInHole(cur, bg);
        if (family == 5) rays = computeRayMasks(cur, bg);
        Grid nxt = cur;
        bool chg = false;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                if (cur[y][x] != srcCol) continue;
                int k   = iterLocalKey(cur, bg, hole, rays, x, y, family, auxCol);
                auto f  = tbl.find(k);
                if (f == tbl.end()) continue;
                int act = f->second;
                int nv  = cur[y][x];
                if (actionMode == 0) {
                    if (act >= 0 && act < 10) nv = act;
                } else if (act == 1) {
                    int nc = uniqueNeighborColor(cur, bg, x, y, 0, 4);
                    if (nc >= 10) nc = uniqueNeighborColor(cur, bg, x, y, 4, 8);
                    if (nc < 10) nv = nc;
                }
                if (nv != cur[y][x]) {
                    nxt[y][x] = nv;
                    chg       = true;
                }
            }
        }
        cur = std::move(nxt);
        if (!chg) {
            conv = true;
            break;
        }
    }
    if (!conv) return {};
    return cur;
}

void solveIteratedLocalRules(const Pairs& train, std::vector<CandidateProgram>& out)
{
    if (!std::all_of(train.begin(), train.end(), [](auto& p) { return H(p.first) == H(p.second) && W(p.first) == W(p.second); })) {
        return;
    }
    int totalChanged = 0, totalArea = 0, maxArea = 0;
    bool bgChanged = false, fgChanged = false;
    bool srcIsBg   = true;
    int fixedSrc   = -1;
    bool singleSrc = true;
    for (const auto& [in, tgt] : train) {
        int h = H(in), w = W(in), bg = backgroundOf(in);
        int area = h * w;
        totalArea += area;
        maxArea = std::max(maxArea, area);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                if (in[y][x] != tgt[y][x]) {
                    ++totalChanged;
                    if (in[y][x] == bg) bgChanged = true;
                    else {
                        fgChanged = true;
                        srcIsBg   = false;
                    }
                    if (fixedSrc < 0) fixedSrc = in[y][x];
                    else if (fixedSrc != in[y][x]) singleSrc = false;
                }
            }
        }
    }
    if (totalChanged == 0) return;
    if (maxArea > 100 && static_cast<double>(totalChanged) > 0.65 * static_cast<double>(totalArea)) return;

    int diffCol = uniqueDiffColor(train);

    if (!bgChanged && fgChanged) {
        for (int nbrMode = 0; nbrMode < 4; ++nbrMode) {
            int dEnd  = (nbrMode < 2) ? 4 : 8;
            bool same = (nbrMode % 2 == 1);
            for (int maxRemove = 0; maxRemove <= 2; ++maxRemove) {
                for (int repMode = 0; repMode <= (diffCol >= 0 ? 1 : 0); ++repMode) {
                    std::map<int, int> ruleTbl;
                    for (int c = 0; c <= 8; ++c) ruleTbl[c] = (c <= maxRemove) ? 1 : 0;
                    auto runErode = [dEnd, same, repMode, diffCol, ruleTbl](const Grid& in, const TableLoop* exec) -> std::optional<Grid> {
                        int h = H(in), w = W(in), bg = backgroundOf(in);
                        std::set<int> q;
                        for (int c = 0; c <= 8; ++c) q.insert(c);
                        auto resolved = exec ? (*exec)(ruleTbl, q) : ruleTbl;
                        int repCol    = repMode ? diffCol : bg;
                        int maxIter   = std::max(h, w) * 2;
                        Grid cur      = in;
                        bool conv     = false;
                        for (int it = 0; it < maxIter; ++it) {
                            Grid nxt = cur;
                            bool chg = false;
                            for (int y = 0; y < h; ++y) {
                                for (int x = 0; x < w; ++x) {
                                    int col = cur[y][x];
                                    if (col == bg || (repMode && col == repCol)) continue;
                                    int cnt = 0;
                                    for (int d = 0; d < dEnd; ++d) {
                                        int nx = x + kDx[d], ny = y + kDy[d];
                                        if (nx >= 0 && ny >= 0 && nx < w && ny < h) {
                                            int nc = cur[ny][nx];
                                            if (same ? (nc == col) : (nc != bg && (!repMode || nc != repCol))) ++cnt;
                                        }
                                    }
                                    auto itR = resolved.find(cnt);
                                    if (itR != resolved.end() && itR->second == 1) {
                                        nxt[y][x] = repCol;
                                        chg       = true;
                                    }
                                }
                            }
                            cur = std::move(nxt);
                            if (!chg) {
                                conv = true;
                                break;
                            }
                        }
                        return conv ? std::optional<Grid>(cur) : std::nullopt;
                    };
                    if (std::all_of(train.begin(), train.end(), [&](auto& p) {
                            auto g = runErode(p.first, nullptr);
                            if (!g || *g != p.second) return false;
                            auto fp = runErode(p.second, nullptr);
                            return fp && *fp == p.second;
                        })) {
                        std::string desc = "while changed: erode pixels with <=" + std::to_string(maxRemove) + (same ? " same-color" : " fg") + (dEnd == 4 ? " ortho" : " 8-conn") + " neighbors";
                        out.push_back({ desc, 1.95 + 0.05 * nbrMode + 0.05 * maxRemove + 0.05 * repMode,
                                        [runErode](const Grid& in, const TableLoop& cellExec) { return runErode(in, &cellExec); } });
                    }
                }
            }
        }
    }

    if (bgChanged && !fgChanged) {
        for (int mode = 0; mode < 4; ++mode) {
            for (int colMode = 0; colMode <= (diffCol >= 0 ? 1 : 0); ++colMode) {
                std::map<int, int> ruleTbl { { 0, 0 }, { 1, 1 } };
                auto runFill = [mode, colMode, diffCol, ruleTbl](const Grid& in, const TableLoop* exec) -> std::optional<Grid> {
                    int h = H(in), w = W(in), bg = backgroundOf(in);
                    std::set<int> q { 0, 1 };
                    auto resolved = exec ? (*exec)(ruleTbl, q) : ruleTbl;
                    int maxIter   = std::max(h, w) * 2;
                    Grid cur      = in;
                    bool conv     = false;
                    for (int it = 0; it < maxIter; ++it) {
                        Grid nxt = cur;
                        bool chg = false;
                        for (int y = 0; y < h; ++y) {
                            for (int x = 0; x < w; ++x) {
                                if (cur[y][x] != bg) continue;
                                int dEnd = (mode < 2) ? 4 : 8;
                                std::array<int, 10> cnt {};
                                int tot = 0, mask = 0;
                                for (int d = 0; d < dEnd; ++d) {
                                    int nx = x + kDx[d], ny = y + kDy[d];
                                    if (nx >= 0 && ny >= 0 && nx < w && ny < h && cur[ny][nx] != bg) {
                                        ++cnt[cur[ny][nx]];
                                        ++tot;
                                        if (d < 4) mask |= (1 << d);
                                    }
                                }
                                bool trig = false;
                                if (mode == 0) trig = (tot >= 3);
                                else if (mode == 1) trig = ((mask & 3) == 3 || (mask & 12) == 12);
                                else if (mode == 2) trig = (tot >= 5);
                                else trig = (tot >= 6);
                                auto itR = resolved.find(trig ? 1 : 0);
                                if (itR != resolved.end() && itR->second == 1) {
                                    int fillCol = diffCol;
                                    if (colMode == 0) {
                                        int best = -1, bestC = 0, ties = 0;
                                        for (int c = 0; c < 10; ++c) {
                                            if (cnt[c] > bestC) {
                                                bestC = cnt[c];
                                                best  = c;
                                                ties  = 1;
                                            } else if (cnt[c] == bestC && bestC > 0) {
                                                ++ties;
                                            }
                                        }
                                        fillCol = (ties == 1) ? best : -1;
                                    }
                                    if (fillCol >= 0 && fillCol != bg) {
                                        nxt[y][x] = fillCol;
                                        chg       = true;
                                    }
                                }
                            }
                        }
                        cur = std::move(nxt);
                        if (!chg) {
                            conv = true;
                            break;
                        }
                    }
                    return conv ? std::optional<Grid>(cur) : std::nullopt;
                };
                if (std::all_of(train.begin(), train.end(), [&](auto& p) {
                        auto g = runFill(p.first, nullptr);
                        if (!g || *g != p.second) return false;
                        auto fp = runFill(p.second, nullptr);
                        return fp && *fp == p.second;
                    })) {
                    const char* mNames[] = { ">=3 ortho", "opposite ortho", ">=5 8-conn", ">=6 8-conn" };
                    out.push_back({ std::string("while changed: cellular fill bg with ") + mNames[mode] + " neighbors",
                                    1.95 + 0.05 * mode + 0.05 * colMode,
                                    [runFill](const Grid& in, const TableLoop& cellExec) { return runFill(in, &cellExec); } });
                }
            }
        }
    }

    if (!srcIsBg && (!singleSrc || fixedSrc < 0)) return;

    std::set<int> auxColors;
    for (const auto& [in, tgt] : train) {
        int h = H(in), w = W(in), bg = backgroundOf(in);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                if (in[y][x] == tgt[y][x]) continue;
                if (tgt[y][x] != bg) auxColors.insert(tgt[y][x]);
                for (int d = 0; d < 4; ++d) {
                    int nx = x + kDx[d], ny = y + kDy[d];
                    if (nx >= 0 && ny >= 0 && nx < w && ny < h && in[ny][nx] != bg) {
                        auxColors.insert(in[ny][nx]);
                    }
                }
            }
        }
    }

    const char* fNames[] = {
        "hasOrthoCol", "orthoCol", "countOrthoNonBg", "orthoDiagCol",
        "dirMask4", "clearRayOrtho", "inHole+hasOrtho", "inHole+orthoCol", "countSameOrtho"
    };

    auto tryInduce = [&](int family, int auxCol, int actionMode) {
        std::set<int> forbidden;
        for (const auto& [in, tgt] : train) {
            int bg     = backgroundOf(in);
            int srcCol = srcIsBg ? bg : fixedSrc;
            std::vector<char> hole;
            std::vector<int> rays;
            if (family == 6 || family == 7) hole = computeInHole(tgt, bg);
            if (family == 5) rays = computeRayMasks(tgt, bg);
            for (int y = 0; y < H(tgt); ++y) {
                for (int x = 0; x < W(tgt); ++x) {
                    if (tgt[y][x] == srcCol) {
                        forbidden.insert(iterLocalKey(tgt, bg, hole, rays, x, y, family, auxCol));
                    }
                }
            }
        }

        std::vector<Grid> cur(train.size());
        for (size_t i = 0; i < train.size(); ++i) cur[i] = train[i].first;
        std::map<int, int> tbl;

        for (int round = 0; round < 4; ++round) {
            std::set<int> curForb = forbidden;
            std::map<int, int> votes;
            for (size_t i = 0; i < train.size(); ++i) {
                int bg     = backgroundOf(train[i].first);
                int srcCol = srcIsBg ? bg : fixedSrc;
                std::vector<char> hole;
                std::vector<int> rays;
                if (family == 6 || family == 7) hole = computeInHole(cur[i], bg);
                if (family == 5) rays = computeRayMasks(cur[i], bg);
                for (int y = 0; y < H(cur[i]); ++y) {
                    for (int x = 0; x < W(cur[i]); ++x) {
                        if (cur[i][y][x] != srcCol) continue;
                        if (train[i].second[y][x] == srcCol) {
                            curForb.insert(iterLocalKey(cur[i], bg, hole, rays, x, y, family, auxCol));
                        }
                    }
                }
            }
            for (size_t i = 0; i < train.size(); ++i) {
                int bg     = backgroundOf(train[i].first);
                int srcCol = srcIsBg ? bg : fixedSrc;
                std::vector<char> hole;
                std::vector<int> rays;
                if (family == 6 || family == 7) hole = computeInHole(cur[i], bg);
                if (family == 5) rays = computeRayMasks(cur[i], bg);
                for (int y = 0; y < H(cur[i]); ++y) {
                    for (int x = 0; x < W(cur[i]); ++x) {
                        if (cur[i][y][x] != srcCol || train[i].second[y][x] == srcCol) continue;
                        int k = iterLocalKey(cur[i], bg, hole, rays, x, y, family, auxCol);
                        if (curForb.count(k) || tbl.count(k)) continue;
                        int want = -1;
                        if (actionMode == 0) {
                            want = train[i].second[y][x];
                        } else {
                            int nc = uniqueNeighborColor(cur[i], bg, x, y, 0, 4);
                            if (nc >= 10) nc = uniqueNeighborColor(cur[i], bg, x, y, 4, 8);
                            if (nc < 10 && nc == train[i].second[y][x]) want = 1;
                        }
                        auto it = votes.find(k);
                        if (it == votes.end()) votes[k] = want;
                        else if (it->second != want) it->second = -1;
                    }
                }
            }
            bool added = false;
            for (auto& [k, v] : votes) {
                if (v >= 0 && (actionMode == 0 || v == 1)) {
                    tbl[k] = v;
                    added  = true;
                }
            }
            if (!added || tbl.size() > 16) break;

            bool okRoll = true;
            bool allDone = true;
            for (size_t i = 0; i < train.size(); ++i) {
                auto nxt = rolloutGrowth(train[i].first, srcIsBg, fixedSrc, family, auxCol, actionMode, tbl);
                if (!nxt) {
                    okRoll = false;
                    break;
                }
                cur[i] = std::move(*nxt);
                if (cur[i] != train[i].second) allDone = false;
            }
            if (!okRoll || allDone) break;
        }

        if (tbl.empty() || tbl.size() > 16) return;
        for (size_t i = 0; i < train.size(); ++i) {
            auto r1 = rolloutGrowth(train[i].first, srcIsBg, fixedSrc, family, auxCol, actionMode, tbl);
            if (!r1 || *r1 != train[i].second) return;
            auto r2 = rolloutGrowth(train[i].second, srcIsBg, fixedSrc, family, auxCol, actionMode, tbl);
            if (!r2 || *r2 != train[i].second) return;
        }

        double cost      = 1.95 + 0.08 * static_cast<double>(tbl.size()) + 0.04 * family + (actionMode == 1 ? -0.1 : 0.0);
        std::string desc = std::string("while changed: local table[") + fNames[family] + "]" + (actionMode == 1 ? " copy-neighbor" : "");
        out.push_back({ desc, cost, [srcIsBg, fixedSrc, family, auxCol, actionMode, tbl](const Grid& in, const TableLoop& cellExec) -> std::optional<Grid> {
                           std::set<int> q;
                           for (auto& [k, v] : tbl) q.insert(k);
                           auto resolved = cellExec(tbl, q);
                           return rolloutGrowth(in, srcIsBg, fixedSrc, family, auxCol, actionMode, resolved);
                       } });
    };

    for (int actionMode = 1; actionMode >= 0; --actionMode) {
        for (int ac : auxColors) {
            tryInduce(0, ac, actionMode);
        }
        for (int fam = 1; fam <= 8; ++fam) {
            tryInduce(fam, -1, actionMode);
        }
    }
}

std::vector<Step1Op> extractPipeline(const std::vector<int>& opIdx, const std::vector<Step1Op>& ops)
{
    std::vector<Step1Op> pipe;
    pipe.reserve(opIdx.size());
    for (int idx : opIdx) pipe.push_back(ops[idx]);
    return pipe;
}

std::optional<Grid> applySteps(const std::vector<Step1Op>& pipe, const Grid& in)
{
    Grid cur = in;
    for (const auto& op : pipe) {
        auto nxt = op.fn(cur);
        if (!nxt || nxt->empty() || (*nxt)[0].empty()) return {};
        cur = std::move(*nxt);
    }
    return cur;
}

std::optional<Grid> applyPipeline(const std::vector<int>& opIdx, const std::vector<Step1Op>& ops, const Grid& in)
{
    Grid cur = in;
    for (int idx : opIdx) {
        auto nxt = ops[idx].fn(cur);
        if (!nxt || nxt->empty() || (*nxt)[0].empty()) return {};
        cur = std::move(*nxt);
    }
    return cur;
}

std::vector<int> simplifyPipeline(std::vector<int> opIdx, const std::vector<Step1Op>& ops, const Pairs& train, const std::function<bool(const std::vector<Grid>&)>& checkFinisher)
{
    bool removed = true;
    while (removed && !opIdx.empty()) {
        removed = false;
        for (size_t k = 0; k < opIdx.size(); ++k) {
            std::vector<int> trial;
            trial.reserve(opIdx.size() - 1);
            for (size_t j = 0; j < opIdx.size(); ++j) {
                if (j != k) trial.push_back(opIdx[j]);
            }
            std::vector<Grid> tmids;
            tmids.reserve(train.size());
            bool ok = true;
            for (const auto& p : train) {
                auto g = applyPipeline(trial, ops, p.first);
                if (!g || g->empty() || (*g)[0].empty()) {
                    ok = false;
                    break;
                }
                tmids.push_back(std::move(*g));
            }
            if (ok && checkFinisher(tmids)) {
                opIdx   = std::move(trial);
                removed = true;
                break;
            }
        }
    }
    return opIdx;
}

std::string pipelineDesc(const std::vector<int>& opIdx, const std::vector<Step1Op>& ops)
{
    std::string s;
    for (size_t i = 0; i < opIdx.size(); ++i) {
        if (i) s += " -> ";
        s += ops[opIdx[i]].name;
    }
    return s;
}

double pipelineCost(const std::vector<int>& opIdx, const std::vector<Step1Op>& ops)
{
    double c = 0.0;
    for (int idx : opIdx) c += ops[idx].cost;
    return c;
}

void solveResidualComposition(const Pairs& train, std::vector<CandidateProgram>& out)
{
    static const std::vector<Step1Op> baseOps = buildStep1Ops();
    const int baseOpCount                     = static_cast<int>(baseOps.size());
    std::vector<Step1Op> ops                  = baseOps;

    struct SearchNode
    {
        std::vector<int> opIdx;
        std::vector<Grid> mids;
        double progCost = 0.0;
        double combErr  = 1e9;
        double shapeErr = 1e9;
        double dimErr   = 1e9;
        std::vector<double> pairErr;
    };

    std::vector<SceneSummary> tgtSum;
    tgtSum.reserve(train.size());
    for (const auto& p : train) tgtSum.push_back(summarizeScene(p.second));

    auto evalNode = [&](SearchNode& nd, bool needShape) {
        nd.pairErr.resize(train.size());
        double sumComb = 0.0, sumShape = 0.0, sumDim = 0.0;
        for (size_t i = 0; i < train.size(); ++i) {
            double de = dimDiff(nd.mids[i], train[i].second);
            double pe = pixelDiff(nd.mids[i], train[i].second);
            double se = needShape ? shapeDiff(summarizeScene(nd.mids[i]), tgtSum[i], de) : (pe + 0.5 * de);
            nd.pairErr[i] = pe + 0.5 * se + de;
            sumComb += nd.pairErr[i];
            sumShape += se;
            sumDim += de;
        }
        double inv  = 1.0 / static_cast<double>(train.size());
        nd.combErr  = sumComb * inv;
        nd.shapeErr = sumShape * inv;
        nd.dimErr   = sumDim * inv;
    };

    std::vector<CandidateProgram> found;
    double bestFoundCost = 1e9;

    auto recordFound = [&](CandidateProgram cp) {
        if (cp.cost < bestFoundCost) bestFoundCost = cp.cost;
        found.push_back(std::move(cp));
    };

    auto tryCropFinisher = [&](const SearchNode& nd) {
        bool smallerOut = true;
        for (size_t i = 0; i < train.size(); ++i) {
            if (H(train[i].second) > H(nd.mids[i]) || W(train[i].second) > W(nd.mids[i]) || (H(train[i].second) == H(nd.mids[i]) && W(train[i].second) == W(nd.mids[i]))) {
                smallerOut = false;
                break;
            }
        }
        if (!smallerOut) return;
        Pairs midPairs;
        midPairs.reserve(train.size());
        for (size_t i = 0; i < train.size(); ++i) {
            midPairs.push_back({ nd.mids[i], train[i].second });
        }
        auto crops = features::solveCrops(midPairs);
        if (!crops.empty()) {
            auto bestC     = crops.front();
            auto checkCrop = [&](const std::vector<Grid>& tmids) {
                for (size_t i = 0; i < train.size(); ++i) {
                    auto g = features::predict(bestC, tmids[i]);
                    if (!g || *g != train[i].second) return false;
                }
                return true;
            };
            auto simp        = simplifyPipeline(nd.opIdx, ops, train, checkCrop);
            auto pipe        = extractPipeline(simp, ops);
            std::string desc = pipelineDesc(simp, ops);
            desc += (desc.empty() ? "" : " + ") + features::text(bestC);
            recordFound({ desc, pipelineCost(simp, ops) + bestC.cost - 0.55,
                          [pipe, bestC](const Grid& in, const TableLoop&) -> std::optional<Grid> {
                              auto m = applySteps(pipe, in);
                              if (!m) return {};
                              return features::predict(bestC, *m);
                          } });
        }
    };

    auto tryFeaturesFinisher = [&](const SearchNode& nd) {
        bool allSame  = true;
        bool allScale = true;
        bool allDown  = true;
        bool allSmall = true;
        bool anyDiff  = false;
        int fh = H(train[0].second), fw = W(train[0].second);
        for (size_t i = 0; i < train.size(); ++i) {
            int mh = H(nd.mids[i]), mw = W(nd.mids[i]);
            int th = H(train[i].second), tw = W(train[i].second);
            if (mh > 30 || mw > 30 || th > 30 || tw > 30) return;
            if (nd.mids[i] != train[i].second) anyDiff = true;
            if (mh != th || mw != tw) allSame = false;
            if (mh <= 0 || mw <= 0 || th % mh != 0 || tw % mw != 0) allScale = false;
            if (th <= 0 || tw <= 0 || mh % th != 0 || mw % tw != 0) allDown = false;
            if (th != fh || tw != fw || th > 10 || tw > 10) allSmall = false;
        }
        if (!anyDiff || (!allSame && !allScale && !allDown && !allSmall)) return;

        Pairs midPairs;
        midPairs.reserve(train.size());
        for (size_t i = 0; i < train.size(); ++i) {
            midPairs.push_back({ nd.mids[i], train[i].second });
        }
        auto progs = features::solve(midPairs);
        for (const auto& fp : progs) {
            if (fp.cost > 8.5 || fp.table.size() > 16) continue;
            auto lookupExact = [&fp](int key) -> std::optional<int> {
                auto it = fp.table.find(key);
                if (it != fp.table.end()) return it->second;
                if (!fp.key.empty()) {
                    auto wt = fp.table.find((key / 32) * 32 + 31);
                    if (wt != fp.table.end()) return wt->second;
                }
                return {};
            };
            auto checkFeat = [&](const std::vector<Grid>& tmids) {
                for (size_t i = 0; i < train.size(); ++i) {
                    auto g = features::predict(fp, tmids[i], lookupExact, false);
                    if (!g || *g != train[i].second) return false;
                }
                return true;
            };
            if (!checkFeat(nd.mids)) continue;
            auto simp        = simplifyPipeline(nd.opIdx, ops, train, checkFeat);
            auto pipe        = extractPipeline(simp, ops);
            std::string desc = pipelineDesc(simp, ops);
            desc += (desc.empty() ? "" : " + ") + features::text(fp);
            recordFound({ desc, pipelineCost(simp, ops) + fp.cost + 0.35,
                          [pipe, fp](const Grid& in, const TableLoop& cellExec) -> std::optional<Grid> {
                              auto m = applySteps(pipe, in);
                              if (!m) return {};
                              std::set<int> queried;
                              features::predict(fp, *m, [&](int key) -> std::optional<int> {
                                  queried.insert(key);
                                  if (!fp.key.empty()) queried.insert((key / 32) * 32 + 31);
                                  return 0;
                              }, true);
                              auto resolved = cellExec(fp.table, queried);
                              return features::predict(fp, *m, [&](int key) -> std::optional<int> {
                                  auto it = resolved.find(key);
                                  if (it != resolved.end()) return it->second;
                                  return {};
                              }, false);
                          } });
            break;
        }
    };

    auto tryObjectsFinisher = [&](const SearchNode& nd) {
        bool anyDiff = false;
        for (size_t i = 0; i < train.size(); ++i) {
            int mh = H(nd.mids[i]), mw = W(nd.mids[i]);
            int th = H(train[i].second), tw = W(train[i].second);
            if (mh != th || mw != tw || mh > 30 || mw > 30) return;
            if (nd.mids[i] != train[i].second) anyDiff = true;
        }
        if (!anyDiff) return;

        Pairs midPairs;
        midPairs.reserve(train.size());
        for (size_t i = 0; i < train.size(); ++i) {
            midPairs.push_back({ nd.mids[i], train[i].second });
        }
        auto progs = objects::solveAll(midPairs);
        for (const auto& op : progs) {
            if (op.cost > 6.5) continue;
            auto dummyExec = [](const std::map<int, int>& tbl, const std::set<int>& keys) {
                std::map<int, int> r;
                for (int k : keys) {
                    auto it = tbl.find(k);
                    if (it != tbl.end()) r[k] = it->second;
                }
                return r;
            };
            auto checkObj = [&](const std::vector<Grid>& tmids) {
                for (size_t i = 0; i < train.size(); ++i) {
                    auto g = op.predict(tmids[i], dummyExec);
                    if (!g || *g != train[i].second) return false;
                }
                return true;
            };
            if (!checkObj(nd.mids)) continue;
            auto simp        = simplifyPipeline(nd.opIdx, ops, train, checkObj);
            auto pipe        = extractPipeline(simp, ops);
            std::string desc = pipelineDesc(simp, ops);
            desc += (desc.empty() ? "" : " + ") + op.text;
            recordFound({ desc, pipelineCost(simp, ops) + op.cost + 0.35,
                          [pipe, op](const Grid& in, const TableLoop& cellExec) -> std::optional<Grid> {
                              auto m = applySteps(pipe, in);
                              if (!m) return {};
                              return op.predict(*m, cellExec);
                          } });
            break;
        }
    };

    auto tryEmergeAndRelFinisher = [&](const SearchNode& nd) {
        bool anyDiff = false;
        for (size_t i = 0; i < train.size(); ++i) {
            if (nd.mids[i] != train[i].second) anyDiff = true;
        }
        if (!anyDiff) return;
        Pairs midPairs;
        midPairs.reserve(train.size());
        for (size_t i = 0; i < train.size(); ++i) {
            midPairs.push_back({ nd.mids[i], train[i].second });
        }
        auto dummyExec = [](const std::map<int, int>& tbl, const std::set<int>& keys) {
            std::map<int, int> r;
            for (int k : keys) {
                auto it = tbl.find(k);
                if (it != tbl.end()) r[k] = it->second;
            }
            return r;
        };
        auto emitSub = [&](const std::string& subText, double subCost, auto subPred) {
            auto checkSub = [&](const std::vector<Grid>& tmids) {
                for (size_t i = 0; i < train.size(); ++i) {
                    auto g = subPred(tmids[i], dummyExec);
                    if (!g || *g != train[i].second) return false;
                }
                return true;
            };
            if (!checkSub(nd.mids)) return false;
            auto simp        = simplifyPipeline(nd.opIdx, ops, train, checkSub);
            auto pipe        = extractPipeline(simp, ops);
            std::string desc = pipelineDesc(simp, ops);
            desc += (desc.empty() ? "" : " + ") + subText;
            recordFound({ desc, pipelineCost(simp, ops) + subCost + 0.35,
                          [pipe, subPred](const Grid& in, const TableLoop& cellExec) -> std::optional<Grid> {
                              auto m = applySteps(pipe, in);
                              if (!m) return {};
                              return subPred(*m, cellExec);
                          } });
            return true;
        };
        if (nd.dimErr == 0.0) {
            for (const auto& ep : emerge::solveAll(midPairs)) {
                if (emitSub(ep.text, ep.cost, ep.predict)) break;
            }
        }
        for (const auto& dp : dims::solveAll(midPairs)) {
            if (dp.cost <= 4.5 && emitSub(dp.text, dp.cost, dp.predict)) break;
        }
        for (const auto& rp : relational::solveAll(midPairs)) {
            if (rp.cost <= 4.5 && emitSub(rp.text, rp.cost, rp.predict)) break;
        }
        if (gUseCorrespondence) {
            if (auto cp = correspondence::solve(midPairs)) {
                auto pred = cp->predict;
                emitSub(cp->text, cp->cost + 3.5, [pred](const Grid& g, const TableLoop&) { return pred(g); });
            }
        }
        if (gUseInduction) {
            for (const auto& ip : induction::solve(midPairs)) {
                if (ip.cost <= 9.5) {
                    auto pred = ip.predict;
                    if (emitSub(ip.text, ip.cost + 3.5, [pred](const Grid& g, const TableLoop&) { return pred(g); })) break;
                }
            }
        }
    };

    auto tryFinishers = [&](const SearchNode& nd, bool tryCrops) {
        for (int t = 0; t < 8; ++t) {
            bool dimOk = true;
            std::map<int, int> colMap;
            int changedCols = 0;
            for (size_t i = 0; i < train.size() && dimOk; ++i) {
                Grid tr         = (t == 0) ? nd.mids[i] : d8Grid(nd.mids[i], t);
                const Grid& tgt = train[i].second;
                if (H(tr) != H(tgt) || W(tr) != W(tgt)) {
                    dimOk = false;
                    break;
                }
                for (int y = 0; y < H(tgt) && dimOk; ++y) {
                    for (int x = 0; x < W(tgt) && dimOk; ++x) {
                        auto [it, ins] = colMap.insert({ tr[y][x], tgt[y][x] });
                        if (!ins && it->second != tgt[y][x]) dimOk = false;
                    }
                }
            }
            if (dimOk) {
                for (auto& [k, v] : colMap) changedCols += (k != v);
                auto simp = simplifyPipeline(nd.opIdx, ops, train, [&](const std::vector<Grid>& tmids) {
                    for (size_t i = 0; i < train.size(); ++i) {
                        Grid tr         = (t == 0) ? tmids[i] : d8Grid(tmids[i], t);
                        const Grid& tgt = train[i].second;
                        if (H(tr) != H(tgt) || W(tr) != W(tgt)) return false;
                        for (int y = 0; y < H(tgt); ++y) {
                            for (int x = 0; x < W(tgt); ++x) {
                                auto it = colMap.find(tr[y][x]);
                                int c   = (it != colMap.end()) ? it->second : tr[y][x];
                                if (c != tgt[y][x]) return false;
                            }
                        }
                    }
                    return true;
                });
                if (simp.empty() && t == 0 && changedCols == 0) break;
                double baseCost  = pipelineCost(simp, ops);
                auto pipe        = extractPipeline(simp, ops);
                double cost      = baseCost + ((t == 0 && changedCols == 0) ? (simp.size() == 1 ? 0.8 : 0.35) : (0.9 + (t ? 0.25 : 0.0) + 0.12 * changedCols));
                std::string desc = pipelineDesc(simp, ops);
                if (t) desc += (desc.empty() ? "" : " + ") + std::string("D8(") + std::to_string(t) + ")";
                if (changedCols) desc += (desc.empty() ? "" : " + ") + std::string("color table");
                recordFound({ desc, cost, [pipe, t, colMap, changedCols](const Grid& in, const TableLoop& cellExec) -> std::optional<Grid> {
                                 auto m = applySteps(pipe, in);
                                 if (!m) return {};
                                 Grid tr = (t == 0) ? std::move(*m) : d8Grid(*m, t);
                                 if (!changedCols) return tr;
                                 std::set<int> q;
                                 for (auto& r : tr)
                                     for (int c : r) q.insert(c);
                                 auto resolved = cellExec(colMap, q);
                                 for (auto& r : tr) {
                                     for (int& c : r) {
                                         auto it = resolved.find(c);
                                         if (it != resolved.end()) c = it->second;
                                     }
                                 }
                                 return tr;
                             } });
                break;
            }
        }

        bool sameMidOut = true;
        for (size_t i = 0; i < train.size(); ++i) {
            if (H(nd.mids[i]) != H(train[i].second) || W(nd.mids[i]) != W(train[i].second)) {
                sameMidOut = false;
                break;
            }
        }
        if (sameMidOut) {
            const char* kNames[] = { "hasOrthoFg", "hasDiagFg", "hasRing8Fg", "neighbours4" };
            for (int kind = 0; kind < 4; ++kind) {
                std::map<int, int> actTbl;
                bool okTbl = true;
                for (size_t i = 0; i < train.size() && okTbl; ++i) {
                    const Grid& m   = nd.mids[i];
                    const Grid& tgt = train[i].second;
                    int bg          = backgroundOf(m);
                    for (int y = 0; y < H(m) && okTbl; ++y) {
                        for (int x = 0; x < W(m) && okTbl; ++x) {
                            int key  = localPixelKey(m, bg, x, y, kind);
                            int want = (tgt[y][x] == m[y][x]) ? 10 : tgt[y][x];
                            auto it  = actTbl.find(key);
                            if (it == actTbl.end()) {
                                actTbl[key] = want;
                            } else if (it->second != want) {
                                if (it->second == 10 && tgt[y][x] == m[y][x]) {
                                } else if (want == 10 && it->second == tgt[y][x]) {
                                } else {
                                    actTbl[key] = -1;
                                }
                            }
                        }
                    }
                }
                if (!okTbl) continue;
                for (size_t i = 0; i < train.size() && okTbl; ++i) {
                    const Grid& m   = nd.mids[i];
                    const Grid& tgt = train[i].second;
                    int bg          = backgroundOf(m);
                    std::map<int, int> fixedConst;
                    for (int y = 0; y < H(m) && okTbl; ++y) {
                        for (int x = 0; x < W(m) && okTbl; ++x) {
                            int key = localPixelKey(m, bg, x, y, kind);
                            if (actTbl[key] == -1) {
                                auto [it, ins] = fixedConst.insert({ key, tgt[y][x] });
                                if (!ins && it->second != tgt[y][x]) okTbl = false;
                            }
                        }
                    }
                    for (auto& [k, v] : fixedConst) actTbl[k] = v;
                }
                for (auto& [k, v] : actTbl) {
                    if (v < 0) okTbl = false;
                }
                if (!okTbl) continue;
                auto checkTbl = [&](const std::vector<Grid>& tmids) {
                    for (size_t i = 0; i < train.size(); ++i) {
                        const Grid& m = tmids[i];
                        if (H(m) != H(train[i].second) || W(m) != W(train[i].second)) return false;
                        int bg = backgroundOf(m);
                        for (int y = 0; y < H(m); ++y) {
                            for (int x = 0; x < W(m); ++x) {
                                auto it = actTbl.find(localPixelKey(m, bg, x, y, kind));
                                if (it == actTbl.end()) return false;
                                int pred = (it->second == 10) ? m[y][x] : it->second;
                                if (pred != train[i].second[y][x]) return false;
                            }
                        }
                    }
                    return true;
                };
                if (checkTbl(nd.mids)) {
                    auto simp        = simplifyPipeline(nd.opIdx, ops, train, checkTbl);
                    auto pipe        = extractPipeline(simp, ops);
                    double cost      = pipelineCost(simp, ops) + 1.15 + 0.12 * static_cast<double>(actTbl.size());
                    std::string desc = pipelineDesc(simp, ops);
                    desc += (desc.empty() ? "" : " + ") + std::string("pixel table[") + kNames[kind] + "]";
                    recordFound({ desc, cost, [pipe, kind, actTbl](const Grid& in, const TableLoop& cellExec) -> std::optional<Grid> {
                                     auto m = applySteps(pipe, in);
                                     if (!m) return {};
                                     int h = H(*m), w = W(*m), bg = backgroundOf(*m);
                                     std::set<int> q;
                                     for (int y = 0; y < h; ++y)
                                         for (int x = 0; x < w; ++x) q.insert(localPixelKey(*m, bg, x, y, kind));
                                     auto resolved = cellExec(actTbl, q);
                                     Grid res      = *m;
                                     for (int y = 0; y < h; ++y) {
                                         for (int x = 0; x < w; ++x) {
                                             int key = localPixelKey(*m, bg, x, y, kind);
                                             auto it = resolved.find(key);
                                             if (it != resolved.end() && it->second != 10) {
                                                 res[y][x] = it->second;
                                             }
                                         }
                                     }
                                     return res;
                                 } });
                    break;
                }
            }
        }

        for (int k : { 2, 3 }) {
            bool scaleMatch = true;
            for (size_t i = 0; i < train.size(); ++i) {
                if (H(train[i].second) != H(nd.mids[i]) * k || W(train[i].second) != W(nd.mids[i]) * k) {
                    scaleMatch = false;
                    break;
                }
            }
            if (scaleMatch) {
                for (int tileMode = 0; tileMode <= 1; ++tileMode) {
                    auto applyStep2 = [k, tileMode](const Grid& m) {
                        int mh = H(m), mw = W(m);
                        Grid res(mh * k, std::vector<int>(mw * k, 0));
                        for (int y = 0; y < mh * k; ++y)
                            for (int x = 0; x < mw * k; ++x)
                                res[y][x] = tileMode ? m[y % mh][x % mw] : m[y / k][x / k];
                        return res;
                    };
                    auto checkScale = [&](const std::vector<Grid>& tmids) {
                        for (size_t i = 0; i < train.size(); ++i) {
                            if (H(tmids[i]) * k != H(train[i].second) || W(tmids[i]) * k != W(train[i].second)) return false;
                            if (applyStep2(tmids[i]) != train[i].second) return false;
                        }
                        return true;
                    };
                    if (checkScale(nd.mids)) {
                        auto simp        = simplifyPipeline(nd.opIdx, ops, train, checkScale);
                        auto pipe        = extractPipeline(simp, ops);
                        std::string desc = pipelineDesc(simp, ops);
                        desc += (desc.empty() ? "" : " + ") + std::string(tileMode ? "tile " : "scale ") + std::to_string(k) + "x";
                        recordFound({ desc, pipelineCost(simp, ops) + 1.05, [pipe, applyStep2](const Grid& in, const TableLoop&) -> std::optional<Grid> {
                                         auto m = applySteps(pipe, in);
                                         if (!m || H(*m) > 15 || W(*m) > 15) return {};
                                         return applyStep2(*m);
                                     } });
                    }
                }
            }
        }

        if (tryCrops) {
            tryCropFinisher(nd);
        }
    };

    SearchNode root;
    root.mids.reserve(train.size());
    for (const auto& p : train) root.mids.push_back(p.first);
    evalNode(root, true);

    std::unordered_set<uint64_t> seenHashes;
    seenHashes.insert(hashGrids(root.mids));

    std::vector<SearchNode> frontier { std::move(root) };
    constexpr int kMaxRounds = 3;
    constexpr int kIslands   = 4;
    constexpr int kMaxStates = 220;
    int statesEval           = 0;

    for (int round = 1; round <= kMaxRounds; ++round) {
        std::vector<SearchNode> nextPool;
        auto dummyExec = [](const std::map<int, int>& tbl, const std::set<int>& keys) {
            std::map<int, int> r;
            for (int k : keys) {
                auto it = tbl.find(k);
                if (it != tbl.end()) r[k] = it->second;
            }
            return r;
        };
        auto expandOp = [&](const SearchNode& parent, int oi) {
            if (statesEval >= kMaxStates) return;
            bool parentWasD8 = !parent.opIdx.empty() && ops[parent.opIdx.back()].isD8;
            if (parentWasD8 && ops[oi].isD8) return;
            std::vector<Grid> mids;
            mids.reserve(train.size());
            bool ok      = true;
            bool changed = false;
            for (size_t i = 0; i < train.size(); ++i) {
                auto m = ops[oi].fn(parent.mids[i]);
                if (!m || m->empty() || (*m)[0].empty() || H(*m) > 30 || W(*m) > 30) {
                    ok = false;
                    break;
                }
                if (*m != parent.mids[i]) changed = true;
                mids.push_back(std::move(*m));
            }
            if (!ok || !changed) return;
            if (!seenHashes.insert(hashGrids(mids)).second) return;
            ++statesEval;

            SearchNode child;
            child.opIdx = parent.opIdx;
            child.opIdx.push_back(oi);
            child.mids     = std::move(mids);
            child.progCost = parent.progCost + ops[oi].cost;
            evalNode(child, round < kMaxRounds);

            if (ops[oi].isD8 && child.combErr >= parent.combErr - 1e-6 && child.dimErr >= parent.dimErr - 1e-6) {
                return;
            }

            tryFinishers(child, round == 1);

            if (round < kMaxRounds) {
                bool exactDimMatch = (child.dimErr == 0.0 && parent.dimErr > 0.0);
                bool improved      = exactDimMatch || (child.combErr <= parent.combErr * 0.90) || (child.shapeErr <= parent.shapeErr * 0.90) || (child.dimErr <= parent.dimErr * 0.90 && parent.dimErr > 0.0);
                for (size_t i = 0; i < train.size() && !improved; ++i) {
                    if (child.pairErr[i] <= parent.pairErr[i] * 0.90) improved = true;
                }
                if (improved) nextPool.push_back(std::move(child));
            }
        };

        for (size_t pi = 0; pi < frontier.size(); ++pi) {
            const auto& parent = frontier[pi];
            if (statesEval >= kMaxStates) break;
            for (int oi = 0; oi < baseOpCount; ++oi) {
                expandOp(parent, oi);
            }
            if (round <= 2 && pi < (round == 1 ? 2u : 3u) && parent.dimErr == 0.0 && statesEval < kMaxStates) {
                Pairs parentPairs;
                parentPairs.reserve(train.size());
                for (size_t i = 0; i < train.size(); ++i) {
                    parentPairs.push_back({ parent.mids[i], train[i].second });
                }
                int lim = (round == 1) ? 6 : 4;
                for (auto& op : objects::proposePartial(parentPairs, lim)) {
                    int oi = static_cast<int>(ops.size());
                    ops.push_back({ op.text, op.cost, false, [op, dummyExec](const Grid& g) { return op.predict(g, dummyExec); } });
                    expandOp(parent, oi);
                }
                for (auto& ep : emerge::proposePartial(parentPairs, lim)) {
                    int oi = static_cast<int>(ops.size());
                    ops.push_back({ ep.text, ep.cost, false, [ep, dummyExec](const Grid& g) { return ep.predict(g, dummyExec); } });
                    expandOp(parent, oi);
                }
                if (gUseInduction) {
                    for (auto& ip : induction::proposePartial(parentPairs, 4)) {
                        int oi = static_cast<int>(ops.size());
                        ops.push_back({ ip.text, ip.cost, false, [ip](const Grid& g) { return ip.predict(g); } });
                        expandOp(parent, oi);
                    }
                }
                for (auto& sp : script::proposePartial(parentPairs, lim)) {
                    int oi = static_cast<int>(ops.size());
                    ops.push_back({ sp.text, sp.cost, false, [sp](const Grid& g) { return sp.predict(g); } });
                    expandOp(parent, oi);
                }
                for (auto& fp : features::proposePartial(parentPairs, lim)) {
                    int oi = static_cast<int>(ops.size());
                    ops.push_back({ "partial " + features::text(fp), fp.cost, false, [fp](const Grid& g) {
                                       return features::predict(fp, g, [&fp](int key) -> std::optional<int> {
                                           auto it = fp.table.find(key);
                                           if (it != fp.table.end()) return it->second;
                                           return {};
                                       }, true);
                                   } });
                    expandOp(parent, oi);
                }
            }
        }

        if (bestFoundCost <= 2.15) break;

        if (round == 1 && !nextPool.empty()) {
            std::vector<int> fIdx;
            fIdx.reserve(nextPool.size());
            for (int i = 0; i < static_cast<int>(nextPool.size()); ++i) {
                if (!ops[nextPool[i].opIdx.back()].isD8) fIdx.push_back(i);
            }
            std::sort(fIdx.begin(), fIdx.end(), [&](int a, int b) {
                int da = (nextPool[a].dimErr == 0.0) ? 0 : 1;
                int db = (nextPool[b].dimErr == 0.0) ? 0 : 1;
                if (da != db) return da < db;
                return (nextPool[a].combErr + 0.04 * nextPool[a].progCost) < (nextPool[b].combErr + 0.04 * nextPool[b].progCost);
            });
            int triedF = 0;
            for (int id : fIdx) {
                tryFeaturesFinisher(nextPool[id]);
                tryEmergeAndRelFinisher(nextPool[id]);
                if (nextPool[id].dimErr == 0.0) {
                    tryObjectsFinisher(nextPool[id]);
                }
                if (++triedF >= 6) break;
            }
            if (bestFoundCost <= 2.15) break;
        }

        if (round == kMaxRounds || nextPool.empty() || statesEval >= kMaxStates) break;

        int n = static_cast<int>(nextPool.size());
        std::vector<int> idx(n);
        for (int i = 0; i < n; ++i) idx[i] = i;

        std::vector<char> picked(n, 0);
        std::vector<SearchNode> islands;
        islands.reserve(kIslands);

        auto pickBy = [&](auto keyFn, int quota) {
            std::sort(idx.begin(), idx.end(), [&](int a, int b) { return keyFn(nextPool[a]) < keyFn(nextPool[b]); });
            int added = 0;
            for (int id : idx) {
                if (picked[id] || static_cast<int>(islands.size()) >= kIslands || added >= quota) continue;
                picked[id] = 1;
                islands.push_back(nextPool[id]);
                ++added;
            }
        };

        pickBy([](const SearchNode& s) { return s.combErr + 0.04 * s.progCost; }, 1);
        pickBy([](const SearchNode& s) { return s.shapeErr + 0.04 * s.progCost; }, 1);
        for (size_t p = 0; p < train.size() && static_cast<int>(islands.size()) < kIslands; ++p) {
            pickBy([p](const SearchNode& s) { return s.pairErr[p] + 0.04 * s.progCost; }, 1);
        }
        pickBy([](const SearchNode& s) { return s.combErr + 0.04 * s.progCost; }, kIslands);

        if (round == 2) {
            for (const auto& isl : islands) {
                tryCropFinisher(isl);
            }
            for (const auto& isl : islands) {
                tryFeaturesFinisher(isl);
                tryEmergeAndRelFinisher(isl);
                if (isl.dimErr == 0.0) {
                    tryObjectsFinisher(isl);
                }
            }
        }

        frontier = std::move(islands);
    }

    std::stable_sort(found.begin(), found.end(), [](const CandidateProgram& a, const CandidateProgram& b) { return a.cost < b.cost; });
    std::set<std::string> seenDesc;
    int emitted = 0;
    for (auto& cp : found) {
        if (seenDesc.insert(cp.text).second) {
            out.push_back(std::move(cp));
            if (++emitted >= 8) break;
        }
    }
}

struct PanelLayout
{
    int sepCol = -1;
    std::vector<std::pair<int, int>> rows;
    std::vector<std::pair<int, int>> cols;
};

std::optional<PanelLayout> detectPanelLayout(const Grid& g, int forcedSep = -1)
{
    int h = H(g), w = W(g), bg = backgroundOf(g);
    std::vector<int> sepCands;
    if (forcedSep >= 0) {
        sepCands.push_back(forcedSep);
    } else {
        for (int c = 0; c < 10; ++c) {
            if (c != bg) sepCands.push_back(c);
        }
    }
    for (int sc : sepCands) {
        std::vector<int> sRows, sCols;
        for (int y = 0; y < h; ++y) {
            bool all = true;
            for (int x = 0; x < w; ++x) {
                if (g[y][x] != sc) {
                    all = false;
                    break;
                }
            }
            if (all) sRows.push_back(y);
        }
        for (int x = 0; x < w; ++x) {
            bool all = true;
            for (int y = 0; y < h; ++y) {
                if (g[y][x] != sc) {
                    all = false;
                    break;
                }
            }
            if (all) sCols.push_back(x);
        }
        if (sRows.empty() && sCols.empty()) continue;
        auto segs = [](int len, const std::vector<int>& cuts) {
            std::vector<std::pair<int, int>> r;
            int prev = 0;
            for (int c : cuts) {
                if (c > prev) r.push_back({ prev, c - 1 });
                prev = c + 1;
            }
            if (prev < len) r.push_back({ prev, len - 1 });
            return r;
        };
        auto rSegs = segs(h, sRows);
        auto cSegs = segs(w, sCols);
        if (rSegs.size() * cSegs.size() >= 2 && rSegs.size() * cSegs.size() <= 16) {
            return PanelLayout { sc, std::move(rSegs), std::move(cSegs) };
        }
    }
    return {};
}

Grid extractPanel(const Grid& g, std::pair<int, int> ry, std::pair<int, int> cx)
{
    Grid out;
    for (int y = ry.first; y <= ry.second; ++y) {
        out.emplace_back(g[y].begin() + cx.first, g[y].begin() + cx.second + 1);
    }
    return out;
}

void solvePanelWise(const Pairs& train, std::vector<CandidateProgram>& out)
{
    if (train.empty()) return;

    auto runPanelReductions = [&](const std::vector<std::vector<Grid>>& trainPanels, int sepCol, int gridR, int gridC) {
        const char* rNames[] = { "OR-first", "OR-last", "AND", "XOR-odd", "XOR-unique", "MAJORITY" };
        auto reducePanels = [](const std::vector<Grid>& ps, int mode, int bg, int fgCol) -> Grid {
            int ph = H(ps[0]), pw = W(ps[0]);
            Grid res(ph, std::vector<int>(pw, bg));
            for (int y = 0; y < ph; ++y) {
                for (int x = 0; x < pw; ++x) {
                    int nonBg = 0, firstC = bg, lastC = bg;
                    std::array<int, 10> cnt {};
                    for (const auto& p : ps) {
                        int v = p[y][x];
                        if (v != bg) {
                            ++nonBg;
                            if (firstC == bg) firstC = v;
                            lastC = v;
                            if (v >= 0 && v < 10) ++cnt[v];
                        }
                    }
                    if (mode == 0) res[y][x] = firstC;
                    else if (mode == 1) res[y][x] = lastC;
                    else if (mode == 2) res[y][x] = (nonBg == static_cast<int>(ps.size())) ? (fgCol >= 0 ? fgCol : firstC) : bg;
                    else if (mode == 3) res[y][x] = (nonBg % 2 == 1) ? (fgCol >= 0 ? fgCol : firstC) : bg;
                    else if (mode == 4) res[y][x] = (nonBg == 1) ? (fgCol >= 0 ? fgCol : firstC) : bg;
                    else if (mode == 5) {
                        int best = bg, bestN = 0;
                        for (int c = 0; c < 10; ++c) {
                            if (cnt[c] > bestN) {
                                bestN = cnt[c];
                                best  = c;
                            }
                        }
                        res[y][x] = (bestN * 2 > static_cast<int>(ps.size())) ? best : bg;
                    }
                }
            }
            return res;
        };

        std::vector<int> fgCands { -1 };
        int outCol    = -1;
        bool oneOutFg = true;
        for (const auto& [in, tgt] : train) {
            int bg = backgroundOf(in);
            for (const auto& r : tgt)
                for (int c : r)
                    if (c != bg) {
                        if (outCol < 0) outCol = c;
                        else if (outCol != c) oneOutFg = false;
                    }
        }
        if (oneOutFg && outCol >= 0) fgCands.push_back(outCol);

        for (int mode = 0; mode < 6; ++mode) {
            for (int fgCol : fgCands) {
                if (fgCol >= 0 && (mode < 2 || mode == 5)) continue;
                bool ok = true;
                for (size_t pi = 0; pi < train.size(); ++pi) {
                    int bg = backgroundOf(train[pi].first);
                    if (reducePanels(trainPanels[pi], mode, bg, fgCol) != train[pi].second) {
                        ok = false;
                        break;
                    }
                }
                if (ok) {
                    std::string desc = std::string(sepCol >= 0 ? "panel reduce " : "tile reduce ") + rNames[mode] + (fgCol >= 0 ? (" -> " + std::to_string(fgCol)) : "");
                    out.push_back({ desc, 1.75 + 0.05 * mode, [sepCol, gridR, gridC, mode, fgCol, reducePanels](const Grid& in, const TableLoop&) -> std::optional<Grid> {
                                       std::vector<Grid> ps;
                                       if (sepCol >= 0) {
                                           auto lay = detectPanelLayout(in, sepCol);
                                           if (!lay) return {};
                                           for (const auto& ry : lay->rows) {
                                               for (const auto& cx : lay->cols) {
                                                   ps.push_back(extractPanel(in, ry, cx));
                                               }
                                           }
                                       } else {
                                           if (H(in) % gridR != 0 || W(in) % gridC != 0) return {};
                                           int ph = H(in) / gridR, pw = W(in) / gridC;
                                           for (int r = 0; r < gridR; ++r) {
                                               for (int c = 0; c < gridC; ++c) {
                                                   ps.push_back(extractPanel(in, { r * ph, (r + 1) * ph - 1 }, { c * pw, (c + 1) * pw - 1 }));
                                               }
                                           }
                                       }
                                       if (ps.size() < 2) return {};
                                       int ph = H(ps[0]), pw = W(ps[0]);
                                       for (const auto& p : ps) {
                                           if (H(p) != ph || W(p) != pw) return {};
                                       }
                                       return reducePanels(ps, mode, backgroundOf(in), fgCol);
                                   } });
                    break;
                }
            }
        }
    };

    {
        int r0 = H(train[0].first) / std::max(1, H(train[0].second));
        int c0 = W(train[0].first) / std::max(1, W(train[0].second));
        if (r0 * c0 >= 2 && r0 * c0 <= 9 && std::all_of(train.begin(), train.end(), [r0, c0](const auto& p) {
                return H(p.first) == H(p.second) * r0 && W(p.first) == W(p.second) * c0;
            })) {
            std::vector<std::vector<Grid>> tPanels(train.size());
            for (size_t pi = 0; pi < train.size(); ++pi) {
                int ph = H(train[pi].second), pw = W(train[pi].second);
                for (int r = 0; r < r0; ++r) {
                    for (int c = 0; c < c0; ++c) {
                        tPanels[pi].push_back(extractPanel(train[pi].first, { r * ph, (r + 1) * ph - 1 }, { c * pw, (c + 1) * pw - 1 }));
                    }
                }
            }
            runPanelReductions(tPanels, -1, r0, c0);
        }
    }

    auto lay0 = detectPanelLayout(train[0].first);
    if (!lay0) return;

    bool allSameSep = true;
    Pairs panelPairs;
    for (const auto& [in, tgt] : train) {
        if (H(in) != H(tgt) || W(in) != W(tgt)) {
            allSameSep = false;
            break;
        }
        auto li = detectPanelLayout(in, lay0->sepCol);
        auto lo = detectPanelLayout(tgt, lay0->sepCol);
        if (!li || !lo || li->rows != lo->rows || li->cols != lo->cols) {
            allSameSep = false;
            break;
        }
        for (const auto& ry : li->rows) {
            for (const auto& cx : li->cols) {
                panelPairs.push_back({ extractPanel(in, ry, cx), extractPanel(tgt, ry, cx) });
            }
        }
    }

    if (allSameSep && panelPairs.size() >= 2 && panelPairs.size() <= 28) {
        auto wrapPanel = [sepCol = lay0->sepCol](const std::string& desc, double cost, std::function<std::optional<Grid>(const Grid&, const TableLoop&)> panelFn) -> CandidateProgram {
            return { "for each panel (sep=" + std::to_string(sepCol) + "): " + desc, cost + 0.45,
                     [sepCol, panelFn](const Grid& in, const TableLoop& cellExec) -> std::optional<Grid> {
                         auto lay = detectPanelLayout(in, sepCol);
                         if (!lay) return {};
                         Grid res = in;
                         for (const auto& ry : lay->rows) {
                             for (const auto& cx : lay->cols) {
                                 auto sub = panelFn(extractPanel(in, ry, cx), cellExec);
                                 if (!sub || H(*sub) != ry.second - ry.first + 1 || W(*sub) != cx.second - cx.first + 1) return {};
                                 for (int y = ry.first; y <= ry.second; ++y) {
                                     for (int x = cx.first; x <= cx.second; ++x) {
                                         res[y][x] = (*sub)[y - ry.first][x - cx.first];
                                     }
                                 }
                             }
                         }
                         return res;
                     } };
        };

        auto dummyExec = [](const std::map<int, int>& tbl, const std::set<int>& keys) {
            std::map<int, int> r;
            for (int k : keys) {
                auto it = tbl.find(k);
                if (it != tbl.end()) r[k] = it->second;
            }
            return r;
        };

        for (int t = 0; t < 8; ++t) {
            std::map<int, int> colMap;
            bool ok = true;
            for (const auto& [pi, po] : panelPairs) {
                Grid tr = (t == 0) ? pi : d8Grid(pi, t);
                if (H(tr) != H(po) || W(tr) != W(po)) {
                    ok = false;
                    break;
                }
                for (int y = 0; y < H(po) && ok; ++y) {
                    for (int x = 0; x < W(po) && ok; ++x) {
                        auto [it, ins] = colMap.insert({ tr[y][x], po[y][x] });
                        if (!ins && it->second != po[y][x]) ok = false;
                    }
                }
            }
            if (ok) {
                int chg = 0;
                for (auto& [k, v] : colMap) chg += (k != v);
                if (t == 0 && chg == 0) continue;
                std::string desc = (t ? ("D8(" + std::to_string(t) + ")") : "") + (chg ? (t ? " + color table" : "color table") : "");
                out.push_back(wrapPanel(desc, 1.3 + 0.1 * chg, [t, colMap, chg](const Grid& p, const TableLoop& cellExec) -> std::optional<Grid> {
                    Grid tr = (t == 0) ? p : d8Grid(p, t);
                    if (!chg) return tr;
                    std::set<int> q;
                    for (auto& r : tr)
                        for (int c : r) q.insert(c);
                    auto resolved = cellExec(colMap, q);
                    for (auto& r : tr)
                        for (int& c : r) {
                            auto it = resolved.find(c);
                            if (it != resolved.end()) c = it->second;
                        }
                    return tr;
                }));
                break;
            }
        }

        for (const auto& ep : emerge::solveAll(panelPairs)) {
            out.push_back(wrapPanel(ep.text, ep.cost, ep.predict));
            break;
        }
        for (const auto& op : objects::solveAll(panelPairs)) {
            if (op.cost <= 5.5) {
                out.push_back(wrapPanel(op.text, op.cost, op.predict));
                break;
            }
        }
        for (const auto& fp : features::solve(panelPairs)) {
            if (fp.cost <= 6.5 && fp.table.size() <= 12) {
                bool ok = true;
                for (const auto& [pi, po] : panelPairs) {
                    auto g = features::predict(fp, pi, [&fp](int key) -> std::optional<int> {
                        auto it = fp.table.find(key);
                        if (it != fp.table.end()) return it->second;
                        if (!fp.key.empty()) {
                            auto wt = fp.table.find((key / 32) * 32 + 31);
                            if (wt != fp.table.end()) return wt->second;
                        }
                        return {};
                    }, false);
                    if (!g || *g != po) {
                        ok = false;
                        break;
                    }
                }
                if (ok) {
                    out.push_back(wrapPanel(features::text(fp), fp.cost, [fp](const Grid& p, const TableLoop& cellExec) -> std::optional<Grid> {
                        std::set<int> queried;
                        features::predict(fp, p, [&](int key) -> std::optional<int> {
                            queried.insert(key);
                            if (!fp.key.empty()) queried.insert((key / 32) * 32 + 31);
                            return 0;
                        }, true);
                        auto resolved = cellExec(fp.table, queried);
                        return features::predict(fp, p, [&](int key) -> std::optional<int> {
                            auto it = resolved.find(key);
                            if (it != resolved.end()) return it->second;
                            return {};
                        }, false);
                    }));
                    break;
                }
            }
        }
        if (gUseCorrespondence) {
            if (auto cp = correspondence::solve(panelPairs)) {
                auto pred = cp->predict;
                out.push_back(wrapPanel(cp->text, cp->cost + 8.0, [pred](const Grid& p, const TableLoop&) { return pred(p); }));
            }
        }
        if (gUseInduction) {
            for (const auto& ip : induction::solve(panelPairs)) {
                if (ip.cost <= 9.0) {
                    auto pred = ip.predict;
                    out.push_back(wrapPanel(ip.text, ip.cost + 8.0, [pred](const Grid& p, const TableLoop&) { return pred(p); }));
                    break;
                }
            }
        }
        (void)dummyExec;
    }

    bool allUniformPanelToOut = true;
    std::vector<std::vector<Grid>> trainPanels(train.size());
    for (size_t pi = 0; pi < train.size(); ++pi) {
        auto lay = detectPanelLayout(train[pi].first, lay0->sepCol);
        if (!lay) {
            allUniformPanelToOut = false;
            break;
        }
        int ph = H(train[pi].second), pw = W(train[pi].second);
        for (const auto& ry : lay->rows) {
            for (const auto& cx : lay->cols) {
                if (ry.second - ry.first + 1 != ph || cx.second - cx.first + 1 != pw) {
                    allUniformPanelToOut = false;
                    break;
                }
                trainPanels[pi].push_back(extractPanel(train[pi].first, ry, cx));
            }
            if (!allUniformPanelToOut) break;
        }
        if (!allUniformPanelToOut || trainPanels[pi].size() < 2) {
            allUniformPanelToOut = false;
            break;
        }
    }

    if (allUniformPanelToOut) {
        runPanelReductions(trainPanels, lay0->sepCol, 0, 0);
    }
}

}

void setExperimentalFinishers(bool useCorrespondence, bool useInduction)
{
    gUseCorrespondence = useCorrespondence;
    gUseInduction      = useInduction;
}

std::vector<CandidateProgram> solveAll(const Pairs& train)
{
    std::vector<CandidateProgram> ret;
    if (train.empty()) return ret;
    solvePanelWise(train, ret);
    solveSeedAndBouncingRays(train, ret);
    solveCellAndLatticeLoops(train, ret);
    solveLocalMotifStamps(train, ret);
    solveIteratedLocalRules(train, ret);
    solveResidualComposition(train, ret);
    std::stable_sort(ret.begin(), ret.end(), [](const CandidateProgram& a, const CandidateProgram& b) { return a.cost < b.cost; });
    return ret;
}

}
}
}
