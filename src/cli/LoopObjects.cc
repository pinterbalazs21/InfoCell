#include "LoopObjects.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <map>
#include <set>
#include <tuple>

namespace infocell {
namespace cli {
namespace objects {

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

struct ObjCell
{
    std::vector<std::array<int, 3>> pixels;
    std::vector<std::pair<int, int>> holePixels;
    int x0            = 0;
    int y0            = 0;
    int x1            = 0;
    int y1            = 0;
    int w             = 0;
    int h             = 0;
    int size          = 0;
    int color         = 0;
    int secondColor   = -1;
    int colors        = 1;
    int holes         = 0;
    bool isRect        = false;
    bool isSquare      = false;
    bool isSquareFrame = false;
    bool isSym        = false;
    bool touchesEdge  = false;
    bool isLine       = false;
    int shapeHash     = 0;
    int d8Hash        = 0;
    int rankDesc      = 0;
    int rankAsc       = 0;
    int sameShape     = 1;
    int sameD8        = 1;
    int sameColor     = 1;
    int nearestIdx    = -1;
    int nearestColor  = -1;
    int touchingColor = -1;
    int containerCol          = -1;
    int containerIdx          = -1;
    int containedColor        = -1;
    int alignedColor          = -1;
    int twinIdx               = -1;
    int colorRank             = 0;
    int touchingCount         = 0;
    bool hasTouchingSameColor = false;
    bool enclosedByHole       = false;
    int orderX                = 0;
    int orderY                = 0;
    int orderInRow            = 0;
    int orderInCol            = 0;
};

struct Scene
{
    Grid g;
    int w             = 0;
    int h             = 0;
    int bg            = 0;
    int mostColor     = -1;
    int leastColor    = -1;
    int smallestColor = -1;
    int largestColor  = -1;
    int totalColors   = 0;
    std::array<int, 10> colorRank {};
    std::vector<ObjCell> objs;
    std::vector<int> owner;
};

int maskHash(const std::vector<std::vector<char>>& m)
{
    uint64_t h = 1469598103934665603ULL;
    auto mix   = [&](uint64_t v) {
        h ^= v;
        h *= 1099511628211ULL;
    };
    mix(m.size());
    mix(m.empty() ? 0 : m[0].size());
    for (auto& row : m) {
        for (char c : row) {
            mix(static_cast<uint64_t>(c + 1));
        }
    }
    return static_cast<int>(h % 1000003ULL);
}

std::vector<std::vector<char>> d8Mask(const std::vector<std::vector<char>>& m, int t)
{
    int mh    = static_cast<int>(m.size());
    int mw    = static_cast<int>(m[0].size());
    bool swap = t >= 4;
    std::vector<std::vector<char>> out(swap ? mw : mh, std::vector<char>(swap ? mh : mw, 0));
    bool fx = t == 1 || t == 3 || t == 6 || t == 7;
    bool fy = t == 2 || t == 3 || t == 5 || t == 7;
    for (int y = 0; y < static_cast<int>(out.size()); ++y) {
        for (int x = 0; x < static_cast<int>(out[0].size()); ++x) {
            int sx    = swap ? y : x, sy = swap ? x : y;
            out[y][x] = m[fy ? mh - 1 - sy : sy][fx ? mw - 1 - sx : sx];
        }
    }
    return out;
}

std::pair<int, int> d8Coord(int lx, int ly, int mw, int mh, int t)
{
    bool fx = t == 1 || t == 3 || t == 6 || t == 7;
    bool fy = t == 2 || t == 3 || t == 5 || t == 7;
    int sx  = fx ? mw - 1 - lx : lx;
    int sy  = fy ? mh - 1 - ly : ly;
    return (t >= 4) ? std::make_pair(sy, sx) : std::make_pair(sx, sy);
}

Scene parseScene(const Grid& g, int mode)
{
    Scene sc;
    sc.g     = g;
    sc.h     = H(g);
    sc.w     = W(g);
    sc.bg    = backgroundOf(g);
    sc.owner.assign(sc.w * sc.h, -1);

    std::array<int, 10> cnt {};
    for (auto& r : g) {
        for (int c : r) {
            ++cnt[c];
        }
    }
    std::vector<int> fgCols;
    for (int c = 0; c < 10; ++c) {
        if (c == sc.bg || !cnt[c]) {
            continue;
        }
        fgCols.push_back(c);
        ++sc.totalColors;
        if (sc.mostColor < 0 || cnt[c] > cnt[sc.mostColor]) {
            sc.mostColor = c;
        }
        if (sc.leastColor < 0 || cnt[c] < cnt[sc.leastColor]) {
            sc.leastColor = c;
        }
    }
    std::stable_sort(fgCols.begin(), fgCols.end(), [&](int a, int b) { return cnt[a] > cnt[b]; });
    sc.colorRank.fill(static_cast<int>(fgCols.size()));
    for (int r = 0; r < static_cast<int>(fgCols.size()); ++r) {
        sc.colorRank[fgCols[r]] = r;
    }

    auto finalizeObj = [&](ObjCell& o, int idx) {
        o.size = static_cast<int>(o.pixels.size());
        o.x0   = sc.w;
        o.y0   = sc.h;
        o.x1   = -1;
        o.y1   = -1;
        std::array<int, 10> oc {};
        for (auto& p : o.pixels) {
            o.x0 = std::min(o.x0, p[0]);
            o.y0 = std::min(o.y0, p[1]);
            o.x1 = std::max(o.x1, p[0]);
            o.y1 = std::max(o.y1, p[1]);
            ++oc[p[2]];
            sc.owner[p[1] * sc.w + p[0]] = idx;
        }
        o.w           = o.x1 - o.x0 + 1;
        o.h           = o.y1 - o.y0 + 1;
        o.colors      = 0;
        o.color       = 0;
        o.secondColor = -1;
        for (int c = 0; c < 10; ++c) {
            if (!oc[c]) {
                continue;
            }
            ++o.colors;
            if (!oc[o.color] || oc[c] > oc[o.color]) {
                o.color = c;
            }
        }
        for (int c = 0; c < 10; ++c) {
            if (c != o.color && oc[c] && (o.secondColor < 0 || oc[c] > oc[o.secondColor])) {
                o.secondColor = c;
            }
        }
        o.colorRank   = sc.colorRank[o.color];
        o.isRect      = (o.size == o.w * o.h);
        o.isSquare    = (o.w == o.h);
        o.touchesEdge = (o.x0 == 0 || o.y0 == 0 || o.x1 == sc.w - 1 || o.y1 == sc.h - 1);
        o.isLine      = (o.w == 1 || o.h == 1);

        std::vector<std::vector<char>> mask(o.h, std::vector<char>(o.w, 0));
        for (auto& p : o.pixels) {
            mask[p[1] - o.y0][p[0] - o.x0] = 1;
        }
        bool symX = true, symY = true;
        for (int y = 0; y < o.h; ++y) {
            for (int x = 0; x < o.w; ++x) {
                symX = symX && (mask[y][x] == mask[y][o.w - 1 - x]);
                symY = symY && (mask[y][x] == mask[o.h - 1 - y][x]);
            }
        }
        o.isSym     = symX || symY;
        bool allPerim = (o.w == o.h && o.w >= 2);
        for (int i = 0; i < o.w && allPerim; ++i) {
            if (!mask[0][i] || !mask[o.h - 1][i] || !mask[i][0] || !mask[i][o.w - 1]) {
                allPerim = false;
            }
        }
        o.isSquareFrame = allPerim;
        o.shapeHash = maskHash(mask);
        o.d8Hash    = o.shapeHash;
        for (int t = 1; t < 8; ++t) {
            o.d8Hash = std::min(o.d8Hash, maskHash(d8Mask(mask, t)));
        }

        if (mode != 4 && o.color != sc.bg && o.w >= 3 && o.h >= 3) {
            int lw = o.w + 2, lh = o.h + 2;
            std::vector<char> solid(lw * lh, 0), vis(lw * lh, 0);
            for (auto& p : o.pixels) {
                solid[(p[1] - o.y0 + 1) * lw + (p[0] - o.x0 + 1)] = 1;
            }
            std::vector<int> st { 0 };
            vis[0] = 1;
            while (!st.empty()) {
                int u = st.back();
                st.pop_back();
                int ux = u % lw, uy = u / lw;
                for (int d = 0; d < 4; ++d) {
                    int nx = ux + kDx[d], ny = uy + kDy[d];
                    if (nx >= 0 && ny >= 0 && nx < lw && ny < lh) {
                        int v = ny * lw + nx;
                        if (!vis[v] && !solid[v]) {
                            vis[v] = 1;
                            st.push_back(v);
                        }
                    }
                }
            }
            for (int ly = 1; ly <= o.h; ++ly) {
                for (int lx = 1; lx <= o.w; ++lx) {
                    int u = ly * lw + lx;
                    if (vis[u] || solid[u]) {
                        continue;
                    }
                    ++o.holes;
                    st.push_back(u);
                    vis[u] = 2;
                    while (!st.empty()) {
                        int cur = st.back();
                        st.pop_back();
                        int cx = cur % lw, cy = cur / lw;
                        int gx = o.x0 + cx - 1, gy = o.y0 + cy - 1;
                        if (gx >= 0 && gy >= 0 && gx < sc.w && gy < sc.h) {
                            o.holePixels.push_back({ gx, gy });
                        }
                        for (int d = 0; d < 4; ++d) {
                            int nx = cx + kDx[d], ny = cy + kDy[d];
                            if (nx >= 1 && ny >= 1 && nx <= o.w && ny <= o.h) {
                                int v = ny * lw + nx;
                                if (!vis[v] && !solid[v]) {
                                    vis[v] = 2;
                                    st.push_back(v);
                                }
                            }
                        }
                    }
                }
            }
        }
    };

    if (mode == 3) {
        for (int c = 0; c < 10; ++c) {
            if (c == sc.bg || !cnt[c]) {
                continue;
            }
            ObjCell o;
            for (int y = 0; y < sc.h; ++y) {
                for (int x = 0; x < sc.w; ++x) {
                    if (g[y][x] == c) {
                        o.pixels.push_back({ x, y, c });
                    }
                }
            }
            int idx = static_cast<int>(sc.objs.size());
            finalizeObj(o, idx);
            sc.objs.push_back(std::move(o));
        }
    } else {
        bool eight = (mode == 1 || mode == 2 || mode == 5);
        std::vector<char> seen(sc.w * sc.h, 0);
        for (int y = 0; y < sc.h; ++y) {
            for (int x = 0; x < sc.w; ++x) {
                int i = y * sc.w + x;
                if (seen[i]) {
                    continue;
                }
                bool want = (mode == 4) ? (g[y][x] == sc.bg) : (g[y][x] != sc.bg);
                if (!want) {
                    continue;
                }
                ObjCell o;
                int seedCol = g[y][x];
                std::vector<int> st { i };
                seen[i] = 1;
                while (!st.empty()) {
                    int u = st.back();
                    st.pop_back();
                    int ux = u % sc.w, uy = u / sc.w;
                    o.pixels.push_back({ ux, uy, g[uy][ux] });
                    for (int d = 0; d < (eight ? 8 : 4); ++d) {
                        int nx = ux + kDx[d], ny = uy + kDy[d];
                        if (nx < 0 || ny < 0 || nx >= sc.w || ny >= sc.h) {
                            continue;
                        }
                        int v = ny * sc.w + nx;
                        if (seen[v]) {
                            continue;
                        }
                        bool match = (mode == 2) ? (g[ny][nx] != sc.bg) : (g[ny][nx] == seedCol);
                        if (match) {
                            seen[v] = 1;
                            st.push_back(v);
                        }
                    }
                }
                int idx = static_cast<int>(sc.objs.size());
                finalizeObj(o, idx);
                sc.objs.push_back(std::move(o));
            }
        }
        if (mode == 5) {
            std::vector<char> extBg(sc.w * sc.h, 0);
            std::vector<int> q;
            for (int y = 0; y < sc.h; ++y) {
                for (int x = 0; x < sc.w; ++x) {
                    if ((x == 0 || y == 0 || x == sc.w - 1 || y == sc.h - 1) && g[y][x] == sc.bg) {
                        int idx  = y * sc.w + x;
                        extBg[idx] = 1;
                        q.push_back(idx);
                    }
                }
            }
            while (!q.empty()) {
                int u = q.back();
                q.pop_back();
                int ux = u % sc.w, uy = u / sc.w;
                for (int d = 0; d < 4; ++d) {
                    int nx = ux + kDx[d], ny = uy + kDy[d];
                    if (nx >= 0 && ny >= 0 && nx < sc.w && ny < sc.h) {
                        int v = ny * sc.w + nx;
                        if (!extBg[v] && g[ny][nx] == sc.bg) {
                            extBg[v] = 1;
                            q.push_back(v);
                        }
                    }
                }
            }
            for (int y = 0; y < sc.h; ++y) {
                for (int x = 0; x < sc.w; ++x) {
                    int i = y * sc.w + x;
                    if (seen[i] || extBg[i] || g[y][x] != sc.bg) {
                        continue;
                    }
                    ObjCell o;
                    std::vector<int> st { i };
                    seen[i] = 1;
                    while (!st.empty()) {
                        int u = st.back();
                        st.pop_back();
                        int ux = u % sc.w, uy = u / sc.w;
                        o.pixels.push_back({ ux, uy, sc.bg });
                        for (int d = 0; d < 4; ++d) {
                            int nx = ux + kDx[d], ny = uy + kDy[d];
                            if (nx < 0 || ny < 0 || nx >= sc.w || ny >= sc.h) {
                                continue;
                            }
                            int v = ny * sc.w + nx;
                            if (!seen[v] && !extBg[v] && g[ny][nx] == sc.bg) {
                                seen[v] = 1;
                                st.push_back(v);
                            }
                        }
                    }
                    int idx = static_cast<int>(sc.objs.size());
                    finalizeObj(o, idx);
                    sc.objs.push_back(std::move(o));
                }
            }
        }
    }

    int n        = static_cast<int>(sc.objs.size());
    int uniqSm   = -1;
    int uniqLg   = -1;
    for (int i = 0; i < n; ++i) {
        auto& a    = sc.objs[i];
        int larger = 0, smaller = 0, sShape = 0, sD8 = 0, sCol = 0;
        int bestDist = 1000000, bestJ = -1;
        bool touchUnique = true;
        int touchCol     = -1;
        int touchCnt     = 0;
        bool touchSame   = false;
        int bestContArea = 1000000, contCol = -1, contIdx = -1;
        int bestAlignDist = 1000000, alignCol = -1;
        int shapeTwin = -1, d8Twin = -1;
        for (int j = 0; j < n; ++j) {
            auto& b = sc.objs[j];
            larger += b.size > a.size;
            smaller += b.size < a.size;
            sShape += b.shapeHash == a.shapeHash;
            sD8 += b.d8Hash == a.d8Hash;
            sCol += b.color == a.color;
            if (i == j) {
                continue;
            }
            if (b.shapeHash == a.shapeHash) {
                shapeTwin = (shapeTwin == -1) ? j : -2;
            }
            if (b.d8Hash == a.d8Hash) {
                d8Twin = (d8Twin == -1) ? j : -2;
            }
            int dx = std::max({ 0, a.x0 - b.x1, b.x0 - a.x1 });
            int dy = std::max({ 0, a.y0 - b.y1, b.y0 - a.y1 });
            int d  = dx + dy;
            if (d < bestDist) {
                bestDist = d;
                bestJ    = j;
            }
            if (dx <= 1 && dy <= 1) {
                bool adj = false;
                for (auto& pa : a.pixels) {
                    for (int dir = 0; dir < 8 && !adj; ++dir) {
                        int nx = pa[0] + kDx[dir], ny = pa[1] + kDy[dir];
                        if (nx >= 0 && ny >= 0 && nx < sc.w && ny < sc.h && sc.owner[ny * sc.w + nx] == j) {
                            adj = true;
                        }
                    }
                    if (adj) {
                        break;
                    }
                }
                if (adj) {
                    ++touchCnt;
                    if (b.color == a.color) {
                        touchSame = true;
                    }
                    if (touchCol < 0) {
                        touchCol = b.color;
                    } else if (touchCol != b.color) {
                        touchUnique = false;
                    }
                }
            }
            if (b.x0 <= a.x0 && b.y0 <= a.y0 && b.x1 >= a.x1 && b.y1 >= a.y1 && (b.w > a.w || b.h > a.h)) {
                int area = b.w * b.h;
                if (area < bestContArea) {
                    bestContArea = area;
                    contCol      = b.color;
                    contIdx      = j;
                }
            }
            if (b.color != a.color && b.color != sc.bg && a.color != sc.bg) {
                bool rowOv = (a.y0 <= b.y1 && b.y0 <= a.y1);
                bool colOv = (a.x0 <= b.x1 && b.x0 <= a.x1);
                if (rowOv || colOv) {
                    if (d < bestAlignDist) {
                        bestAlignDist = d;
                        alignCol      = b.color;
                    }
                }
            }
        }
        if (mode == 5 && a.color == sc.bg && contCol < 0) {
            std::array<int, 10> wCnt {};
            int wOwner = -1;
            for (auto& pa : a.pixels) {
                for (int dir = 0; dir < 4; ++dir) {
                    int nx = pa[0] + kDx[dir], ny = pa[1] + kDy[dir];
                    if (nx >= 0 && ny >= 0 && nx < sc.w && ny < sc.h && g[ny][nx] != sc.bg) {
                        ++wCnt[g[ny][nx]];
                        int ow = sc.owner[ny * sc.w + nx];
                        if (ow >= 0) {
                            wOwner = (wOwner == -1 || wOwner == ow) ? ow : -2;
                        }
                    }
                }
            }
            int bestWc = 0;
            for (int c = 0; c < 10; ++c) {
                if (wCnt[c] > bestWc) {
                    bestWc  = wCnt[c];
                    contCol = c;
                }
            }
            if (wOwner >= 0) {
                contIdx = wOwner;
            }
        }
        a.rankDesc             = larger;
        a.rankAsc              = smaller;
        a.sameShape            = sShape;
        a.sameD8               = sD8;
        a.sameColor            = sCol;
        a.nearestIdx           = bestJ;
        a.nearestColor         = bestJ >= 0 ? sc.objs[bestJ].color : -1;
        a.touchingColor        = touchUnique ? touchCol : -1;
        a.touchingCount        = touchCnt;
        a.hasTouchingSameColor = touchSame;
        a.twinIdx              = (sShape == 2 && shapeTwin >= 0) ? shapeTwin : ((sD8 == 2 && d8Twin >= 0) ? d8Twin : -1);
        a.containerCol         = contCol;
        a.containerIdx         = contIdx;
        a.alignedColor         = alignCol;
        a.enclosedByHole       = (contIdx >= 0 && (sc.objs[contIdx].holes > 0 || (sc.objs[contIdx].x0 < a.x0 && sc.objs[contIdx].y0 < a.y0 && sc.objs[contIdx].x1 > a.x1 && sc.objs[contIdx].y1 > a.y1))) || (mode == 5 && a.color == sc.bg && contCol >= 0);
        if (mode != 5 || a.color != sc.bg) {
            if (smaller == 0) {
                uniqSm = (uniqSm == -1) ? i : -2;
            }
            if (larger == 0) {
                uniqLg = (uniqLg == -1) ? i : -2;
            }
        }
    }
    for (int i = 0; i < n; ++i) {
        if (sc.objs[i].containerIdx >= 0 && sc.objs[i].color != sc.bg) {
            int ci = sc.objs[i].containerIdx;
            if (sc.objs[ci].containedColor < 0) {
                sc.objs[ci].containedColor = sc.objs[i].color;
            } else if (sc.objs[ci].containedColor != sc.objs[i].color) {
                sc.objs[ci].containedColor = -2;
            }
        }
    }
    for (int i = 0; i < n; ++i) {
        if (sc.objs[i].containedColor < 0) {
            sc.objs[i].containedColor = -1;
        }
    }
    for (int i = 0; i < n; ++i) {
        auto& a = sc.objs[i];
        int rRow = 0, rCol = 0;
        int ax = a.x0 + a.x1, ay = a.y0 + a.y1;
        for (int j = 0; j < n; ++j) {
            if (i == j) {
                continue;
            }
            auto& b = sc.objs[j];
            if (a.y0 <= b.y1 && b.y0 <= a.y1) {
                int bx = b.x0 + b.x1;
                if (bx < ax || (bx == ax && (b.x0 < a.x0 || (b.x0 == a.x0 && b.y0 < a.y0)))) {
                    ++rRow;
                }
            }
            if (a.x0 <= b.x1 && b.x0 <= a.x1) {
                int by = b.y0 + b.y1;
                if (by < ay || (by == ay && (b.y0 < a.y0 || (b.y0 == a.y0 && b.x0 < a.x0)))) {
                    ++rCol;
                }
            }
        }
        a.orderInRow = rRow;
        a.orderInCol = rCol;
    }
    if (uniqSm >= 0) {
        sc.smallestColor = sc.objs[uniqSm].color;
    }
    if (uniqLg >= 0) {
        sc.largestColor = sc.objs[uniqLg].color;
    }
    std::vector<int> ordX(n), ordY(n);
    for (int i = 0; i < n; ++i) {
        ordX[i] = ordY[i] = i;
    }
    std::stable_sort(ordX.begin(), ordX.end(), [&](int a, int b) {
        int ax = sc.objs[a].x0 + sc.objs[a].x1, bx = sc.objs[b].x0 + sc.objs[b].x1;
        return ax != bx ? ax < bx : (sc.objs[a].y0 < sc.objs[b].y0);
    });
    std::stable_sort(ordY.begin(), ordY.end(), [&](int a, int b) {
        int ay = sc.objs[a].y0 + sc.objs[a].y1, by = sc.objs[b].y0 + sc.objs[b].y1;
        return ay != by ? ay < by : (sc.objs[a].x0 < sc.objs[b].x0);
    });
    for (int r = 0; r < n; ++r) {
        sc.objs[ordX[r]].orderX = r;
        sc.objs[ordY[r]].orderY = r;
    }
    return sc;
}

const char* kParseNames[] = { "parts4", "figs8", "multi8", "byColor", "bgRegions", "figGround" };
const char* kFeatNames[]  = {
    "color", "size", "w", "h", "holes", "hasHole", "colors", "isLargest", "isSmallest",
    "rankDesc", "rankAsc", "isRect", "isSquare", "isSym", "touchesEdge", "isLine",
    "sameShape", "sameD8", "sameColor", "uniqueShape", "uniqueColor", "hasContainer",
    "touchesOther", "smallestColor", "objectCount",
    "orderX", "orderY", "orderX mod 2", "orderX mod 3", "orderY mod 2", "orderY mod 3",
    "colorRank", "isMostColor", "isLeastColor", "orderInRow", "orderInCol",
    "hasUniqueTwin", "hasTouchingSameColor", "touchingCount", "enclosedByHole",
    "areaRatio", "isHoleObj", "extreme", "isSquareFrame"
};
constexpr int kNumFeats = 44;

int objFeat(const Scene& sc, const ObjCell& o, int f)
{
    switch (f) {
    case 0: return o.color;
    case 1: return std::min(o.size, 60);
    case 2: return o.w;
    case 3: return o.h;
    case 4: return std::min(o.holes, 10);
    case 5: return o.holes > 0 ? 1 : 0;
    case 6: return o.colors;
    case 7: return o.rankDesc == 0 ? 1 : 0;
    case 8: return o.rankAsc == 0 ? 1 : 0;
    case 9: return std::min(o.rankDesc, 15);
    case 10: return std::min(o.rankAsc, 15);
    case 11: return o.isRect ? 1 : 0;
    case 12: return o.isSquare ? 1 : 0;
    case 13: return o.isSym ? 1 : 0;
    case 14: return o.touchesEdge ? 1 : 0;
    case 15: return o.isLine ? 1 : 0;
    case 16: return std::min(o.sameShape, 15);
    case 17: return std::min(o.sameD8, 15);
    case 18: return std::min(o.sameColor, 15);
    case 19: return o.sameShape == 1 ? 1 : 0;
    case 20: return o.sameColor == 1 ? 1 : 0;
    case 21: return o.containerCol >= 0 ? 1 : 0;
    case 22: return o.touchingColor >= 0 ? 1 : 0;
    case 23: return sc.smallestColor >= 0 ? sc.smallestColor : 10;
    case 24: return std::min(static_cast<int>(sc.objs.size()), 30);
    case 25: return std::min(o.orderX, 30);
    case 26: return std::min(o.orderY, 30);
    case 27: return o.orderX % 2;
    case 28: return o.orderX % 3;
    case 29: return o.orderY % 2;
    case 30: return o.orderY % 3;
    case 31: return std::min(o.colorRank, 10);
    case 32: return o.color == sc.mostColor ? 1 : 0;
    case 33: return o.color == sc.leastColor ? 1 : 0;
    case 34: return std::min(o.orderInRow, 30);
    case 35: return std::min(o.orderInCol, 30);
    case 36: return (o.sameD8 == 2 || o.sameShape == 2) ? 1 : 0;
    case 37: return o.hasTouchingSameColor ? 1 : 0;
    case 38: return std::min(o.touchingCount, 15);
    case 39: return o.enclosedByHole ? 1 : 0;
    case 40: return o.size == o.w * o.h ? 2 : (o.size * 2 >= o.w * o.h ? 1 : 0);
    case 41: return o.color == sc.bg ? 1 : 0;
    case 42: return o.rankDesc == 0 ? 0 : (o.rankAsc == 0 ? 1 : 2);
    case 43: return o.isSquareFrame ? 1 : 0;
    }
    return 0;
}

struct ShiftAction
{
    int kind     = 0;
    int dx       = 0;
    int dy       = 0;
    int edgeMode = 0;
    int slot     = -1;
    int bias     = 0;
};

int objSlotVal(const Scene& sc, const ObjCell& o, int slot)
{
    switch (slot) {
    case 0: return o.w;
    case 1: return o.h;
    case 2: return o.size;
    case 3: return o.holes;
    case 4: return sc.totalColors;
    case 5: return static_cast<int>(sc.objs.size());
    case 6: return o.w / 2;
    case 7: return o.h / 2;
    case 8: return o.sameColor;
    case 9: return o.sameShape;
    }
    return 0;
}

int bounceCoord(int v, int lim)
{
    if (lim <= 1) {
        return 0;
    }
    int period = 2 * (lim - 1);
    int r      = ((v % period) + period) % period;
    return r < lim ? r : period - r;
}

int resolveColor(const Scene& sc, const ObjCell& o, int colAct, int origCol, bool isInterior4, bool isInterior8)
{
    if (colAct == 0) {
        return origCol;
    }
    if (colAct >= 1 && colAct <= 10) {
        return colAct - 1;
    }
    if (colAct == 11) {
        return o.nearestColor >= 0 ? o.nearestColor : origCol;
    }
    if (colAct == 12) {
        return o.touchingColor >= 0 ? o.touchingColor : origCol;
    }
    if (colAct == 13) {
        return o.containerCol >= 0 ? o.containerCol : origCol;
    }
    if (colAct == 14) {
        return sc.smallestColor >= 0 ? sc.smallestColor : origCol;
    }
    if (colAct == 15) {
        return sc.largestColor >= 0 ? sc.largestColor : origCol;
    }
    if (colAct == 16) {
        if (o.secondColor < 0) {
            return origCol;
        }
        return origCol == o.color ? o.secondColor : (origCol == o.secondColor ? o.color : origCol);
    }
    if (colAct == 17) {
        return o.containedColor >= 0 ? o.containedColor : origCol;
    }
    if (colAct == 18) {
        return o.alignedColor >= 0 ? o.alignedColor : origCol;
    }
    if (colAct == 19) {
        return isInterior4 && o.secondColor >= 0 ? o.secondColor : origCol;
    }
    if (colAct >= 20 && colAct <= 29) {
        return isInterior4 ? (colAct - 20) : origCol;
    }
    if (colAct == 30) {
        return isInterior8 && o.secondColor >= 0 ? o.secondColor : origCol;
    }
    if (colAct >= 31 && colAct <= 40) {
        return isInterior8 ? (colAct - 31) : origCol;
    }
    return origCol;
}

std::vector<std::array<int, 3>> transformBody(const Scene& sc, const ObjCell& o, int geo, const ShiftAction& pos, int colAct, const std::vector<char>* blocked)
{
    std::set<std::pair<int, int>> memberSet;
    for (auto& p : o.pixels) {
        memberSet.insert({ p[0], p[1] });
    }
    std::vector<std::array<int, 3>> base;
    base.reserve(o.pixels.size());
    for (auto& p : o.pixels) {
        bool inter4 = true;
        bool inter8 = true;
        for (int d = 0; d < 4 && inter4; ++d) {
            inter4 = memberSet.count({ p[0] + kDx[d], p[1] + kDy[d] }) > 0;
        }
        inter8 = inter4;
        for (int d = 4; d < 8 && inter8; ++d) {
            inter8 = memberSet.count({ p[0] + kDx[d], p[1] + kDy[d] }) > 0;
        }
        int newC       = resolveColor(sc, o, colAct, p[2], inter4, inter8);
        auto [tx, ty]  = d8Coord(p[0] - o.x0, p[1] - o.y0, o.w, o.h, geo);
        int ox         = o.x0 + tx;
        int oy         = o.y0 + ty;
        if (geo >= 4 && o.w != o.h) {
            int cx = (o.x0 + o.x1) / 2, cy = (o.y0 + o.y1) / 2;
            ox = cx - o.h / 2 + tx;
            oy = cy - o.w / 2 + ty;
        }
        base.push_back({ ox, oy, newC });
    }

    int sdx = 0, sdy = 0;
    if (pos.kind == 1) {
        sdx = pos.dx;
        sdy = pos.dy;
    } else if (pos.kind == 2) {
        sdx = pos.dx * o.w;
        sdy = pos.dy * o.h;
    } else if (pos.kind == 3) {
        int dir = pos.dx;
        while (true) {
            int nx = sdx + kDx[dir], ny = sdy + kDy[dir];
            bool ok = true;
            for (auto& p : base) {
                int px = p[0] + nx, py = p[1] + ny;
                if (px < 0 || py < 0 || px >= sc.w || py >= sc.h || (blocked && (*blocked)[py * sc.w + px])) {
                    ok = false;
                    break;
                }
            }
            if (!ok) {
                break;
            }
            sdx = nx;
            sdy = ny;
        }
    } else if (pos.kind == 4 && o.nearestIdx >= 0) {
        auto& nb = sc.objs[o.nearestIdx];
        int vx   = (nb.x0 + nb.x1) - (o.x0 + o.x1);
        int vy   = (nb.y0 + nb.y1) - (o.y0 + o.y1);
        int dir  = (std::abs(vx) >= std::abs(vy)) ? (vx > 0 ? 1 : 0) : (vy > 0 ? 3 : 2);
        while (true) {
            int nx = sdx + kDx[dir], ny = sdy + kDy[dir];
            bool ok = true;
            for (auto& p : base) {
                int px = p[0] + nx, py = p[1] + ny;
                if (px < 0 || py < 0 || px >= sc.w || py >= sc.h || (blocked && (*blocked)[py * sc.w + px])) {
                    ok = false;
                    break;
                }
            }
            if (!ok) {
                break;
            }
            sdx = nx;
            sdy = ny;
        }
    } else if (pos.kind == 5) {
        int dir = pos.dx;
        if (dir == 0) sdx = -o.x0;
        if (dir == 1) sdx = sc.w - 1 - o.x1;
        if (dir == 2) sdy = -o.y0;
        if (dir == 3) sdy = sc.h - 1 - o.y1;
    } else if (pos.kind == 6 && o.twinIdx >= 0) {
        auto& tw = sc.objs[o.twinIdx];
        sdx      = tw.x0 - o.x0;
        sdy      = tw.y0 - o.y0;
    } else if (pos.kind == 7 && o.containerIdx >= 0) {
        auto& ct = sc.objs[o.containerIdx];
        if (pos.dx == 0) {
            sdx = (ct.x0 + ct.x1 - o.x0 - o.x1) / 2;
            sdy = (ct.y0 + ct.y1 - o.y0 - o.y1) / 2;
        } else {
            sdx = (ct.x0 + 1) - o.x0;
            sdy = (ct.y0 + 1) - o.y0;
        }
    } else if (pos.kind == 8 && pos.slot >= 0) {
        int dist = std::max(0, objSlotVal(sc, o, pos.slot) + pos.bias);
        sdx      = pos.dx * dist;
        sdy      = pos.dy * dist;
    }

    for (auto& p : base) {
        int nx = p[0] + sdx;
        int ny = p[1] + sdy;
        if (pos.edgeMode == 1) {
            nx = ((nx % sc.w) + sc.w) % sc.w;
            ny = ((ny % sc.h) + sc.h) % sc.h;
        } else if (pos.edgeMode == 2) {
            nx = bounceCoord(nx, sc.w);
            ny = bounceCoord(ny, sc.h);
        } else if (nx < 0 || ny < 0 || nx >= sc.w || ny >= sc.h) {
            return {};
        }
        p[0] = nx;
        p[1] = ny;
    }
    return base;
}

std::vector<std::array<int, 3>> computeAddition(const Scene& sc, int objIdx, int addAct)
{
    std::vector<std::array<int, 3>> out;
    if (addAct == 0) {
        return out;
    }
    const ObjCell& o = sc.objs[objIdx];
    auto addBg = [&](int x, int y, int col) {
        if (x >= 0 && y >= 0 && x < sc.w && y < sc.h && sc.g[y][x] == sc.bg) {
            out.push_back({ x, y, col });
        }
    };
    if (addAct >= 1 && addAct <= 10) {
        int col = addAct - 1;
        for (auto& p : o.pixels) {
            for (int d = 0; d < 4; ++d) {
                addBg(p[0] + kDx[d], p[1] + kDy[d], col);
            }
        }
    } else if (addAct >= 11 && addAct <= 20) {
        int col = addAct - 11;
        for (auto& p : o.pixels) {
            for (int d = 0; d < 8; ++d) {
                addBg(p[0] + kDx[d], p[1] + kDy[d], col);
            }
        }
    } else if (addAct >= 21 && addAct <= 30) {
        int col = addAct - 21;
        for (auto& p : o.pixels) {
            for (int d = 4; d < 8; ++d) {
                addBg(p[0] + kDx[d], p[1] + kDy[d], col);
            }
        }
    } else if (addAct >= 31 && addAct <= 41) {
        int col = (addAct == 41) ? o.color : (addAct - 31);
        for (auto [hx, hy] : o.holePixels) {
            if (sc.g[hy][hx] == sc.bg) {
                out.push_back({ hx, hy, col });
            }
        }
    } else if (addAct >= 42 && addAct <= 51) {
        int col = addAct - 42;
        for (int y = o.y0; y <= o.y1; ++y) {
            for (int x = o.x0; x <= o.x1; ++x) {
                addBg(x, y, col);
            }
        }
    } else if (addAct >= 52 && addAct <= 59) {
        int d = addAct - 52;
        for (auto& p : o.pixels) {
            for (int x = p[0] + kDx[d], y = p[1] + kDy[d]; x >= 0 && y >= 0 && x < sc.w && y < sc.h; x += kDx[d], y += kDy[d]) {
                if (sc.g[y][x] != sc.bg) {
                    break;
                }
                out.push_back({ x, y, o.color });
            }
        }
    } else if (addAct >= 60 && addAct <= 70) {
        int col = (addAct == 60) ? o.color : (addAct - 61);
        for (auto& p : o.pixels) {
            for (int d = 0; d < 4; ++d) {
                std::vector<std::pair<int, int>> seg;
                bool hitSame = false;
                for (int x = p[0] + kDx[d], y = p[1] + kDy[d]; x >= 0 && y >= 0 && x < sc.w && y < sc.h; x += kDx[d], y += kDy[d]) {
                    int ow = sc.owner[y * sc.w + x];
                    if (ow == objIdx) {
                        seg.clear();
                        break;
                    }
                    if (sc.g[y][x] != sc.bg) {
                        hitSame = (ow >= 0 && sc.objs[ow].color == o.color);
                        break;
                    }
                    seg.push_back({ x, y });
                }
                if (hitSame) {
                    for (auto [sx, sy] : seg) {
                        out.push_back({ sx, sy, col });
                    }
                }
            }
        }
    } else if (addAct >= 71 && addAct <= 74) {
        int d  = 4 + (addAct - 71);
        int cx = (kDx[d] < 0) ? o.x0 : o.x1;
        int cy = (kDy[d] < 0) ? o.y0 : o.y1;
        if (sc.owner[cy * sc.w + cx] == objIdx) {
            for (int x = cx + kDx[d], y = cy + kDy[d]; x >= 0 && y >= 0 && x < sc.w && y < sc.h; x += kDx[d], y += kDy[d]) {
                if (sc.g[y][x] != sc.bg) {
                    break;
                }
                out.push_back({ x, y, o.color });
            }
        }
    } else if (addAct >= 75 && addAct <= 82) {
        int d   = (addAct - 75) % 4;
        int pad = (addAct >= 79) ? 1 : 0;
        int sx  = kDx[d] * (o.w + pad);
        int sy  = kDy[d] * (o.h + pad);
        for (auto& p : o.pixels) {
            addBg(p[0] + sx, p[1] + sy, p[2]);
        }
    } else if (addAct >= 83 && addAct <= 92) {
        int col = addAct - 83;
        std::set<std::pair<int, int>> holeSet(o.holePixels.begin(), o.holePixels.end());
        for (auto& p : o.pixels) {
            for (int d = 0; d < 4; ++d) {
                int nx = p[0] + kDx[d], ny = p[1] + kDy[d];
                if (!holeSet.count({ nx, ny })) {
                    addBg(nx, ny, col);
                }
            }
        }
    }
    return out;
}

struct PropTable
{
    int f1        = -1;
    int f2        = -1;
    int v1        = 0;
    int v2        = 0;
    int sepKind   = 0;
    int fallback  = -1;
    int totalGain = 0;
    std::map<int, int> table;
    double cost = 0;
};

int propKey(const Scene& sc, const ObjCell& o, int f1, int f2)
{
    if (f1 < 0) {
        return 0;
    }
    int v1 = objFeat(sc, o, f1);
    if (f2 < 0) {
        return v1;
    }
    return v1 * 64 + objFeat(sc, o, f2);
}

double featPenalty(int f)
{
    if (f < 0) {
        return 0.0;
    }
    if (f == 31) {
        return 0.25;
    }
    if ((f >= 25 && f <= 30) || f == 34 || f == 35) {
        return 0.22;
    }
    if (f == 2 || f == 3) {
        return 0.14;
    }
    if (f == 1 || f == 9 || f == 10 || (f >= 16 && f <= 18) || f == 23 || f == 24 || f == 38) {
        return 0.06;
    }
    return 0.0;
}

double valPenalty(int f, int v)
{
    if (f < 0 || f == 0 || f == 23 || v <= 4) {
        return 0.0;
    }
    return 0.35 + 0.08 * static_cast<double>(v - 4);
}

int evalPropKey(const Scene& sc, const ObjCell& o, const PropTable& pt)
{
    if (pt.sepKind == 1) {
        return objFeat(sc, o, pt.f1) == pt.v1 ? 1 : 0;
    }
    if (pt.sepKind == 2) {
        return objFeat(sc, o, pt.f1) != pt.v1 ? 1 : 0;
    }
    if (pt.sepKind == 3) {
        return (objFeat(sc, o, pt.f1) == pt.v1 && objFeat(sc, o, pt.f2) == pt.v2) ? 1 : 0;
    }
    if (pt.sepKind == 4) {
        return (objFeat(sc, o, pt.f1) == pt.v1 && objFeat(sc, o, pt.f2) != pt.v2) ? 1 : 0;
    }
    return propKey(sc, o, pt.f1, pt.f2);
}

struct ObjBitSet
{
    std::array<uint64_t, 4> w {};

