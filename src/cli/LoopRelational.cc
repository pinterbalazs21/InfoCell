#include "LoopRelational.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <numeric>
#include <optional>
#include <queue>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace infocell {
namespace cli {
namespace relational {

namespace {

constexpr int kDx4[] = { -1, 1, 0, 0 };
constexpr int kDy4[] = { 0, 0, -1, 1 };
constexpr int kDx8[] = { -1, 1, 0, 0, -1, 1, -1, 1 };
constexpr int kDy8[] = { 0, 0, -1, 1, -1, -1, 1, 1 };

int H(const Grid& g) { return static_cast<int>(g.size()); }
int W(const Grid& g) { return g.empty() ? 0 : static_cast<int>(g[0].size()); }

int backgroundOf(const Grid& g)
{
    std::array<int, 10> cnt {};
    for (const auto& r : g) {
        for (int c : r) {
            if (c >= 0 && c < 10) ++cnt[c];
        }
    }
    int most = static_cast<int>(std::max_element(cnt.begin(), cnt.end()) - cnt.begin());
    int area = H(g) * W(g);
    if (!cnt[0] || (most != 0 && cnt[most] * 2 > area && cnt[most] >= 4 * cnt[0])) {
        return most;
    }
    return 0;
}

int mostFreqColor(const Grid& g)
{
    std::array<int, 10> cnt {};
    for (const auto& r : g) {
        for (int c : r) {
            if (c >= 0 && c < 10) ++cnt[c];
        }
    }
    return static_cast<int>(std::max_element(cnt.begin(), cnt.end()) - cnt.begin());
}

struct Box
{
    int y1 = 0, x1 = 0, y2 = -1, x2 = -1;
    int h() const { return y2 >= y1 ? y2 - y1 + 1 : 0; }
    int w() const { return x2 >= x1 ? x2 - x1 + 1 : 0; }
    bool valid() const { return y2 >= y1 && x2 >= x1; }
    bool contains(int y, int x) const { return y >= y1 && y <= y2 && x >= x1 && x <= x2; }
};

Grid subgrid(const Grid& g, const Box& b)
{
    Grid out(b.h(), std::vector<int>(b.w(), 0));
    for (int y = 0; y < b.h(); ++y) {
        for (int x = 0; x < b.w(); ++x) {
            out[y][x] = g[b.y1 + y][b.x1 + x];
        }
    }
    return out;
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
            int sx    = swap ? y : x;
            int sy    = swap ? x : y;
            out[y][x] = g[fy ? h - 1 - sy : sy][fx ? w - 1 - sx : sx];
        }
    }
    return out;
}

std::map<int, int> directExec(const std::map<int, int>& tbl, const std::set<int>& queries)
{
    std::map<int, int> res;
    for (int q : queries) {
        auto it = tbl.find(q);
        if (it != tbl.end()) res[q] = it->second;
    }
    return res;
}

std::optional<Grid> readOcclusionOrder(const Grid& grid, bool topOnly, bool vertical)
{
    int bg = mostFreqColor(grid);
    std::map<int, std::vector<std::pair<int, int>>> pixels;
    for (int y = 0; y < H(grid); ++y)
        for (int x = 0; x < W(grid); ++x)
            if (grid[y][x] != bg) pixels[grid[y][x]].emplace_back(x, y);
    if (pixels.size() < 2) return {};

    std::map<int, std::set<int>> above;
    for (const auto& [color, points] : pixels) {
        if (points.size() < 2) return {};
        int bestArea = H(grid) * W(grid) + 1;
        std::set<int> blockers;
        bool ambiguous = false;
        for (int axis = 0; axis < 4; ++axis) {
            auto projection = [axis](int x, int y) {
                if (axis == 0) return x;
                if (axis == 1) return y;
                return axis == 2 ? x - y : x + y;
            };
            int low = projection(points.front().first, points.front().second), high = low;
            for (auto [x, y] : points) {
                low = std::min(low, projection(x, y));
                high = std::max(high, projection(x, y));
            }
            int area = 0;
            std::set<int> covers;
            for (int y = 0; y < H(grid); ++y)
                for (int x = 0; x < W(grid); ++x) {
                    int p = projection(x, y);
                    if (p < low || p > high) continue;
                    ++area;
                    if (grid[y][x] != color) covers.insert(grid[y][x]);
                }
            if (covers.contains(bg) || area > bestArea) continue;
            if (area == bestArea) {
                ambiguous |= covers != blockers;
            } else {
                bestArea = area;
                blockers = std::move(covers);
                ambiguous = false;
            }
        }
        if (ambiguous || bestArea > H(grid) * W(grid)) return {};
        above.emplace(color, std::move(blockers));
    }

    std::vector<int> order;
    while (!above.empty()) {
        std::vector<int> exposed;
        for (const auto& [color, blockers] : above)
            if (blockers.empty()) exposed.push_back(color);
        if (exposed.empty() || ((!topOnly || order.empty()) && exposed.size() != 1)) return {};
        for (int color : exposed) {
            order.push_back(color);
            above.erase(color);
            for (auto& [other, blockers] : above) blockers.erase(color);
        }
    }
    if (topOnly) return Grid { { order.front() } };
    std::reverse(order.begin(), order.end());
    if (!vertical) return Grid { order };
    Grid column;
    for (int color : order) column.push_back({ color });
    return column;
}

bool verifyAll(const Pairs& train, const std::function<std::optional<Grid>(const Grid&, const TableLoop&)>& fn)
{
    if (train.empty()) return false;
    TableLoop exec = directExec;
    for (const auto& [in, out] : train) {
        auto pred = fn(in, exec);
        if (!pred || *pred != out) return false;
    }
    return true;
}

std::optional<Grid> extractDelimitedRows(const Grid& grid, int start, int end, bool columns)
{
    Grid source = columns ? d8Grid(grid, 4) : grid;
    Grid result;
    for (const auto& line : source) {
        auto first = std::find(line.begin(), line.end(), start);
        auto last = std::find(line.begin(), line.end(), end);
        if (first == line.end() && last == line.end()) continue;
        if (first == line.end() || last == line.end() || last <= first + 1) return {};
        if (std::find(first + 1, line.end(), start) != line.end() ||
            std::find(last + 1, line.end(), end) != line.end()) return {};
        result.emplace_back(first + 1, last);
        if (result.back().size() != result.front().size()) return {};
    }
    if (result.empty()) return {};
    return columns ? d8Grid(result, 4) : result;
}

void solveDelimitedStrips(const Pairs& train, std::vector<CandidateProgram>& out)
{
    const auto& [in, target] = train.front();
    for (bool columns : { false, true }) {
        Grid source = columns ? d8Grid(in, 4) : in;
        Grid wanted = columns ? d8Grid(target, 4) : target;
        if (W(wanted) + 2 > W(source) || H(wanted) > H(source)) continue;
        std::set<std::pair<int, int>> delimiters;
        for (const auto& line : source)
            for (int x = 1; x + W(wanted) < W(source); ++x)
                if (std::equal(wanted.front().begin(), wanted.front().end(), line.begin() + x))
                    delimiters.emplace(line[x - 1], line[x + W(wanted)]);
        for (auto [start, end] : delimiters) {
            if (start == end) continue;
            auto read = [=](const Grid& g, const TableLoop&) { return extractDelimitedRows(g, start, end, columns); };
            if (verifyAll(train, read)) {
                std::string desc = columns ? "collect columns between " : "collect rows between ";
                out.push_back({ desc + std::to_string(start) + " and " + std::to_string(end), 2.8, read });
            }
        }
    }
}

struct Obj
{
    std::vector<std::pair<int, int>> pixels;
    int color = -1;
    std::set<int> colors;
    Box box;
    uint64_t shapeHash = 0;
    uint64_t d8Hash    = 0;
    int size() const { return static_cast<int>(pixels.size()); }
    double cy() const { return 0.5 * (box.y1 + box.y2); }
    double cx() const { return 0.5 * (box.x1 + box.x2); }
};

uint64_t hashMask(const std::vector<std::pair<int, int>>& rel, int bh, int bw)
{
    uint64_t h = 14695981039346656037ULL;
    auto mix   = [&](uint64_t v) {
        h ^= v;
        h *= 1099511628211ULL;
    };
    mix(static_cast<uint64_t>(bh));
    mix(static_cast<uint64_t>(bw));
    for (const auto& [y, x] : rel) {
        mix(static_cast<uint64_t>(y * 1000 + x + 1));
    }
    return h;
}

void computeHashes(Obj& o)
{
    int bh = o.box.h();
    int bw = o.box.w();
    std::vector<std::pair<int, int>> base;
    base.reserve(o.pixels.size());
    for (const auto& [y, x] : o.pixels) {
        base.push_back({ y - o.box.y1, x - o.box.x1 });
    }
    std::sort(base.begin(), base.end());
    o.shapeHash = hashMask(base, bh, bw);
    o.d8Hash    = o.shapeHash;
    for (int t = 1; t < 8; ++t) {
        bool sw = t >= 4;
        bool fx = t == 1 || t == 3 || t == 6 || t == 7;
        bool fy = t == 2 || t == 3 || t == 5 || t == 7;
        int nh  = sw ? bw : bh;
        int nw  = sw ? bh : bw;
        std::vector<std::pair<int, int>> tr;
        tr.reserve(base.size());
        for (const auto& [y, x] : base) {
            int ry = fy ? bh - 1 - y : y;
            int rx = fx ? bw - 1 - x : x;
            tr.push_back(sw ? std::make_pair(rx, ry) : std::make_pair(ry, rx));
        }
        std::sort(tr.begin(), tr.end());
        uint64_t hh = hashMask(tr, nh, nw);
        if (hh < o.d8Hash) o.d8Hash = hh;
    }
}

std::vector<Obj> extractObjects(const Grid& g, const Box& region, int bg, bool conn8, bool multiColor)
{
    int rh = region.h();
    int rw = region.w();
    std::vector<Obj> objs;
    if (rh <= 0 || rw <= 0) return objs;
    std::vector<std::vector<uint8_t>> vis(rh, std::vector<uint8_t>(rw, 0));
    const int* dx = conn8 ? kDx8 : kDx4;
    const int* dy = conn8 ? kDy8 : kDy4;
    int nd        = conn8 ? 8 : 4;

    for (int ry = 0; ry < rh; ++ry) {
        for (int rx = 0; rx < rw; ++rx) {
            int c0 = g[region.y1 + ry][region.x1 + rx];
            if (vis[ry][rx] || c0 == bg) continue;
            Obj o;
            o.box = { region.y1 + ry, region.x1 + rx, region.y1 + ry, region.x1 + rx };
            std::queue<std::pair<int, int>> q;
            q.push({ ry, rx });
            vis[ry][rx] = 1;
            while (!q.empty()) {
                auto [cy, cx] = q.front();
                q.pop();
                int gy = region.y1 + cy;
                int gx = region.x1 + cx;
                int cc = g[gy][gx];
                o.pixels.push_back({ gy, gx });
                o.colors.insert(cc);
                if (gy < o.box.y1) o.box.y1 = gy;
                if (gy > o.box.y2) o.box.y2 = gy;
                if (gx < o.box.x1) o.box.x1 = gx;
                if (gx > o.box.x2) o.box.x2 = gx;
                for (int d = 0; d < nd; ++d) {
                    int ny = cy + dy[d];
                    int nx = cx + dx[d];
                    if (ny < 0 || ny >= rh || nx < 0 || nx >= rw || vis[ny][nx]) continue;
                    int nc = g[region.y1 + ny][region.x1 + nx];
                    if (nc == bg) continue;
                    if (!multiColor && nc != c0) continue;
                    vis[ny][nx] = 1;
                    q.push({ ny, nx });
                }
            }
            o.color = (o.colors.size() == 1) ? *o.colors.begin() : -1;
            computeHashes(o);
            objs.push_back(std::move(o));
            if (objs.size() > 120) return {};
        }
    }
    return objs;
}

enum class SplitKind
{
    DivHTop,
    DivHBot,
    DivVLeft,
    DivVRight,
    CornerLBorder,
    FramedBox,
    MarginTop,
    MarginBot,
    MarginLeft,
    MarginRight
};

struct SplitSpec
{
    SplitKind kind = SplitKind::DivHTop;
    int param      = 0;
};

struct SplitResult
{
    Box keyBox;
    Box canvasBox;
    Box eraseBox;
    int divColor = -1;
};

std::string splitName(const SplitSpec& sp)
{
    switch (sp.kind) {
    case SplitKind::DivHTop: return "divH(top)";
    case SplitKind::DivHBot: return "divH(bot)";
    case SplitKind::DivVLeft: return "divV(left)";
    case SplitKind::DivVRight: return "divV(right)";
    case SplitKind::CornerLBorder: return "cornerL";
    case SplitKind::FramedBox: return "framedBox";
    case SplitKind::MarginTop: return "marginTop(" + std::to_string(sp.param) + ")";
    case SplitKind::MarginBot: return "marginBot(" + std::to_string(sp.param) + ")";
    case SplitKind::MarginLeft: return "marginLeft(" + std::to_string(sp.param) + ")";
    case SplitKind::MarginRight: return "marginRight(" + std::to_string(sp.param) + ")";
    }
    return "split";
}

std::optional<SplitResult> applySplit(const Grid& g, const SplitSpec& sp)
{
    int h  = H(g);
    int w  = W(g);
    int bg = mostFreqColor(g);
    if (h < 3 || w < 3) return std::nullopt;

    if (sp.kind == SplitKind::DivHTop || sp.kind == SplitKind::DivHBot) {
        std::vector<std::pair<int, int>> divs;
        for (int y = 1; y < h - 1; ++y) {
            int c = g[y][0];
            if (c == bg && sp.param == 0) continue;
            bool full = true;
            for (int x = 1; x < w; ++x) {
                if (g[y][x] != c) { full = false; break; }
            }
            if (full) divs.push_back({ y, c });
        }
        if (divs.size() != 1) return std::nullopt;
        int dy = divs[0].first;
        int dc = divs[0].second;
        Box top { 0, 0, dy - 1, w - 1 };
        Box bot { dy + 1, 0, h - 1, w - 1 };
        if (sp.kind == SplitKind::DivHTop) {
            return SplitResult { top, bot, { 0, 0, dy, w - 1 }, dc };
        }
        return SplitResult { bot, top, { dy, 0, h - 1, w - 1 }, dc };
    }

    if (sp.kind == SplitKind::DivVLeft || sp.kind == SplitKind::DivVRight) {
        std::vector<std::pair<int, int>> divs;
        for (int x = 1; x < w - 1; ++x) {
            int c = g[0][x];
            if (c == bg && sp.param == 0) continue;
            bool full = true;
            for (int y = 1; y < h; ++y) {
                if (g[y][x] != c) { full = false; break; }
            }
            if (full) divs.push_back({ x, c });
        }
        if (divs.size() != 1) return std::nullopt;
        int dx = divs[0].first;
        int dc = divs[0].second;
        Box left { 0, 0, h - 1, dx - 1 };
        Box right { 0, dx + 1, h - 1, w - 1 };
        if (sp.kind == SplitKind::DivVLeft) {
            return SplitResult { left, right, { 0, 0, h - 1, dx }, dc };
        }
        return SplitResult { right, left, { 0, dx, h - 1, w - 1 }, dc };
    }

    if (sp.kind == SplitKind::CornerLBorder) {
        for (int corner = 0; corner < 4; ++corner) {
            bool top  = (corner == 0 || corner == 1);
            bool left = (corner == 0 || corner == 2);
            for (int kh = 2; kh <= std::min(4, h / 2); ++kh) {
                for (int kw = 2; kw <= std::min(4, w / 2); ++kw) {
                    int arm1y = top ? 0 : h - kh;
                    int arm1x = left ? kw : 0;
                    int arm1w = w - kw;
                    int arm2y = top ? kh : 0;
                    int arm2x = left ? 0 : w - kw;
                    int arm2h = h - kh;
                    if (arm1w < 2 || arm2h < 2) continue;
                    int dc = g[arm1y][arm1x];
                    if (dc == bg) continue;
                    bool ok = true;
                    for (int y = arm1y; y < arm1y + kh && ok; ++y) {
                        for (int x = arm1x; x < arm1x + arm1w; ++x) {
                            if (g[y][x] != dc) { ok = false; break; }
                        }
                    }
                    for (int y = arm2y; y < arm2y + arm2h && ok; ++y) {
                        for (int x = arm2x; x < arm2x + kw; ++x) {
                            if (g[y][x] != dc) { ok = false; break; }
                        }
                    }
                    if (!ok) continue;
                    Box kb { top ? 0 : h - kh, left ? 0 : w - kw, top ? kh - 1 : h - 1, left ? kw - 1 : w - 1 };
                    Box cb { top ? kh : 0, left ? kw : 0, top ? h - 1 : h - kh - 1, left ? w - 1 : w - kw - 1 };
                    std::set<int> kc;
                    for (int y = kb.y1; y <= kb.y2; ++y) {
                        for (int x = kb.x1; x <= kb.x2; ++x) kc.insert(g[y][x]);
                    }
                    if (kc.size() >= 2 && !kc.count(dc)) {
                        return SplitResult { kb, cb, kb, dc };
                    }
                }
            }
        }
        return std::nullopt;
    }

    if (sp.kind == SplitKind::FramedBox) {
        Box bestOuter;
        int bestArea = 0;
        int bestCol  = -1;
        for (int y1 = 0; y1 < h - 2; ++y1) {
            for (int x1 = 0; x1 < w - 2; ++x1) {
                int c = g[y1][x1];
                if (c == bg) continue;
                if (x1 > 0 && g[y1][x1 - 1] == c) continue;
                if (y1 > 0 && g[y1 - 1][x1] == c) continue;
                int x2 = x1;
                while (x2 + 1 < w && g[y1][x2 + 1] == c) ++x2;
                int y2 = y1;
                while (y2 + 1 < h && g[y2 + 1][x1] == c) ++y2;
                int bh = y2 - y1 + 1;
                int bw = x2 - x1 + 1;
                if (bh < 3 || bw < 3 || bh * bw > (h * w) / 2) continue;
                bool ok = true;
                for (int x = x1; x <= x2 && ok; ++x) {
                    if (g[y2][x] != c) ok = false;
                }
                for (int y = y1; y <= y2 && ok; ++y) {
                    if (g[y][x2] != c) ok = false;
                }
                if (!ok) continue;
                bool hasInner = false;
                for (int y = y1 + 1; y < y2 && !hasInner; ++y) {
                    for (int x = x1 + 1; x < x2; ++x) {
                        if (g[y][x] != c && g[y][x] != bg) { hasInner = true; break; }
                    }
                }
                if (hasInner && bh * bw > bestArea) {
                    bestArea  = bh * bw;
                    bestOuter = { y1, x1, y2, x2 };
                    bestCol   = c;
                }
            }
        }
        if (bestArea > 0) {
            Box inner { bestOuter.y1 + 1, bestOuter.x1 + 1, bestOuter.y2 - 1, bestOuter.x2 - 1 };
            Box full { 0, 0, h - 1, w - 1 };
            return SplitResult { inner, full, bestOuter, bestCol };
        }
        return std::nullopt;
    }

    int k = sp.param;
    if (k < 1 || k > 3) return std::nullopt;
    if (sp.kind == SplitKind::MarginTop && h > k + 2) {
        Box kb { 0, 0, k - 1, w - 1 };
        Box cb { k, 0, h - 1, w - 1 };
        return SplitResult { kb, cb, kb, -1 };
    }
    if (sp.kind == SplitKind::MarginBot && h > k + 2) {
        Box kb { h - k, 0, h - 1, w - 1 };
        Box cb { 0, 0, h - k - 1, w - 1 };
        return SplitResult { kb, cb, kb, -1 };
    }
    if (sp.kind == SplitKind::MarginLeft && w > k + 2) {
        Box kb { 0, 0, h - 1, k - 1 };
        Box cb { 0, k, h - 1, w - 1 };
        return SplitResult { kb, cb, kb, -1 };
    }
    if (sp.kind == SplitKind::MarginRight && w > k + 2) {
        Box kb { 0, w - k, h - 1, w - 1 };
        Box cb { 0, 0, h - 1, w - k - 1 };
        return SplitResult { kb, cb, kb, -1 };
    }
    return std::nullopt;
}

std::vector<SplitSpec> discoverSplits(const Pairs& train)
{
    std::vector<SplitSpec> candidates = {
        { SplitKind::DivHTop, 0 },
        { SplitKind::DivHBot, 0 },
        { SplitKind::DivVLeft, 0 },
        { SplitKind::DivVRight, 0 },
        { SplitKind::CornerLBorder, 0 },
        { SplitKind::FramedBox, 0 },
    };
    for (int k = 1; k <= 3; ++k) {
        candidates.push_back({ SplitKind::MarginTop, k });
        candidates.push_back({ SplitKind::MarginBot, k });
        candidates.push_back({ SplitKind::MarginLeft, k });
        candidates.push_back({ SplitKind::MarginRight, k });
    }
    std::vector<SplitSpec> valid;
    for (const auto& sp : candidates) {
        bool ok = true;
        for (const auto& [in, out] : train) {
            auto sr = applySplit(in, sp);
            if (!sr) { ok = false; break; }
            if (sp.kind == SplitKind::MarginTop || sp.kind == SplitKind::MarginBot ||
                sp.kind == SplitKind::MarginLeft || sp.kind == SplitKind::MarginRight) {
                bool dimMatch = (H(out) == sr->canvasBox.h() && W(out) == sr->canvasBox.w());
                bool sameSz   = (H(out) == H(in) && W(out) == W(in));
                if (!dimMatch && !sameSz) { ok = false; break; }
                if (sameSz) {
                    int bg = mostFreqColor(in);
                    bool keyHasNonBg = false;
                    for (int y = sr->keyBox.y1; y <= sr->keyBox.y2 && !keyHasNonBg; ++y) {
                        for (int x = sr->keyBox.x1; x <= sr->keyBox.x2; ++x) {
                            if (in[y][x] != bg) { keyHasNonBg = true; break; }
                        }
                    }
                    if (!keyHasNonBg) { ok = false; break; }
                    bool sepEmpty = true;
                    if (sp.kind == SplitKind::MarginTop) {
                        int ry = sr->canvasBox.y1;
                        for (int x = 0; x < W(in); ++x) if (in[ry][x] != bg) { sepEmpty = false; break; }
                    } else if (sp.kind == SplitKind::MarginBot) {
                        int ry = sr->canvasBox.y2;
                        for (int x = 0; x < W(in); ++x) if (in[ry][x] != bg) { sepEmpty = false; break; }
                    } else if (sp.kind == SplitKind::MarginLeft) {
                        int rx = sr->canvasBox.x1;
                        for (int y = 0; y < H(in); ++y) if (in[y][rx] != bg) { sepEmpty = false; break; }
                    } else if (sp.kind == SplitKind::MarginRight) {
                        int rx = sr->canvasBox.x2;
                        for (int y = 0; y < H(in); ++y) if (in[y][rx] != bg) { sepEmpty = false; break; }
                    }
                    if (!sepEmpty) { ok = false; break; }
                }
            }
        }
        if (ok) valid.push_back(sp);
    }
    return valid;
}

enum class OutMode
{
    KeepKey,
    EraseKey,
    CropCanvas
};

std::vector<OutMode> validOutModes(const Pairs& train, const SplitSpec& sp)
{
    bool allSame = true;
    bool allCrop = true;
    for (const auto& [in, out] : train) {
        auto sr = applySplit(in, sp);
        if (!sr) return {};
        if (H(out) != H(in) || W(out) != W(in)) allSame = false;
        if (H(out) != sr->canvasBox.h() || W(out) != sr->canvasBox.w()) allCrop = false;
    }
    std::vector<OutMode> modes;
    if (allCrop) modes.push_back(OutMode::CropCanvas);
    if (allSame) {
        modes.push_back(OutMode::KeepKey);
        modes.push_back(OutMode::EraseKey);
    }
    return modes;
}

Grid finalizeOutput(const Grid& in, const Grid& modified, const SplitResult& sr, OutMode mode, int bg)
{
    if (mode == OutMode::CropCanvas) {
        return subgrid(modified, sr.canvasBox);
    }
    Grid out = modified;
    if (mode == OutMode::EraseKey) {
        for (int y = sr.eraseBox.y1; y <= sr.eraseBox.y2; ++y) {
            for (int x = sr.eraseBox.x1; x <= sr.eraseBox.x2; ++x) {
                out[y][x] = bg;
            }
        }
    }
    return out;
}

std::optional<std::map<int, int>> extractColorPairs(const Grid& g, const Box& keyBox, int bg, int pairMode)
{
    std::map<int, int> cmap;
    int kh = keyBox.h();
    int kw = keyBox.w();

    if (pairMode == 0 || pairMode == 1) {
        auto objs = extractObjects(g, keyBox, bg, false, false);
        if (objs.size() < 2 || objs.size() % 2 != 0) return std::nullopt;
        std::vector<bool> used(objs.size(), false);
        for (size_t i = 0; i < objs.size(); ++i) {
            if (used[i]) continue;
            int bestJ   = -1;
            int bestDist = 1000000;
            for (size_t j = i + 1; j < objs.size(); ++j) {
                if (used[j]) continue;
                int dy = std::abs((objs[i].box.y1 + objs[i].box.y2) - (objs[j].box.y1 + objs[j].box.y2));
                int dx = std::abs((objs[i].box.x1 + objs[i].box.x2) - (objs[j].box.x1 + objs[j].box.x2));
                int d  = dy + dx;
                if (d < bestDist) { bestDist = d; bestJ = static_cast<int>(j); }
            }
            if (bestJ < 0) return std::nullopt;
            used[i]     = true;
            used[bestJ] = true;
            const Obj& a = objs[i];
            const Obj& b = objs[bestJ];
            bool aFirst  = (a.box.y1 < b.box.y1) || (a.box.y1 == b.box.y1 && a.box.x1 < b.box.x1);
            int c1       = aFirst ? a.color : b.color;
            int c2       = aFirst ? b.color : a.color;
            if (pairMode == 1) std::swap(c1, c2);
            if (c1 < 0 || c2 < 0) return std::nullopt;
            if (cmap.count(c1) && cmap[c1] != c2) return std::nullopt;
            cmap[c1] = c2;
        }
        return cmap.empty() ? std::nullopt : std::make_optional(cmap);
    }

    if ((pairMode == 2 || pairMode == 3) && kh == 2) {
        for (int x = 0; x < kw; ++x) {
            int c1 = g[keyBox.y1][keyBox.x1 + x];
            int c2 = g[keyBox.y1 + 1][keyBox.x1 + x];
            if (c1 == bg && c2 == bg) continue;
            if (c1 == bg || c2 == bg) return std::nullopt;
            if (pairMode == 3) std::swap(c1, c2);
            if (cmap.count(c1) && cmap[c1] != c2) return std::nullopt;
            cmap[c1] = c2;
        }
        return cmap.empty() ? std::nullopt : std::make_optional(cmap);
    }

    if ((pairMode == 4 || pairMode == 5) && kw == 2) {
        for (int y = 0; y < kh; ++y) {
            int c1 = g[keyBox.y1 + y][keyBox.x1];
            int c2 = g[keyBox.y1 + y][keyBox.x1 + 1];
            if (c1 == bg && c2 == bg) continue;
            if (c1 == bg || c2 == bg) return std::nullopt;
            if (pairMode == 5) std::swap(c1, c2);
            if (cmap.count(c1) && cmap[c1] != c2) return std::nullopt;
            cmap[c1] = c2;
        }
        return cmap.empty() ? std::nullopt : std::make_optional(cmap);
    }

    if (pairMode == 6 || pairMode == 7) {
        auto objs = extractObjects(g, keyBox, bg, false, false);
        if (objs.size() < 2) return std::nullopt;
        for (size_t i = 0; i < objs.size(); ++i) {
            for (size_t j = 0; j < objs.size(); ++j) {
                if (i == j) continue;
                const Obj& outer = objs[i];
                const Obj& inner = objs[j];
                if (inner.box.y1 > outer.box.y1 && inner.box.y2 < outer.box.y2 &&
                    inner.box.x1 > outer.box.x1 && inner.box.x2 < outer.box.x2) {
                    int c1 = pairMode == 6 ? outer.color : inner.color;
                    int c2 = pairMode == 6 ? inner.color : outer.color;
                    if (c1 < 0 || c2 < 0) return std::nullopt;
                    if (cmap.count(c1) && cmap[c1] != c2) return std::nullopt;
                    cmap[c1] = c2;
                }
            }
        }
        return cmap.empty() ? std::nullopt : std::make_optional(cmap);
    }

    return std::nullopt;
}

void solveColorPairLegend(const Pairs& train, const std::vector<SplitSpec>& splits, std::vector<CandidateProgram>& out)
{
    for (const auto& sp : splits) {
        auto modes = validOutModes(train, sp);
        if (modes.empty()) continue;
        for (int bgMode = 0; bgMode < 2; ++bgMode) {
            for (int pairMode = 0; pairMode < 8; ++pairMode) {
                for (OutMode om : modes) {
                    auto predict = [sp, bgMode, pairMode, om](const Grid& in, const TableLoop& cellExec) -> std::optional<Grid> {
                        auto sr = applySplit(in, sp);
                        if (!sr) return std::nullopt;
                        int bg = (bgMode == 0) ? backgroundOf(in) : mostFreqColor(in);
                        auto cmap = extractColorPairs(in, sr->keyBox, bg, pairMode);
                        if (!cmap || cmap->empty()) return std::nullopt;
                        std::set<int> queries;
                        for (int y = sr->canvasBox.y1; y <= sr->canvasBox.y2; ++y) {
                            for (int x = sr->canvasBox.x1; x <= sr->canvasBox.x2; ++x) {
                                if (sp.kind == SplitKind::FramedBox && sr->eraseBox.contains(y, x)) continue;
                                queries.insert(in[y][x]);
                            }
                        }
                        auto resolved = cellExec(*cmap, queries);
                        Grid mod      = in;
                        for (int y = sr->canvasBox.y1; y <= sr->canvasBox.y2; ++y) {
                            for (int x = sr->canvasBox.x1; x <= sr->canvasBox.x2; ++x) {
                                if (sp.kind == SplitKind::FramedBox && sr->eraseBox.contains(y, x)) continue;
                                auto it = resolved.find(in[y][x]);
                                if (it != resolved.end()) mod[y][x] = it->second;
                            }
                        }
                        return finalizeOutput(in, mod, *sr, om, bg);
                    };
                    if (verifyAll(train, predict)) {
                        double cost = 2.05 + (om == OutMode::EraseKey ? 0.05 : 0.0) + (pairMode >= 2 ? 0.05 : 0.0);
                        out.push_back({ "key[" + splitName(sp) + "] color-pair legend -> recolor canvas", cost, predict });
                        return;
                    }
                }
            }
        }
    }
}

void solveShapeToColorLegend(const Pairs& train, const std::vector<SplitSpec>& splits, std::vector<CandidateProgram>& out)
{
    for (const auto& sp : splits) {
        auto modes = validOutModes(train, sp);
        if (modes.empty()) continue;
        for (bool conn8 : { false, true }) {
            for (bool useD8 : { false, true }) {
                for (OutMode om : modes) {
                    auto predict = [sp, conn8, useD8, om](const Grid& in, const TableLoop& cellExec) -> std::optional<Grid> {
                        auto sr = applySplit(in, sp);
                        if (!sr) return std::nullopt;
                        int bg    = mostFreqColor(in);
                        auto kObj = extractObjects(in, sr->keyBox, bg, conn8, false);
                        auto cObj = extractObjects(in, sr->canvasBox, bg, conn8, false);
                        if (kObj.empty() || cObj.empty()) return std::nullopt;
                        std::map<uint64_t, int> hashToId;
                        std::map<int, int> idToColor;
                        int nextId = 1;
                        for (const auto& ko : kObj) {
                            if (ko.color < 0) continue;
                            uint64_t hh = useD8 ? ko.d8Hash : ko.shapeHash;
                            auto it     = hashToId.find(hh);
                            if (it == hashToId.end()) {
                                int id       = nextId++;
                                hashToId[hh] = id;
                                idToColor[id] = ko.color;
                            } else if (idToColor[it->second] != ko.color) {
                                return std::nullopt;
                            }
                        }
                        if (idToColor.empty()) return std::nullopt;
                        std::set<int> queries;
                        std::vector<int> cIds(cObj.size(), -1);
                        for (size_t i = 0; i < cObj.size(); ++i) {
                            if (sp.kind == SplitKind::FramedBox && sr->eraseBox.contains(cObj[i].box.y1, cObj[i].box.x1)) continue;
                            uint64_t hh = useD8 ? cObj[i].d8Hash : cObj[i].shapeHash;
                            auto it     = hashToId.find(hh);
                            if (it != hashToId.end()) {
                                cIds[i] = it->second;
                                queries.insert(it->second);
                            }
                        }
                        if (queries.empty()) return std::nullopt;
                        auto resolved = cellExec(idToColor, queries);
                        Grid mod      = in;
                        for (size_t i = 0; i < cObj.size(); ++i) {
                            if (cIds[i] < 0) continue;
                            auto it = resolved.find(cIds[i]);
                            if (it == resolved.end()) continue;
                            for (const auto& [y, x] : cObj[i].pixels) {
                                mod[y][x] = it->second;
                            }
                        }
                        return finalizeOutput(in, mod, *sr, om, bg);
                    };
                    if (verifyAll(train, predict)) {
                        double cost = 2.15 + (useD8 ? 0.10 : 0.0) + (om == OutMode::EraseKey ? 0.05 : 0.0);
                        out.push_back({ "key[" + splitName(sp) + "] " + std::string(useD8 ? "d8Shape" : "shape") + "->color join", cost, predict });
                        return;
                    }
                }
            }
        }
    }

    bool allSame = true;
    for (const auto& [in, outG] : train) {
        if (H(in) != H(outG) || W(in) != W(outG)) { allSame = false; break; }
    }
    if (!allSame) return;

    for (bool conn8 : { false, true }) {
        for (bool useD8 : { false, true }) {
            for (bool eraseKeys : { false, true }) {
                auto predict = [conn8, useD8, eraseKeys](const Grid& in, const TableLoop& cellExec) -> std::optional<Grid> {
                    int bg    = mostFreqColor(in);
                    Box full  = { 0, 0, H(in) - 1, W(in) - 1 };
                    auto objs = extractObjects(in, full, bg, conn8, false);
                    if (objs.size() < 3) return std::nullopt;
                    std::map<int, int> colCnt;
                    for (const auto& o : objs) {
                        if (o.color >= 0) colCnt[o.color]++;
                    }
                    int targetCol = -1;
                    int maxCnt    = 0;
                    for (const auto& [c, cnt] : colCnt) {
                        if (cnt > maxCnt) { maxCnt = cnt; targetCol = c; }
                    }
                    if (targetCol < 0 || maxCnt < 2) return std::nullopt;
                    std::map<uint64_t, int> hashToId;
                    std::map<int, int> idToColor;
                    int nextId = 1;
                    for (const auto& o : objs) {
                        if (o.color == targetCol || o.color < 0) continue;
                        uint64_t hh = useD8 ? o.d8Hash : o.shapeHash;
                        auto it     = hashToId.find(hh);
                        if (it == hashToId.end()) {
                            int id        = nextId++;
                            hashToId[hh]  = id;
                            idToColor[id] = o.color;
                        } else if (idToColor[it->second] != o.color) {
                            return std::nullopt;
                        }
                    }
                    if (idToColor.size() < 2) return std::nullopt;
                    std::set<int> queries;
                    std::vector<int> cIds(objs.size(), -1);
                    for (size_t i = 0; i < objs.size(); ++i) {
                        if (objs[i].color != targetCol) continue;
                        uint64_t hh = useD8 ? objs[i].d8Hash : objs[i].shapeHash;
                        auto it     = hashToId.find(hh);
                        if (it != hashToId.end()) {
                            cIds[i] = it->second;
                            queries.insert(it->second);
                        }
                    }
                    if (queries.empty()) return std::nullopt;
                    auto resolved = cellExec(idToColor, queries);
                    Grid mod      = in;
                    for (size_t i = 0; i < objs.size(); ++i) {
                        if (objs[i].color == targetCol) {
                            if (cIds[i] < 0) continue;
                            auto it = resolved.find(cIds[i]);
                            if (it == resolved.end()) continue;
                            for (const auto& [y, x] : objs[i].pixels) mod[y][x] = it->second;
                        } else if (eraseKeys) {
                            for (const auto& [y, x] : objs[i].pixels) mod[y][x] = bg;
                        }
                    }
                    return mod;
                };
                if (verifyAll(train, predict)) {
                    double cost = 2.20 + (useD8 ? 0.10 : 0.0) + (eraseKeys ? 0.05 : 0.0);
                    out.push_back({ "object-role " + std::string(useD8 ? "d8Shape" : "shape") + "->color join", cost, predict });
                    return;
                }
            }
        }
    }
}

void solvePositionMinimapJoin(const Pairs& train, const std::vector<SplitSpec>& splits, std::vector<CandidateProgram>& out)
{
    for (const auto& sp : splits) {
        auto modes = validOutModes(train, sp);
        if (modes.empty()) continue;
        for (int d8 = 0; d8 < 8; ++d8) {
            for (int action = 0; action < 2; ++action) {
                for (OutMode om : modes) {
                    auto predict = [sp, d8, action, om](const Grid& in, const TableLoop& cellExec) -> std::optional<Grid> {
                        auto sr = applySplit(in, sp);
                        if (!sr) return std::nullopt;
                        int bg   = backgroundOf(in);
                        Grid key = d8Grid(subgrid(in, sr->keyBox), d8);
                        int kh   = H(key);
                        int kw   = W(key);
                        int ch   = sr->canvasBox.h();
                        int cw   = sr->canvasBox.w();
                        if (kh <= 0 || kw <= 0 || ch <= 0 || cw <= 0) return std::nullopt;
                        if (kh > ch || kw > cw) return std::nullopt;
                        if (kh > 8 || kw > 8) return std::nullopt;

                        std::map<int, int> tbl;
                        std::set<int> queries;
                        for (int ky = 0; ky < kh; ++ky) {
                            for (int kx = 0; kx < kw; ++kx) {
                                int id  = ky * kw + kx;
                                tbl[id] = key[ky][kx];
                            }
                        }
                        for (int y = 0; y < ch; ++y) {
                            for (int x = 0; x < cw; ++x) {
                                int gy = sr->canvasBox.y1 + y;
                                int gx = sr->canvasBox.x1 + x;
                                if (sp.kind == SplitKind::FramedBox && sr->eraseBox.contains(gy, gx)) continue;
                                if (in[gy][gx] != bg) {
                                    int ky = (y * kh) / ch;
                                    int kx = (x * kw) / cw;
                                    queries.insert(ky * kw + kx);
                                }
                            }
                        }
                        if (queries.empty()) return std::nullopt;
                        auto resolved = cellExec(tbl, queries);
                        Grid mod      = in;
                        for (int y = 0; y < ch; ++y) {
                            for (int x = 0; x < cw; ++x) {
                                int gy = sr->canvasBox.y1 + y;
                                int gx = sr->canvasBox.x1 + x;
                                if (sp.kind == SplitKind::FramedBox && sr->eraseBox.contains(gy, gx)) continue;
                                if (in[gy][gx] != bg) {
                                    int ky  = (y * kh) / ch;
                                    int kx  = (x * kw) / cw;
                                    auto it = resolved.find(ky * kw + kx);
                                    if (it == resolved.end()) continue;
                                    if (action == 0) {
                                        mod[gy][gx] = it->second;
                                    } else {
                                        if (it->second == bg) mod[gy][gx] = bg;
                                    }
                                }
                            }
                        }
                        return finalizeOutput(in, mod, *sr, om, bg);
                    };
                    if (verifyAll(train, predict)) {
                        double cost = 2.00 + (d8 > 0 ? 0.15 : 0.0) + (om == OutMode::EraseKey ? 0.05 : 0.0);
                        out.push_back({ "key[" + splitName(sp) + "] proportional minimap -> canvas", cost, predict });
                        return;
                    }
                }
            }
        }
    }

    bool allSame = true;
    for (const auto& [in, outG] : train) {
        if (H(in) != H(outG) || W(in) != W(outG)) { allSame = false; break; }
    }
    if (!allSame) return;

    for (bool conn8 : { true, false }) {
        for (int d8 = 0; d8 < 2; ++d8) {
            for (bool eraseKey : { false, true }) {
                auto predict = [conn8, d8, eraseKey](const Grid& in, const TableLoop& cellExec) -> std::optional<Grid> {
                    int bg    = mostFreqColor(in);
                    Box full  = { 0, 0, H(in) - 1, W(in) - 1 };
                    auto figs = extractObjects(in, full, bg, conn8, true);
                    if (figs.size() < 3) return std::nullopt;
                    int keyIdx = -1;
                    for (size_t i = 0; i < figs.size(); ++i) {
                        const auto& f = figs[i];
                        if (f.colors.size() >= 2 && f.box.h() >= 2 && f.box.w() >= 2 &&
                            f.size() == f.box.h() * f.box.w()) {
                            if (keyIdx >= 0) return std::nullopt;
                            keyIdx = static_cast<int>(i);
                        }
                    }
                    if (keyIdx < 0) return std::nullopt;
                    Grid key = d8Grid(subgrid(in, figs[keyIdx].box), d8 == 0 ? 0 : 4);
                    int kh   = H(key);
                    int kw   = W(key);
                    std::vector<Obj> canvas;
                    for (size_t i = 0; i < figs.size(); ++i) {
                        if (static_cast<int>(i) != keyIdx) canvas.push_back(figs[i]);
                    }
                    if (static_cast<int>(canvas.size()) != kh * kw) return std::nullopt;
                    std::sort(canvas.begin(), canvas.end(), [](const Obj& a, const Obj& b) {
                        return a.box.y1 < b.box.y1;
                    });
                    for (int r = 0; r < kh; ++r) {
                        std::sort(canvas.begin() + r * kw, canvas.begin() + (r + 1) * kw, [](const Obj& a, const Obj& b) {
                            return a.box.x1 < b.box.x1;
                        });
                    }
                    std::map<int, int> tbl;
                    std::set<int> queries;
                    for (int r = 0; r < kh; ++r) {
                        for (int c = 0; c < kw; ++c) {
                            int id  = r * kw + c;
                            tbl[id] = key[r][c];
                            queries.insert(id);
                        }
                    }
                    auto resolved = cellExec(tbl, queries);
                    Grid mod      = in;
                    for (int r = 0; r < kh; ++r) {
                        for (int c = 0; c < kw; ++c) {
                            int id  = r * kw + c;
                            auto it = resolved.find(id);
                            if (it == resolved.end()) continue;
                            for (const auto& [y, x] : canvas[id].pixels) {
                                mod[y][x] = it->second;
                            }
                        }
                    }
                    if (eraseKey) {
                        for (const auto& [y, x] : figs[keyIdx].pixels) mod[y][x] = bg;
                    }
                    return mod;
                };
                if (verifyAll(train, predict)) {
                    double cost = 2.05 + (d8 > 0 ? 0.10 : 0.0) + (eraseKey ? 0.05 : 0.0);
                    out.push_back({ "compact minimap object -> (orderY, orderX) canvas objects", cost, predict });
                    return;
                }
            }
        }
    }

    for (bool sortByX : { true, false }) {
        for (int groupMode = 0; groupMode < 3; ++groupMode) {
            for (bool eraseKeys : { true, false }) {
                auto predict = [sortByX, groupMode, eraseKeys](const Grid& in, const TableLoop& cellExec) -> std::optional<Grid> {
                    int bg    = mostFreqColor(in);
                    int h     = H(in);
                    int w     = W(in);
                    Box full  = { 0, 0, h - 1, w - 1 };
                    auto objs = extractObjects(in, full, bg, groupMode == 1, false);
                    if (objs.size() < 3) return std::nullopt;
                    std::map<int, int> colArea;
                    for (const auto& o : objs) {
                        if (o.color >= 0) colArea[o.color] += o.size();
                    }
                    int targetCol = -1;
                    int maxArea   = 0;
                    for (const auto& [c, area] : colArea) {
                        if (area > maxArea) { maxArea = area; targetCol = c; }
                    }
                    if (targetCol < 0) return std::nullopt;
                    std::vector<Obj> keyObjs;
                    std::vector<Obj> canvasObjs;
                    for (const auto& o : objs) {
                        if (o.color == targetCol) canvasObjs.push_back(o);
                        else keyObjs.push_back(o);
                    }
                    if (keyObjs.size() < 2) return std::nullopt;
                    if (sortByX) {
                        std::sort(keyObjs.begin(), keyObjs.end(), [](const Obj& a, const Obj& b) {
                            return a.box.x1 != b.box.x1 ? a.box.x1 < b.box.x1 : a.box.y1 < b.box.y1;
                        });
                    } else {
                        std::sort(keyObjs.begin(), keyObjs.end(), [](const Obj& a, const Obj& b) {
                            return a.box.y1 != b.box.y1 ? a.box.y1 < b.box.y1 : a.box.x1 < b.box.x1;
                        });
                    }
                    std::vector<std::vector<std::pair<int, int>>> groups;
                    if (groupMode < 2) {
                        if (sortByX) {
                            std::sort(canvasObjs.begin(), canvasObjs.end(), [](const Obj& a, const Obj& b) {
                                return a.box.x1 != b.box.x1 ? a.box.x1 < b.box.x1 : a.box.y1 < b.box.y1;
                            });
                        } else {
                            std::sort(canvasObjs.begin(), canvasObjs.end(), [](const Obj& a, const Obj& b) {
                                return a.box.y1 != b.box.y1 ? a.box.y1 < b.box.y1 : a.box.x1 < b.box.x1;
                            });
                        }
                        for (const auto& co : canvasObjs) groups.push_back(co.pixels);
                    } else {
                        if (sortByX) {
                            std::vector<uint64_t> colMask(w, 0);
                            for (int x = 0; x < w; ++x) {
                                uint64_t m = 0;
                                for (int y = 0; y < h && y < 63; ++y) {
                                    if (in[y][x] == targetCol) m |= (1ULL << y);
                                }
                                colMask[x] = m;
                            }
                            int x = 0;
                            while (x < w) {
                                if (colMask[x] == 0) { ++x; continue; }
                                uint64_t m = colMask[x];
                                std::vector<std::pair<int, int>> grp;
                                while (x < w && colMask[x] == m) {
                                    for (int y = 0; y < h; ++y) {
                                        if (in[y][x] == targetCol) grp.push_back({ y, x });
                                    }
                                    ++x;
                                }
                                groups.push_back(std::move(grp));
                            }
                        } else {
                            std::vector<uint64_t> rowMask(h, 0);
                            for (int y = 0; y < h; ++y) {
                                uint64_t m = 0;
                                for (int x = 0; x < w && x < 63; ++x) {
                                    if (in[y][x] == targetCol) m |= (1ULL << x);
                                }
                                rowMask[y] = m;
                            }
                            int y = 0;
                            while (y < h) {
                                if (rowMask[y] == 0) { ++y; continue; }
                                uint64_t m = rowMask[y];
                                std::vector<std::pair<int, int>> grp;
                                while (y < h && rowMask[y] == m) {
                                    for (int x = 0; x < w; ++x) {
                                        if (in[y][x] == targetCol) grp.push_back({ y, x });
                                    }
                                    ++y;
                                }
                                groups.push_back(std::move(grp));
                            }
                        }
                    }
                    if (groups.size() != keyObjs.size()) return std::nullopt;
                    std::map<int, int> tbl;
                    std::set<int> queries;
                    for (size_t i = 0; i < keyObjs.size(); ++i) {
                        tbl[static_cast<int>(i)] = keyObjs[i].color;
                        queries.insert(static_cast<int>(i));
                    }
                    auto resolved = cellExec(tbl, queries);
                    Grid mod      = in;
                    for (size_t i = 0; i < groups.size(); ++i) {
                        auto it = resolved.find(static_cast<int>(i));
                        if (it == resolved.end()) continue;
                        for (const auto& [y, x] : groups[i]) mod[y][x] = it->second;
                    }
                    if (eraseKeys) {
                        for (const auto& ko : keyObjs) {
                            for (const auto& [y, x] : ko.pixels) mod[y][x] = bg;
                        }
                    }
                    return mod;
                };
                if (verifyAll(train, predict)) {
                    double cost = 2.15 + (groupMode == 2 ? 0.10 : 0.0);
                    out.push_back({ "1D key sequence -> " + std::string(sortByX ? "orderX" : "orderY") + " canvas groups", cost, predict });
                    return;
                }
            }
        }
    }
}

void solveTemplateStampJoin(const Pairs& train, const std::vector<SplitSpec>& splits, std::vector<CandidateProgram>& out)
{
    for (const auto& sp : splits) {
        auto modes = validOutModes(train, sp);
        if (modes.empty()) continue;
        for (int anchor = 0; anchor < 2; ++anchor) {
            for (bool transparent : { true, false }) {
                for (OutMode om : modes) {
                    auto predict = [sp, anchor, transparent, om](const Grid& in, const TableLoop& cellExec) -> std::optional<Grid> {
                        auto sr = applySplit(in, sp);
                        if (!sr) return std::nullopt;
                        int bg    = mostFreqColor(in);
                        auto kObj = extractObjects(in, sr->keyBox, bg, true, true);
                        if (kObj.size() < 2) return std::nullopt;
                        std::vector<Obj> markers;
                        std::vector<Obj> templates;
                        for (const auto& o : kObj) {
                            if (o.size() == 1) markers.push_back(o);
                            else templates.push_back(o);
                        }
                        if (markers.empty() || markers.size() != templates.size()) return std::nullopt;
                        std::map<int, int> markerToTmplIdx;
                        std::vector<bool> usedT(templates.size(), false);
                        for (const auto& m : markers) {
                            if (m.color < 0) return std::nullopt;
                            int bestT    = -1;
                            double bestD = 1e9;
                            for (size_t j = 0; j < templates.size(); ++j) {
                                if (usedT[j]) continue;
                                double d = std::abs(m.cx() - templates[j].cx()) + std::abs(m.cy() - templates[j].cy());
                                if (d < bestD) { bestD = d; bestT = static_cast<int>(j); }
                            }
                            if (bestT < 0) return std::nullopt;
                            usedT[bestT]            = true;
                            markerToTmplIdx[m.color] = bestT;
                        }
                        std::set<int> queries;
                        for (int y = sr->canvasBox.y1; y <= sr->canvasBox.y2; ++y) {
                            for (int x = sr->canvasBox.x1; x <= sr->canvasBox.x2; ++x) {
                                if (sp.kind == SplitKind::FramedBox && sr->eraseBox.contains(y, x)) continue;
                                if (markerToTmplIdx.count(in[y][x])) queries.insert(in[y][x]);
                            }
                        }
                        if (queries.empty()) return std::nullopt;
                        auto resolved = cellExec(markerToTmplIdx, queries);
                        Grid mod      = in;
                        for (int y = sr->canvasBox.y1; y <= sr->canvasBox.y2; ++y) {
                            for (int x = sr->canvasBox.x1; x <= sr->canvasBox.x2; ++x) {
                                if (sp.kind == SplitKind::FramedBox && sr->eraseBox.contains(y, x)) continue;
                                auto it = resolved.find(in[y][x]);
                                if (it == resolved.end()) continue;
                                const Obj& tmpl = templates[it->second];
                                int oy          = anchor == 0 ? (y - tmpl.box.h() / 2) : y;
                                int ox          = anchor == 0 ? (x - tmpl.box.w() / 2) : x;
                                mod[y][x]       = bg;
                                for (int ty = 0; ty < tmpl.box.h(); ++ty) {
                                    for (int tx = 0; tx < tmpl.box.w(); ++tx) {
                                        int tc = in[tmpl.box.y1 + ty][tmpl.box.x1 + tx];
                                        if (transparent && tc == bg) continue;
                                        int ny = oy + ty;
                                        int nx = ox + tx;
                                        if (sr->canvasBox.contains(ny, nx)) {
                                            mod[ny][nx] = tc;
                                        }
                                    }
                                }
                            }
                        }
                        return finalizeOutput(in, mod, *sr, om, bg);
                    };
                    if (verifyAll(train, predict)) {
                        double cost = 2.20 + (anchor ? 0.05 : 0.0) + (om == OutMode::EraseKey ? 0.05 : 0.0);
                        out.push_back({ "key[" + splitName(sp) + "] template-by-color stamp -> canvas", cost, predict });
                        return;
                    }
                    auto predictSameCol = [sp, anchor, transparent, om](const Grid& in, const TableLoop& cellExec) -> std::optional<Grid> {
                        auto sr = applySplit(in, sp);
                        if (!sr) return std::nullopt;
                        int bg    = mostFreqColor(in);
                        auto kObj = extractObjects(in, sr->keyBox, bg, true, false);
                        if (kObj.empty()) return std::nullopt;
                        std::map<int, int> colToIdx;
                        for (size_t i = 0; i < kObj.size(); ++i) {
                            if (kObj[i].color < 0 || kObj[i].size() < 2) return std::nullopt;
                            if (colToIdx.count(kObj[i].color)) return std::nullopt;
                            colToIdx[kObj[i].color] = static_cast<int>(i);
                        }
                        std::set<int> queries;
                        for (int y = sr->canvasBox.y1; y <= sr->canvasBox.y2; ++y) {
                            for (int x = sr->canvasBox.x1; x <= sr->canvasBox.x2; ++x) {
                                if (sp.kind == SplitKind::FramedBox && sr->eraseBox.contains(y, x)) continue;
                                if (colToIdx.count(in[y][x])) queries.insert(in[y][x]);
                            }
                        }
                        if (queries.empty()) return std::nullopt;
                        auto resolved = cellExec(colToIdx, queries);
                        Grid mod      = in;
                        for (int y = sr->canvasBox.y1; y <= sr->canvasBox.y2; ++y) {
                            for (int x = sr->canvasBox.x1; x <= sr->canvasBox.x2; ++x) {
                                if (sp.kind == SplitKind::FramedBox && sr->eraseBox.contains(y, x)) continue;
                                auto it = resolved.find(in[y][x]);
                                if (it == resolved.end()) continue;
                                const Obj& tmpl = kObj[it->second];
                                int oy          = anchor == 0 ? (y - tmpl.box.h() / 2) : y;
                                int ox          = anchor == 0 ? (x - tmpl.box.w() / 2) : x;
                                mod[y][x]       = bg;
                                for (int ty = 0; ty < tmpl.box.h(); ++ty) {
                                    for (int tx = 0; tx < tmpl.box.w(); ++tx) {
                                        int tc = in[tmpl.box.y1 + ty][tmpl.box.x1 + tx];
                                        if (transparent && tc == bg) continue;
                                        int ny = oy + ty;
                                        int nx = ox + tx;
                                        if (sr->canvasBox.contains(ny, nx)) mod[ny][nx] = tc;
                                    }
                                }
                            }
                        }
                        return finalizeOutput(in, mod, *sr, om, bg);
                    };
                    if (verifyAll(train, predictSameCol)) {
                        double cost = 2.15 + (anchor ? 0.05 : 0.0) + (om == OutMode::EraseKey ? 0.05 : 0.0);
                        out.push_back({ "key[" + splitName(sp) + "] color-matched template stamp -> canvas", cost, predictSameCol });
                        return;
                    }
                }
            }
        }
    }

    for (int axisMode = 0; axisMode < 3; ++axisMode) {
        auto predict = [axisMode](const Grid& in, const TableLoop& cellExec) -> std::optional<Grid> {
            int bg    = mostFreqColor(in);
            Box full  = { 0, 0, H(in) - 1, W(in) - 1 };
            auto objs = extractObjects(in, full, bg, true, false);
            if (objs.size() < 2) return std::nullopt;
            int tmplIdx = -1;
            std::vector<Obj> markers;
            for (size_t i = 0; i < objs.size(); ++i) {
                if (objs[i].size() == 1) {
                    markers.push_back(objs[i]);
                } else {
                    if (tmplIdx >= 0) return std::nullopt;
                    tmplIdx = static_cast<int>(i);
                }
            }
            if (tmplIdx < 0 || markers.empty()) return std::nullopt;
            int minY = markers[0].box.y1, maxY = markers[0].box.y1;
            int minX = markers[0].box.x1, maxX = markers[0].box.x1;
            for (const auto& m : markers) {
                minY = std::min(minY, m.box.y1);
                maxY = std::max(maxY, m.box.y1);
                minX = std::min(minX, m.box.x1);
                maxX = std::max(maxX, m.box.x1);
            }
            bool stackVert = (axisMode == 0) ? true : (axisMode == 1 ? false : ((maxY - minY) >= (maxX - minX)));
            if (stackVert) {
                std::sort(markers.begin(), markers.end(), [](const Obj& a, const Obj& b) {
                    return a.box.y1 != b.box.y1 ? a.box.y1 < b.box.y1 : a.box.x1 < b.box.x1;
                });
            } else {
                std::sort(markers.begin(), markers.end(), [](const Obj& a, const Obj& b) {
                    return a.box.x1 != b.box.x1 ? a.box.x1 < b.box.x1 : a.box.y1 < b.box.y1;
                });
            }
            const Obj& tmpl = objs[tmplIdx];
            int th          = tmpl.box.h();
            int tw          = tmpl.box.w();
            int m           = static_cast<int>(markers.size());
            std::map<int, int> tbl;
            std::set<int> queries;
            for (int i = 0; i < m; ++i) {
                tbl[i] = markers[i].color;
                queries.insert(i);
            }
            auto resolved = cellExec(tbl, queries);
            int oh        = stackVert ? m * th : th;
            int ow        = stackVert ? tw : m * tw;
            Grid res(oh, std::vector<int>(ow, bg));
            for (int i = 0; i < m; ++i) {
                auto it = resolved.find(i);
                if (it == resolved.end()) continue;
                int oy = stackVert ? i * th : 0;
                int ox = stackVert ? 0 : i * tw;
                for (const auto& [y, x] : tmpl.pixels) {
                    res[oy + (y - tmpl.box.y1)][ox + (x - tmpl.box.x1)] = it->second;
                }
            }
            return res;
        };
        if (verifyAll(train, predict)) {
            std::string ax = axisMode == 0 ? "V" : (axisMode == 1 ? "H" : "auto");
            out.push_back({ "template + markers -> stack(" + ax + ")", 2.25, predict });
            return;
        }
    }

    bool allSame = true;
    for (const auto& [in, outG] : train) {
        if (H(in) != H(outG) || W(in) != W(outG)) { allSame = false; break; }
    }
    if (allSame) {
        for (int d8 = 0; d8 < 8; ++d8) {
            auto predict = [d8](const Grid& in, const TableLoop& cellExec) -> std::optional<Grid> {
                int bg    = mostFreqColor(in);
                Box full  = { 0, 0, H(in) - 1, W(in) - 1 };
                auto figs = extractObjects(in, full, bg, false, true);
                if (figs.size() < 2) return std::nullopt;
                int tmplIdx = -1;
                for (size_t i = 0; i < figs.size(); ++i) {
                    if (figs[i].colors.size() >= 2 && figs[i].size() == figs[i].box.h() * figs[i].box.w()) {
                        if (tmplIdx >= 0) return std::nullopt;
                        tmplIdx = static_cast<int>(i);
                    }
                }
                if (tmplIdx < 0) return std::nullopt;
                Grid tmpl = d8Grid(subgrid(in, figs[tmplIdx].box), d8);
                int th    = H(tmpl);
                int tw    = W(tmpl);
                std::map<int, int> tbl;
                std::set<int> queries;
                for (int y = 0; y < th; ++y) {
                    for (int x = 0; x < tw; ++x) {
                        int id  = y * tw + x;
                        tbl[id] = tmpl[y][x];
                        queries.insert(id);
                    }
                }
                auto resolved = cellExec(tbl, queries);
                Grid mod      = in;
                int stamped   = 0;
                for (size_t i = 0; i < figs.size(); ++i) {
                    if (static_cast<int>(i) == tmplIdx) continue;
                    const auto& f = figs[i];
                    if (f.colors.size() != 1) continue;
                    if (f.size() != f.box.h() * f.box.w()) continue;
                    if (f.box.h() != th || f.box.w() != tw) continue;
                    ++stamped;
                    for (int y = 0; y < th; ++y) {
                        for (int x = 0; x < tw; ++x) {
                            auto it = resolved.find(y * tw + x);
                            if (it != resolved.end()) mod[f.box.y1 + y][f.box.x1 + x] = it->second;
                        }
                    }
                }
                return stamped > 0 ? std::make_optional(mod) : std::nullopt;
            };
            if (verifyAll(train, predict)) {
                out.push_back({ "multi-color template box -> blank box stamp(d8=" + std::to_string(d8) + ")", 2.15 + (d8 > 0 ? 0.10 : 0.0), predict });
                return;
            }
        }
    }
}

struct SepGrid
{
    int sepColor = -1;
    std::vector<int> rowStarts, rowLens;
    std::vector<int> colStarts, colLens;
    int R() const { return static_cast<int>(rowStarts.size()); }
    int C() const { return static_cast<int>(colStarts.size()); }
    Box cellBox(int r, int c) const
    {
        return { rowStarts[r], colStarts[c], rowStarts[r] + rowLens[r] - 1, colStarts[c] + colLens[c] - 1 };
    }
};

std::optional<SepGrid> detectSepGrid(const Grid& g)
{
    int h  = H(g);
    int w  = W(g);
    int bg = mostFreqColor(g);
    if (h < 5 || w < 5) return std::nullopt;
    std::vector<int> hLines, vLines;
    int sepCol = -1;
    for (int y = 0; y < h; ++y) {
        int c     = g[y][0];
        bool full = true;
        for (int x = 1; x < w; ++x) if (g[y][x] != c) { full = false; break; }
        if (full && c != bg) {
            if (sepCol < 0) sepCol = c;
            if (c == sepCol) hLines.push_back(y);
        }
    }
    for (int x = 0; x < w; ++x) {
        int c     = g[0][x];
        bool full = true;
        for (int y = 1; y < h; ++y) if (g[y][x] != c) { full = false; break; }
        if (full && c != bg) {
            if (sepCol < 0) sepCol = c;
            if (c == sepCol) vLines.push_back(x);
        }
    }
    if (sepCol < 0 || hLines.empty() || vLines.empty()) return std::nullopt;
    SepGrid sg;
    sg.sepColor = sepCol;
    int prev    = 0;
    for (int y : hLines) {
        if (y > prev) { sg.rowStarts.push_back(prev); sg.rowLens.push_back(y - prev); }
        prev = y + 1;
    }
    if (prev < h) { sg.rowStarts.push_back(prev); sg.rowLens.push_back(h - prev); }
    prev = 0;
    for (int x : vLines) {
        if (x > prev) { sg.colStarts.push_back(prev); sg.colLens.push_back(x - prev); }
        prev = x + 1;
    }
    if (prev < w) { sg.colStarts.push_back(prev); sg.colLens.push_back(w - prev); }
    if (sg.R() < 2 || sg.C() < 2) return std::nullopt;
    int ch0 = sg.rowLens[0];
    int cw0 = sg.colLens[0];
    for (int l : sg.rowLens) if (l != ch0) return std::nullopt;
    for (int l : sg.colLens) if (l != cw0) return std::nullopt;
    return sg;
}

void solveSepGridRelational(const Pairs& train, const std::vector<SplitSpec>& splits, std::vector<CandidateProgram>& out)
{
    for (const auto& sp : splits) {
        auto modes = validOutModes(train, sp);
        if (modes.empty()) continue;
        bool canvasIsSep = true;
        for (const auto& [in, outG] : train) {
            auto sr = applySplit(in, sp);
            if (!sr) { canvasIsSep = false; break; }
            Grid cg = subgrid(in, sr->canvasBox);
            auto sg = detectSepGrid(cg);
            if (!sg || sg->R() != sr->keyBox.h() || sg->C() != sr->keyBox.w()) {
                canvasIsSep = false;
                break;
            }
        }
        if (!canvasIsSep) continue;
        for (int action = 0; action < 3; ++action) {
            for (OutMode om : modes) {
                auto predict = [sp, action, om](const Grid& in, const TableLoop& cellExec) -> std::optional<Grid> {
                    auto sr = applySplit(in, sp);
                    if (!sr) return std::nullopt;
                    int bg  = mostFreqColor(in);
                    Grid cg = subgrid(in, sr->canvasBox);
                    auto sg = detectSepGrid(cg);
                    if (!sg || sg->R() != sr->keyBox.h() || sg->C() != sr->keyBox.w()) return std::nullopt;
                    int R = sg->R();
                    int C = sg->C();
                    std::map<int, int> tbl;
                    std::set<int> queries;
                    for (int r = 0; r < R; ++r) {
                        for (int c = 0; c < C; ++c) {
                            int id  = r * C + c;
                            tbl[id] = in[sr->keyBox.y1 + r][sr->keyBox.x1 + c];
                            queries.insert(id);
                        }
                    }
                    auto resolved = cellExec(tbl, queries);
                    Grid mod      = in;
                    for (int r = 0; r < R; ++r) {
                        for (int c = 0; c < C; ++c) {
                            auto it = resolved.find(r * C + c);
                            if (it == resolved.end()) continue;
                            Box cb = sg->cellBox(r, c);
                            for (int y = cb.y1; y <= cb.y2; ++y) {
                                for (int x = cb.x1; x <= cb.x2; ++x) {
                                    int gy = sr->canvasBox.y1 + y;
                                    int gx = sr->canvasBox.x1 + x;
                                    if (action == 0) {
                                        if (mod[gy][gx] != bg) mod[gy][gx] = it->second;
                                    } else if (action == 1) {
                                        mod[gy][gx] = it->second;
                                    } else {
                                        if (it->second == bg) mod[gy][gx] = bg;
                                    }
                                }
                            }
                        }
                    }
                    return finalizeOutput(in, mod, *sr, om, bg);
                };
                if (verifyAll(train, predict)) {
                    out.push_back({ "key[" + splitName(sp) + "] minimap -> sepGrid cells", 2.05, predict });
                    return;
                }
            }
        }
    }

    for (const auto& [in, outG] : train) {
        if (H(in) != H(outG) || W(in) != W(outG)) return;
        if (!detectSepGrid(in)) return;
    }

    for (int keySide = 0; keySide < 4; ++keySide) {
        auto predict = [keySide](const Grid& in, const TableLoop& cellExec) -> std::optional<Grid> {
            auto sgOpt = detectSepGrid(in);
            if (!sgOpt) return std::nullopt;
            const SepGrid& sg = *sgOpt;
            int bg            = backgroundOf(in);
            int R             = sg.R();
            int C             = sg.C();
            bool byRow        = (keySide == 0 || keySide == 1);
            int fixedIdx      = (keySide == 0) ? 0 : (keySide == 1 ? C - 1 : (keySide == 2 ? 0 : R - 1));
            int nKeys         = byRow ? R : C;

            std::map<int, int> keyColors;
            std::set<int> keyColorSet;
            for (int i = 0; i < nKeys; ++i) {
                Box b = byRow ? sg.cellBox(i, fixedIdx) : sg.cellBox(fixedIdx, i);
                int kc = -1;
                for (int y = b.y1; y <= b.y2; ++y) {
                    for (int x = b.x1; x <= b.x2; ++x) {
                        int c = in[y][x];
                        if (c == bg) continue;
                        if (kc < 0) kc = c;
                        else if (kc != c) return std::nullopt;
                    }
                }
                if (kc < 0) return std::nullopt;
                keyColors[i] = kc;
                keyColorSet.insert(kc);
            }

            int tmplR = -1, tmplC = -1;
            for (int r = 0; r < R; ++r) {
                for (int c = 0; c < C; ++c) {
                    if ((byRow && c == fixedIdx) || (!byRow && r == fixedIdx)) continue;
                    Box b        = sg.cellBox(r, c);
                    bool hasNonBg = false;
                    for (int y = b.y1; y <= b.y2 && !hasNonBg; ++y) {
                        for (int x = b.x1; x <= b.x2; ++x) {
                            if (in[y][x] != bg) { hasNonBg = true; break; }
                        }
                    }
                    if (hasNonBg) {
                        if (tmplR >= 0) return std::nullopt;
                        tmplR = r;
                        tmplC = c;
                    }
                }
            }
            if (tmplR < 0) return std::nullopt;
            Box tb = sg.cellBox(tmplR, tmplC);
            std::vector<std::pair<int, int>> tmplMask;
            for (int y = 0; y < tb.h(); ++y) {
                for (int x = 0; x < tb.w(); ++x) {
                    if (in[tb.y1 + y][tb.x1 + x] != bg) tmplMask.push_back({ y, x });
                }
            }
            if (tmplMask.empty()) return std::nullopt;

            std::set<int> queries;
            for (int i = 0; i < nKeys; ++i) queries.insert(i);
            auto resolved = cellExec(keyColors, queries);
            Grid mod      = in;
            for (int r = 0; r < R; ++r) {
                for (int c = 0; c < C; ++c) {
                    Box b   = sg.cellBox(r, c);
                    int idx = byRow ? r : c;
                    auto it = resolved.find(idx);
                    if (it == resolved.end()) continue;
                    for (int y = b.y1; y <= b.y2; ++y) {
                        for (int x = b.x1; x <= b.x2; ++x) mod[y][x] = bg;
                    }
                    for (const auto& [dy, dx] : tmplMask) {
                        mod[b.y1 + dy][b.x1 + dx] = it->second;
                    }
                }
            }
            return mod;
        };
        if (verifyAll(train, predict)) {
            out.push_back({ "sepGrid key-strip + template cell -> stamp all cells", 2.10, predict });
            return;
        }
    }
}

}

std::vector<CandidateProgram> solveAll(const Pairs& train)
{
    std::vector<CandidateProgram> out;
    if (train.empty()) return out;
    bool row = std::all_of(train.begin(), train.end(), [](const auto& p) { return H(p.second) == 1; });
    bool column = std::all_of(train.begin(), train.end(), [](const auto& p) { return W(p.second) == 1; });
    if (row || column) {
        bool topOnly = row && column;
        auto read = [topOnly, column](const Grid& g, const TableLoop&) { return readOcclusionOrder(g, topOnly, column); };
        if (verifyAll(train, read)) {
            out.push_back({ topOnly ? "crossing bands: top visible layer" : "crossing bands: back-to-front order", 2.5, read });
        }
    }
    solveDelimitedStrips(train, out);
    auto splits = discoverSplits(train);
    solveColorPairLegend(train, splits, out);
    solveShapeToColorLegend(train, splits, out);
    solvePositionMinimapJoin(train, splits, out);
    solveTemplateStampJoin(train, splits, out);
    solveSepGridRelational(train, splits, out);
    return out;
}

}
}
}