    void set(int i) { w[i >> 6] |= (uint64_t(1) << (i & 63)); }
    bool test(int i) const { return ((w[i >> 6] >> (i & 63)) & 1ULL) != 0; }
    bool any() const { return (w[0] | w[1] | w[2] | w[3]) != 0; }
    bool eq(const ObjBitSet& o) const { return w == o.w; }
    bool subsetOf(const ObjBitSet& o) const
    {
        return ((w[0] & ~o.w[0]) | (w[1] & ~o.w[1]) | (w[2] & ~o.w[2]) | (w[3] & ~o.w[3])) == 0;
    }
    ObjBitSet andWith(const ObjBitSet& o) const
    {
        return { { w[0] & o.w[0], w[1] & o.w[1], w[2] & o.w[2], w[3] & o.w[3] } };
    }
    ObjBitSet andNot(const ObjBitSet& o) const
    {
        return { { w[0] & ~o.w[0], w[1] & ~o.w[1], w[2] & ~o.w[2], w[3] & ~o.w[3] } };
    }
    int firstBit() const
    {
        for (int k = 0; k < 4; ++k) {
            if (w[k]) {
                return k * 64 + std::countr_zero(w[k]);
            }
        }
        return -1;
    }
};

std::vector<PropTable> learnPropTables(const std::vector<Scene>& scenes, const std::vector<std::vector<std::vector<int>>>& allowed, int defaultVal, bool isAddition, const std::vector<Grid>& outs)
{
    std::vector<PropTable> tables;
    size_t nPairs = scenes.size();

    struct FlatObj
    {
        size_t pi;
        size_t oi;
        uint32_t pairBit;
        std::array<int, kNumFeats> feats;
    };
    std::vector<FlatObj> flat;
    for (size_t pi = 0; pi < nPairs; ++pi) {
        auto& sc       = scenes[pi];
        uint32_t pBit  = uint32_t(1) << std::min<size_t>(pi, 31);
        for (size_t oi = 0; oi < sc.objs.size(); ++oi) {
            if (allowed[pi][oi].empty()) {
                continue;
            }
            FlatObj fo { pi, oi, pBit, {} };
            for (int f = 0; f < kNumFeats; ++f) {
                fo.feats[f] = objFeat(sc, sc.objs[oi], f);
            }
            flat.push_back(fo);
        }
    }
    int M = static_cast<int>(flat.size());
    if (M == 0) {
        return tables;
    }

    std::vector<int> activeFeats;
    for (int f = 0; f < kNumFeats; ++f) {
        int v0   = flat[0].feats[f];
        bool var = false;
        for (int m = 1; m < M; ++m) {
            if (flat[m].feats[f] != v0) {
                var = true;
                break;
            }
        }
        if (var) {
            activeFeats.push_back(f);
        }
    }

    auto flatKey = [&](int m, int f1, int f2) -> int {
        if (f1 < 0) {
            return 0;
        }
        int v1 = flat[m].feats[f1];
        return (f2 < 0) ? v1 : (v1 * 64 + flat[m].feats[f2]);
    };

    auto tryKey = [&](int f1, int f2) {
        std::map<int, std::vector<int>> inter;
        std::map<int, uint32_t> pairMask;
        for (int m = 0; m < M; ++m) {
            auto& al = allowed[flat[m].pi][flat[m].oi];
            int k    = flatKey(m, f1, f2);
            pairMask[k] |= flat[m].pairBit;
            auto it = inter.find(k);
            if (it == inter.end()) {
                inter[k] = al;
            } else {
                std::vector<int> nxt;
                std::set_intersection(it->second.begin(), it->second.end(), al.begin(), al.end(), std::back_inserter(nxt));
                if (nxt.empty()) {
                    return;
                }
                it->second = std::move(nxt);
            }
        }
        if (inter.empty()) {
            return;
        }
        PropTable pt { f1, f2, 0, 0, 0, -1, 0, {}, 0.0 };
        std::map<int, int> valCounts;
        int singlePairs = 0;
        bool nonDefault = false;
        for (auto& [k, choices] : inter) {
            int chosen   = (std::find(choices.begin(), choices.end(), defaultVal) != choices.end()) ? defaultVal : choices.front();
            int bestGain = 0;
            if (isAddition && choices.size() > 1) {
                bestGain = -1;
                for (int cand : choices) {
                    if (cand == 0) {
                        continue;
                    }
                    int gain = 0;
                    for (int m = 0; m < M; ++m) {
                        if (flatKey(m, f1, f2) == k) {
                            for (auto& ap : computeAddition(scenes[flat[m].pi], static_cast<int>(flat[m].oi), cand)) {
                                gain += (outs[flat[m].pi][ap[1]][ap[0]] == ap[2] && scenes[flat[m].pi].g[ap[1]][ap[0]] != ap[2]);
                            }
                        }
                    }
                    if (gain > bestGain) {
                        bestGain = gain;
                        chosen   = cand;
                    }
                }
            } else if (isAddition && chosen != 0) {
                for (int m = 0; m < M; ++m) {
                    if (flatKey(m, f1, f2) == k) {
                        for (auto& ap : computeAddition(scenes[flat[m].pi], static_cast<int>(flat[m].oi), chosen)) {
                            bestGain += (outs[flat[m].pi][ap[1]][ap[0]] == ap[2] && scenes[flat[m].pi].g[ap[1]][ap[0]] != ap[2]);
                        }
                    }
                }
            }
            pt.totalGain += std::max(0, bestGain);
            pt.table[k] = chosen;
            ++valCounts[chosen];
            if (chosen != defaultVal) {
                nonDefault = true;
                if (nPairs > 1 && std::popcount(pairMask[k]) < 2) {
                    ++singlePairs;
                }
            }
        }
        if ((f1 >= 0) && !nonDefault) {
            return;
        }
        if (singlePairs > 1) {
            return;
        }
        int bestFb = defaultVal, bestCnt = 0;
        for (auto& [v, cnt] : valCounts) {
            if (cnt > bestCnt) {
                bestCnt = cnt;
                bestFb  = v;
            }
        }
        pt.fallback = bestFb;
        int nFeats  = (f1 >= 0) + (f2 >= 0);
        double vPen = 0.0;
        for (auto& [k, v] : pt.table) {
            if (v != defaultVal) {
                if (f2 < 0) {
                    vPen += valPenalty(f1, k);
                } else {
                    vPen += valPenalty(f1, k / 64) + valPenalty(f2, k % 64);
                }
            }
        }
        pt.cost     = (nonDefault ? 0.35 : 0.0) + 0.55 * nFeats + 0.08 * static_cast<double>(pt.table.size()) + 0.9 * singlePairs + featPenalty(f1) + featPenalty(f2) + vPen;
        tables.push_back(std::move(pt));
    };

    bool anyMustPos = false;
    for (int m = 0; m < M; ++m) {
        auto& al = allowed[flat[m].pi][flat[m].oi];
        if (!std::binary_search(al.begin(), al.end(), defaultVal)) {
            anyMustPos = true;
            break;
        }
    }

    tryKey(-1, -1);
    if (isAddition || anyMustPos) {
        for (int f1 : activeFeats) {
            tryKey(f1, -1);
        }
    }

    if (M <= 256 && !activeFeats.empty()) {
        ObjBitSet allMask;
        ObjBitSet mustPos;
        std::vector<int> commonActs;
        bool hasCommon = false;
        for (int m = 0; m < M; ++m) {
            allMask.set(m);
            auto& al = allowed[flat[m].pi][flat[m].oi];
            if (!std::binary_search(al.begin(), al.end(), defaultVal)) {
                mustPos.set(m);
                if (!hasCommon) {
                    commonActs = al;
                    hasCommon  = true;
                } else {
                    std::vector<int> nxt;
                    std::set_intersection(commonActs.begin(), commonActs.end(), al.begin(), al.end(), std::back_inserter(nxt));
                    commonActs = std::move(nxt);
                }
            }
        }

        std::vector<int> candActs;
        std::map<int, std::vector<int>> addGains;
        if (mustPos.any()) {
            for (int a : commonActs) {
                if (a != defaultVal) {
                    candActs.push_back(a);
                }
            }
        } else if (isAddition) {
            std::map<int, int> totGain;
            for (int m = 0; m < M; ++m) {
                for (int a : allowed[flat[m].pi][flat[m].oi]) {
                    if (a == 0) {
                        continue;
                    }
                    int g = 0;
                    for (auto& ap : computeAddition(scenes[flat[m].pi], static_cast<int>(flat[m].oi), a)) {
                        g += (outs[flat[m].pi][ap[1]][ap[0]] == ap[2] && scenes[flat[m].pi].g[ap[1]][ap[0]] != ap[2]);
                    }
                    if (g > 0) {
                        auto& vec = addGains[a];
                        if (vec.empty()) {
                            vec.assign(M, 0);
                        }
                        vec[m] = g;
                        totGain[a] += g;
                    }
                }
            }
            std::vector<std::pair<int, int>> ranked;
            for (auto& [a, g] : totGain) {
                ranked.push_back({ g, a });
            }
            std::stable_sort(ranked.begin(), ranked.end(), [](auto& a, auto& b) { return a.first > b.first; });
            for (size_t i = 0; i < ranked.size() && i < 8; ++i) {
                candActs.push_back(ranked[i].second);
            }
        }

        if (!candActs.empty()) {
            struct ValAtom
            {
                int f;
                int v;
                ObjBitSet mask;
            };
            std::array<std::vector<std::pair<int, ObjBitSet>>, kNumFeats> valMasks;
            for (int f : activeFeats) {
                auto& vm = valMasks[f];
                for (int m = 0; m < M; ++m) {
                    int v     = flat[m].feats[f];
                    bool hit  = false;
                    for (auto& [ev, em] : vm) {
                        if (ev == v) {
                            em.set(m);
                            hit = true;
                            break;
                        }
                    }
                    if (!hit) {
                        ObjBitSet bs;
                        bs.set(m);
                        vm.push_back({ v, bs });
                    }
                }
            }

            auto findMask = [&](int f, int v) -> const ObjBitSet* {
                for (auto& [ev, em] : valMasks[f]) {
                    if (ev == v) {
                        return &em;
                    }
                }
                return nullptr;
            };

            for (int act : candActs) {
                ObjBitSet canPos;
                for (int m = 0; m < M; ++m) {
                    auto& al = allowed[flat[m].pi][flat[m].oi];
                    if (std::binary_search(al.begin(), al.end(), act)) {
                        canPos.set(m);
                    }
                }
                ObjBitSet mustNeg = allMask.andNot(canPos);
                if (!canPos.any() || !mustNeg.any()) {
                    continue;
                }

                std::map<std::array<uint64_t, 4>, int> selCount;
                int bestAddGain = 0;
                auto emitSep    = [&](int sepKind, int f1, int v1, int f2, int v2, const ObjBitSet& sel) {
                    if (!sel.any() || sel.eq(allMask)) {
                        return;
                    }
                    if (selCount[sel.w] >= 2) {
                        return;
                    }
                    uint32_t hitPairs = 0;
                    int gain          = 0;
                    const auto* gVec  = isAddition ? &addGains[act] : nullptr;
                    for (int m = 0; m < M; ++m) {
                        if (sel.test(m)) {
                            hitPairs |= flat[m].pairBit;
                            if (gVec && !gVec->empty()) {
                                gain += (*gVec)[m];
                            }
                        }
                    }
                    if (isAddition && gain <= 0) {
                        return;
                    }
                    int singlePairs = (nPairs > 1 && std::popcount(hitPairs) < 2) ? 1 : 0;
                    if (sepKind >= 3 && singlePairs > 0) {
                        return;
                    }
                    PropTable pt { f1, f2, v1, v2, sepKind, defaultVal, gain, { { 0, defaultVal }, { 1, act } }, 0.0 };
                    int nFeats = (sepKind >= 3) ? 2 : 1;
                    pt.cost    = 0.35 + 0.55 * nFeats + 0.08 * 2 + (sepKind == 2 || sepKind == 4 ? 0.05 : 0.0) + 0.9 * singlePairs + featPenalty(f1) + featPenalty(f2) + valPenalty(f1, v1) + valPenalty(f2, v2);
                    ++selCount[sel.w];
                    if (gain > bestAddGain) {
                        bestAddGain = gain;
                    }
                    tables.push_back(std::move(pt));
                };

                if (mustPos.any()) {
                    int firstPos = mustPos.firstBit();
                    int firstNeg = mustNeg.firstBit();
                    std::vector<ValAtom> superAtoms;
                    std::vector<ValAtom> negSuperAtoms;
                    for (int f : activeFeats) {
                        int v              = flat[firstPos].feats[f];
                        const ObjBitSet* m = findMask(f, v);
                        if (m && mustPos.subsetOf(*m)) {
                            if (m->subsetOf(canPos)) {
                                if (valMasks[f].size() > 2) {
                                    emitSep(1, f, v, -1, 0, *m);
                                }
                            } else {
                                superAtoms.push_back({ f, v, *m });
                            }
                        }
                        int vn              = flat[firstNeg].feats[f];
                        const ObjBitSet* mn = findMask(f, vn);
                        if (mn && valMasks[f].size() > 2) {
                            ObjBitSet sel = allMask.andNot(*mn);
                            if (mustPos.subsetOf(sel)) {
                                if (sel.subsetOf(canPos)) {
                                    emitSep(2, f, vn, -1, 0, sel);
                                } else {
                                    negSuperAtoms.push_back({ f, vn, sel });
                                }
                            }
                        }
                    }
                    for (size_t i = 0; i < superAtoms.size(); ++i) {
                        for (size_t j = i + 1; j < superAtoms.size(); ++j) {
                            ObjBitSet sel = superAtoms[i].mask.andWith(superAtoms[j].mask);
                            if (sel.subsetOf(canPos)) {
                                emitSep(3, superAtoms[i].f, superAtoms[i].v, superAtoms[j].f, superAtoms[j].v, sel);
                            }
                        }
                        for (size_t j = 0; j < negSuperAtoms.size(); ++j) {
                            if (superAtoms[i].f == negSuperAtoms[j].f) {
                                continue;
                            }
                            ObjBitSet sel = superAtoms[i].mask.andWith(negSuperAtoms[j].mask);
                            if (sel.subsetOf(canPos)) {
                                emitSep(4, superAtoms[i].f, superAtoms[i].v, negSuperAtoms[j].f, negSuperAtoms[j].v, sel);
                            }
                        }
                    }
                } else if (isAddition) {
                    const auto& gVec = addGains[act];
                    int maxPossGain  = 0;
                    for (int g : gVec) {
                        maxPossGain += g;
                    }
                    std::vector<std::pair<int, ValAtom>> candAtoms;
                    for (int f : activeFeats) {
                        for (auto& [v, mask] : valMasks[f]) {
                            ObjBitSet ov = mask.andWith(canPos);
                            if (!ov.any()) {
                                continue;
                            }
                            if (mask.subsetOf(canPos)) {
                                if (valMasks[f].size() > 2) {
                                    emitSep(1, f, v, -1, 0, mask);
                                }
                            } else {
                                int g = 0;
                                for (int m = 0; m < M; ++m) {
                                    if (ov.test(m)) {
                                        g += gVec[m];
                                    }
                                }
                                if (g > 0) {
                                    candAtoms.push_back({ g, { f, v, mask } });
                                }
                            }
                            if (valMasks[f].size() > 2) {
                                ObjBitSet negSel = allMask.andNot(mask);
                                if (negSel.subsetOf(canPos)) {
                                    emitSep(2, f, v, -1, 0, negSel);
                                }
                            }
                        }
                    }
                    if (bestAddGain < maxPossGain && candAtoms.size() >= 2) {
                        std::stable_sort(candAtoms.begin(), candAtoms.end(), [](auto& a, auto& b) { return a.first > b.first; });
                        if (candAtoms.size() > 32) {
                            candAtoms.resize(32);
                        }
                        for (size_t i = 0; i < candAtoms.size(); ++i) {
                            for (size_t j = i + 1; j < candAtoms.size(); ++j) {
                                if (candAtoms[i].second.f == candAtoms[j].second.f) {
                                    continue;
                                }
                                ObjBitSet sel = candAtoms[i].second.mask.andWith(candAtoms[j].second.mask);
                                if (sel.any() && sel.subsetOf(canPos)) {
                                    emitSep(3, candAtoms[i].second.f, candAtoms[i].second.v, candAtoms[j].second.f, candAtoms[j].second.v, sel);
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    if ((isAddition || anyMustPos) && tables.size() < 4) {
        for (size_t i = 0; i < activeFeats.size(); ++i) {
            for (size_t j = i + 1; j < activeFeats.size(); ++j) {
                tryKey(activeFeats[i], activeFeats[j]);
            }
        }
    }
    std::stable_sort(tables.begin(), tables.end(), [isAddition](const PropTable& a, const PropTable& b) {
        if (isAddition && a.totalGain != b.totalGain) {
            if (a.totalGain == 0 || b.totalGain == 0) {
                return a.totalGain > b.totalGain;
            }
            return a.totalGain > b.totalGain;
        }
        return a.cost < b.cost;
    });
    if (isAddition && tables.size() > 5) {
        PropTable zeroTab;
        bool hasZero = false;
        for (auto& t : tables) {
            if (t.totalGain == 0) {
                zeroTab = t;
                hasZero = true;
                break;
            }
        }
        tables.resize(5);
        if (hasZero && std::none_of(tables.begin(), tables.end(), [](const PropTable& t) { return t.totalGain == 0; })) {
            tables.back() = std::move(zeroTab);
        }
    } else if (tables.size() > 5) {
        tables.resize(5);
    }
    return tables;
}

struct ZPolicy
{
    int mode         = 0;
    bool bodiesFirst = false;
    std::array<int, 10> colorOrder { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9 };
};

std::optional<Grid> renderFate(const Scene& sc, const std::vector<ShiftAction>& shifts, const std::array<PropTable, 5>& tabs, const ZPolicy& zp, const TableLoop* cellExec, bool allowFallback, bool* usedFb)
{
    int n = static_cast<int>(sc.objs.size());
    std::array<std::vector<int>, 5> acts;
    for (int p = 0; p < 5; ++p) {
        acts[p].assign(n, 0);
        std::set<int> keys;
        for (int i = 0; i < n; ++i) {
            keys.insert(evalPropKey(sc, sc.objs[i], tabs[p]));
        }
        std::map<int, int> resolved;
        if (cellExec) {
            resolved = (*cellExec)(tabs[p].table, keys);
        } else {
            for (int k : keys) {
                auto it = tabs[p].table.find(k);
                if (it != tabs[p].table.end()) {
                    resolved[k] = it->second;
                }
            }
        }
        for (int i = 0; i < n; ++i) {
            int k   = evalPropKey(sc, sc.objs[i], tabs[p]);
            auto it = resolved.find(k);
            if (it != resolved.end()) {
                acts[p][i] = it->second;
            } else if (allowFallback && tabs[p].fallback >= 0) {
                acts[p][i] = tabs[p].fallback;
                if (usedFb) {
                    *usedFb = true;
                }
            } else {
                return {};
            }
        }
    }

    Grid canvas = sc.g;
    for (auto& o : sc.objs) {
        for (auto& px : o.pixels) {
            canvas[px[1]][px[0]] = sc.bg;
        }
    }

    std::vector<char> stationary(sc.w * sc.h, 0);
    std::vector<char> isMoving(n, 0);
    for (int i = 0; i < n; ++i) {
        if (sc.objs[i].color != sc.bg && acts[0][i] == 0 && shifts[acts[2][i]].kind == 0 && acts[1][i] == 0) {
            for (auto& px : sc.objs[i].pixels) {
                stationary[px[1] * sc.w + px[0]] = 1;
            }
        } else if (acts[0][i] == 0) {
            isMoving[i] = 1;
        }
    }

    std::array<int, 10> colRankOrder = zp.colorOrder;
    if (zp.mode == 7 && cellExec) {
        std::map<int, int> tbl;
        std::set<int> q;
        for (int c = 0; c < 10; ++c) {
            tbl[c] = zp.colorOrder[c];
            q.insert(c);
        }
        auto res = (*cellExec)(tbl, q);
        for (int c = 0; c < 10; ++c) {
            auto it = res.find(c);
            if (it != res.end()) {
                colRankOrder[c] = it->second;
            }
        }
    }

    std::vector<int> order(n);
    for (int i = 0; i < n; ++i) {
        order[i] = i;
    }
    if (zp.mode == 0) {
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return sc.objs[a].size > sc.objs[b].size; });
    } else if (zp.mode == 1) {
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return sc.objs[a].size < sc.objs[b].size; });
    } else if (zp.mode == 3) {
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return isMoving[a] < isMoving[b]; });
    } else if (zp.mode == 4) {
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return isMoving[a] > isMoving[b]; });
    } else if (zp.mode == 5) {
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return sc.objs[a].colorRank < sc.objs[b].colorRank; });
    } else if (zp.mode == 6) {
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return sc.objs[a].colorRank > sc.objs[b].colorRank; });
    } else if (zp.mode == 7) {
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return colRankOrder[sc.objs[a].color] < colRankOrder[sc.objs[b].color]; });
    }

    auto paintAdditions = [&]() {
        for (int i : order) {
            if (acts[4][i] != 0) {
                for (auto& px : computeAddition(sc, i, acts[4][i])) {
                    canvas[px[1]][px[0]] = px[2];
                }
            }
        }
    };
    auto paintBodies = [&]() -> bool {
        for (int i : order) {
            if (acts[0][i] == 1) {
                continue;
            }
            if (sc.objs[i].color == sc.bg && acts[1][i] == 0 && shifts[acts[2][i]].kind == 0 && acts[3][i] == 0) {
                continue;
            }
            std::vector<char> blk = stationary;
            for (auto& px : sc.objs[i].pixels) {
                blk[px[1] * sc.w + px[0]] = 0;
            }
            auto body = transformBody(sc, sc.objs[i], acts[1][i], shifts[acts[2][i]], acts[3][i], &blk);
            if (body.empty() && !sc.objs[i].pixels.empty()) {
                return false;
            }
            for (auto& px : body) {
                canvas[px[1]][px[0]] = px[2];
            }
        }
        return true;
    };

    if (zp.bodiesFirst) {
        if (!paintBodies()) {
            return {};
        }
        paintAdditions();
    } else {
        paintAdditions();
        if (!paintBodies()) {
            return {};
        }
    }
    return canvas;
}

bool inferCollisionZOrder(const std::vector<Scene>& scenes, const std::vector<Grid>& outs, const std::vector<ShiftAction>& shifts, const std::array<PropTable, 5>& tabs, bool& hasOverlap, std::array<int, 10>& colorOrder)
{
    hasOverlap = false;
    std::array<std::array<bool, 10>, 10> prec {};
    bool hasEdge = false;
    for (size_t pi = 0; pi < scenes.size(); ++pi) {
        const auto& sc = scenes[pi];
        const auto& tgt = outs[pi];
        int n = static_cast<int>(sc.objs.size());
        std::array<std::vector<int>, 5> acts;
        for (int p = 0; p < 5; ++p) {
            acts[p].assign(n, 0);
            for (int i = 0; i < n; ++i) {
                int k = evalPropKey(sc, sc.objs[i], tabs[p]);
                auto it = tabs[p].table.find(k);
                if (it == tabs[p].table.end()) {
                    return false;
                }
                acts[p][i] = it->second;
            }
        }
        std::vector<char> stationary(sc.w * sc.h, 0);
        for (int i = 0; i < n; ++i) {
            if (sc.objs[i].color != sc.bg && acts[0][i] == 0 && shifts[acts[2][i]].kind == 0 && acts[1][i] == 0) {
                for (auto& px : sc.objs[i].pixels) {
                    stationary[px[1] * sc.w + px[0]] = 1;
                }
            }
        }
        std::vector<int> firstCol(sc.w * sc.h, -1);
        std::vector<int> firstObj(sc.w * sc.h, -1);
        for (int i = 0; i < n; ++i) {
            if (acts[0][i] == 1) {
                continue;
            }
            if (sc.objs[i].color == sc.bg && acts[1][i] == 0 && shifts[acts[2][i]].kind == 0 && acts[3][i] == 0) {
                continue;
            }
            std::vector<char> blk = stationary;
            for (auto& px : sc.objs[i].pixels) {
                blk[px[1] * sc.w + px[0]] = 0;
            }
            auto body = transformBody(sc, sc.objs[i], acts[1][i], shifts[acts[2][i]], acts[3][i], &blk);
            for (auto& px : body) {
                int idx = px[1] * sc.w + px[0];
                if (firstObj[idx] >= 0 && firstObj[idx] != i && firstCol[idx] != px[2]) {
                    hasOverlap = true;
                    int c1 = firstCol[idx];
                    int c2 = px[2];
                    int tc = tgt[px[1]][px[0]];
                    int oc1 = sc.objs[firstObj[idx]].color;
                    int oc2 = sc.objs[i].color;
                    if (oc1 != oc2) {
                        if (tc == c1 && tc != c2) {
                            prec[oc2][oc1] = true;
                            hasEdge = true;
                        } else if (tc == c2 && tc != c1) {
                            prec[oc1][oc2] = true;
                            hasEdge = true;
                        }
                    }
                } else {
                    firstObj[idx] = i;
                    firstCol[idx] = px[2];
                }
            }
        }
        for (int i = 0; i < n; ++i) {
            if (acts[4][i] != 0) {
                for (auto& px : computeAddition(sc, i, acts[4][i])) {
                    int idx = px[1] * sc.w + px[0];
                    if (firstObj[idx] >= 0 && firstCol[idx] != px[2]) {
                        hasOverlap = true;
                    }
                }
            }
        }
    }
    if (!hasEdge) {
        return false;
    }
    std::array<int, 10> indeg {};
    for (int u = 0; u < 10; ++u) {
        for (int v = 0; v < 10; ++v) {
            if (u != v && prec[u][v]) {
                ++indeg[v];
            }
        }
    }
    std::vector<int> q;
    for (int c = 0; c < 10; ++c) {
        if (indeg[c] == 0) {
            q.push_back(c);
        }
    }
    int rank = 0;
    colorOrder.fill(0);
    for (size_t qi = 0; qi < q.size(); ++qi) {
        int u = q[qi];
        colorOrder[u] = rank++;
        for (int v = 0; v < 10; ++v) {
            if (u != v && prec[u][v]) {
                if (--indeg[v] == 0) {
                    q.push_back(v);
                }
            }
        }
    }
    return rank == 10;
}

void solveObjectFates(const Pairs& train, std::vector<CandidateProgram>& out)
{
    for (auto& [in, o] : train) {
        if (H(in) != H(o) || W(in) != W(o)) {
            return;
        }
    }

    for (int mode = 0; mode < 6; ++mode) {
        std::vector<Scene> scenes;
        std::vector<Grid> outs;
        bool okCount  = true;
        bool hasHoles = false;
        for (auto& [in, o] : train) {
            Scene sc = parseScene(in, mode);
            if (sc.objs.empty() || sc.objs.size() > 60) {
                okCount = false;
                break;
            }
            if (mode == 5) {
                for (auto& obj : sc.objs) {
                    if (obj.color == sc.bg) {
                        hasHoles = true;
                        break;
                    }
                }
            }
            scenes.push_back(std::move(sc));
            outs.push_back(o);
        }
        if (!okCount || (mode == 5 && !hasHoles)) {
            continue;
        }

        std::vector<ShiftAction> shifts;
        shifts.push_back({ 0, 0, 0, 0 });
        if (mode <= 2 || mode == 5) {
            for (int d = 0; d < 4; ++d) {
                shifts.push_back({ 3, d, 0, 0 });
            }
            shifts.push_back({ 4, 0, 0, 0 });
            for (int d = 0; d < 4; ++d) {
                shifts.push_back({ 5, d, 0, 0 });
            }
            shifts.push_back({ 2, 1, 0, 0 });
            shifts.push_back({ 2, -1, 0, 0 });
            shifts.push_back({ 2, 0, 1, 0 });
            shifts.push_back({ 2, 0, -1, 0 });
            bool anyTwin = false, anyCont = false;
            for (auto& o : scenes[0].objs) {
                if (o.twinIdx >= 0) {
                    anyTwin = true;
                }
                if (o.containerIdx >= 0) {
                    anyCont = true;
                }
            }
            if (anyTwin) {
                shifts.push_back({ 6, 0, 0, 0 });
            }
            if (anyCont) {
                shifts.push_back({ 7, 0, 0, 0 });
                shifts.push_back({ 7, 1, 0, 0 });
            }
            std::set<std::pair<int, int>> candOffsets, candWrapOffsets, candBounceOffsets;
            for (auto& o : scenes[0].objs) {
                if (o.color == scenes[0].bg) {
                    continue;
                }
                for (int dy = -6; dy <= 6; ++dy) {
                    for (int dx = -6; dx <= 6; ++dx) {
                        if (dx == 0 && dy == 0) {
                            continue;
                        }
                        bool oob = (o.x0 + dx < 0 || o.y0 + dy < 0 || o.x1 + dx >= scenes[0].w || o.y1 + dy >= scenes[0].h);
                        if (!oob) {
                            bool allNonBg = true;
                            for (auto& px : o.pixels) {
                                if (outs[0][px[1] + dy][px[0] + dx] == scenes[0].bg) {
                                    allNonBg = false;
                                    break;
                                }
                            }
                            if (allNonBg) {
                                candOffsets.insert({ dx, dy });
                            }
                        } else {
                            bool allWrap = true, allBounce = true;
                            for (auto& px : o.pixels) {
                                int wx = ((px[0] + dx) % scenes[0].w + scenes[0].w) % scenes[0].w;
                                int wy = ((px[1] + dy) % scenes[0].h + scenes[0].h) % scenes[0].h;
                                if (outs[0][wy][wx] == scenes[0].bg) {
                                    allWrap = false;
                                }
                                int bx = bounceCoord(px[0] + dx, scenes[0].w);
                                int by = bounceCoord(px[1] + dy, scenes[0].h);
                                if (outs[0][by][bx] == scenes[0].bg) {
                                    allBounce = false;
                                }
                                if (!allWrap && !allBounce) {
                                    break;
                                }
                            }
                            if (allWrap) {
                                candWrapOffsets.insert({ dx, dy });
                            }
                            if (allBounce) {
                                candBounceOffsets.insert({ dx, dy });
                            }
                        }
                    }
                }
            }
            for (auto [dx, dy] : candOffsets) {
                if (shifts.size() < 28) {
                    shifts.push_back({ 1, dx, dy, 0 });
                }
            }
            int addedWrap = 0;
            for (auto [dx, dy] : candWrapOffsets) {
                if (addedWrap < 6) {
                    shifts.push_back({ 1, dx, dy, 1 });
                    ++addedWrap;
                }
            }
            int addedBounce = 0;
            for (auto [dx, dy] : candBounceOffsets) {
                if (addedBounce < 4) {
                    shifts.push_back({ 1, dx, dy, 2 });
                    ++addedBounce;
                }
            }
            int addedLifted = 0;
            for (int slot = 0; slot < 10 && addedLifted < 12; ++slot) {
                for (int bias : { 0, 1, -1 }) {
                    if (slot >= 6 && bias != 0) {
                        continue;
                    }
                    for (int dir = 0; dir < 4 && addedLifted < 12; ++dir) {
                        int sx = kDx[dir], sy = kDy[dir];
                        auto fitsPair = [&](size_t pi) {
                            for (auto& o : scenes[pi].objs) {
                                if (o.color == scenes[pi].bg) {
                                    continue;
                                }
                                int dist = objSlotVal(scenes[pi], o, slot) + bias;
                                if (dist <= 0) {
                                    continue;
                                }
                                int ddx = sx * dist, ddy = sy * dist;
                                if (o.x0 + ddx < 0 || o.y0 + ddy < 0 || o.x1 + ddx >= scenes[pi].w || o.y1 + ddy >= scenes[pi].h) {
                                    continue;
                                }
                                bool allNonBg = true;
                                for (auto& px : o.pixels) {
                                    if (outs[pi][px[1] + ddy][px[0] + ddx] == scenes[pi].bg) {
                                        allNonBg = false;
                                        break;
                                    }
                                }
                                if (allNonBg) {
                                    return true;
                                }
                            }
                            return false;
                        };
                        if (fitsPair(0) && (scenes.size() < 2 || fitsPair(1))) {
                            shifts.push_back({ 8, sx, sy, 0, slot, bias });
                            ++addedLifted;
                        }
                    }
                }
            }
        }

        std::array<std::vector<std::vector<std::vector<int>>>, 5> allowed;
        for (int p = 0; p < 5; ++p) {
            allowed[p].resize(scenes.size());
        }

        bool possible = true;
        for (size_t pi = 0; pi < scenes.size() && possible; ++pi) {
            auto& sc        = scenes[pi];
            const Grid& tgt = outs[pi];
            int n           = static_cast<int>(sc.objs.size());
            for (int p = 0; p < 5; ++p) {
                allowed[p][pi].resize(n);
            }

            std::vector<char> stationary(sc.w * sc.h, 0);
            for (auto& o : sc.objs) {
                if (o.color == sc.bg) {
                    continue;
                }
                bool stays = true;
                for (auto& px : o.pixels) {
                    if (tgt[px[1]][px[0]] != px[2]) {
                        stays = false;
                        break;
                    }
                }
                if (stays) {
                    for (auto& px : o.pixels) {
                        stationary[px[1] * sc.w + px[0]] = 1;
                    }
                }
            }

            for (int oi = 0; oi < n; ++oi) {
                auto& o        = sc.objs[oi];
                bool anyChange = false;
                for (auto& px : o.pixels) {
                    if (tgt[px[1]][px[0]] != px[2]) {
                        anyChange = true;
                        break;
                    }
                }

                std::set<int> gSet, pSet, cSet;
                std::vector<char> blk = stationary;
                for (auto& px : o.pixels) {
                    blk[px[1] * sc.w + px[0]] = 0;
                }

                std::array<bool, 10> tgtHasCol {};
                for (auto& r : tgt) {
                    for (int c : r) {
                        if (c >= 0 && c < 10) {
                            tgtHasCol[c] = true;
                        }
                    }
                }
                int maxGeo = (mode <= 2 || mode == 5) ? 8 : 1;
                std::vector<int> colCands { 0 };
                for (int c = 0; c < 10; ++c) {
                    if (c != sc.bg && tgtHasCol[c]) {
                        colCands.push_back(1 + c);
                    }
                }
                for (int r = 11; r <= 16; ++r) {
                    colCands.push_back(r);
                }
                if (o.containedColor >= 0) {
                    colCands.push_back(17);
                }
                if (o.alignedColor >= 0) {
                    colCands.push_back(18);
                }
                if (o.w >= 3 && o.h >= 3) {
                    if (o.secondColor >= 0) {
                        colCands.push_back(19);
                        colCands.push_back(30);
                    }
                    for (int c = 0; c < 10; ++c) {
                        if (tgtHasCol[c]) {
                            colCands.push_back(20 + c);
                            colCands.push_back(31 + c);
                        }
                    }
                }

                for (int geo = 0; geo < maxGeo; ++geo) {
                    for (int si = 0; si < static_cast<int>(shifts.size()); ++si) {
                        auto moved = transformBody(sc, o, geo, shifts[si], 0, &blk);
                        if (moved.empty()) {
                            continue;
                        }
                        if (si > 0 && (shifts[si].kind < 6 || !anyChange)) {
                            int novel = 0;
                            for (auto& mp : moved) {
                                novel += !stationary[mp[1] * sc.w + mp[0]];
                            }
                            if (novel * 2 < static_cast<int>(moved.size())) {
                                continue;
                            }
                        }
                        for (int ca : colCands) {
                            auto painted = (ca == 0) ? moved : transformBody(sc, o, geo, shifts[si], ca, &blk);
                            bool match   = !painted.empty();
                            for (auto& mp : painted) {
                                if (tgt[mp[1]][mp[0]] != mp[2]) {
                                    match = false;
                                    break;
                                }
                            }
                            if (match) {
                                gSet.insert(geo);
                                pSet.insert(si);
                                cSet.insert(ca);
                            }
                        }
                    }
                }

                if (gSet.empty() && o.size >= 2 && o.color != sc.bg) {
                    int samePx = 0;
                    bool allNonBgTgt = true;
                    for (auto& px : o.pixels) {
                        if (tgt[px[1]][px[0]] == px[2]) {
                            ++samePx;
                        } else if (tgt[px[1]][px[0]] == sc.bg) {
                            allNonBgTgt = false;
                            break;
                        }
                    }
                    if (allNonBgTgt && samePx * 2 >= o.size) {
                        gSet.insert(0);
                        pSet.insert(0);
                        cSet.insert(0);
                    }
                }

                if (!gSet.empty()) {
                    allowed[0][pi][oi].push_back(0);
                }
                if (anyChange) {
                    allowed[0][pi][oi].push_back(1);
                }
                if (allowed[0][pi][oi].empty()) {
                    possible = false;
                    break;
                }

                if (gSet.empty()) {
                    for (int geo = 0; geo < maxGeo; ++geo) gSet.insert(geo);
                    for (int si = 0; si < static_cast<int>(shifts.size()); ++si) pSet.insert(si);
                    for (int ca : colCands) cSet.insert(ca);
                }
                allowed[1][pi][oi].assign(gSet.begin(), gSet.end());
                allowed[2][pi][oi].assign(pSet.begin(), pSet.end());
                allowed[3][pi][oi].assign(cSet.begin(), cSet.end());

                allowed[4][pi][oi].push_back(0);
                if (mode != 4 && o.color != sc.bg) {
                    for (int add = 1; add <= 92; ++add) {
                        if ((add >= 1 && add <= 10 && add - 1 == sc.bg) || (add >= 11 && add <= 20 && add - 11 == sc.bg) || (add >= 21 && add <= 30 && add - 21 == sc.bg) || (add >= 31 && add <= 40 && add - 31 == sc.bg) || (add >= 42 && add <= 51 && add - 42 == sc.bg) || (add >= 61 && add <= 70 && add - 61 == sc.bg) || (add >= 83 && add <= 92 && add - 83 == sc.bg)) {
                            continue;
                        }
                        auto pts = computeAddition(sc, oi, add);
                        if (pts.empty()) {
                            continue;
                        }
                        bool allMatch = true;
                        int changed   = 0;
                        for (auto& ap : pts) {
                            if (tgt[ap[1]][ap[0]] != ap[2]) {
                                allMatch = false;
                                break;
                            }
                            changed += (sc.g[ap[1]][ap[0]] != ap[2]);
                        }
                        if (allMatch && changed > 0) {
                            allowed[4][pi][oi].push_back(add);
                        }
                    }
                }
            }
        }
        if (!possible) {
            continue;
        }

        std::array<std::vector<PropTable>, 5> candTables;
        bool allHave = true;
        for (int p = 0; p < 5; ++p) {
            candTables[p] = learnPropTables(scenes, allowed[p], 0, p == 4, outs);
            if (candTables[p].empty()) {
                allHave = false;
                break;
            }
        }
        if (!allHave) {
            continue;
        }

        struct Combo
        {
            std::array<int, 5> idx;
            double cost;
        };
        std::vector<Combo> combos;
        for (int i0 = 0; i0 < static_cast<int>(candTables[0].size()); ++i0)
            for (int i1 = 0; i1 < static_cast<int>(candTables[1].size()); ++i1)
                for (int i2 = 0; i2 < static_cast<int>(candTables[2].size()); ++i2)
                    for (int i3 = 0; i3 < static_cast<int>(candTables[3].size()); ++i3)
                        for (int i4 = 0; i4 < static_cast<int>(candTables[4].size()); ++i4) {
                            double c = 1.9 + candTables[0][i0].cost + candTables[1][i1].cost + candTables[2][i2].cost + candTables[3][i3].cost + candTables[4][i4].cost;
                            combos.push_back({ { i0, i1, i2, i3, i4 }, c });
                        }
        std::stable_sort(combos.begin(), combos.end(), [](const Combo& a, const Combo& b) { return a.cost < b.cost; });
        if (combos.size() > 220) {
            combos.resize(220);
        }

        bool foundForMode = false;
        for (auto& cb : combos) {
            if (foundForMode) {
                break;
            }
            std::array<PropTable, 5> tabs {
                candTables[0][cb.idx[0]], candTables[1][cb.idx[1]], candTables[2][cb.idx[2]], candTables[3][cb.idx[3]], candTables[4][cb.idx[4]]
            };
            std::vector<ZPolicy> zCands;
            zCands.push_back({ 0, false, {} });
            bool hasAdd = (tabs[4].f1 >= 0 || (!tabs[4].table.empty() && tabs[4].table.begin()->second != 0));
            if (hasAdd) {
                zCands.push_back({ 2, true, {} });
            }
            auto tryPolicy = [&](const ZPolicy& zp) -> bool {
                for (size_t pi = 0; pi < scenes.size(); ++pi) {
                    auto pred = renderFate(scenes[pi], shifts, tabs, zp, nullptr, false, nullptr);
                    if (!pred || *pred != outs[pi]) {
                        return false;
                    }
                }
                std::string desc = std::string("for each object (") + kParseNames[mode] + ", z=" + std::to_string(zp.mode) + (zp.bodiesFirst ? "b" : "") + "): fate tables";
                const char* pNames[] = { "exists", "geo", "pos", "color", "add" };
                for (int p = 0; p < 5; ++p) {
                    if (tabs[p].sepKind == 1) {
                        desc += std::string(" ") + pNames[p] + "[" + kFeatNames[tabs[p].f1] + "=" + std::to_string(tabs[p].v1) + "]";
                    } else if (tabs[p].sepKind == 2) {
                        desc += std::string(" ") + pNames[p] + "[" + kFeatNames[tabs[p].f1] + "!=" + std::to_string(tabs[p].v1) + "]";
                    } else if (tabs[p].sepKind == 3) {
                        desc += std::string(" ") + pNames[p] + "[" + kFeatNames[tabs[p].f1] + "=" + std::to_string(tabs[p].v1) + "&" + kFeatNames[tabs[p].f2] + "=" + std::to_string(tabs[p].v2) + "]";
                    } else if (tabs[p].sepKind == 4) {
                        desc += std::string(" ") + pNames[p] + "[" + kFeatNames[tabs[p].f1] + "=" + std::to_string(tabs[p].v1) + "&" + kFeatNames[tabs[p].f2] + "!=" + std::to_string(tabs[p].v2) + "]";
                    } else if (tabs[p].f1 >= 0) {
                        desc += std::string(" ") + pNames[p] + "[" + kFeatNames[tabs[p].f1] + (tabs[p].f2 >= 0 ? std::string(",") + kFeatNames[tabs[p].f2] : "") + "]";
                    } else if (tabs[p].table.begin()->second != 0) {
                        desc += std::string(" ") + pNames[p] + "=" + std::to_string(tabs[p].table.begin()->second);
                    }
                }
                double baseCost = cb.cost + (zp.mode == 7 ? 0.25 : ((zp.mode > 0 || zp.bodiesFirst) ? 0.1 : 0.0));
                out.push_back({ desc, baseCost, [mode, shifts, tabs, zp](const Grid& in, const TableLoop& cellExec) -> std::optional<Grid> {
                                   Scene sc = parseScene(in, mode);
                                   if (sc.objs.empty()) {
                                       return {};
                                   }
                                   auto strict = renderFate(sc, shifts, tabs, zp, &cellExec, false, nullptr);
                                   if (strict) {
                                       return strict;
                                   }
                                   return renderFate(sc, shifts, tabs, zp, &cellExec, true, nullptr);
                               } });
                return true;
            };
            for (auto& zp : zCands) {
                if (tryPolicy(zp)) {
                    foundForMode = true;
                    break;
                }
            }
            if (!foundForMode) {
                bool hasOverlap = false;
                std::array<int, 10> learnedOrder {};
                bool hasLearned = inferCollisionZOrder(scenes, outs, shifts, tabs, hasOverlap, learnedOrder);
                if (hasOverlap) {
                    std::vector<ZPolicy> extraZ {
                        { 1, false, {} }, { 3, false, {} }, { 4, false, {} }, { 5, false, {} }, { 6, false, {} }
                    };
                    if (hasLearned) {
                        extraZ.push_back({ 7, false, learnedOrder });
                    }
                    if (hasAdd) {
                        extraZ.push_back({ 0, true, {} });
                        extraZ.push_back({ 1, true, {} });
                        extraZ.push_back({ 3, true, {} });
                    }
                    for (auto& zp : extraZ) {
                        if (tryPolicy(zp)) {
                            foundForMode = true;
                            break;
                        }
                    }
                }
            }
        }
    }
}

Grid applyPixelGravity(const Grid& in, int dir, int wallMode)
{
    int h = H(in), w = W(in), bg = backgroundOf(in);
    Scene sc = parseScene(in, 0);
    std::vector<char> isWall(w * h, 0);
    int wallColor = -1;
    if (wallMode > 0) {
        for (auto& o : sc.objs) {
            if ((o.isLine && o.size >= 3) || (o.color == sc.mostColor && o.size >= 4)) {
                wallColor = o.color;
                for (auto& p : o.pixels) {
                    isWall[p[1] * w + p[0]] = 1;
                }
            }
        }
    }

    Grid out(h, std::vector<int>(w, bg));
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (isWall[y * w + x]) {
                out[y][x] = in[y][x];
            }
        }
    }

    auto processLine = [&](int len, const std::function<std::pair<int, int>(int)>& coordAt) {
        int writePos = len - 1;
        for (int i = len - 1; i >= 0; --i) {
            auto [x, y] = coordAt(i);
            if (isWall[y * w + x]) {
                writePos = i - 1;
            } else if (in[y][x] != bg) {
                if (wallMode == 2) {
                    bool hasWallAhead = (writePos + 1 < len);
                    if (!hasWallAhead) {
                        continue;
                    }
                }
                if (writePos >= 0) {
                    auto [wx, wy] = coordAt(writePos);
                    out[wy][wx]   = (wallMode == 2 && wallColor >= 0) ? wallColor : in[y][x];
                    --writePos;
                }
            }
        }
    };

    if (dir == 3) {
        for (int x = 0; x < w; ++x) processLine(h, [x](int i) { return std::make_pair(x, i); });
    } else if (dir == 2) {
        for (int x = 0; x < w; ++x) processLine(h, [x, h](int i) { return std::make_pair(x, h - 1 - i); });
    } else if (dir == 1) {
        for (int y = 0; y < h; ++y) processLine(w, [y](int i) { return std::make_pair(i, y); });
    } else {
        for (int y = 0; y < h; ++y) processLine(w, [y, w](int i) { return std::make_pair(w - 1 - i, y); });
    }
    return out;
}

Grid applyMagnetBar(const Grid& in, bool recolorToWall)
{
    int h = H(in), w = W(in), bg = backgroundOf(in);
    Scene sc = parseScene(in, 0);
    int barIdx = -1;
    for (int i = 0; i < static_cast<int>(sc.objs.size()); ++i) {
        auto& o = sc.objs[i];
        if ((o.w == w || o.h == h) && o.size >= 3) {
            barIdx = i;
            break;
        }
    }
    if (barIdx < 0) {
        return in;
    }
    const auto& bar = sc.objs[barIdx];
    Grid out(h, std::vector<int>(w, bg));
    for (auto& p : bar.pixels) {
        out[p[1]][p[0]] = p[2];
    }
    if (bar.w == w) {
        for (int x = 0; x < w; ++x) {
            int wy = bar.y0 - 1;
            for (int y = bar.y0 - 1; y >= 0; --y) {
                if (in[y][x] != bg && sc.owner[y * w + x] != barIdx) {
                    out[wy--][x] = recolorToWall ? bar.color : in[y][x];
                }
            }
            wy = bar.y1 + 1;
            for (int y = bar.y1 + 1; y < h; ++y) {
                if (in[y][x] != bg && sc.owner[y * w + x] != barIdx) {
                    out[wy++][x] = recolorToWall ? bar.color : in[y][x];
                }
            }
        }
    } else {
        for (int y = 0; y < h; ++y) {
            int wx = bar.x0 - 1;
            for (int x = bar.x0 - 1; x >= 0; --x) {
                if (in[y][x] != bg && sc.owner[y * w + x] != barIdx) {
                    out[y][wx--] = recolorToWall ? bar.color : in[y][x];
                }
            }
            wx = bar.x1 + 1;
            for (int x = bar.x1 + 1; x < w; ++x) {
                if (in[y][x] != bg && sc.owner[y * w + x] != barIdx) {
                    out[y][wx++] = recolorToWall ? bar.color : in[y][x];
                }
            }
        }
    }
    return out;
}

Grid applyRigidObjectGravity(const Grid& in, int mode, int dir)
{
    Scene sc = parseScene(in, mode);
    Grid out(sc.h, std::vector<int>(sc.w, sc.bg));
    std::vector<int> order(sc.objs.size());
    for (size_t i = 0; i < order.size(); ++i) {
        order[i] = static_cast<int>(i);
    }
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        if (dir == 3) return sc.objs[a].y1 > sc.objs[b].y1;
        if (dir == 2) return sc.objs[a].y0 < sc.objs[b].y0;
        if (dir == 1) return sc.objs[a].x1 > sc.objs[b].x1;
        return sc.objs[a].x0 < sc.objs[b].x0;
    });
    std::vector<char> occ(sc.w * sc.h, 0);
    for (int idx : order) {
        auto& o = sc.objs[idx];
        int dx = 0, dy = 0;
        while (true) {
            int nx = dx + kDx[dir], ny = dy + kDy[dir];
            bool ok = true;
            for (auto& p : o.pixels) {
                int px = p[0] + nx, py = p[1] + ny;
                if (px < 0 || py < 0 || px >= sc.w || py >= sc.h || occ[py * sc.w + px]) {
                    ok = false;
                    break;
                }
            }
            if (!ok) {
                break;
            }
            dx = nx;
            dy = ny;
        }
        for (auto& p : o.pixels) {
            int px = p[0] + dx, py = p[1] + dy;
            occ[py * sc.w + px] = 1;
            out[py][px]         = p[2];
        }
    }
    return out;
}

void solveGravityLoops(const Pairs& train, std::vector<CandidateProgram>& out)
{
    for (auto& [in, o] : train) {
        if (H(in) != H(o) || W(in) != W(o)) {
            return;
        }
    }
    const char* dNames[] = { "left", "right", "up", "down" };
    for (int wallMode = 0; wallMode <= 1; ++wallMode) {
        for (int dir = 0; dir < 4; ++dir) {
            if (std::all_of(train.begin(), train.end(), [&](auto& p) { return applyPixelGravity(p.first, dir, wallMode) == p.second; })) {
                std::string desc = std::string("for each pixel: gravity ") + dNames[dir] + (wallMode ? " (stopped by walls)" : "");
                out.push_back({ desc, 1.8 + 0.2 * wallMode, [dir, wallMode](const Grid& in, const TableLoop&) -> std::optional<Grid> {
                                   return applyPixelGravity(in, dir, wallMode);
                               } });
            }
        }
    }
    for (int recol = 0; recol <= 1; ++recol) {
        if (std::all_of(train.begin(), train.end(), [&](auto& p) { return applyMagnetBar(p.first, recol == 1) == p.second; })) {
            std::string desc = std::string("for each pixel: attract to divider bar") + (recol ? " and recolor" : "");
            out.push_back({ desc, 2.0 + 0.1 * recol, [recol](const Grid& in, const TableLoop&) -> std::optional<Grid> {
                               return applyMagnetBar(in, recol == 1);
                           } });
        }
    }
    for (int mode = 0; mode <= 2; ++mode) {
        for (int dir = 0; dir < 4; ++dir) {
            if (std::all_of(train.begin(), train.end(), [&](auto& p) { return applyRigidObjectGravity(p.first, mode, dir) == p.second; })) {
                std::string desc = std::string("for each object (") + kParseNames[mode] + "): fall " + dNames[dir];
                out.push_back({ desc, 1.9 + 0.05 * mode, [mode, dir](const Grid& in, const TableLoop&) -> std::optional<Grid> {
                                   return applyRigidObjectGravity(in, mode, dir);
                               } });
            }
        }
    }
}

std::optional<Grid> applyRepeatTowardMarkers(const Grid& in, int gapMode)
{
    Scene sc = parseScene(in, 1);
    if (sc.objs.size() < 2) {
        return {};
    }
    int tmplIdx = -1;
    for (int i = 0; i < static_cast<int>(sc.objs.size()); ++i) {
        if (sc.objs[i].rankDesc == 0) {
            tmplIdx = (tmplIdx == -1) ? i : -2;
        }
    }
    if (tmplIdx < 0 || sc.objs[tmplIdx].size < 3) {
        return {};
    }
    const auto& T = sc.objs[tmplIdx];
    Grid out      = in;
    std::map<std::pair<int, int>, int> dirColors;
    for (int i = 0; i < static_cast<int>(sc.objs.size()); ++i) {
        if (i == tmplIdx) {
            continue;
        }
        const auto& M = sc.objs[i];
        int dx        = (M.x1 < T.x0) ? -1 : (M.x0 > T.x1 ? 1 : 0);
        int dy        = (M.y1 < T.y0) ? -1 : (M.y0 > T.y1 ? 1 : 0);
        if (dx == 0 && dy == 0) {
            return {};
        }
        int distX = (dx < 0) ? (T.x0 - M.x1) : (dx > 0 ? (M.x0 - T.x1) : 0);
        int distY = (dy < 0) ? (T.y0 - M.y1) : (dy > 0 ? (M.y0 - T.y1) : 0);
        if (distX > 3 || distY > 3) {
            return {};
        }
        auto it = dirColors.find({ dx, dy });
        if (it != dirColors.end() && it->second != M.color) {
            return {};
        }
        dirColors[{ dx, dy }] = M.color;
        for (auto& mp : M.pixels) {
            out[mp[1]][mp[0]] = sc.bg;
        }
    }
    if (dirColors.empty()) {
        return {};
    }
    for (auto& [dir, mCol] : dirColors) {
        int stepX = dir.first * (T.w + gapMode);
        int stepY = dir.second * (T.h + gapMode);
        if (stepX == 0 && stepY == 0) {
            return {};
        }
        for (int k = 1; k <= 30; ++k) {
            bool anyIn = false;
            for (auto& tp : T.pixels) {
                int px = tp[0] + k * stepX, py = tp[1] + k * stepY;
                if (px >= 0 && py >= 0 && px < sc.w && py < sc.h) {
                    out[py][px] = mCol;
                    anyIn       = true;
                }
            }
            if (!anyIn) {
                break;
            }
        }
    }
    return out;
}

std::optional<Grid> applyMultiAnchorPoseStamp(const Grid& in, bool keepTemplate)
{
    Scene sc = parseScene(in, 2);
    if (sc.objs.size() < 2) {
        return {};
    }
    std::vector<int> cands;
    for (int i = 0; i < static_cast<int>(sc.objs.size()); ++i) {
        if (sc.objs[i].colors >= 2 && sc.objs[i].size >= 4) {
            cands.push_back(i);
        }
    }
    std::stable_sort(cands.begin(), cands.end(), [&](int a, int b) {
        if (sc.objs[a].colors != sc.objs[b].colors) return sc.objs[a].colors > sc.objs[b].colors;
        return sc.objs[a].size > sc.objs[b].size;
    });
    for (int tmplIdx : cands) {
        const auto& T = sc.objs[tmplIdx];
        std::vector<std::array<int, 3>> tMarks;
        for (auto& tp : T.pixels) {
            if (tp[2] != T.color) {
                tMarks.push_back(tp);
            }
        }
        if (tMarks.size() < 2) {
            continue;
        }
        Grid out = in;
        if (!keepTemplate) {
            for (auto& tp : T.pixels) {
                out[tp[1]][tp[0]] = sc.bg;
            }
        }
        std::vector<char> usedMarker(sc.w * sc.h, 0);
        int totalOutside = 0;
        for (int y = 0; y < sc.h; ++y) {
            for (int x = 0; x < sc.w; ++x) {
                if (in[y][x] != sc.bg && sc.owner[y * sc.w + x] != tmplIdx) {
                    ++totalOutside;
                }
            }
        }
        if (totalOutside == 0) {
            continue;
        }
        int covered = 0;
        for (int t = 0; t < 8; ++t) {
            std::vector<std::array<int, 3>> rotT, rotMarks;
            for (auto& tp : T.pixels) {
                auto [rx, ry] = d8Coord(tp[0] - T.x0, tp[1] - T.y0, T.w, T.h, t);
                rotT.push_back({ rx, ry, tp[2] });
                if (tp[2] != T.color) {
                    rotMarks.push_back({ rx, ry, tp[2] });
                }
            }
            for (int y = 0; y < sc.h; ++y) {
                for (int x = 0; x < sc.w; ++x) {
                    if (in[y][x] != rotMarks[0][2] || sc.owner[y * sc.w + x] == tmplIdx || usedMarker[y * sc.w + x]) {
                        continue;
                    }
                    int ox      = x - rotMarks[0][0];
                    int oy      = y - rotMarks[0][1];
                    bool allHit = true;
                    for (auto& rm : rotMarks) {
                        int px = ox + rm[0], py = oy + rm[1];
                        if (px < 0 || py < 0 || px >= sc.w || py >= sc.h || sc.owner[py * sc.w + px] == tmplIdx || usedMarker[py * sc.w + px] || in[py][px] != rm[2]) {
                            allHit = false;
                            break;
                        }
                    }
                    if (!allHit) {
                        continue;
                    }
                    for (auto& rm : rotMarks) {
                        int px = ox + rm[0], py = oy + rm[1];
                        usedMarker[py * sc.w + px] = 1;
                        ++covered;
                    }
                    for (auto& rp : rotT) {
                        int px = ox + rp[0], py = oy + rp[1];
                        if (px >= 0 && py >= 0 && px < sc.w && py < sc.h) {
                            out[py][px] = rp[2];
                        }
                    }
                }
            }
        }
        if (covered == totalOutside) {
            return out;
        }
    }
    return {};
}

std::optional<Grid> applyRelationalMoves(const Grid& in, int kind, int param, int parseMode = 0)
{
    Scene sc = parseScene(in, parseMode);
    if (sc.objs.size() < 2) {
        return {};
    }
    if (kind == 0) {
        int anchorIdx = -1;
        for (int i = 0; i < static_cast<int>(sc.objs.size()); ++i) {
            if (sc.objs[i].color == param) {
                anchorIdx = (anchorIdx == -1) ? i : -2;
            }
        }
        if (anchorIdx < 0) return {};
        Grid out(sc.h, std::vector<int>(sc.w, sc.bg));
        int ty = sc.objs[anchorIdx].y0;
        for (auto& o : sc.objs) {
            int dy = ty - o.y0;
            for (auto& p : o.pixels) {
                int ny = p[1] + dy;
                if (ny < 0 || ny >= sc.h) return {};
                out[ny][p[0]] = p[2];
            }
        }
        return out;
    }
    if (kind == 1) {
        int anchorIdx = -1;
        for (int i = 0; i < static_cast<int>(sc.objs.size()); ++i) {
            if (sc.objs[i].color == param) {
                anchorIdx = (anchorIdx == -1) ? i : -2;
            }
        }
        if (anchorIdx < 0) return {};
        Grid out(sc.h, std::vector<int>(sc.w, sc.bg));
        int tx = sc.objs[anchorIdx].x0;
        for (auto& o : sc.objs) {
            int dx = tx - o.x0;
            for (auto& p : o.pixels) {
                int nx = p[0] + dx;
                if (nx < 0 || nx >= sc.w) return {};
                out[p[1]][nx] = p[2];
            }
        }
        return out;
    }
    if (kind == 2) {
        struct HoleSlot
        {
            int x0, y0, shapeHash;
            bool used = false;
        };
        std::vector<HoleSlot> holes;
        for (auto& o : sc.objs) {
            if (o.holes != 1 || o.holePixels.empty()) continue;
            int hx0 = sc.w, hy0 = sc.h, hx1 = -1, hy1 = -1;
            for (auto [hx, hy] : o.holePixels) {
                hx0 = std::min(hx0, hx);
                hy0 = std::min(hy0, hy);
                hx1 = std::max(hx1, hx);
                hy1 = std::max(hy1, hy);
            }
            std::vector<std::vector<char>> hm(hy1 - hy0 + 1, std::vector<char>(hx1 - hx0 + 1, 0));
            for (auto [hx, hy] : o.holePixels) hm[hy - hy0][hx - hx0] = 1;
            holes.push_back({ hx0, hy0, maskHash(hm), false });
        }
        if (holes.empty()) return {};
        Grid out  = in;
        int moved = 0;
        for (int pass = 0; pass < 2; ++pass) {
            for (int oi = 0; oi < static_cast<int>(sc.objs.size()); ++oi) {
                auto& o = sc.objs[oi];
                if (o.holes > 0) continue;
                if (pass == 0 && o.sameColor != 1) continue;
                if (pass == 1 && o.sameColor == 1) continue;
                int hitH = -1;
                for (int hi = 0; hi < static_cast<int>(holes.size()); ++hi) {
                    if (!holes[hi].used && holes[hi].shapeHash == o.shapeHash) {
                        hitH = (hitH == -1) ? hi : -2;
                    }
                }
                if (hitH >= 0) {
                    int sameCand = 0;
                    for (int oj = 0; oj < static_cast<int>(sc.objs.size()); ++oj) {
                        if (sc.objs[oj].holes == 0 && sc.objs[oj].shapeHash == holes[hitH].shapeHash && ((pass == 0) ? (sc.objs[oj].sameColor == 1) : true)) {
                            ++sameCand;
                        }
                    }
                    if (sameCand != 1) continue;
                    holes[hitH].used = true;
                    ++moved;
                    for (auto& p : o.pixels) out[p[1]][p[0]] = sc.bg;
                    for (auto& p : o.pixels) {
                        out[holes[hitH].y0 + (p[1] - o.y0)][holes[hitH].x0 + (p[0] - o.x0)] = p[2];
                    }
                }
            }
        }
        return moved == static_cast<int>(holes.size()) ? std::optional<Grid>(out) : std::nullopt;
    }
    if (kind == 3) {
        std::vector<int> lineOfColor(10, -1);
        std::vector<char> isLineObj(sc.objs.size(), 0);
        int lines = 0;
        for (int i = 0; i < static_cast<int>(sc.objs.size()); ++i) {
            auto& o = sc.objs[i];
            if ((o.w == sc.w || o.h == sc.h || o.size >= 6) && o.isLine) {
                isLineObj[i]         = 1;
                lineOfColor[o.color] = i;
                ++lines;
            }
        }
        if (!lines) return {};
        Grid out(sc.h, std::vector<int>(sc.w, sc.bg));
        for (int i = 0; i < static_cast<int>(sc.objs.size()); ++i) {
            if (isLineObj[i]) {
                for (auto& p : sc.objs[i].pixels) out[p[1]][p[0]] = p[2];
            }
        }
        for (int i = 0; i < static_cast<int>(sc.objs.size()); ++i) {
            if (isLineObj[i]) continue;
            auto& o = sc.objs[i];
            int li  = lineOfColor[o.color];
            if (li < 0) continue;
            auto& L = sc.objs[li];
            int dx = 0, dy = 0;
            if (L.w == 1) {
                dx = (o.x1 < L.x0) ? (L.x0 - 1 - o.x1) : (L.x0 + 1 - o.x0);
            } else {
                dy = (o.y1 < L.y0) ? (L.y0 - 1 - o.y1) : (L.y0 + 1 - o.y0);
            }
            for (auto& p : o.pixels) {
                int px = p[0] + dx, py = p[1] + dy;
                if (px >= 0 && py >= 0 && px < sc.w && py < sc.h) out[py][px] = p[2];
            }
        }
        return out;
    }
    return {};
}

std::optional<Grid> applyTemplateStamp(const Grid& in, int pickMode, bool keepTemplate, bool recolorBody, bool allowD8)
{
    Scene sc = parseScene(in, 2);
    if (sc.objs.size() < 2) {
        return {};
    }
    int tmplIdx = -1;
    if (pickMode == 0) {
        int maxCols = 1;
        for (int i = 0; i < static_cast<int>(sc.objs.size()); ++i) {
            if (sc.objs[i].colors > maxCols) {
                maxCols = sc.objs[i].colors;
                tmplIdx = i;
            } else if (sc.objs[i].colors == maxCols && maxCols > 1) {
                tmplIdx = -2;
            }
        }
    } else {
        for (int i = 0; i < static_cast<int>(sc.objs.size()); ++i) {
            if (sc.objs[i].rankDesc == 0) {
                tmplIdx = (tmplIdx == -1) ? i : -2;
            }
        }
    }
    if (tmplIdx < 0) {
        return {};
    }
    const auto& T = sc.objs[tmplIdx];
    Grid out      = in;
    if (!keepTemplate) {
        for (auto& p : T.pixels) {
            out[p[1]][p[0]] = sc.bg;
        }
    }

    if (pickMode == 1 && T.colors == 1) {
        if (T.w % 2 == 0 || T.h % 2 == 0) {
            return {};
        }
        int cx = (T.x0 + T.x1) / 2, cy = (T.y0 + T.y1) / 2;
        for (int i = 0; i < static_cast<int>(sc.objs.size()); ++i) {
            if (i == tmplIdx) {
                continue;
            }
            const auto& M = sc.objs[i];
            if (M.size != 1) {
                return {};
            }
            int mx = M.pixels[0][0], my = M.pixels[0][1];
            out[my][mx] = sc.bg;
            for (auto& tp : T.pixels) {
                int px = mx + (tp[0] - cx), py = my + (tp[1] - cy);
                if (px >= 0 && py >= 0 && px < sc.w && py < sc.h) {
                    out[py][px] = recolorBody ? M.color : tp[2];
                }
            }
        }
        return out;
    }

    std::vector<std::array<int, 3>> tMarkers;
    for (auto& tp : T.pixels) {
        if (tp[2] != T.color) {
            tMarkers.push_back(tp);
        }
    }
    if (tMarkers.empty()) {
        return {};
    }

    for (int i = 0; i < static_cast<int>(sc.objs.size()); ++i) {
        if (i == tmplIdx) {
            continue;
        }
        const auto& M = sc.objs[i];
        bool matched  = false;
        int maxT      = allowD8 ? 8 : 1;
        for (int t = 0; t < maxT && !matched; ++t) {
            std::vector<std::array<int, 3>> rotT, rotMarks;
            for (auto& tp : T.pixels) {
                auto [rx, ry] = d8Coord(tp[0] - T.x0, tp[1] - T.y0, T.w, T.h, t);
                rotT.push_back({ rx, ry, tp[2] });
                if (tp[2] != T.color) {
                    rotMarks.push_back({ rx, ry, tp[2] });
                }
            }
            if (M.size == 1 && !allowD8) {
                int mCol = M.pixels[0][2];
                int hitK = -1;
                for (int k = 0; k < static_cast<int>(rotMarks.size()); ++k) {
                    if (rotMarks[k][2] == mCol) {
                        hitK = (hitK == -1) ? k : -2;
                    }
                }
                if (hitK >= 0) {
                    int ox = M.pixels[0][0] - rotMarks[hitK][0];
                    int oy = M.pixels[0][1] - rotMarks[hitK][1];
                    for (auto& rp : rotT) {
                        int px = ox + rp[0], py = oy + rp[1];
                        if (px >= 0 && py >= 0 && px < sc.w && py < sc.h) {
                            out[py][px] = (recolorBody && rp[2] == T.color) ? mCol : rp[2];
                        }
                    }
                    matched = true;
                }
            } else if (M.size == static_cast<int>(rotMarks.size())) {
                int ox    = M.pixels[0][0] - rotMarks[0][0];
                int oy    = M.pixels[0][1] - rotMarks[0][1];
                bool TryAllAnchors = true;
                for (auto& rm0 : rotMarks) {
                    if (!TryAllAnchors) break;
                    ox = M.pixels[0][0] - rm0[0];
                    oy = M.pixels[0][1] - rm0[1];
                    if (M.pixels[0][2] != rm0[2]) {
                        continue;
                    }
                    bool allHit = true;
                    for (auto& rm : rotMarks) {
                        int px = ox + rm[0], py = oy + rm[1];
                        bool foundPx = false;
                        for (auto& mp : M.pixels) {
                            if (mp[0] == px && mp[1] == py && mp[2] == rm[2]) {
                                foundPx = true;
                                break;
                            }
                        }
                        if (!foundPx) {
                            allHit = false;
                            break;
                        }
                    }
                    if (allHit) {
                        for (auto& rp : rotT) {
                            int px = ox + rp[0], py = oy + rp[1];
                            if (px >= 0 && py >= 0 && px < sc.w && py < sc.h) {
                                out[py][px] = rp[2];
                            }
                        }
                        matched       = true;
                        TryAllAnchors = false;
                    }
                }
            }
        }
        if (!matched) {
            return {};
        }
    }
    return out;
}

void solveStampLoops(const Pairs& train, std::vector<CandidateProgram>& out)
{
    for (auto& [in, o] : train) {
        if (H(in) != H(o) || W(in) != W(o)) {
            return;
        }
    }
    for (int gap = 0; gap <= 2; ++gap) {
        if (std::all_of(train.begin(), train.end(), [&](auto& p) {
                auto g = applyRepeatTowardMarkers(p.first, gap);
                return g && *g == p.second;
            })) {
            out.push_back({ "while in bounds: repeat template toward marker (gap " + std::to_string(gap) + ")", 2.0 + 0.05 * gap,
                            [gap](const Grid& in, const TableLoop&) { return applyRepeatTowardMarkers(in, gap); } });
        }
    }
    for (int keep = 1; keep >= 0; --keep) {
        if (std::all_of(train.begin(), train.end(), [&](auto& p) {
                auto g = applyMultiAnchorPoseStamp(p.first, keep == 1);
                return g && *g == p.second;
            })) {
            out.push_back({ std::string("for each marker pose: stamp D8 multi-anchor template") + (keep ? "" : ", delete template"), 2.05 + 0.05 * (1 - keep),
                            [keep](const Grid& in, const TableLoop&) { return applyMultiAnchorPoseStamp(in, keep == 1); } });
        }
    }
    for (int pm : { 0, 1, 3 }) {
        for (int axis = 0; axis <= 1; ++axis) {
            for (int col = 0; col < 10; ++col) {
                if (std::all_of(train.begin(), train.end(), [&](auto& p) {
                        auto g = applyRelationalMoves(p.first, axis, col, pm);
                        return g && *g == p.second;
                    })) {
                    out.push_back({ std::string("for each object (") + kParseNames[pm] + "): align " + (axis == 0 ? "y" : "x") + " to color " + std::to_string(col), 2.05 + 0.03 * pm,
                                    [axis, col, pm](const Grid& in, const TableLoop&) { return applyRelationalMoves(in, axis, col, pm); } });
                }
            }
        }
    }
    if (std::all_of(train.begin(), train.end(), [&](auto& p) {
            auto g = applyRelationalMoves(p.first, 2, 0);
            return g && *g == p.second;
        })) {
        out.push_back({ "for each object: move into shape-matching hole", 2.0,
                        [](const Grid& in, const TableLoop&) { return applyRelationalMoves(in, 2, 0); } });
    }
    if (std::all_of(train.begin(), train.end(), [&](auto& p) {
            auto g = applyRelationalMoves(p.first, 3, 0);
            return g && *g == p.second;
        })) {
        out.push_back({ "for each object: slide to touch same-color line", 2.05,
                        [](const Grid& in, const TableLoop&) { return applyRelationalMoves(in, 3, 0); } });
    }
    for (int pick = 0; pick <= 1; ++pick) {
        for (int keep = 1; keep >= 0; --keep) {
            for (int recol = 0; recol <= 1; ++recol) {
                for (int d8 = 0; d8 <= 1; ++d8) {
                    if (pick == 1 && d8 == 1) {
                        continue;
                    }
                    if (std::all_of(train.begin(), train.end(), [&](auto& p) {
                            auto g = applyTemplateStamp(p.first, pick, keep == 1, recol == 1, d8 == 1);
                            return g && *g == p.second;
                        })) {
                        std::string desc = std::string("for each marker: stamp ") + (pick == 0 ? "colorful" : "largest") + " template" + (d8 ? " (with D8 pose)" : "") + (keep ? "" : ", delete template");
                        out.push_back({ desc, 2.1 + 0.2 * d8 + 0.1 * recol + 0.1 * (1 - keep),
                                        [pick, keep, recol, d8](const Grid& in, const TableLoop&) {
                                            return applyTemplateStamp(in, pick, keep == 1, recol == 1, d8 == 1);
                                        } });
                    }
                }
            }
        }
    }
    for (int pm : { 0, 1 }) {
        for (int useD8 = 0; useD8 <= 1; ++useD8) {
            for (int useFrameCol = 0; useFrameCol <= 1; ++useFrameCol) {
                auto runFramedRecolor = [pm, useD8, useFrameCol](const Grid& in, const TableLoop* exec) -> std::optional<Grid> {
                    Scene sc = parseScene(in, pm);
                    int frameIdx = -1, tmplIdx = -1;
                    for (int fi = 0; fi < static_cast<int>(sc.objs.size()); ++fi) {
                        auto& F = sc.objs[fi];
                        if (F.w < 4 || F.h < 4) continue;
                        bool isFrame = (F.holes >= 1);
                        if (!isFrame && ((F.x0 == 0 && F.y0 == 0) || (F.x1 == sc.w - 1 && F.y0 == 0) || (F.x0 == 0 && F.y1 == sc.h - 1) || (F.x1 == sc.w - 1 && F.y1 == sc.h - 1))) {
                            isFrame = (F.size == F.w + F.h - 1);
                        }
                        if (!isFrame) continue;
                        int inside = -1;
                        for (int ti = 0; ti < static_cast<int>(sc.objs.size()); ++ti) {
                            if (ti == fi) continue;
                            auto& T = sc.objs[ti];
                            if (T.x0 >= F.x0 && T.y0 >= F.y0 && T.x1 <= F.x1 && T.y1 <= F.y1 && (T.w < F.w || T.h < F.h)) {
                                inside = (inside == -1) ? ti : -2;
                            }
                        }
                        if (inside >= 0) {
                            frameIdx = fi;
                            tmplIdx  = inside;
                            break;
                        }
                    }
                    if (frameIdx < 0 || tmplIdx < 0) return {};
                    const auto& F = sc.objs[frameIdx];
                    const auto& T = sc.objs[tmplIdx];
                    int targetCol = useFrameCol ? F.color : T.color;
                    int matchKey  = useD8 ? T.d8Hash : T.shapeHash;
                    std::map<int, int> tbl { { 0, 0 }, { 1, 1 } };
                    std::set<int> q { 0, 1 };
                    auto res = exec ? (*exec)(tbl, q) : tbl;
                    Grid out = in;
                    int hits = 0;
                    for (int i = 0; i < static_cast<int>(sc.objs.size()); ++i) {
                        if (i == frameIdx || i == tmplIdx) continue;
                        auto& o  = sc.objs[i];
                        int oKey = useD8 ? o.d8Hash : o.shapeHash;
                        if (res[oKey == matchKey ? 1 : 0] == 1) {
                            ++hits;
                            for (auto& p : o.pixels) out[p[1]][p[0]] = targetCol;
                        }
                    }
                    return hits > 0 ? std::optional<Grid>(out) : std::nullopt;
                };
                if (std::all_of(train.begin(), train.end(), [&](auto& p) {
                        auto g = runFramedRecolor(p.first, nullptr);
                        return g && *g == p.second;
                    })) {
                    std::string desc = std::string("for each object (") + kParseNames[pm] + ") matching framed template" + (useD8 ? " (D8)" : "") + ": recolor to " + (useFrameCol ? "frame" : "template");
                    out.push_back({ desc, 1.95 + 0.05 * useD8 + 0.03 * pm,
                                    [runFramedRecolor](const Grid& in, const TableLoop& cellExec) { return runFramedRecolor(in, &cellExec); } });
                }
            }
        }
    }

    auto runDenoise = [](const Grid& in) -> std::optional<Grid> {
        Scene sc = parseScene(in, 0);
        if (sc.leastColor < 0) return {};
        Grid out    = in;
        int changed = 0;
        for (auto& o : sc.objs) {
            if (o.size != 1 || o.color != sc.leastColor) continue;
            int x = o.pixels[0][0], y = o.pixels[0][1];
            std::array<int, 10> adj {};
            for (int d = 0; d < 4; ++d) {
                int nx = x + kDx[d], ny = y + kDy[d];
                if (nx >= 0 && ny >= 0 && nx < sc.w && ny < sc.h && in[ny][nx] != sc.leastColor) {
                    ++adj[in[ny][nx]];
                }
            }
            int rep = sc.bg;
            for (int c = 0; c < 10; ++c) {
                if (c != sc.bg && adj[c] >= 2 && (rep == sc.bg || adj[c] > adj[rep])) {
                    rep = c;
                }
            }
            out[y][x] = rep;
            ++changed;
        }
        return changed > 0 ? std::optional<Grid>(out) : std::nullopt;
    };
    if (std::all_of(train.begin(), train.end(), [&](auto& p) {
            auto g = runDenoise(p.first);
            return g && *g == p.second;
        })) {
        out.push_back({ "for each singleton noise pixel: replace by local majority", 1.95,
                        [runDenoise](const Grid& in, const TableLoop&) { return runDenoise(in); } });
    }

    for (int shift : { -1, 1 }) {
        auto runRingCycle = [shift](const Grid& in, const TableLoop* exec) -> std::optional<Grid> {
            int h = H(in), w = W(in);
            if (w != h || w < 3) return {};
            int layers = (w + 1) / 2;
            std::vector<int> ringCols(layers, -1);
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    int r = std::min({ x, y, w - 1 - x, h - 1 - y });
                    if (ringCols[r] < 0) ringCols[r] = in[y][x];
                    else if (ringCols[r] != in[y][x]) return {};
                }
            }
            std::vector<int> palette;
            for (int c : ringCols) {
                if (std::find(palette.begin(), palette.end(), c) == palette.end()) {
                    palette.push_back(c);
                }
            }
            int m = static_cast<int>(palette.size());
            if (m < 2) return {};
            std::map<int, int> tbl;
            std::set<int> q;
            for (int i = 0; i < m; ++i) {
                tbl[palette[i]] = palette[(i + shift + m) % m];
                q.insert(palette[i]);
            }
            auto resolved = exec ? (*exec)(tbl, q) : tbl;
            Grid out      = in;
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    out[y][x] = resolved[in[y][x]];
                }
            }
            return out;
        };
        if (std::all_of(train.begin(), train.end(), [&](auto& p) {
                auto g = runRingCycle(p.first, nullptr);
                return g && *g == p.second;
            })) {
            out.push_back({ std::string("cycle concentric ring palette ") + (shift < 0 ? "outward" : "inward"), 1.9,
                            [runRingCycle](const Grid& in, const TableLoop& cellExec) { return runRingCycle(in, &cellExec); } });
        }
    }
}

std::optional<Grid> applyObjectBridge(const Grid& in, int parseMode, int matchKind, int dirMode, bool clearPath, bool recolorCrossed, int colorMode, const TableLoop* cellExec)
{
    Scene sc = parseScene(in, parseMode);
    int n    = static_cast<int>(sc.objs.size());
    if (n < 2 || n > 50) {
        return {};
    }
    std::map<int, int> tbl;
    std::set<int> q;
    if (colorMode > 0) {
        tbl[1] = colorMode - 1;
        q.insert(1);
    } else {
        for (int c = 0; c < 10; ++c) {
            tbl[c] = c;
            q.insert(c);
        }
    }
    auto res = cellExec ? (*cellExec)(tbl, q) : tbl;

    Grid out = in;
    bool any = false;
    for (int i = 0; i < n; ++i) {
        const auto& a = sc.objs[i];
        if (a.color == sc.bg) {
            continue;
        }
        int acx = (a.x0 + a.x1) / 2;
        int acy = (a.y0 + a.y1) / 2;
        for (int j = i + 1; j < n; ++j) {
            const auto& b = sc.objs[j];
            if (b.color == sc.bg) {
                continue;
            }
            if (matchKind == 1 && a.color != b.color) {
                continue;
            }
            if (matchKind == 2 && a.shapeHash != b.shapeHash) {
                continue;
            }
            if (matchKind == 3 && a.d8Hash != b.d8Hash) {
                continue;
            }
            if (matchKind == 4 && a.color == b.color) {
                continue;
            }
            int bCol = (colorMode > 0) ? res[1] : res[a.color];
            if (dirMode == 3) {
                int yLo = std::max(a.y0, b.y0);
                int yHi = std::min(a.y1, b.y1);
                if (yLo <= yHi && (a.x1 + 1 < b.x0 || b.x1 + 1 < a.x0)) {
                    int xLo = std::min(a.x1, b.x1) + 1;
                    int xHi = std::max(a.x0, b.x0) - 1;
                    bool ok = true;
                    std::set<int> crossed;
                    for (int y = yLo; y <= yHi && ok; ++y) {
                        for (int x = xLo; x <= xHi; ++x) {
                            int ow = sc.owner[y * sc.w + x];
                            if (in[y][x] != sc.bg && ow != i && ow != j) {
                                if (clearPath) {
                                    ok = false;
                                    break;
                                }
                                if (ow >= 0) {
                                    crossed.insert(ow);
                                }
                            }
                        }
                    }
                    if (ok) {
                        for (int y = yLo; y <= yHi; ++y) {
                            for (int x = xLo; x <= xHi; ++x) {
                                if (in[y][x] == sc.bg) {
                                    out[y][x] = bCol;
                                    any       = true;
                                }
                            }
                        }
                        if (recolorCrossed) {
                            for (int k : crossed) {
                                for (auto& p : sc.objs[k].pixels) {
                                    out[p[1]][p[0]] = bCol;
                                    any             = true;
                                }
                            }
                        }
                    }
                }
                int xLo = std::max(a.x0, b.x0);
                int xHi = std::min(a.x1, b.x1);
                if (xLo <= xHi && (a.y1 + 1 < b.y0 || b.y1 + 1 < a.y0)) {
                    int yLo2 = std::min(a.y1, b.y1) + 1;
                    int yHi2 = std::max(a.y0, b.y0) - 1;
                    bool ok  = true;
                    std::set<int> crossed;
                    for (int y = yLo2; y <= yHi2 && ok; ++y) {
                        for (int x = xLo; x <= xHi; ++x) {
                            int ow = sc.owner[y * sc.w + x];
                            if (in[y][x] != sc.bg && ow != i && ow != j) {
                                if (clearPath) {
                                    ok = false;
                                    break;
                                }
                                if (ow >= 0) {
                                    crossed.insert(ow);
                                }
                            }
                        }
                    }
                    if (ok) {
                        for (int y = yLo2; y <= yHi2; ++y) {
                            for (int x = xLo; x <= xHi; ++x) {
                                if (in[y][x] == sc.bg) {
                                    out[y][x] = bCol;
                                    any       = true;
                                }
                            }
                        }
                        if (recolorCrossed) {
                            for (int k : crossed) {
                                for (auto& p : sc.objs[k].pixels) {
                                    out[p[1]][p[0]] = bCol;
                                    any             = true;
                                }
                            }
                        }
                    }
                }
                continue;
            }
            int bcx = (b.x0 + b.x1) / 2;
            int bcy = (b.y0 + b.y1) / 2;
            int dx  = bcx - acx;
            int dy  = bcy - acy;
            bool ortho = (dx == 0 || dy == 0) && (dx != 0 || dy != 0);
            bool diag  = (std::abs(dx) == std::abs(dy)) && (dx != 0);
            if (dirMode == 0 && !ortho) {
                continue;
            }
            if (dirMode == 1 && !diag) {
                continue;
            }
            if (dirMode == 2 && !ortho && !diag) {
                continue;
            }
            int sx = (dx > 0) ? 1 : (dx < 0 ? -1 : 0);
            int sy = (dy > 0) ? 1 : (dy < 0 ? -1 : 0);
            int steps = std::max(std::abs(dx), std::abs(dy));
            std::vector<std::pair<int, int>> seg;
            std::set<int> crossed;
            bool ok = true;
            for (int s = 1; s < steps; ++s) {
                int x  = acx + s * sx;
                int y  = acy + s * sy;
                int ow = sc.owner[y * sc.w + x];
                if (ow == i || ow == j) {
                    continue;
                }
                if (in[y][x] != sc.bg) {
                    if (clearPath) {
                        ok = false;
                        break;
                    }
                    if (ow >= 0) {
                        crossed.insert(ow);
                    }
                } else {
                    seg.push_back({ x, y });
                }
            }
            if (ok && (!seg.empty() || (recolorCrossed && !crossed.empty()))) {
                for (auto [px, py] : seg) {
                    out[py][px] = bCol;
                    any         = true;
                }
                if (recolorCrossed) {
                    for (int k : crossed) {
                        for (auto& p : sc.objs[k].pixels) {
                            out[p[1]][p[0]] = bCol;
                            any             = true;
                        }
                    }
                }
            }
        }
    }
    return any ? std::optional<Grid>(out) : std::nullopt;
}

void solveObjectBridges(const Pairs& train, std::vector<CandidateProgram>& out)
{
    for (auto& [in, o] : train) {
        if (H(in) != H(o) || W(in) != W(o)) {
            return;
        }
    }
    int bg0 = backgroundOf(train[0].first);
    std::set<int> diffCols;
    bool hasFgChange = false;
    for (int y = 0; y < H(train[0].first); ++y) {
        for (int x = 0; x < W(train[0].first); ++x) {
            int a = train[0].first[y][x], b = train[0].second[y][x];
            if (a == bg0 && b != bg0) {
                diffCols.insert(b);
            } else if (a != bg0 && b != a) {
                hasFgChange = true;
            }
        }
    }
    if (diffCols.empty() || diffCols.size() > 4) {
        return;
    }
    std::vector<int> colModes { 0 };
    for (int c : diffCols) {
        colModes.push_back(1 + c);
    }
    const char* mNames[] = { "any", "sameColor", "sameShape", "sameD8", "diffColor" };
    const char* dNames[] = { "ortho", "diag", "ortho+diag", "bboxOverlap" };
    for (int pm : { 0, 1, 2 }) {
        Scene sc0 = parseScene(train[0].first, pm);
        if (sc0.objs.size() < 2 || sc0.objs.size() > 50) {
            continue;
        }
        for (int dm = 0; dm < 4; ++dm) {
            bool foundDir = false;
            for (int mk = 0; mk < 5 && !foundDir; ++mk) {
                for (int cp = 1; cp >= 0 && !foundDir; --cp) {
                    int maxRec = (cp == 0 && hasFgChange) ? 1 : 0;
                    for (int rec = 0; rec <= maxRec && !foundDir; ++rec) {
                        for (int cm : colModes) {
                            auto g0 = applyObjectBridge(train[0].first, pm, mk, dm, cp == 1, rec == 1, cm, nullptr);
                            if (!g0 || *g0 != train[0].second) {
                                continue;
                            }
                            bool allOk = true;
                            for (size_t pi = 1; pi < train.size(); ++pi) {
                                auto gp = applyObjectBridge(train[pi].first, pm, mk, dm, cp == 1, rec == 1, cm, nullptr);
                                if (!gp || *gp != train[pi].second) {
                                    allOk = false;
                                    break;
                                }
                            }
                            if (allOk) {
                                std::string desc = std::string("for each object pair (") + kParseNames[pm] + ", " + mNames[mk] + "): " + dNames[dm] + " bridge" + (rec ? " + recolor crossed" : "");
                                double cost      = 1.95 + 0.04 * mk + 0.04 * dm + (rec ? 0.08 : 0.0) + (cm > 0 ? 0.08 : 0.0) + 0.02 * pm;
                                out.push_back({ desc, cost, [pm, mk, dm, cp, rec, cm](const Grid& in, const TableLoop& cellExec) {
                                                   return applyObjectBridge(in, pm, mk, dm, cp == 1, rec == 1, cm, &cellExec);
                                               } });
                                foundDir = true;
                                break;
                            }
                        }
                    }
                }
            }
        }
    }
}

std::optional<Grid> applyGroupPatternCopy(const Grid& in, int parseMode, int groupMode, int copyMode, const TableLoop* cellExec)
{
    Scene sc = parseScene(in, parseMode);
    int n    = static_cast<int>(sc.objs.size());
    if (n < 2 || n > 60) {
        return {};
    }
    std::map<int, int> tbl;
    std::set<int> q;
    for (int c = 0; c < 10; ++c) {
        tbl[c] = c;
        q.insert(c);
    }
    auto res = cellExec ? (*cellExec)(tbl, q) : tbl;

    std::map<std::tuple<int, int, int>, std::vector<int>> groups;
    for (int i = 0; i < n; ++i) {
        const auto& o = sc.objs[i];
        if (o.color == sc.bg || o.w < 3 || o.h < 3) {
            continue;
        }
        if (groupMode == 0) {
            groups[{ o.color, o.w, o.h }].push_back(i);
        } else if (groupMode == 1) {
            groups[{ 0, o.w, o.h }].push_back(i);
        } else {
            groups[{ o.color, 0, 0 }].push_back(i);
        }
    }

    Grid out = in;
    bool any = false;
    for (auto& [key, idxs] : groups) {
        if (idxs.size() < 2) {
            continue;
        }
        auto richness = [&](int idx) -> std::pair<int, int> {
            const auto& o = sc.objs[idx];
            int nonBg     = 0;
            std::set<int> cols;
            for (int y = o.y0; y <= o.y1; ++y) {
                for (int x = o.x0; x <= o.x1; ++x) {
                    if (in[y][x] != sc.bg) {
                        ++nonBg;
                        cols.insert(in[y][x]);
                    }
                }
            }
            return { static_cast<int>(cols.size()), nonBg };
        };
        int srcIdx = -1;
        std::pair<int, int> bestR { -1, -1 };
        bool tie = false;
        for (int idx : idxs) {
            auto r = richness(idx);
            if (r > bestR) {
                bestR  = r;
                srcIdx = idx;
                tie    = false;
            } else if (r == bestR) {
                tie = true;
            }
        }
        if (srcIdx < 0 || tie) {
            continue;
        }
        const auto& S = sc.objs[srcIdx];
        for (int idx : idxs) {
            if (idx == srcIdx) {
                continue;
            }
            const auto& D = sc.objs[idx];
            if (groupMode <= 1) {
                if (D.w != S.w || D.h != S.h) {
                    continue;
                }
                for (int ly = 0; ly < S.h; ++ly) {
                    for (int lx = 0; lx < S.w; ++lx) {
                        int scCol = in[S.y0 + ly][S.x0 + lx];
                        int dcCol = in[D.y0 + ly][D.x0 + lx];
                        if (scCol == sc.bg) {
                            continue;
                        }
                        if (copyMode == 0 && dcCol == sc.bg) {
                            out[D.y0 + ly][D.x0 + lx] = res[scCol];
                            any                       = true;
                        } else if (copyMode == 1 && dcCol == sc.bg) {
                            out[D.y0 + ly][D.x0 + lx] = (scCol == S.color) ? res[D.color] : res[scCol];
                            any                       = true;
                        } else if (copyMode == 2 && scCol != S.color) {
                            out[D.y0 + ly][D.x0 + lx] = res[scCol];
                            any                       = true;
                        }
                    }
                }
            } else {
                if (bestR.first < 2) {
                    continue;
                }
                if (S.w > D.w && S.h > D.h && S.w % D.w == 0 && S.h % D.h == 0) {
                    int kx = S.w / D.w, ky = S.h / D.h;
                    for (int ly = 0; ly < D.h; ++ly) {
                        for (int lx = 0; lx < D.w; ++lx) {
                            int scCol = in[S.y0 + ly * ky][S.x0 + lx * kx];
                            if (scCol != sc.bg && scCol != S.color) {
                                out[D.y0 + ly][D.x0 + lx] = res[scCol];
                                any                       = true;
                            }
                        }
                    }
                } else if (D.w > S.w && D.h > S.h && D.w % S.w == 0 && D.h % S.h == 0) {
                    int kx = D.w / S.w, ky = D.h / S.h;
                    for (int ly = 0; ly < D.h; ++ly) {
                        for (int lx = 0; lx < D.w; ++lx) {
                            int scCol = in[S.y0 + ly / ky][S.x0 + lx / kx];
                            if (scCol != sc.bg && scCol != S.color) {
                                out[D.y0 + ly][D.x0 + lx] = res[scCol];
                                any                       = true;
                            }
                        }
                    }
                }
            }
        }
    }
    return any ? std::optional<Grid>(out) : std::nullopt;
}

std::optional<Grid> applyMarkerColorTransfer(const Grid& in, int parseMode, int relMode, bool keepMarkers, const TableLoop* cellExec)
{
    Scene sc = parseScene(in, parseMode);
    int n    = static_cast<int>(sc.objs.size());
    if (n < 2 || n > 60) {
        return {};
    }
    std::vector<int> markers, targets;
    for (int i = 0; i < n; ++i) {
        if (sc.objs[i].color == sc.bg) {
            continue;
        }
        if (sc.objs[i].size == 1) {
            markers.push_back(i);
        } else {
            targets.push_back(i);
        }
    }
    if (markers.empty() || targets.empty()) {
        return {};
    }
    std::map<int, int> tbl;
    std::set<int> q;
    for (int m : markers) {
        tbl[sc.objs[m].color] = sc.objs[m].color;
        q.insert(sc.objs[m].color);
    }
    auto res = cellExec ? (*cellExec)(tbl, q) : tbl;

    Grid out = in;
    if (!keepMarkers) {
        for (int m : markers) {
            for (auto& p : sc.objs[m].pixels) {
                out[p[1]][p[0]] = sc.bg;
            }
        }
    }
    bool any = false;
    for (int ti : targets) {
        const auto& t = sc.objs[ti];
        int bestM     = -1;
        int bestD     = 1000000;
        for (int mi : markers) {
            const auto& m = sc.objs[mi];
            int dx        = std::max({ 0, t.x0 - m.x1, m.x0 - t.x1 });
            int dy        = std::max({ 0, t.y0 - m.y1, m.y0 - t.y1 });
            int d         = dx + dy;
            if (relMode == 1 && !(m.x0 >= t.x0 && m.x0 <= t.x1) && !(m.y0 >= t.y0 && m.y0 <= t.y1)) {
                continue;
            }
            if (relMode == 2 && (dx > 1 || dy > 1)) {
                continue;
            }
            if (d < bestD) {
                bestD = d;
                bestM = mi;
            }
        }
        if (bestM >= 0) {
            int col = res[sc.objs[bestM].color];
            for (auto& p : t.pixels) {
                out[p[1]][p[0]] = col;
                any             = true;
            }
        }
    }
    return any ? std::optional<Grid>(out) : std::nullopt;
}

void solveObjectTransfers(const Pairs& train, std::vector<CandidateProgram>& out)
{
    for (auto& [in, o] : train) {
        if (H(in) != H(o) || W(in) != W(o)) {
            return;
        }
    }
    if (train[0].first == train[0].second) {
        return;
    }
    const char* gNames[] = { "color+size", "size", "color+scale" };
    for (int pm : { 0, 1, 2 }) {
        for (int gm = 0; gm < 3; ++gm) {
            int maxCm = (gm == 2) ? 0 : 2;
            for (int cm = 0; cm <= maxCm; ++cm) {
                auto g0 = applyGroupPatternCopy(train[0].first, pm, gm, cm, nullptr);
                if (!g0 || *g0 != train[0].second) {
                    continue;
                }
                bool allOk = true;
                for (size_t pi = 1; pi < train.size(); ++pi) {
                    auto gp = applyGroupPatternCopy(train[pi].first, pm, gm, cm, nullptr);
                    if (!gp || *gp != train[pi].second) {
                        allOk = false;
                        break;
                    }
                }
                if (allOk) {
                    std::string desc = std::string("for each object group (") + kParseNames[pm] + ", " + gNames[gm] + "): copy densest template to peers";
                    out.push_back({ desc, 2.0 + 0.05 * gm + 0.03 * cm + 0.02 * pm,
                                    [pm, gm, cm](const Grid& in, const TableLoop& cellExec) {
                                        return applyGroupPatternCopy(in, pm, gm, cm, &cellExec);
                                    } });
                    break;
                }
            }
        }
    }
    const char* rNames[] = { "nearest", "aligned", "touching" };
    for (int pm : { 0, 1 }) {
        for (int rm = 0; rm < 3; ++rm) {
            for (int km = 0; km <= 1; ++km) {
                auto g0 = applyMarkerColorTransfer(train[0].first, pm, rm, km == 1, nullptr);
                if (!g0 || *g0 != train[0].second) {
                    continue;
                }
                bool allOk = true;
                for (size_t pi = 1; pi < train.size(); ++pi) {
                    auto gp = applyMarkerColorTransfer(train[pi].first, pm, rm, km == 1, nullptr);
                    if (!gp || *gp != train[pi].second) {
                        allOk = false;
                        break;
                    }
                }
                if (allOk) {
                    std::string desc = std::string("for each object (") + kParseNames[pm] + "): recolor from " + rNames[rm] + " marker" + (km ? "" : " (erase markers)");
                    out.push_back({ desc, 2.0 + 0.05 * rm + 0.03 * pm,
                                    [pm, rm, km](const Grid& in, const TableLoop& cellExec) {
                                        return applyMarkerColorTransfer(in, pm, rm, km == 1, &cellExec);
                                    } });
                }
            }
        }
    }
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

std::optional<Grid> applyPatchReplace(const Grid& in, const Grid& P, const Grid& Q, int bgP, int fgP, bool colorAgnostic, bool allowD8, const TableLoop* cellExec)
{
    int h  = H(in);
    int w  = W(in);
    int bg = backgroundOf(in);
    Grid out = in;
    bool any = false;
    std::map<int, int> tbl;
    std::set<int> qSet;
    for (int c = 0; c < 10; ++c) {
        tbl[c] = c;
        qSet.insert(c);
    }
    auto res = cellExec ? (*cellExec)(tbl, qSet) : tbl;

    int maxT = allowD8 ? 8 : 1;
    for (int t = 0; t < maxT; ++t) {
        Grid pT = (t == 0) ? P : d8Grid(P, t);
        Grid qT = (t == 0) ? Q : d8Grid(Q, t);
        int ph  = H(pT);
        int pw  = W(pT);
        if (ph > h || pw > w) {
            continue;
        }
        for (int y = 0; y <= h - ph; ++y) {
            for (int x = 0; x <= w - pw; ++x) {
                if (!colorAgnostic) {
                    bool ok = true;
                    for (int ly = 0; ly < ph && ok; ++ly) {
                        for (int lx = 0; lx < pw; ++lx) {
                            if (in[y + ly][x + lx] != pT[ly][lx]) {
                                ok = false;
                                break;
                            }
                        }
                    }
                    if (ok) {
                        for (int ly = 0; ly < ph; ++ly) {
                            for (int lx = 0; lx < pw; ++lx) {
                                out[y + ly][x + lx] = res[qT[ly][lx]];
                            }
                        }
                        any = true;
                    }
                } else {
                    int matchedFg = -1;
                    bool ok       = true;
                    for (int ly = 0; ly < ph && ok; ++ly) {
                        for (int lx = 0; lx < pw; ++lx) {
                            int pc = pT[ly][lx];
                            int ic = in[y + ly][x + lx];
                            if (pc == bgP) {
                                if (ic != bg) {
                                    ok = false;
                                    break;
                                }
                            } else {
                                if (ic == bg) {
                                    ok = false;
                                    break;
                                }
                                if (matchedFg < 0) {
                                    matchedFg = ic;
                                } else if (matchedFg != ic) {
                                    ok = false;
                                    break;
                                }
                            }
                        }
                    }
                    if (ok && matchedFg >= 0) {
                        for (int ly = 0; ly < ph; ++ly) {
                            for (int lx = 0; lx < pw; ++lx) {
                                int qc = qT[ly][lx];
                                if (qc == bgP) {
                                    out[y + ly][x + lx] = bg;
                                } else if (qc == fgP) {
                                    out[y + ly][x + lx] = res[matchedFg];
                                } else {
                                    out[y + ly][x + lx] = res[qc];
                                }
                            }
                        }
                        any = true;
                    }
                }
            }
        }
    }
    return any ? std::optional<Grid>(out) : std::nullopt;
}

std::optional<Grid> applySolidRectRecolor(const Grid& in, int minW, int minH, bool allowBg, int targetCol, const std::map<int, int>& colMap, const TableLoop* cellExec)
{
    int h  = H(in);
    int w  = W(in);
    int bg = backgroundOf(in);
    std::set<int> qSet;
    for (auto& [k, v] : colMap) {
        qSet.insert(k);
    }
    auto res = (cellExec && !colMap.empty()) ? (*cellExec)(colMap, qSet) : colMap;

    Grid out = in;
    bool any = false;
    for (int c = 0; c < 10; ++c) {
        if (!allowBg && c == bg) {
            continue;
        }
        int newC = targetCol;
        if (newC < 0) {
            auto it = res.find(c);
            if (it == res.end()) {
                continue;
            }
            newC = it->second;
        }
        std::vector<int> ht(w, 0);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                ht[x] = (in[y][x] == c) ? (ht[x] + 1) : 0;
            }
            for (int x = 0; x < w; ++x) {
                if (ht[x] < minH) {
                    continue;
                }
                int minCurH = ht[x];
                for (int x2 = x; x2 < w && ht[x2] >= minH; ++x2) {
                    minCurH = std::min(minCurH, ht[x2]);
                    int rw  = x2 - x + 1;
                    if (rw >= minW && minCurH >= minH) {
                        for (int py = y - minCurH + 1; py <= y; ++py) {
                            for (int px = x; px <= x2; ++px) {
                                out[py][px] = newC;
                                any         = true;
                            }
                        }
                    }
                }
            }
        }
    }
    return any ? std::optional<Grid>(out) : std::nullopt;
}

void solvePatchMatch(const Pairs& train, std::vector<CandidateProgram>& out)
{
    for (auto& [in, o] : train) {
        if (H(in) != H(o) || W(in) != W(o)) {
            return;
        }
    }
    const Grid& in0  = train[0].first;
    const Grid& out0 = train[0].second;
    int h0           = H(in0);
    int w0           = W(in0);
    int bg0          = backgroundOf(in0);

    std::vector<char> vis(w0 * h0, 0);
    struct DiffComp
    {
        int x0, y0, x1, y1, count;
        int inCol, outCol;
        bool uniformRect;
    };
    std::vector<DiffComp> comps;
    for (int y = 0; y < h0; ++y) {
        for (int x = 0; x < w0; ++x) {
            if (vis[y * w0 + x] || in0[y][x] == out0[y][x]) {
                continue;
            }
            DiffComp dc { x, y, x, y, 0, in0[y][x], out0[y][x], true };
            std::vector<int> st { y * w0 + x };
            vis[y * w0 + x] = 1;
            while (!st.empty()) {
                int u = st.back();
                st.pop_back();
                int ux = u % w0, uy = u / w0;
                ++dc.count;
                dc.x0 = std::min(dc.x0, ux);
                dc.y0 = std::min(dc.y0, uy);
                dc.x1 = std::max(dc.x1, ux);
                dc.y1 = std::max(dc.y1, uy);
                if (in0[uy][ux] != dc.inCol || out0[uy][ux] != dc.outCol) {
                    dc.uniformRect = false;
                }
                for (int d = 0; d < 8; ++d) {
                    int nx = ux + kDx[d], ny = uy + kDy[d];
                    if (nx >= 0 && ny >= 0 && nx < w0 && ny < h0 && !vis[ny * w0 + nx] && in0[ny][nx] != out0[ny][nx]) {
                        vis[ny * w0 + nx] = 1;
                        st.push_back(ny * w0 + nx);
                    }
                }
            }
            int rw = dc.x1 - dc.x0 + 1, rh = dc.y1 - dc.y0 + 1;
            if (dc.count != rw * rh) {
                dc.uniformRect = false;
            }
            comps.push_back(dc);
        }
    }
    if (comps.empty()) {
        return;
    }

    bool allUniformRect = true;
    int minRW = 1000, minRH = 1000;
    bool anyBgRect = false;
    std::set<int> rectTargets;
    std::map<int, int> rectColMap;
    bool colMapOk = true;
    for (auto& c : comps) {
        if (!c.uniformRect) {
            allUniformRect = false;
            break;
        }
        minRW = std::min(minRW, c.x1 - c.x0 + 1);
        minRH = std::min(minRH, c.y1 - c.y0 + 1);
        if (c.inCol == bg0) {
            anyBgRect = true;
        }
        rectTargets.insert(c.outCol);
        auto it = rectColMap.find(c.inCol);
        if (it == rectColMap.end()) {
            rectColMap[c.inCol] = c.outCol;
        } else if (it->second != c.outCol) {
            colMapOk = false;
        }
    }
    if (allUniformRect && minRW >= 3 && minRH >= 3) {
        int minDim = std::min(minRW, minRH);
        std::vector<std::pair<int, int>> dims { { minDim, minDim } };
        if (minRW != minRH) {
            dims.push_back({ minRW, minRH });
        }
        for (auto [mw, mh] : dims) {
            if (rectTargets.size() == 1) {
                int tc = *rectTargets.begin();
                std::map<int, int> emptyMap;
                auto g0 = applySolidRectRecolor(in0, mw, mh, anyBgRect, tc, emptyMap, nullptr);
                if (g0 && *g0 == out0) {
                    bool allOk = true;
                    for (size_t pi = 1; pi < train.size(); ++pi) {
                        auto gp = applySolidRectRecolor(train[pi].first, mw, mh, anyBgRect, tc, emptyMap, nullptr);
                        if (!gp || *gp != train[pi].second) {
                            allOk = false;
                            break;
                        }
                    }
                    if (allOk) {
                        std::string desc = "for each solid monochrome rect (>=" + std::to_string(mw) + "x" + std::to_string(mh) + "): recolor to " + std::to_string(tc);
                        out.push_back({ desc, 2.05, [mw, mh, anyBgRect, tc, emptyMap](const Grid& in, const TableLoop& cellExec) {
                                           return applySolidRectRecolor(in, mw, mh, anyBgRect, tc, emptyMap, &cellExec);
                                       } });
                        break;
                    }
                }
            } else if (colMapOk && !rectColMap.empty()) {
                auto g0 = applySolidRectRecolor(in0, mw, mh, anyBgRect, -1, rectColMap, nullptr);
                if (g0 && *g0 == out0) {
                    bool allOk = true;
                    for (size_t pi = 1; pi < train.size(); ++pi) {
                        auto gp = applySolidRectRecolor(train[pi].first, mw, mh, anyBgRect, -1, rectColMap, nullptr);
                        if (!gp || *gp != train[pi].second) {
                            allOk = false;
                            break;
                        }
                    }
                    if (allOk) {
                        std::string desc = "for each solid monochrome rect (>=" + std::to_string(mw) + "x" + std::to_string(mh) + "): recolor via table";
                        out.push_back({ desc, 2.1, [mw, mh, anyBgRect, rectColMap](const Grid& in, const TableLoop& cellExec) {
                                           return applySolidRectRecolor(in, mw, mh, anyBgRect, -1, rectColMap, &cellExec);
                                       } });
                        break;
                    }
                }
            }
        }
    }

    std::stable_sort(comps.begin(), comps.end(), [](const DiffComp& a, const DiffComp& b) {
        return (a.x1 - a.x0 + 1) * (a.y1 - a.y0 + 1) < (b.x1 - b.x0 + 1) * (b.y1 - b.y0 + 1);
    });
    int tried = 0;
    for (auto& dc : comps) {
        if (tried >= 2) {
            break;
        }
        ++tried;
        for (int pad = 0; pad <= 1; ++pad) {
            int x0 = std::max(0, dc.x0 - pad);
            int y0 = std::max(0, dc.y0 - pad);
            int x1 = std::min(w0 - 1, dc.x1 + pad);
            int y1 = std::min(h0 - 1, dc.y1 + pad);
            int pw = x1 - x0 + 1;
            int ph = y1 - y0 + 1;
            if (pw < 2 || ph < 2 || pw > 7 || ph > 7 || pw * ph > 36 || (pw == w0 && ph == h0)) {
                continue;
            }
            Grid P(ph, std::vector<int>(pw, 0));
            Grid Q(ph, std::vector<int>(pw, 0));
            std::set<int> fgPSet;
            for (int ly = 0; ly < ph; ++ly) {
                for (int lx = 0; lx < pw; ++lx) {
                    P[ly][lx] = in0[y0 + ly][x0 + lx];
                    Q[ly][lx] = out0[y0 + ly][x0 + lx];
                    if (P[ly][lx] != bg0) {
                        fgPSet.insert(P[ly][lx]);
                    }
                }
            }
            int fgP = (fgPSet.size() == 1) ? *fgPSet.begin() : -1;
            for (int ag = 0; ag <= (fgP >= 0 ? 1 : 0); ++ag) {
                for (int d8 = 0; d8 <= 1; ++d8) {
                    auto g0 = applyPatchReplace(in0, P, Q, bg0, fgP, ag == 1, d8 == 1, nullptr);
                    if (!g0 || *g0 != out0) {
                        continue;
                    }
                    bool allOk = true;
                    for (size_t pi = 1; pi < train.size(); ++pi) {
                        auto gp = applyPatchReplace(train[pi].first, P, Q, bg0, fgP, ag == 1, d8 == 1, nullptr);
                        if (!gp || *gp != train[pi].second) {
                            allOk = false;
                            break;
                        }
                    }
                    if (allOk) {
                        std::string desc = std::string("for each ") + std::to_string(pw) + "x" + std::to_string(ph) + " patch match" + (ag ? " (mask)" : "") + (d8 ? " (D8)" : "") + ": replace";
                        out.push_back({ desc, 2.05 + 0.05 * d8 + 0.05 * (1 - ag),
                                        [P, Q, bg0, fgP, ag, d8](const Grid& in, const TableLoop& cellExec) {
                                            return applyPatchReplace(in, P, Q, bg0, fgP, ag == 1, d8 == 1, &cellExec);
                                        } });
                        return;
                    }
                }
            }
        }
    }
}

} // namespace

std::vector<CandidateProgram> solveAll(const Pairs& train)
{
    std::vector<CandidateProgram> ret;
    solveGravityLoops(train, ret);
    solveStampLoops(train, ret);
    solveObjectBridges(train, ret);
    solveObjectTransfers(train, ret);
    solvePatchMatch(train, ret);
    solveObjectFates(train, ret);
    std::stable_sort(ret.begin(), ret.end(), [](const CandidateProgram& a, const CandidateProgram& b) { return a.cost < b.cost; });
    return ret;
}

std::vector<CandidateProgram> proposePartial(const Pairs& train, int limit)
{
    std::vector<CandidateProgram> ret;
    if (train.empty() || limit <= 0) {
        return ret;
    }
    for (const auto& [in, o] : train) {
        if (H(in) != H(o) || W(in) != W(o) || H(in) > 30 || W(in) > 30) {
            return ret;
        }
    }
    int totalOldDiff = 0;
    std::vector<int> oldDiff(train.size(), 0);
    for (size_t pi = 0; pi < train.size(); ++pi) {
        const auto& in  = train[pi].first;
        const auto& tgt = train[pi].second;
        for (int y = 0; y < H(in); ++y) {
            for (int x = 0; x < W(in); ++x) {
                if (in[y][x] != tgt[y][x]) {
                    ++oldDiff[pi];
                    ++totalOldDiff;
                }
            }
        }
    }
    if (totalOldDiff == 0) {
        return ret;
    }

    struct ScoredCand
    {
        double score;
        CandidateProgram prog;
    };
    std::vector<ScoredCand> cands;
    std::set<std::vector<Grid>> seenMids;

    std::vector<ShiftAction> baseShifts;
    baseShifts.push_back({ 0, 0, 0, 0 });
    for (int d = 0; d < 4; ++d) {
        baseShifts.push_back({ 3, d, 0, 0 });
        baseShifts.push_back({ 5, d, 0, 0 });
    }
    baseShifts.push_back({ 4, 0, 0, 0 });
    baseShifts.push_back({ 6, 0, 0, 0 });
    baseShifts.push_back({ 7, 0, 0, 0 });

    for (int mode : { 0, 1, 2 }) {
        std::vector<Scene> scenes;
        bool ok = true;
        for (const auto& [in, o] : train) {
            Scene sc = parseScene(in, mode);
            if (sc.objs.empty() || sc.objs.size() > 80) {
                ok = false;
                break;
            }
            scenes.push_back(std::move(sc));
        }
        if (!ok) {
            continue;
        }

        std::vector<ShiftAction> modeShifts = baseShifts;
        {
            Scene out0 = parseScene(train[0].second, mode);
            std::set<std::pair<int, int>> inferred;
            for (const auto& io : scenes[0].objs) {
                for (const auto& oo : out0.objs) {
                    if (io.shapeHash == oo.shapeHash && (io.x0 != oo.x0 || io.y0 != oo.y0)) {
                        inferred.insert({ oo.x0 - io.x0, oo.y0 - io.y0 });
                    }
                }
            }
            int added = 0;
            for (auto [dx, dy] : inferred) {
                modeShifts.push_back({ 1, dx, dy, 0 });
                if (++added >= 10) break;
            }
        }

        auto evalPartialAction = [&](int actKind, int actVal, int sepKind, int f1, int v1, const std::string& actName) {
            auto applyOnScene = [actKind, actVal, sepKind, f1, v1, modeShifts](const Scene& sc) -> std::optional<Grid> {
                if (sc.objs.empty()) {
                    return {};
                }
                Grid out = sc.g;
                std::vector<char> stationary(sc.w * sc.h, 0);
                std::vector<char> selected(sc.objs.size(), 0);
                for (size_t i = 0; i < sc.objs.size(); ++i) {
                    bool hit = (sepKind == 0) ? true : (sepKind == 1 ? objFeat(sc, sc.objs[i], f1) == v1 : objFeat(sc, sc.objs[i], f1) != v1);
                    selected[i] = hit ? 1 : 0;
                    if (!hit && sc.objs[i].color != sc.bg) {
                        for (auto& px : sc.objs[i].pixels) {
                            stationary[px[1] * sc.w + px[0]] = 1;
                        }
                    }
                }
                if (actKind == 0) {
                    for (size_t i = 0; i < sc.objs.size(); ++i) {
                        if (selected[i]) {
                            for (auto& px : sc.objs[i].pixels) {
                                out[px[1]][px[0]] = sc.bg;
                            }
                        }
                    }
                } else if (actKind == 1) {
                    for (size_t i = 0; i < sc.objs.size(); ++i) {
                        if (selected[i]) {
                            auto body = transformBody(sc, sc.objs[i], 0, modeShifts[0], actVal, nullptr);
                            for (auto& px : body) {
                                out[px[1]][px[0]] = px[2];
                            }
                        }
                    }
                } else if (actKind == 2) {
                    for (size_t i = 0; i < sc.objs.size(); ++i) {
                        if (selected[i]) {
                            for (auto& px : sc.objs[i].pixels) {
                                out[px[1]][px[0]] = sc.bg;
                            }
                        }
                    }
                    for (size_t i = 0; i < sc.objs.size(); ++i) {
                        if (selected[i]) {
                            std::vector<char> blk = stationary;
                            for (auto& px : sc.objs[i].pixels) {
                                blk[px[1] * sc.w + px[0]] = 0;
                            }
                            auto body = transformBody(sc, sc.objs[i], 0, modeShifts[actVal], 0, &blk);
                            if (body.empty()) {
                                return {};
                            }
                            for (auto& px : body) {
                                out[px[1]][px[0]] = px[2];
                            }
                        }
                    }
                } else if (actKind == 3) {
                    for (size_t i = 0; i < sc.objs.size(); ++i) {
                        if (selected[i]) {
                            for (auto& px : computeAddition(sc, static_cast<int>(i), actVal)) {
                                out[px[1]][px[0]] = px[2];
                            }
                        }
                    }
                }
                return out;
            };

            std::vector<Grid> mids;
            mids.reserve(train.size());
            int totalNewDiff    = 0;
            int totalNewErr     = 0;
            int totalFixed      = 0;
            int totalOldSilDiff = 0;
            int totalNewSilDiff = 0;
            int totalSilFixed   = 0;
            int totalSilHurt    = 0;
            bool allPairPixOk   = true;
            bool allPairSilOk   = (actKind == 2);
            for (size_t pi = 0; pi < train.size(); ++pi) {
                auto g = applyOnScene(scenes[pi]);
                if (!g) {
                    return;
                }
                const auto& in  = train[pi].first;
                const auto& tgt = train[pi].second;
                int bg = scenes[pi].bg;
                int newDiff = 0, fixed = 0, hurt = 0;
                int oldSil = 0, newSil = 0, sFix = 0, sHurt = 0;
                for (int y = 0; y < H(in); ++y) {
                    for (int x = 0; x < W(in); ++x) {
                        if ((*g)[y][x] != tgt[y][x]) {
                            ++newDiff;
                            if (in[y][x] == tgt[y][x]) {
                                ++hurt;
                            }
                        } else if (in[y][x] != tgt[y][x]) {
                            ++fixed;
                        }
                        if (actKind == 2) {
                            bool inF  = in[y][x] != bg;
                            bool gF   = (*g)[y][x] != bg;
                            bool tgtF = tgt[y][x] != bg;
                            if (inF != tgtF) ++oldSil;
                            if (gF != tgtF) {
                                ++newSil;
                                if (inF == tgtF) ++sHurt;
                            } else if (inF != tgtF) {
                                ++sFix;
                            }
                        }
                    }
                }
                if ((oldDiff[pi] > 0 && newDiff >= oldDiff[pi]) || hurt > std::max(0, fixed / 10)) {
                    allPairPixOk = false;
                }
                if (actKind == 2) {
                    if ((oldSil > 0 && newSil >= oldSil) || sHurt > std::max(0, sFix / 10)) {
                        allPairSilOk = false;
                    }
                    totalOldSilDiff += oldSil;
                    totalNewSilDiff += newSil;
                    totalSilFixed += sFix;
                    totalSilHurt += sHurt;
                }
                totalNewDiff += newDiff;
                totalNewErr += hurt;
                totalFixed += fixed;
                mids.push_back(std::move(*g));
            }
            int netFixed = totalOldDiff - totalNewDiff;
            bool pixGood = allPairPixOk && netFixed >= std::max(1, totalOldDiff / 10) && totalNewDiff > 0 && totalNewErr <= netFixed / 10;
            bool silGood = allPairSilOk && totalOldSilDiff > 0 && (totalOldSilDiff - totalNewSilDiff) >= std::max(1, totalOldSilDiff / 4) && totalNewDiff > 0 && totalSilHurt <= (totalOldSilDiff - totalNewSilDiff) / 10;
            if (!pixGood && !silGood) {
                return;
            }
            if (!seenMids.insert(mids).second) {
                return;
            }
            double cost = 1.0 + (sepKind > 0 ? 0.55 + featPenalty(f1) + valPenalty(f1, v1) : 0.0);
            std::string selStr = (sepKind == 0) ? "all" : (std::string(kFeatNames[f1]) + (sepKind == 1 ? "=" : "!=") + std::to_string(v1));
            std::string desc = std::string("partial obj(") + kParseNames[mode] + ", " + selStr + "): " + actName;
            double gainFrac = pixGood ? (static_cast<double>(netFixed) / static_cast<double>(totalOldDiff)) : (0.7 * static_cast<double>(totalOldSilDiff - totalNewSilDiff) / static_cast<double>(totalOldSilDiff));
            double score = -gainFrac + 0.04 * cost;
            auto applyOne = [mode, applyOnScene](const Grid& in, const TableLoop&) -> std::optional<Grid> {
                Scene sc = parseScene(in, mode);
                return applyOnScene(sc);
            };
            cands.push_back({ score, CandidateProgram { desc, cost, applyOne } });
        };

        auto testAtomicAction = [&](int actKind, int actVal, const std::string& actName) {
            std::vector<std::vector<int>> posObjs(scenes.size());
            std::vector<std::vector<int>> okObjs(scenes.size());
            for (size_t pi = 0; pi < scenes.size(); ++pi) {
                const auto& sc  = scenes[pi];
                const auto& tgt = train[pi].second;
                std::vector<char> stationary(sc.w * sc.h, 0);
                for (const auto& o : sc.objs) {
                    bool stays = true;
                    for (const auto& px : o.pixels) {
                        if (tgt[px[1]][px[0]] != px[2]) {
                            stays = false;
                            break;
                        }
                    }
                    if (stays) {
                        for (const auto& px : o.pixels) {
                            stationary[px[1] * sc.w + px[0]] = 1;
                        }
                    }
                }
                for (int oi = 0; oi < static_cast<int>(sc.objs.size()); ++oi) {
                    const auto& o = sc.objs[oi];
                    int fixed = 0, hurt = 0;
                    if (actKind == 0) {
                        for (const auto& px : o.pixels) {
                            if (tgt[px[1]][px[0]] == sc.bg && px[2] != sc.bg) ++fixed;
                            else if (tgt[px[1]][px[0]] != sc.bg && px[2] == tgt[px[1]][px[0]]) ++hurt;
                        }
                    } else if (actKind == 1) {
                        auto body = transformBody(sc, o, 0, modeShifts[0], actVal, nullptr);
                        for (const auto& px : body) {
                            int cur = sc.g[px[1]][px[0]];
                            int want = tgt[px[1]][px[0]];
                            if (px[2] == want && cur != want) ++fixed;
                            else if (px[2] != want && cur == want) ++hurt;
                        }
                    } else if (actKind == 2) {
                        std::vector<char> blk = stationary;
                        for (const auto& px : o.pixels) blk[px[1] * sc.w + px[0]] = 0;
                        auto body = transformBody(sc, o, 0, modeShifts[actVal], 0, &blk);
                        if (body.empty()) continue;
                        bool moved = false;
                        for (size_t k = 0; k < body.size(); ++k) {
                            if (body[k][0] != o.pixels[k][0] || body[k][1] != o.pixels[k][1]) {
                                moved = true;
                                break;
                            }
                        }
                        if (!moved) continue;
                        for (const auto& px : body) {
                            bool tgtFg = tgt[px[1]][px[0]] != sc.bg;
                            bool inFg  = sc.g[px[1]][px[0]] != sc.bg;
                            if (tgtFg && !inFg) ++fixed;
                            else if (!tgtFg) ++hurt;
                        }
                    } else if (actKind == 3) {
                        auto add = computeAddition(sc, oi, actVal);
                        if (add.empty()) continue;
                        for (const auto& px : add) {
                            int want = tgt[px[1]][px[0]];
                            if (px[2] == want && sc.g[px[1]][px[0]] != want) ++fixed;
                            else if (px[2] != want) ++hurt;
                        }
                    }
                    if (hurt == 0) {
                        okObjs[pi].push_back(oi);
                        if (fixed > 0) {
                            posObjs[pi].push_back(oi);
                        }
                    }
                }
                if (posObjs[pi].empty()) {
                    return;
                }
            }
            evalPartialAction(actKind, actVal, 0, -1, 0, actName);
            const auto& sc0 = scenes[0];
            int p0 = posObjs[0][0];
            for (int f = 0; f < kNumFeats; ++f) {
                int v = objFeat(sc0, sc0.objs[p0], f);
                bool allPosMatch = true;
                for (size_t pi = 0; pi < scenes.size() && allPosMatch; ++pi) {
                    for (int oi : posObjs[pi]) {
                        if (objFeat(scenes[pi], scenes[pi].objs[oi], f) != v) {
                            allPosMatch = false;
                            break;
                        }
                    }
                }
                if (allPosMatch) {
                    evalPartialAction(actKind, actVal, 1, f, v, actName);
                }
            }
            int negObj = -1;
            for (int oi = 0; oi < static_cast<int>(sc0.objs.size()); ++oi) {
                if (std::find(okObjs[0].begin(), okObjs[0].end(), oi) == okObjs[0].end()) {
                    negObj = oi;
                    break;
                }
            }
            if (negObj >= 0) {
                for (int f = 0; f < kNumFeats; ++f) {
                    int vn = objFeat(sc0, sc0.objs[negObj], f);
                    bool noPosHasVn = true;
                    for (size_t pi = 0; pi < scenes.size() && noPosHasVn; ++pi) {
                        for (int oi : posObjs[pi]) {
                            if (objFeat(scenes[pi], scenes[pi].objs[oi], f) == vn) {
                                noPosHasVn = false;
                                break;
                            }
                        }
                    }
                    if (noPosHasVn) {
                        evalPartialAction(actKind, actVal, 2, f, vn, actName);
                    }
                }
            }
        };

        testAtomicAction(0, 0, "delete");
        std::array<bool, 10> tgtCols {};
        for (const auto& [in, tgt] : train) {
            for (const auto& r : tgt) {
                for (int c : r) {
                    if (c >= 0 && c < 10) tgtCols[c] = true;
                }
            }
        }
        for (int c = 0; c < 10; ++c) {
            if (tgtCols[c]) {
                testAtomicAction(1, 1 + c, "recolor " + std::to_string(c));
            }
        }
        for (int r = 11; r <= 18; ++r) {
            testAtomicAction(1, r, "recolor rel(" + std::to_string(r) + ")");
        }
        for (int si = 1; si < static_cast<int>(modeShifts.size()); ++si) {
            testAtomicAction(2, si, "move(" + std::to_string(si) + ")");
        }
        for (int c = 0; c < 10; ++c) {
            if (tgtCols[c]) {
                testAtomicAction(3, 1 + c, "outline4 " + std::to_string(c));
                testAtomicAction(3, 11 + c, "outline8 " + std::to_string(c));
                testAtomicAction(3, 31 + c, "fillHoles " + std::to_string(c));
                testAtomicAction(3, 42 + c, "fillBox " + std::to_string(c));
            }
        }
        testAtomicAction(3, 41, "fillHoles own");
        for (int d = 0; d < 8; ++d) {
            testAtomicAction(3, 52 + d, "ray(" + std::to_string(d) + ")");
        }
        testAtomicAction(3, 60, "connect ortho");
    }

    std::stable_sort(cands.begin(), cands.end(), [](const ScoredCand& a, const ScoredCand& b) { return a.score < b.score; });
    for (int i = 0; i < static_cast<int>(cands.size()) && i < limit; ++i) {
        ret.push_back(std::move(cands[i].prog));
    }
    return ret;
}

} // namespace objects
} // namespace cli
} // namespace infocell
