#include "LoopFeatures.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <set>

namespace infocell {
namespace cli {
namespace features {

namespace {

constexpr int kNone      = 10;
constexpr int kBase      = 32;
constexpr int kWild      = 31;
constexpr int kValMax    = 30;
constexpr size_t kMaxKey = 4;
constexpr size_t kBeam   = 18;
constexpr int kMaxTable  = 64;

const int kDx[]     = { -1, 1, 0, 0, -1, 1, -1, 1 };
const int kDy[]     = { 0, 0, -1, 1, -1, -1, 1, 1 };
const char* kDirs[] = { "Left", "Right", "Up", "Down", "UpLeft", "UpRight", "DownLeft", "DownRight" };

int background(const std::array<int, 10>& counts, int area, int most)
{
    return (!counts[0] || (most != 0 && counts[most] * 2 > area && counts[most] >= 4 * counts[0])) ? most : 0;
}

struct View
{
    explicit View(const Grid& grid) :
        g(grid), h(static_cast<int>(grid.size())), w(static_cast<int>(grid[0].size()))
    {
        for (auto& row : g) {
            for (int c : row) {
                ++counts[c];
            }
        }
        mostAll  = static_cast<int>(std::max_element(counts.begin(), counts.end()) - counts.begin());
        leastAll = kNone;
        for (int c = 0; c < 10; ++c) {
            if (counts[c] && (leastAll == kNone || counts[c] < counts[leastAll])) {
                leastAll = c;
            }
        }
        bg       = background(counts, w * h, mostAll);
        leastBox = { w, h, -1, -1 };
        mostBox  = { w, h, -1, -1 };
        for (int c = 0; c < 10; ++c) {
            if (c == bg || !counts[c]) {
                continue;
            }
            ++colors;
            if (most == kNone || counts[c] > counts[most]) {
                most = c;
            }
            if (least == kNone || counts[c] < counts[least]) {
                least = c;
            }
        }
        rowCount.assign(h, 0);
        colCount.assign(w, 0);
        rowColors.assign(h, 0);
        colColors.assign(w, 0);
        rowMajor.assign(h, kNone);
        colMajor.assign(w, kNone);
        rowUniform.assign(h, false);
        colUniform.assign(w, false);
        for (int y = 0; y < h; ++y) {
            rowUniform[y] = std::all_of(g[y].begin(), g[y].end(), [&](int c) { return c == g[y][0]; });
            std::array<int, 10> rc {};
            for (int x = 0; x < w; ++x) {
                int c = g[y][x];
                if (c == least) {
                    leastBox = { std::min(leastBox[0], x), std::min(leastBox[1], y), std::max(leastBox[2], x), std::max(leastBox[3], y) };
                }
                if (c == most) {
                    mostBox = { std::min(mostBox[0], x), std::min(mostBox[1], y), std::max(mostBox[2], x), std::max(mostBox[3], y) };
                }
                if (c != bg) {
                    ++rowCount[y];
                    ++colCount[x];
                    ++rc[c];
                }
            }
            for (int c = 0; c < 10; ++c) {
                if (rc[c]) {
                    ++rowColors[y];
                    if (rowMajor[y] == kNone || rc[c] > rc[rowMajor[y]]) {
                        rowMajor[y] = c;
                    }
                }
            }
        }
        for (int x = 0; x < w; ++x) {
            bool uni = true;
            std::array<int, 10> cc {};
            for (int y = 0; y < h; ++y) {
                if (g[y][x] != g[0][x]) {
                    uni = false;
                }
                if (g[y][x] != bg) {
                    ++cc[g[y][x]];
                }
            }
            colUniform[x] = uni;
            for (int c = 0; c < 10; ++c) {
                if (cc[c]) {
                    ++colColors[x];
                    if (colMajor[x] == kNone || cc[c] > cc[colMajor[x]]) {
                        colMajor[x] = c;
                    }
                }
            }
        }
        morphBlocks();
        parts();
        figures();
        holes();
        layers();
        objects();
        cells();
        emergeMasks();
    }

    int at(int x, int y) const { return x < 0 || y < 0 || x >= w || y >= h ? kNone : g[y][x]; }
    bool filled(int x, int y) const
    {
        int c = at(x, y);
        return c != kNone && c != bg;
    }

    int ray(int x, int y, int d, bool other, int* dist = nullptr, bool* atBorder = nullptr) const
    {
        int own = at(x, y);
        int n   = 0;
        for (x += kDx[d], y += kDy[d]; x >= 0 && y >= 0 && x < w && y < h; x += kDx[d], y += kDy[d]) {
            ++n;
            if (other ? g[y][x] != own : g[y][x] != bg) {
                if (dist) {
                    *dist = n;
                }
                if (atBorder) {
                    *atBorder = (x == 0 || y == 0 || x == w - 1 || y == h - 1);
                }
                return g[y][x];
            }
        }
        if (dist) {
            *dist = 0;
        }
        if (atBorder) {
            *atBorder = false;
        }
        return kNone;
    }

    int nearestRay4(int x, int y) const
    {
        bool other  = filled(x, y);
        int bestD   = 1000;
        int bestCol = kNone;
        bool tie    = false;
        for (int d = 0; d < 4; ++d) {
            int dist = 0;
            int col  = ray(x, y, d, other, &dist);
            if (col == kNone || col == bg || dist <= 0) {
                continue;
            }
            if (dist < bestD) {
                bestD   = dist;
                bestCol = col;
                tie     = false;
            } else if (dist == bestD && col != bestCol) {
                tie = true;
            }
        }
        return tie ? kNone : bestCol;
    }

    void morphBlocks()
    {
        in2x2.assign(w * h, false);
        in3x3.assign(w * h, false);
        for (int y = 0; y + 1 < h; ++y) {
            for (int x = 0; x + 1 < w; ++x) {
                int c = g[y][x];
                if (c != bg && g[y][x + 1] == c && g[y + 1][x] == c && g[y + 1][x + 1] == c) {
                    in2x2[y * w + x] = in2x2[y * w + x + 1] = in2x2[(y + 1) * w + x] = in2x2[(y + 1) * w + x + 1] = true;
                }
            }
        }
        for (int y = 0; y + 2 < h; ++y) {
            for (int x = 0; x + 2 < w; ++x) {
                int c   = g[y][x];
                bool ok = c != bg;
                for (int dy = 0; dy < 3 && ok; ++dy) {
                    for (int dx = 0; dx < 3 && ok; ++dx) {
                        ok = g[y + dy][x + dx] == c;
                    }
                }
                if (ok) {
                    for (int dy = 0; dy < 3; ++dy) {
                        for (int dx = 0; dx < 3; ++dx) {
                            in3x3[(y + dy) * w + (x + dx)] = true;
                        }
                    }
                }
            }
        }
    }

    void flood(std::vector<int>& id, int start, int label, bool eight, const std::function<bool(int, int)>& joins, const std::function<void(int)>& visit)
    {
        std::vector<int> stack { start };
        id[start] = label;
        while (!stack.empty()) {
            int i = stack.back();
            stack.pop_back();
            visit(i);
            int x = i % w, y = i / w;
            for (int d = 0; d < (eight ? 8 : 4); ++d) {
                int nx = x + kDx[d], ny = y + kDy[d];
                if (nx < 0 || ny < 0 || nx >= w || ny >= h) {
                    continue;
                }
                int j = ny * w + nx;
                if (id[j] < 0 && joins(i, j)) {
                    id[j] = label;
                    stack.push_back(j);
                }
            }
        }
    }

    void parts()
    {
        part.assign(w * h, -1);
        for (int i = 0; i < w * h; ++i) {
            if (part[i] >= 0) {
                continue;
            }
            int label = static_cast<int>(partSize.size());
            partSize.push_back(0);
            partBorder.push_back(false);
            partColor.push_back(g[i / w][i % w]);
            partBox.push_back({ w, h, -1, -1 });
            flood(part, i, label, false, [&](int a, int b) { return g[a / w][a % w] == g[b / w][b % w]; }, [&](int k) {
                ++partSize[label];
                int x     = k % w, y = k / w;
                auto& box = partBox[label];
                box       = { std::min(box[0], x), std::min(box[1], y), std::max(box[2], x), std::max(box[3], y) };
                if (x == 0 || y == 0 || x == w - 1 || y == h - 1) {
                    partBorder[label] = true;
                }
            });
            auto& b  = partBox[label];
            int bw   = b[2] - b[0] + 1, bh = b[3] - b[1] + 1;
            partFilled.push_back(partSize[label] == bw * bh);
            partSquare.push_back(bw == bh);
        }
        partRank.assign(partSize.size(), kValMax);
        partRankAsc.assign(partSize.size(), kValMax);
        for (size_t p = 0; p < partSize.size(); ++p) {
            if (partColor[p] == bg) {
                continue;
            }
            int larger = 0, smaller = 0;
            for (size_t q = 0; q < partSize.size(); ++q) {
                if (partColor[q] == bg) {
                    continue;
                }
                larger += partSize[q] > partSize[p];
                smaller += partSize[q] < partSize[p];
            }
            partRank[p]    = larger;
            partRankAsc[p] = smaller;
        }
    }

    void figures()
    {
        fig.assign(w * h, -1);
        for (int i = 0; i < w * h; ++i) {
            if (fig[i] >= 0 || g[i / w][i % w] == bg) {
                continue;
            }
            int label = static_cast<int>(figSize.size());
            figSize.push_back(0);
            figColor.push_back(g[i / w][i % w]);
            figBox.push_back({ w, h, -1, -1 });
            flood(fig, i, label, true, [&](int a, int b) { return g[a / w][a % w] == g[b / w][b % w]; }, [&](int k) {
                ++figSize[label];
                int x     = k % w, y = k / w;
                auto& box = figBox[label];
                box       = { std::min(box[0], x), std::min(box[1], y), std::max(box[2], x), std::max(box[3], y) };
            });
        }
    }

    void holes()
    {
        partHoles.assign(partSize.size(), 0);
        holeContainer.assign(w * h, -1);
        bgEnclosed.assign(w * h, false);
        for (int i = 0; i < w * h; ++i) {
            int p = part[i];
            if (partColor[p] == bg && !partBorder[p]) {
                bgEnclosed[i] = true;
            }
        }
        for (size_t p = 0; p < partSize.size(); ++p) {
            if (partColor[p] == bg || partSize[p] < 4) {
                continue;
            }
            auto& bx = partBox[p];
            int x0 = std::max(0, bx[0] - 1), y0 = std::max(0, bx[1] - 1);
            int x1 = std::min(w - 1, bx[2] + 1), y1 = std::min(h - 1, bx[3] + 1);
            int lw = x1 - x0 + 1, lh = y1 - y0 + 1;
            if (lw < 3 || lh < 3) {
                continue;
            }
            std::vector<int> vis(lw * lh, 0);
            std::vector<int> st;
            auto pushIfOpen = [&](int lx, int ly) {
                int gx = x0 + lx, gy = y0 + ly;
                int li = ly * lw + lx;
                if (!vis[li] && part[gy * w + gx] != static_cast<int>(p)) {
                    vis[li] = 1;
                    st.push_back(li);
                }
            };
            for (int lx = 0; lx < lw; ++lx) {
                pushIfOpen(lx, 0);
                pushIfOpen(lx, lh - 1);
            }
            for (int ly = 0; ly < lh; ++ly) {
                pushIfOpen(0, ly);
                pushIfOpen(lw - 1, ly);
            }
            while (!st.empty()) {
                int li = st.back();
                st.pop_back();
                int lx = li % lw, ly = li / lw;
                for (int d = 0; d < 4; ++d) {
                    int nx = lx + kDx[d], ny = ly + kDy[d];
                    if (nx >= 0 && ny >= 0 && nx < lw && ny < lh) {
                        pushIfOpen(nx, ny);
                    }
                }
            }
            int hCount = 0;
            for (int ly = 0; ly < lh; ++ly) {
                for (int lx = 0; lx < lw; ++lx) {
                    int gx = x0 + lx, gy = y0 + ly;
                    int li = ly * lw + lx;
                    if (vis[li] || part[gy * w + gx] == static_cast<int>(p)) {
                        continue;
                    }
                    ++hCount;
                    st.push_back(li);
                    vis[li] = 2;
                    while (!st.empty()) {
                        int ci = st.back();
                        st.pop_back();
                        int cx = ci % lw, cy = ci / lw;
                        int gi = (y0 + cy) * w + (x0 + cx);
                        if (holeContainer[gi] < 0 || partSize[p] < partSize[holeContainer[gi]]) {
                            holeContainer[gi] = static_cast<int>(p);
                        }
                        for (int d = 0; d < 4; ++d) {
                            int nx = cx + kDx[d], ny = cy + kDy[d];
                            if (nx >= 0 && ny >= 0 && nx < lw && ny < lh) {
                                int ni = ny * lw + nx;
                                if (!vis[ni] && part[(y0 + ny) * w + (x0 + nx)] != static_cast<int>(p)) {
                                    vis[ni] = 2;
                                    st.push_back(ni);
                                }
                            }
                        }
                    }
                }
            }
            partHoles[p] = hCount;
        }
    }

    void layers()
    {
        partDepth.assign(w * h, 0);
        std::vector<int> q;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                int i   = y * w + x;
                int pid = part[i];
                bool bd = false;
                for (int d = 0; d < 4 && !bd; ++d) {
                    int nx = x + kDx[d], ny = y + kDy[d];
                    bd = (nx < 0 || ny < 0 || nx >= w || ny >= h || part[ny * w + nx] != pid);
                }
                if (bd) {
                    partDepth[i] = 1;
                    q.push_back(i);
                }
            }
        }
        size_t head = 0;
        while (head < q.size()) {
            int i   = q[head++];
            int x   = i % w, y = i / w;
            int pid = part[i];
            for (int d = 0; d < 4; ++d) {
                int nx = x + kDx[d], ny = y + kDy[d];
                if (nx >= 0 && ny >= 0 && nx < w && ny < h) {
                    int ni = ny * w + nx;
                    if (part[ni] == pid && partDepth[ni] == 0) {
                        partDepth[ni] = partDepth[i] + 1;
                        q.push_back(ni);
                    }
                }
            }
        }
    }

    void objects()
    {
        obj.assign(w * h, -1);
        contentBox = { w, h, -1, -1 };
        for (int i = 0; i < w * h; ++i) {
            if (g[i / w][i % w] != bg) {
                int x = i % w, y = i / w;
                contentBox = { std::min(contentBox[0], x), std::min(contentBox[1], y), std::max(contentBox[2], x), std::max(contentBox[3], y) };
            }
            if (obj[i] >= 0 || g[i / w][i % w] == bg) {
                continue;
            }
            int label = static_cast<int>(objSize.size());
            objSize.push_back(0);
            objBox.push_back({ w, h, -1, -1 });
            std::array<int, 10> seen {};
            flood(obj, i, label, true, [&](int, int b) { return g[b / w][b % w] != bg; }, [&](int k) {
                ++objSize[label];
                int x     = k % w, y = k / w;
                auto& box = objBox[label];
                box       = { std::min(box[0], x), std::min(box[1], y), std::max(box[2], x), std::max(box[3], y) };
                ++seen[g[y][x]];
            });
            int n = 0;
            for (int s : seen) {
                n += s > 0;
            }
            objColors.push_back(n);
            objColor.push_back(static_cast<int>(std::max_element(seen.begin(), seen.end()) - seen.begin()));
            auto& b = objBox[label];
            objFilled.push_back(objSize[label] == (b[2] - b[0] + 1) * (b[3] - b[1] + 1));
            objTouch.push_back(b[0] == 0 || b[1] == 0 || b[2] == w - 1 || b[3] == h - 1);
            std::string mask;
            for (int y = b[1]; y <= b[3]; ++y) {
                for (int x = b[0]; x <= b[2]; ++x) {
                    mask += obj[y * w + x] == label ? '1' : '0';
                }
                mask += '/';
            }
            objShape.push_back(static_cast<int>(std::hash<std::string> {}(mask) % 1000003));
            int bw = b[2] - b[0] + 1, bh = b[3] - b[1] + 1, dir = 4;
            if (objSize[label] < 2) {
                dir = 5;
            } else if (bh == 1) {
                dir = 0;
            } else if (bw == 1) {
                dir = 1;
            } else if (bw == bh && objSize[label] == bw) {
                bool main = obj[b[1] * w + b[0]] == label;
                dir       = main ? 2 : 3;
            }
            objDir.push_back(dir);
        }
        for (size_t o = 0; o < objSize.size(); ++o) {
            int larger = 0, smaller = 0, sameSh = 0;
            for (size_t p = 0; p < objSize.size(); ++p) {
                larger += objSize[p] > objSize[o];
                smaller += objSize[p] < objSize[o];
                sameSh += objShape[p] == objShape[o];
            }
            objRank.push_back(larger);
            objRankAsc.push_back(smaller);
            objShapeCount.push_back(sameSh);
        }
        int largest = -1;
        for (size_t o = 0; o < objSize.size(); ++o) {
            if (objRank[o] == 0) {
                largest = largest == -1 ? static_cast<int>(o) : -2;
            }
        }
        if (largest >= 0) {
            largestColor = objColor[largest];
        }
    }

    void cells()
    {
        inCellX.assign(w, -1);
        inCellY.assign(h, -1);
        std::vector<int> cand;
        for (int s = 0; s < 10; ++s) {
            if (s != bg && counts[s]) {
                cand.push_back(s);
            }
        }
        if (counts[bg]) {
            cand.push_back(bg);
        }
        for (int s : cand) {
            if (!cellX.empty()) {
                break;
            }
            std::vector<char> rowSep(h, 0), colSep(w, 0);
            int lines = 0;
            for (int y = 0; y < h; ++y) {
                rowSep[y] = std::all_of(g[y].begin(), g[y].end(), [&](int c) { return c == s; });
                lines += rowSep[y];
            }
            for (int x = 0; x < w; ++x) {
                bool all = true;
                for (int y = 0; y < h && all; ++y) {
                    all = g[y][x] == s;
                }
                colSep[x] = all;
                lines += all;
            }
            if (!lines) {
                continue;
            }
            auto ranges = [](const std::vector<char>& line) {
                std::vector<std::pair<int, int>> r;
                int start = -1;
                for (int i = 0; i <= static_cast<int>(line.size()); ++i) {
                    bool isSep = i == static_cast<int>(line.size()) || line[i];
                    if (!isSep && start < 0) {
                        start = i;
                    }
                    if (isSep && start >= 0) {
                        r.push_back({ start, i - 1 });
                        start = -1;
                    }
                }
                return r;
            };
            auto xs = ranges(colSep), ys = ranges(rowSep);
            if (s == bg) {
                if (xs.size() < 2 || ys.size() < 2) {
                    continue;
                }
                bool validBgSep = true;
                for (size_t cy = 0; cy < ys.size() && validBgSep; ++cy) {
                    if (ys[cy].second - ys[cy].first + 1 < 2) {
                        validBgSep = false;
                        break;
                    }
                    for (size_t cx = 0; cx < xs.size() && validBgSep; ++cx) {
                        if (xs[cx].second - xs[cx].first + 1 < 2) {
                            validBgSep = false;
                            break;
                        }
                        bool anyFg = false;
                        for (int yy = ys[cy].first; yy <= ys[cy].second && !anyFg; ++yy) {
                            for (int xx = xs[cx].first; xx <= xs[cx].second && !anyFg; ++xx) {
                                anyFg = (g[yy][xx] != bg);
                            }
                        }
                        validBgSep = anyFg;
                    }
                }
                if (!validBgSep) {
                    continue;
                }
            }
            if (xs.size() * ys.size() >= 2) {
                sep   = s;
                cellX = xs;
                cellY = ys;
                for (size_t cx = 0; cx < cellX.size(); ++cx) {
                    for (int x = cellX[cx].first; x <= cellX[cx].second; ++x) {
                        inCellX[x] = static_cast<int>(cx);
                    }
                }
                for (size_t cy = 0; cy < cellY.size(); ++cy) {
                    for (int y = cellY[cy].first; y <= cellY[cy].second; ++y) {
                        inCellY[y] = static_cast<int>(cy);
                    }
                }
            }
        }
    }

    std::array<int, 10> cellCounts(int cx, int cy) const
    {
        std::array<int, 10> c {};
        for (int y = cellY[cy].first; y <= cellY[cy].second; ++y) {
            for (int x = cellX[cx].first; x <= cellX[cx].second; ++x) {
                ++c[g[y][x]];
            }
        }
        return c;
    }

    int major(const std::array<int, 10>& c, bool least) const
    {
        int best = kNone;
        for (int k = 0; k < 10; ++k) {
            if (k == bg || k == sep || !c[k]) {
                continue;
            }
            if (best == kNone || (least ? c[k] < c[best] : c[k] > c[best])) {
                best = k;
            }
        }
        return best;
    }

    int periodic(int x, int y) const
    {
        if (!periodDone) {
            periodDone   = true;
            int bestArea = w * h;
            for (int m = 0; m < 10; ++m) {
                if (!counts[m]) {
                    continue;
                }
                for (int area = 1; area < bestArea && area <= w * h / 2; ++area) {
                    bool found = false;
                    for (int px = 1; px <= w && !found; ++px) {
                        if (area % px || area / px > h) {
                            continue;
                        }
                        int py = area / px;
                        std::vector<int> cls(px * py, -1);
                        bool ok = true;
                        for (int yy = 0; yy < h && ok; ++yy) {
                            for (int xx = 0; xx < w && ok; ++xx) {
                                int c = g[yy][xx];
                                if (c == m) {
                                    continue;
                                }
                                int& k = cls[(yy % py) * px + xx % px];
                                ok     = k == -1 || k == c;
                                k      = c;
                            }
                        }
                        if (ok) {
                            found    = true;
                            bestArea = area;
                            period   = { px, py, m };
                            pattern  = cls;
                        }
                    }
                    if (found) {
                        break;
                    }
                }
            }
        }
        if (pattern.empty()) {
            return kNone;
        }
        int c = pattern[(y % period[1]) * period[0] + x % period[0]];
        return c < 0 ? kNone : c;
    }

    int hiddenShape(int x, int y) const
    {
        if (!hiddenDone) {
            hiddenDone = true;
            hidden.assign(w * h, kNone);
            for (int c = 0; c < 10; ++c) {
                if (c == bg || !counts[c]) {
                    continue;
                }
                int x0 = w, y0 = h, x1 = -1, y1 = -1;
                for (int yy = 0; yy < h; ++yy) {
                    for (int xx = 0; xx < w; ++xx) {
                        if (g[yy][xx] == c) {
                            x0 = std::min(x0, xx), y0 = std::min(y0, yy), x1 = std::max(x1, xx), y1 = std::max(y1, yy);
                        }
                    }
                }
                std::vector<std::vector<int>> shapes(1);
                for (int yy = y0; yy <= y1; ++yy) {
                    for (int xx = x0; xx <= x1; ++xx) {
                        shapes[0].push_back(yy * w + xx);
                    }
                }
                if (x1 - x0 == y1 - y0 && x1 > x0) {
                    shapes.emplace_back();
                    shapes.emplace_back();
                    for (int k = 0; k <= x1 - x0; ++k) {
                        shapes[1].push_back((y0 + k) * w + x0 + k);
                        shapes[2].push_back((y0 + k) * w + x1 - k);
                    }
                }
                for (auto& sh : shapes) {
                    int own = 0, covered = 0;
                    bool open = false;
                    for (int i : sh) {
                        int v = g[i / w][i % w];
                        own += v == c;
                        covered += v != c && v != bg;
                        open |= v == bg;
                    }
                    if (own != counts[c] || open) {
                        continue;
                    }
                    if (covered) {
                        for (int i : sh) {
                            hidden[i] = hidden[i] == kNone || hidden[i] == c ? c : -2;
                        }
                    }
                    break;
                }
            }
            for (int& v : hidden) {
                v = v == -2 ? kNone : v;
            }
        }
        return hidden[y * w + x];
    }

    int sideClass(int axis, int x, int y) const
    {
        int o = obj[y * w + x];
        if (o < 0) {
            return -1;
        }
        auto& bx = objBox[o];
        int lo = axis ? bx[1] : bx[0], hi = axis ? bx[3] : bx[2], v = axis ? y : x;
        return 2 * v < lo + hi ? 0 : (2 * v == lo + hi ? 1 : 2);
    }

    int sameSideAsLeast(int axis, int x, int y) const
    {
        if (!sideDone[axis]) {
            sideDone[axis] = true;
            sideRef[axis]  = -2;
            for (int i = 0; i < w * h && least != kNone; ++i) {
                if (g[i / w][i % w] == least) {
                    int s         = sideClass(axis, i % w, i / w);
                    sideRef[axis] = sideRef[axis] == -2 || sideRef[axis] == s ? s : -1;
                }
            }
        }
        int s = sideClass(axis, x, y);
        return s < 0 ? 2 : sideRef[axis] < 0 ? 3 : (s == sideRef[axis] ? 1 : 0);
    }

    int runDir(int x, int y) const
    {
        if (!runDone) {
            runDone = true;
            runDirs.assign(w * h, -1);
            static const int dx[4] = { 1, 0, 1, -1 }, dy[4] = { 0, 1, 1, 1 };
            for (int yy = 0; yy < h; ++yy) {
                for (int xx = 0; xx < w; ++xx) {
                    int c = g[yy][xx];
                    if (c == bg) {
                        continue;
                    }
                    std::array<int, 4> run {};
                    for (int d = 0; d < 4; ++d) {
                        run[d] = 1;
                        for (int s : { 1, -1 }) {
                            for (int k = 1; at(xx + s * k * dx[d], yy + s * k * dy[d]) == c; ++k) {
                                ++run[d];
                            }
                        }
                    }
                    int best = static_cast<int>(std::max_element(run.begin(), run.end()) - run.begin());
                    bool clear = run[best] > 1 && std::count(run.begin(), run.end(), run[best]) == 1;
                    runDirs[yy * w + xx] = clear ? best : 4;
                }
            }
        }
        return runDirs[y * w + x];
    }

    int groupKey(int key, int x, int y) const
    {
        int i = y * w + x, o = obj[i];
        switch (key) {
        case 0: return o;
        case 1: return part[i];
        case 2: return y;
        case 3: return x;
        case 4: return g[y][x];
        case 5: return runDir(x, y);
        case 6: return o < 0 ? -1 : objShape[o];
        case 7: return o < 0 ? -1 : objColor[o];
        default: return o < 0 ? -1 : objSize[o];
        }
    }

    int grouped(int key, int agg, int rel, int x, int y) const
    {
        int id  = (key * 4 + agg) * 10 + rel;
        auto it = groupCache.find(id);
        if (it == groupCache.end()) {
            std::vector<int> keys(w * h);
            std::map<int, std::pair<int, std::set<int>>> groups;
            for (int i = 0; i < w * h; ++i) {
                keys[i] = groupKey(key, i % w, i / w);
                if (keys[i] < 0) {
                    continue;
                }
                int c   = g[i / w][i % w];
                auto& gr = groups[keys[i]];
                if (agg == 0 || (agg == 1 && c != bg)) {
                    ++gr.first;
                } else if (agg == 2 && obj[i] >= 0) {
                    gr.second.insert(obj[i]);
                } else if (agg == 3) {
                    gr.second.insert(c);
                }
            }
            std::map<int, int> amount;
            for (auto& [k, gr] : groups) {
                amount[k] = agg < 2 ? gr.first : static_cast<int>(gr.second.size());
            }
            std::map<int, std::array<int, 11>> tint;
            std::set<int> refs;
            for (int i = 0; i < w * h; ++i) {
                if (keys[i] >= 0) {
                    ++tint[keys[i]][g[i / w][i % w]];
                    if (g[i / w][i % w] == least) {
                        refs.insert(keys[i]);
                    }
                }
            }
            std::map<int, int> hue;
            for (auto& [k, t] : tint) {
                hue[k] = static_cast<int>(std::max_element(t.begin(), t.end()) - t.begin());
            }
            std::set<int> levels;
            for (auto& [k, v] : amount) {
                levels.insert(v);
            }
            std::set<int> refLevels;
            for (int k : refs) {
                refLevels.insert(amount[k]);
            }
            auto level = [&](int v) { return static_cast<int>(std::distance(levels.begin(), levels.find(v))); };
            std::vector<int> out(w * h, kValMax);
            for (int i = 0; i < w * h; ++i) {
                if (keys[i] < 0) {
                    continue;
                }
                int a = amount[keys[i]];
                if (rel == 0) {
                    out[i] = std::min(a, kValMax - 1);
                } else if (rel == 7) {
                    if (refLevels.size() == 1) {
                        out[i] = std::clamp(level(a) - level(*refLevels.begin()), -3, 3) + 3;
                    }
                } else {
                    bool peers = rel == 5 || rel == 6 || rel == 9;
                    int above = 0, below = 0;
                    for (auto& [k, v] : amount) {
                        if (!peers || hue[k] == hue[keys[i]]) {
                            above += v > a;
                            below += v < a;
                        }
                    }
                    bool up = rel == 1 || rel == 3 || rel == 5;
                    int r   = up ? above : below;
                    out[i]  = rel <= 2 ? std::min(r, kValMax - 1) : rel >= 8 ? (above == 0 ? 0 : below == 0 ? 1 : 2) : r == 0;
                }
            }
            it = groupCache.emplace(id, std::move(out)).first;
        }
        return it->second[y * w + x];
    }

    int diagPeriodic(int x, int y) const
    {
        if (!diagDone) {
            diagDone   = true;
            int maxP   = std::min(12, w + h - 1);
            int bestP  = maxP + 1;
            for (int m = 0; m < 10; ++m) {
                if (!counts[m]) {
                    continue;
                }
                for (int sign : { 1, -1 }) {
                    for (int p = 2; p < bestP; ++p) {
                        std::vector<int> cls(p, -1);
                        bool ok    = true;
                        int filled = 0;
                        for (int yy = 0; yy < h && ok; ++yy) {
                            for (int xx = 0; xx < w && ok; ++xx) {
                                int c = g[yy][xx];
                                if (c == m) {
                                    continue;
                                }
                                int idx = ((xx + sign * yy) % p + p) % p;
                                if (cls[idx] == -1) {
                                    cls[idx] = c;
                                    ++filled;
                                } else if (cls[idx] != c) {
                                    ok = false;
                                }
                            }
                        }
                        if (ok && filled == p) {
                            bestP       = p;
                            diagSign    = sign;
                            diagPattern = cls;
                            break;
                        }
                    }
                }
            }
        }
        if (diagPattern.empty()) {
            return kNone;
        }
        int p   = static_cast<int>(diagPattern.size());
        int idx = ((x + diagSign * y) % p + p) % p;
        return diagPattern[idx];
    }

    int symPartner(int x, int y) const
    {
        if (!symDone) {
            symDone = true;
            symGrid.assign(w * h, kNone);
            std::vector<std::array<int, 3>> fg;
            for (int yy = 0; yy < h; ++yy) {
                for (int xx = 0; xx < w; ++xx) {
                    if (g[yy][xx] != bg) {
                        fg.push_back({ xx, yy, g[yy][xx] });
                    }
                }
            }
            if (fg.size() >= 3) {
                int bestScore = 0;
                auto evalOrbit = [&](const std::function<std::vector<std::pair<int, int>>(int, int)>& orbit) {
                    int matches = 0, completions = 0, conflicts = 0;
                    for (auto& p : fg) {
                        bool matched = false;
                        for (auto [tx, ty] : orbit(p[0], p[1])) {
                            if (tx == p[0] && ty == p[1]) {
                                continue;
                            }
                            if (tx >= 0 && ty >= 0 && tx < w && ty < h) {
                                int tc = g[ty][tx];
                                if (tc == p[2]) {
                                    matched = true;
                                } else if (tc == bg) {
                                    ++completions;
                                } else {
                                    ++conflicts;
                                }
                            }
                        }
                        matches += matched;
                    }
                    if (matches * 3 < static_cast<int>(fg.size()) || matches < 2) {
                        return;
                    }
                    int score = matches * 8 + std::min(completions, matches * 2) - conflicts * 20;
                    if (completions == 0 && conflicts == 0) {
                        score -= 4;
                    }
                    if (score <= bestScore) {
                        return;
                    }
                    bestScore = score;
                    for (int yy = 0; yy < h; ++yy) {
                        for (int xx = 0; xx < w; ++xx) {
                            auto pts   = orbit(xx, yy);
                            int chosen = kNone;
                            bool anyIn = false;
                            for (auto [tx, ty] : pts) {
                                if ((tx == xx && ty == yy) || tx < 0 || ty < 0 || tx >= w || ty >= h) {
                                    continue;
                                }
                                anyIn  = true;
                                int tc = g[ty][tx];
                                if (pts.size() == 1) {
                                    if (tc != g[yy][xx] || g[yy][xx] == bg) {
                                        chosen = tc;
                                        break;
                                    }
                                }
                                if (tc != bg && tc != g[yy][xx]) {
                                    chosen = tc;
                                    break;
                                }
                                if (tc != bg && chosen == kNone) {
                                    chosen = tc;
                                }
                            }
                            if (chosen == kNone && anyIn) {
                                chosen = bg;
                            }
                            symGrid[yy * w + xx] = chosen;
                        }
                    }
                };

                for (int sx = 1; sx <= 2 * (w - 1) - 1; ++sx) {
                    evalOrbit([sx](int px, int py) { return std::vector<std::pair<int, int>> { { sx - px, py } }; });
                }
                for (int sy = 1; sy <= 2 * (h - 1) - 1; ++sy) {
                    evalOrbit([sy](int px, int py) { return std::vector<std::pair<int, int>> { { px, sy - py } }; });
                }
                for (int d = -(h - 1); d <= w - 1; ++d) {
                    evalOrbit([d](int px, int py) { return std::vector<std::pair<int, int>> { { py + d, px - d } }; });
                }
                for (int s = 1; s <= w + h - 3; ++s) {
                    evalOrbit([s](int px, int py) { return std::vector<std::pair<int, int>> { { s - py, s - px } }; });
                }
                std::set<std::pair<int, int>> centers;
                centers.insert({ w - 1, h - 1 });
                if (contentBox[2] >= 0) {
                    centers.insert({ contentBox[0] + contentBox[2], contentBox[1] + contentBox[3] });
                }
                for (auto& bx : objBox) {
                    centers.insert({ bx[0] + bx[2], bx[1] + bx[3] });
                }
                std::map<std::pair<int, int>, int> votes;
                size_t step = std::max<size_t>(1, fg.size() / 40);
                for (size_t i = 0; i < fg.size(); i += step) {
                    for (size_t j = i + 1; j < fg.size(); j += step) {
                        if (fg[i][2] == fg[j][2]) {
                            ++votes[{ fg[i][0] + fg[j][0], fg[i][1] + fg[j][1] }];
                        }
                    }
                }
                std::vector<std::pair<int, std::pair<int, int>>> topV;
                for (auto& [c2, cnt] : votes) {
                    topV.push_back({ cnt, c2 });
                }
                std::sort(topV.begin(), topV.end(), [](auto& a, auto& b) { return a.first > b.first; });
                for (size_t i = 0; i < std::min<size_t>(8, topV.size()); ++i) {
                    centers.insert(topV[i].second);
                }
                if (fg.size() <= 30) {
                    for (auto& p : fg) {
                        centers.insert({ 2 * p[0], 2 * p[1] });
                    }
                }
                for (auto [sx, sy] : centers) {
                    evalOrbit([sx, sy](int px, int py) {
                        return std::vector<std::pair<int, int>> { { sx - px, sy - py } };
                    });
                    if ((sx + sy) % 2 == 0) {
                        evalOrbit([sx, sy](int px, int py) {
                            int dx2 = 2 * px - sx, dy2 = 2 * py - sy;
                            return std::vector<std::pair<int, int>> {
                                { (sx - dy2) / 2, (sy + dx2) / 2 },
                                { sx - px, sy - py },
                                { (sx + dy2) / 2, (sy - dx2) / 2 },
                                { sx - px, py },
                                { px, sy - py },
                                { (sx + dy2) / 2, (sy + dx2) / 2 },
                                { (sx - dy2) / 2, (sy - dx2) / 2 }
                            };
                        });
                    }
                }
            }
        }
        return symGrid[y * w + x];
    }

    std::array<int, 4> localBox(int x, int y) const
    {
        int oid = o(x, y);
        if (oid >= 0) {
            return objBox[oid];
        }
        for (auto& b : objBox) {
            if (x >= b[0] && x <= b[2] && y >= b[1] && y <= b[3]) {
                return b;
            }
        }
        return contentBox;
    }

    bool inBox(int x, int y) const
    {
        for (auto& b : objBox) {
            if (x >= b[0] && x <= b[2] && y >= b[1] && y <= b[3]) {
                return true;
            }
        }
        return false;
    }

    bool inFigBox(int x, int y) const
    {
        for (auto& b : figBox) {
            if (x >= b[0] && x <= b[2] && y >= b[1] && y <= b[3]) {
                return true;
            }
        }
        return false;
    }

    bool symmetricX() const
    {
        for (auto& row : g) {
            if (!std::equal(row.begin(), row.end(), row.rbegin())) {
                return false;
            }
        }
        return true;
    }

    bool symmetricY() const
    {
        for (int y = 0; y < h; ++y) {
            if (g[y] != g[h - 1 - y]) {
                return false;
            }
        }
        return true;
    }

    void emergeMasks()
    {
        int n = w * h;
        outsideBg.assign(n, false);
        outerWall.assign(n, false);
        innerWall.assign(n, false);
        erode4Fg.assign(n, false);
        dilate4Least.assign(n, false);
        dilate8Least.assign(n, false);
        dilate4Most.assign(n, false);
        reach4Least.assign(n, false);
        reach8Least.assign(n, false);
        rowHasLeast.assign(h, false);
        colHasLeast.assign(w, false);

        std::vector<int> q;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                int i = y * w + x;
                int c = g[y][x];
                if (c == bg && (x == 0 || y == 0 || x == w - 1 || y == h - 1)) {
                    outsideBg[i] = true;
                    q.push_back(i);
                }
                if (least != kNone && c == least) {
                    rowHasLeast[y] = true;
                    colHasLeast[x] = true;
                }
            }
        }
        size_t head = 0;
        while (head < q.size()) {
            int i = q[head++];
            int x = i % w, y = i / w;
            for (int d = 0; d < 4; ++d) {
                int nx = x + kDx[d], ny = y + kDy[d];
                if (nx >= 0 && ny >= 0 && nx < w && ny < h) {
                    int ni = ny * w + nx;
                    if (!outsideBg[ni] && g[ny][nx] == bg) {
                        outsideBg[ni] = true;
                        q.push_back(ni);
                    }
                }
            }
        }

        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                int i = y * w + x;
                int c = g[y][x];
                if (c != bg) {
                    bool all4     = true;
                    bool touchOut = (x == 0 || y == 0 || x == w - 1 || y == h - 1);
                    bool touchIn  = false;
                    for (int d = 0; d < 4; ++d) {
                        int nx = x + kDx[d], ny = y + kDy[d];
                        if (nx < 0 || ny < 0 || nx >= w || ny >= h) {
                            all4 = false;
                        } else {
                            int ni = ny * w + nx;
                            if (g[ny][nx] == bg) {
                                all4 = false;
                                if (outsideBg[ni]) {
                                    touchOut = true;
                                } else {
                                    touchIn = true;
                                }
                            }
                        }
                    }
                    erode4Fg[i]  = all4;
                    outerWall[i] = touchOut;
                    innerWall[i] = touchIn;
                }
                if (least != kNone) {
                    for (int d = 0; d < 8; ++d) {
                        int nx = x + kDx[d], ny = y + kDy[d];
                        if (nx >= 0 && ny >= 0 && nx < w && ny < h && g[ny][nx] == least) {
                            if (d < 4) {
                                dilate4Least[i] = true;
                            }
                            dilate8Least[i] = true;
                        }
                    }
                }
                if (most != kNone) {
                    for (int d = 0; d < 4; ++d) {
                        int nx = x + kDx[d], ny = y + kDy[d];
                        if (nx >= 0 && ny >= 0 && nx < w && ny < h && g[ny][nx] == most) {
                            dilate4Most[i] = true;
                            break;
                        }
                    }
                }
            }
        }

        if (least != kNone) {
            auto runReach = [&](bool eight, std::vector<bool>& vis) {
                q.clear();
                for (int y = 0; y < h; ++y) {
                    for (int x = 0; x < w; ++x) {
                        if (g[y][x] == least) {
                            int i  = y * w + x;
                            vis[i] = true;
                            q.push_back(i);
                        }
                    }
                }
                size_t hIdx = 0;
                while (hIdx < q.size()) {
                    int i = q[hIdx++];
                    int x = i % w, y = i / w;
                    for (int d = 0; d < (eight ? 8 : 4); ++d) {
                        int nx = x + kDx[d], ny = y + kDy[d];
                        if (nx >= 0 && ny >= 0 && nx < w && ny < h) {
                            int ni = ny * w + nx;
                            if (!vis[ni] && g[ny][nx] != bg) {
                                vis[ni] = true;
                                q.push_back(ni);
                            }
                        }
                    }
                }
            };
            runReach(false, reach4Least);
            runReach(true, reach8Least);
        }
    }

    int o(int x, int y) const { return obj[y * w + x]; }
    int p(int x, int y) const { return part[y * w + x]; }
    int fgId(int x, int y) const { return fig[y * w + x]; }

    const Grid& g;
    int h, w;
    int bg           = 0;
    int mostAll      = 0;
    int leastAll     = kNone;
    int sep          = kNone;
    int colors       = 0;
    int most         = kNone;
    int least        = kNone;
    int largestColor = kNone;
    std::array<int, 4> contentBox {}, leastBox {}, mostBox {};
    std::array<int, 10> counts {};
    std::vector<int> rowCount, colCount, rowColors, colColors, rowMajor, colMajor;
    std::vector<bool> rowUniform, colUniform, in2x2, in3x3;
    std::vector<bool> outsideBg, outerWall, innerWall, erode4Fg, dilate4Least, dilate8Least, dilate4Most, reach4Least, reach8Least, rowHasLeast, colHasLeast;
    std::vector<int> part, partSize, partColor, partRank, partRankAsc, partHoles, holeContainer, partDepth;
    std::vector<int> fig, figSize, figColor;
    std::vector<int> obj, objSize, objColors, objColor, objRank, objRankAsc, objShape, objShapeCount, objDir;
    std::vector<int> inCellX, inCellY;
    std::vector<bool> partBorder, partFilled, partSquare, bgEnclosed, objFilled, objTouch;
    std::vector<std::array<int, 4>> partBox, figBox, objBox;
    std::vector<std::pair<int, int>> cellX, cellY;
    mutable bool periodDone = false;
    mutable std::array<int, 3> period {};
    mutable std::vector<int> pattern;
    mutable bool diagDone = false;
    mutable int diagSign  = 1;
    mutable std::vector<int> diagPattern;
    mutable bool symDone = false;
    mutable bool runDone = false;
    mutable std::map<int, std::vector<int>> spreadCache;
    mutable std::array<bool, 2> sideDone {};
    mutable std::array<int, 2> sideRef {};
    mutable std::vector<int> runDirs;
    mutable std::map<int, std::vector<int>> groupCache;
    mutable bool hiddenDone = false;
    mutable std::vector<int> hidden;
    mutable std::vector<int> symGrid;
};

struct Ctx
{
    const View& v;
    int x, y;
    int kx, ky;
    int sep = 0;
    int bw  = 0;
    int bh  = 0;
};

using Fn = std::function<int(const Ctx&)>;

struct Feature
{
    std::string name;
    bool color;
    double cost;
    Fn f;
    bool grouped = false;
};

int b(bool v) { return v ? 1 : 0; }
int cap(int v) { return std::clamp(v, 0, kValMax); }

int panelAt(const Ctx& c, int idx, bool mx = false, bool my = false)
{
    int total = c.kx * c.ky;
    if (idx < 0 || idx >= total) {
        return kNone;
    }
    int bx = idx % c.kx, by = idx / c.kx;
    int lx = mx ? (c.bw - 1 - c.x) : c.x;
    int ly = my ? (c.bh - 1 - c.y) : c.y;
    if (c.sep == 2) {
        if (bx >= static_cast<int>(c.v.cellX.size()) || by >= static_cast<int>(c.v.cellY.size())) {
            return kNone;
        }
        return c.v.at(c.v.cellX[bx].first + lx, c.v.cellY[by].first + ly);
    }
    int sx = c.kx > 1 ? c.sep : 0;
    int sy = c.ky > 1 ? c.sep : 0;
    return c.v.at(bx * (c.bw + sx) + lx, by * (c.bh + sy) + ly);
}

std::vector<Feature> sameFeatures()
{
    std::vector<Feature> f;
    auto color = [&](std::string n, double c, Fn fn) { f.push_back({ std::move(n), true, c, std::move(fn) }); };
    auto value = [&](std::string n, double c, Fn fn) { f.push_back({ std::move(n), false, c, std::move(fn) }); };
    color("color", 1, [](const Ctx& c) { return c.v.at(c.x, c.y); });
    for (int d = 0; d < 8; ++d) {
        std::string n = kDirs[d];
        n[0]          = static_cast<char>(std::tolower(n[0]));
        color(n, 1, [d](const Ctx& c) { return c.v.at(c.x + kDx[d], c.y + kDy[d]); });
    }
    for (int d = 0; d < 8; ++d) {
        color(std::string("ray") + kDirs[d], 1, [d](const Ctx& c) { return c.v.ray(c.x, c.y, d, false); });
    }
    color("mirrorX", 1, [](const Ctx& c) { return c.v.at(c.v.w - 1 - c.x, c.y); });
    color("mirrorY", 1, [](const Ctx& c) { return c.v.at(c.x, c.v.h - 1 - c.y); });
    color("mirrorXY", 1, [](const Ctx& c) { return c.v.at(c.v.w - 1 - c.x, c.v.h - 1 - c.y); });
    color("transpose", 1, [](const Ctx& c) { return c.v.w == c.v.h ? c.v.at(c.y, c.x) : kNone; });
    color("joinedEnds", 1.3, [](const Ctx& c) {
        auto single = [&](int x, int y) { return c.v.partSize[c.v.p(x, y)] == 1; };
        int r = c.v.at(0, c.y), q = c.v.at(c.x, 0);
        bool row = r != c.v.bg && r == c.v.at(c.v.w - 1, c.y) && single(0, c.y) && single(c.v.w - 1, c.y);
        bool col = q != c.v.bg && q == c.v.at(c.x, c.v.h - 1) && single(c.x, 0) && single(c.x, c.v.h - 1);
        return row && col && r != q ? kNone : row ? r : col ? q : kNone;
    });
    color("hiddenShape", 1.5, [](const Ctx& c) { return c.v.hiddenShape(c.x, c.y); });
    color("symPartner", 1.2, [](const Ctx& c) { return c.v.symPartner(c.x, c.y); });
    color("boxMirrorX", 1.5, [](const Ctx& c) { auto bx = c.v.localBox(c.x, c.y); return bx[2] < 0 ? kNone : c.v.at(bx[0] + bx[2] - c.x, c.y); });
    color("boxMirrorY", 1.5, [](const Ctx& c) { auto bx = c.v.localBox(c.x, c.y); return bx[2] < 0 ? kNone : c.v.at(c.x, bx[1] + bx[3] - c.y); });
    color("boxMirrorXY", 1.5, [](const Ctx& c) { auto bx = c.v.localBox(c.x, c.y); return bx[2] < 0 ? kNone : c.v.at(bx[0] + bx[2] - c.x, bx[1] + bx[3] - c.y); });
    for (int d = 0; d < 4; ++d) {
        color(std::string("rayOther") + kDirs[d], 2, [d](const Ctx& c) { return c.v.ray(c.x, c.y, d, true); });
    }
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            if (std::abs(dx) == 2 || std::abs(dy) == 2) {
                color("at(" + std::to_string(dx) + ", " + std::to_string(dy) + ")", 2, [dx, dy](const Ctx& c) { return c.v.at(c.x + dx, c.y + dy); });
            }
        }
    }
    color("nearestRay4", 1.2, [](const Ctx& c) { return c.v.nearestRay4(c.x, c.y); });
    color("orthoColor", 1.1, [](const Ctx& c) {
        std::array<int, 10> cnt {};
        int best = kNone;
        for (int d = 0; d < 4; ++d) {
            int col = c.v.at(c.x + kDx[d], c.y + kDy[d]);
            if (col != kNone && col != c.v.bg && (++cnt[col] > (best == kNone ? 0 : cnt[best]))) {
                best = col;
            }
        }
        return best;
    });
    color("diagColor", 1.1, [](const Ctx& c) {
        std::array<int, 10> cnt {};
        int best = kNone;
        for (int d = 4; d < 8; ++d) {
            int col = c.v.at(c.x + kDx[d], c.y + kDy[d]);
            if (col != kNone && col != c.v.bg && (++cnt[col] > (best == kNone ? 0 : cnt[best]))) {
                best = col;
            }
        }
        return best;
    });
    color("ring8Color", 1.1, [](const Ctx& c) {
        std::array<int, 10> cnt {};
        int best = kNone;
        for (int d = 0; d < 8; ++d) {
            int col = c.v.at(c.x + kDx[d], c.y + kDy[d]);
            if (col != kNone && col != c.v.bg && (++cnt[col] > (best == kNone ? 0 : cnt[best]))) {
                best = col;
            }
        }
        return best;
    });
    color("rowColor", 1.2, [](const Ctx& c) { return c.v.rowMajor[c.y]; });
    color("colColor", 1.2, [](const Ctx& c) { return c.v.colMajor[c.x]; });
    color("inCellColor", 1.2, [](const Ctx& c) {
        int cx = c.v.inCellX[c.x], cy = c.v.inCellY[c.y];
        return cx < 0 || cy < 0 ? kNone : c.v.major(c.v.cellCounts(cx, cy), false);
    });
    color("objectColor", 1, [](const Ctx& c) { int o = c.v.o(c.x, c.y); return o < 0 ? kNone : c.v.objColor[o]; });
    color("containerColor", 1.5, [](const Ctx& c) { int h = c.v.holeContainer[c.y * c.v.w + c.x]; return h < 0 ? kNone : c.v.partColor[h]; });
    color("periodic", 2, [](const Ctx& c) { return c.v.periodic(c.x, c.y); });
    color("diagPeriodic", 2, [](const Ctx& c) { return c.v.diagPeriodic(c.x, c.y); });
    color("mostColor", 1, [](const Ctx& c) { return c.v.most; });
    color("leastColor", 1, [](const Ctx& c) { return c.v.least; });
    color("mostFrequent", 1.2, [](const Ctx& c) { return c.v.mostAll; });
    color("leastFrequent", 1.5, [](const Ctx& c) { return c.v.leastAll; });
    color("largestObjectColor", 2, [](const Ctx& c) { return c.v.largestColor; });
    color("background", 1, [](const Ctx& c) { return c.v.bg; });
    size_t colors = f.size();

    value("colorRole", 1, [](const Ctx& c) {
        int k = c.v.at(c.x, c.y);
        return k == c.v.bg ? 0 : k == c.v.most ? 1 : k == c.v.least ? 2 : 3;
    });
    value("isBackground", 1, [](const Ctx& c) { return b(c.v.at(c.x, c.y) == c.v.bg); });
    value("isMostFrequent", 1, [](const Ctx& c) { return b(c.v.at(c.x, c.y) == c.v.mostAll); });
    value("isSeparator", 1, [](const Ctx& c) { return b(c.v.sep != kNone && c.v.at(c.x, c.y) == c.v.sep); });
    value("hasSymPartner", 1.2, [](const Ctx& c) { int s = c.v.symPartner(c.x, c.y); return b(s != kNone && s != c.v.bg); });
    value("in2x2Same", 1.2, [](const Ctx& c) { return b(c.v.in2x2[c.y * c.v.w + c.x]); });
    value("in3x3Same", 1.2, [](const Ctx& c) { return b(c.v.in3x3[c.y * c.v.w + c.x]); });
    value("neighbours4", 1, [](const Ctx& c) {
        int n = 0;
        for (int d = 0; d < 4; ++d) {
            n += c.v.filled(c.x + kDx[d], c.y + kDy[d]);
        }
        return n;
    });
    value("neighbours8", 1, [](const Ctx& c) {
        int n = 0;
        for (int d = 0; d < 8; ++d) {
            n += c.v.filled(c.x + kDx[d], c.y + kDy[d]);
        }
        return n;
    });
    value("neighboursDiag", 1.2, [](const Ctx& c) {
        int n = 0;
        for (int d = 4; d < 8; ++d) {
            n += c.v.filled(c.x + kDx[d], c.y + kDy[d]);
        }
        return n;
    });
    value("sameNeighbours4", 1.5, [](const Ctx& c) {
        int own = c.v.at(c.x, c.y), n = 0;
        for (int d = 0; d < 4; ++d) {
            n += c.v.at(c.x + kDx[d], c.y + kDy[d]) == own;
        }
        return n;
    });
    value("interior", 1, [](const Ctx& c) {
        if (!c.v.filled(c.x, c.y)) {
            return 0;
        }
        for (int d = 0; d < 8; ++d) {
            if (!c.v.filled(c.x + kDx[d], c.y + kDy[d])) {
                return 0;
            }
        }
        return 1;
    });
    value("isolated", 1, [](const Ctx& c) {
        if (!c.v.filled(c.x, c.y)) {
            return 0;
        }
        for (int d = 0; d < 4; ++d) {
            if (c.v.filled(c.x + kDx[d], c.y + kDy[d])) {
                return 0;
            }
        }
        return 1;
    });
    for (int d = 0; d < 8; ++d) {
        value(std::string("distance") + kDirs[d], 2, [d](const Ctx& c) { int n = 0; c.v.ray(c.x, c.y, d, false, &n); return cap(n); });
    }
    value("clearRowToBorder", 1.5, [](const Ctx& c) {
        bool bL = false, bR = false;
        c.v.ray(c.x, c.y, 0, false, nullptr, &bL);
        c.v.ray(c.x, c.y, 1, false, nullptr, &bR);
        return b(bL && bR);
    });
    value("clearColToBorder", 1.5, [](const Ctx& c) {
        bool bU = false, bD = false;
        c.v.ray(c.x, c.y, 2, false, nullptr, &bU);
        c.v.ray(c.x, c.y, 3, false, nullptr, &bD);
        return b(bU && bD);
    });
    value("inHole", 1, [](const Ctx& c) { return b(c.v.holeContainer[c.y * c.v.w + c.x] >= 0); });
    value("bgEnclosed", 1, [](const Ctx& c) { return b(c.v.bgEnclosed[c.y * c.v.w + c.x]); });
    value("enclosed", 1.5, [](const Ctx& c) { return b(!c.v.partBorder[c.v.part[c.y * c.v.w + c.x]]); });
    value("partDepth", 1.8, [](const Ctx& c) { return cap(c.v.partDepth[c.y * c.v.w + c.x]); });
    value("partFilled", 1.2, [](const Ctx& c) { return b(c.v.partFilled[c.v.p(c.x, c.y)]); });
    value("partSquare", 1.5, [](const Ctx& c) { return b(c.v.partSquare[c.v.p(c.x, c.y)]); });
    value("partHoles", 1, [](const Ctx& c) { return cap(c.v.partHoles[c.v.p(c.x, c.y)]); });
    value("containerSize", 2, [](const Ctx& c) { int h = c.v.holeContainer[c.y * c.v.w + c.x]; return h < 0 ? 0 : cap(c.v.partSize[h]); });
    value("containerHoles", 1.5, [](const Ctx& c) { int h = c.v.holeContainer[c.y * c.v.w + c.x]; return h < 0 ? 0 : cap(c.v.partHoles[h]); });
    value("onPartCorner", 2, [](const Ctx& c) {
        int p = c.v.p(c.x, c.y);
        if (c.v.partColor[p] == c.v.bg) {
            return 2;
        }
        auto& bx = c.v.partBox[p];
        return b((c.x == bx[0] || c.x == bx[2]) && (c.y == bx[1] || c.y == bx[3]));
    });
    value("figSize", 1.8, [](const Ctx& c) { int id = c.v.fgId(c.x, c.y); return id < 0 ? 0 : cap(c.v.figSize[id]); });
    value("inFigBox", 1.5, [](const Ctx& c) { return b(c.v.inFigBox(c.x, c.y)); });
    value("inLeastColorBox", 1.5, [](const Ctx& c) {
        auto& bx = c.v.leastBox;
        return b(bx[2] >= 0 && c.x >= bx[0] && c.x <= bx[2] && c.y >= bx[1] && c.y <= bx[3]);
    });
    value("inMostColorBox", 1.5, [](const Ctx& c) {
        auto& bx = c.v.mostBox;
        return b(bx[2] >= 0 && c.x >= bx[0] && c.x <= bx[2] && c.y >= bx[1] && c.y <= bx[3]);
    });
    value("fix(edge, ~fg)", 1.3, [](const Ctx& c) { return b(c.v.outsideBg[c.y * c.v.w + c.x]); });
    value("outerWall", 1.3, [](const Ctx& c) { return b(c.v.outerWall[c.y * c.v.w + c.x]); });
    value("innerWall", 1.3, [](const Ctx& c) { return b(c.v.innerWall[c.y * c.v.w + c.x]); });
    value("erode4(fg)", 1.2, [](const Ctx& c) { return b(c.v.erode4Fg[c.y * c.v.w + c.x]); });
    value("dilate4(leastColor)", 2.0, [](const Ctx& c) { return b(c.v.dilate4Least[c.y * c.v.w + c.x]); });
    value("dilate8(leastColor)", 2.0, [](const Ctx& c) { return b(c.v.dilate8Least[c.y * c.v.w + c.x]); });
    value("dilate4(mostColor)", 2.8, [](const Ctx& c) { return b(c.v.dilate4Most[c.y * c.v.w + c.x]); });
    value("fix4(leastColor, fg)", 1.3, [](const Ctx& c) { return b(c.v.reach4Least[c.y * c.v.w + c.x]); });
    value("fix8(leastColor, fg)", 1.3, [](const Ctx& c) { return b(c.v.reach8Least[c.y * c.v.w + c.x]); });
    value("rowHasLeast", 1.4, [](const Ctx& c) { return b(c.v.rowHasLeast[c.y]); });
    value("colHasLeast", 1.4, [](const Ctx& c) { return b(c.v.colHasLeast[c.x]); });
    value("inCellX", 2, [](const Ctx& c) { int cx = c.v.inCellX[c.x]; return cx < 0 ? kValMax : cap(cx); });
    value("inCellY", 2, [](const Ctx& c) { int cy = c.v.inCellY[c.y]; return cy < 0 ? kValMax : cap(cy); });
    value("inCellEmpty", 1.5, [](const Ctx& c) {
        int cx = c.v.inCellX[c.x], cy = c.v.inCellY[c.y];
        if (cx < 0 || cy < 0) {
            return 2;
        }
        return b(c.v.major(c.v.cellCounts(cx, cy), false) == kNone);
    });
    value("onBorder", 1, [](const Ctx& c) { return b(c.x == 0 || c.y == 0 || c.x == c.v.w - 1 || c.y == c.v.h - 1); });
    value("onCenterX", 1.1, [](const Ctx& c) { return b(c.x * 2 == c.v.w - 1); });
    value("onCenterY", 1.1, [](const Ctx& c) { return b(c.y * 2 == c.v.h - 1); });
    value("onDiag", 1.2, [](const Ctx& c) { return b(c.x == c.y); });
    value("onAntiDiag", 1.2, [](const Ctx& c) { return b(c.x == c.v.w - 1 - c.y); });
    value("cmpPartY", 1.3, [](const Ctx& c) {
        int pid = c.v.p(c.x, c.y);
        if (c.v.partColor[pid] == c.v.bg) {
            return 3;
        }
        auto& bx = c.v.partBox[pid];
        int du   = c.y - bx[1];
        int dd   = bx[3] - c.y;
        return du < dd ? 0 : (du == dd ? 1 : 2);
    });
    value("cmpPartX", 1.3, [](const Ctx& c) {
        int pid = c.v.p(c.x, c.y);
        if (c.v.partColor[pid] == c.v.bg) {
            return 3;
        }
        auto& bx = c.v.partBox[pid];
        int dl   = c.x - bx[0];
        int dr   = bx[2] - c.x;
        return dl < dr ? 0 : (dl == dr ? 1 : 2);
    });
    value("objectInset", 1.5, [](const Ctx& c) {
        int o = c.v.o(c.x, c.y);
        if (o < 0) {
            return 5;
        }
        auto& bx = c.v.objBox[o];
        return std::min({ c.x - bx[0], bx[2] - c.x, c.y - bx[1], bx[3] - c.y, 4 });
    });
    value("cmpObjectY", 1.3, [](const Ctx& c) {
        int o = c.v.o(c.x, c.y);
        if (o < 0) {
            return 3;
        }
        auto& bx = c.v.objBox[o];
        int du   = c.y - bx[1];
        int dd   = bx[3] - c.y;
        return du < dd ? 0 : (du == dd ? 1 : 2);
    });
    value("cmpObjectX", 1.3, [](const Ctx& c) {
        int o = c.v.o(c.x, c.y);
        if (o < 0) {
            return 3;
        }
        auto& bx = c.v.objBox[o];
        int dl   = c.x - bx[0];
        int dr   = bx[2] - c.x;
        return dl < dr ? 0 : (dl == dr ? 1 : 2);
    });
    for (int m = 2; m <= 3; ++m) {
        value("x mod " + std::to_string(m), 1.5, [m](const Ctx& c) { return c.x % m; });
        value("y mod " + std::to_string(m), 1.5, [m](const Ctx& c) { return c.y % m; });
        value("fromRight mod " + std::to_string(m), 1.6, [m](const Ctx& c) { return (c.v.w - 1 - c.x) % m; });
        value("fromBottom mod " + std::to_string(m), 1.6, [m](const Ctx& c) { return (c.v.h - 1 - c.y) % m; });
    }
    value("(x + y) mod 2", 2, [](const Ctx& c) { return (c.x + c.y) % 2; });
    value("x", 2, [](const Ctx& c) { return cap(c.x); });
    value("y", 2, [](const Ctx& c) { return cap(c.y); });
    value("fromRight", 2, [](const Ctx& c) { return cap(c.v.w - 1 - c.x); });
    value("fromBottom", 2, [](const Ctx& c) { return cap(c.v.h - 1 - c.y); });
    value("sameSideAsLeastX", 1.5, [](const Ctx& c) { return c.v.sameSideAsLeast(0, c.x, c.y); });
    value("sameSideAsLeastY", 1.5, [](const Ctx& c) { return c.v.sameSideAsLeast(1, c.x, c.y); });
    value("runDirection", 1.2, [](const Ctx& c) { return c.v.runDir(c.x, c.y) + 1; });
    static const char* kKeys[] = { "object", "part", "row", "column", "color", "runDirection", "objectShape", "objectColor", "objectSize" };
    static const char* kAggs[] = { "size", "fg", "objects", "colors" };
    static const char* kRels[] = { "", ".rank", ".rankAsc", ".isMax", ".isMin", ".isMaxOfColor", ".isMinOfColor", ".fromLeast", ".extreme", ".extremeOfColor" };
    for (int k = 0; k < 9; ++k) {
        bool fgOnly = k == 0 || k >= 5;
        for (int a = 0; a < 4; ++a) {
            if ((a == 0 && (k == 2 || k == 3)) || (a == 1 && k != 2 && k != 3) || (a == 2 && (k == 0 || k == 1)) || (a == 3 && (k == 1 || k == 4))) {
                continue;
            }
            if (fgOnly && a == 1) {
                continue;
            }
            for (int r = 0; r < 10; ++r) {
                std::string n = std::string(kAggs[a]) + "(" + kKeys[k] + ")" + kRels[r];
                value(n, 1.3 + (a >= 2 ? 0.2 : 0) + (r == 1 || r == 2 || r == 7 ? 0.3 : r == 5 || r == 6 || r == 9 ? 0.2 : r ? 0.1 : 0), [k, a, r](const Ctx& c) { return c.v.grouped(k, a, r, c.x, c.y); });
                f.back().grouped = true;
            }
        }
    }
    value("objectFilled", 1, [](const Ctx& c) { int o = c.v.o(c.x, c.y); return o < 0 ? 2 : b(c.v.objFilled[o]); });
    value("objectTouchesBorder", 1, [](const Ctx& c) { int o = c.v.o(c.x, c.y); return o < 0 ? 2 : b(c.v.objTouch[o]); });
    value("objectWidth", 2, [](const Ctx& c) { int o = c.v.o(c.x, c.y); return o < 0 ? 0 : cap(c.v.objBox[o][2] - c.v.objBox[o][0] + 1); });
    value("objectHeight", 2, [](const Ctx& c) { int o = c.v.o(c.x, c.y); return o < 0 ? 0 : cap(c.v.objBox[o][3] - c.v.objBox[o][1] + 1); });
    value("onObjectBoxEdge", 2, [](const Ctx& c) {
        int o = c.v.o(c.x, c.y);
        if (o < 0) {
            return 2;
        }
        auto& bx = c.v.objBox[o];
        return b(c.x == bx[0] || c.x == bx[2] || c.y == bx[1] || c.y == bx[3]);
    });
    value("inObjectBox", 1, [](const Ctx& c) { return b(c.v.inBox(c.x, c.y)); });
    value("rowUniform", 1.2, [](const Ctx& c) { return b(c.v.rowUniform[c.y]); });
    value("colUniform", 1.2, [](const Ctx& c) { return b(c.v.colUniform[c.x]); });

    std::vector<size_t> sensors;
    for (size_t i = 0; i < colors; ++i) {
        if (f[i].cost <= 1.0 || f[i].name == "nearestRay4") {
            if (f[i].name != "background") {
                sensors.push_back(i);
            }
        }
    }
    std::vector<size_t> sources = sensors;
    for (size_t i = 0; i < colors; ++i) {
        if (f[i].name == "joinedEnds") {
            sources.push_back(i);
        }
    }
    for (int key : { 0, 1, 2 }) {
        for (size_t si : sources) {
            Fn src = f[si].f;
            int id = key * 1000 + static_cast<int>(si);
            std::string n = std::string(key == 2 ? "touched(" : "spread(") + (key == 1 ? "part" : "object") + ", " + f[si].name + ")";
            f.push_back({ n, true, 1.6, [src, key, id](const Ctx& c) {
                auto& v  = c.v;
                auto it  = v.spreadCache.find(id);
                if (it == v.spreadCache.end()) {
                    std::map<int, int> carried;
                    std::vector<int> ids(v.w * v.h);
                    for (int yy = 0; yy < v.h; ++yy) {
                        for (int xx = 0; xx < v.w; ++xx) {
                            int i  = yy * v.w + xx;
                            ids[i] = key == 1 ? v.part[i] : v.obj[i];
                            if (ids[i] < 0 || (key == 1 && v.partColor[ids[i]] == v.bg)) {
                                ids[i] = -1;
                                continue;
                            }
                            for (int d = -1; d < (key == 2 ? 4 : 0); ++d) {
                                int px = d < 0 ? xx : xx + kDx[d], py = d < 0 ? yy : yy + kDy[d];
                                if (d >= 0 && v.at(px, py) != v.bg) {
                                    continue;
                                }
                                int val = px < 0 || py < 0 || px >= v.w || py >= v.h ? kNone : src(Ctx { v, px, py, c.kx, c.ky, c.sep, c.bw, c.bh });
                                if (val == kNone || val == v.bg) {
                                    continue;
                                }
                                auto [e, fresh] = carried.emplace(ids[i], val);
                                if (!fresh && e->second != val) {
                                    e->second = -1;
                                }
                            }
                        }
                    }
                    std::vector<int> out(v.w * v.h, kNone);
                    for (int i = 0; i < v.w * v.h; ++i) {
                        auto e = ids[i] < 0 ? carried.end() : carried.find(ids[i]);
                        if (e != carried.end() && e->second >= 0) {
                            out[i] = e->second;
                        }
                    }
                    it = v.spreadCache.emplace(id, std::move(out)).first;
                }
                return it->second[c.y * v.w + c.x];
            } });
        }
    }
    for (size_t i = 0; i < sensors.size(); ++i) {
        for (size_t j = i + 1; j < sensors.size(); ++j) {
            Fn a = f[sensors[i]].f, c = f[sensors[j]].f;
            value("eq(" + f[sensors[i]].name + ", " + f[sensors[j]].name + ")", 2.5, [a, c](const Ctx& x) {
                int va = a(x);
                return b(va != kNone && va != x.v.bg && va == c(x));
            });
        }
    }
    return f;
}

std::vector<Feature> scaleFeatures()
{
    auto tile = [](const Ctx& c, int x, int y) { return c.v.at(x, y); };
    return {
        { "coarse", true, 1, [](const Ctx& c) { return c.v.at(c.x / c.kx, c.y / c.ky); } },
        { "tile", true, 1, [tile](const Ctx& c) { return tile(c, c.x % c.v.w, c.y % c.v.h); } },
        { "tileMirrorX", true, 1, [tile](const Ctx& c) { return tile(c, c.v.w - 1 - c.x % c.v.w, c.y % c.v.h); } },
        { "tileMirrorY", true, 1, [tile](const Ctx& c) { return tile(c, c.x % c.v.w, c.v.h - 1 - c.y % c.v.h); } },
        { "tileMirrorXY", true, 1, [tile](const Ctx& c) { return tile(c, c.v.w - 1 - c.x % c.v.w, c.v.h - 1 - c.y % c.v.h); } },
        { "tileTranspose", true, 1, [tile](const Ctx& c) { return c.v.w == c.v.h ? tile(c, c.y % c.v.h, c.x % c.v.w) : kNone; } },
        { "tileRotate90", true, 1, [tile](const Ctx& c) { return c.v.w == c.v.h ? tile(c, c.y % c.v.h, c.v.w - 1 - c.x % c.v.w) : kNone; } },
        { "tileRotate270", true, 1, [tile](const Ctx& c) { return c.v.w == c.v.h ? tile(c, c.v.h - 1 - c.y % c.v.h, c.x % c.v.w) : kNone; } },
        { "tileAntiTranspose", true, 1, [tile](const Ctx& c) { return c.v.w == c.v.h ? tile(c, c.v.h - 1 - c.y % c.v.h, c.v.w - 1 - c.x % c.v.w) : kNone; } },
        { "mostColor", true, 1, [](const Ctx& c) { return c.v.most; } },
        { "leastColor", true, 1.5, [](const Ctx& c) { return c.v.least; } },
        { "background", true, 1, [](const Ctx& c) { return c.v.bg; } },
        { "tileX", false, 1, [](const Ctx& c) { return cap(c.x / c.v.w); } },
        { "tileY", false, 1, [](const Ctx& c) { return cap(c.y / c.v.h); } },
        { "subX", false, 1, [](const Ctx& c) { return cap(c.x % c.kx); } },
        { "subY", false, 1, [](const Ctx& c) { return cap(c.y % c.ky); } },
        { "coarseIsBackground", false, 1, [](const Ctx& c) { return b(c.v.at(c.x / c.kx, c.y / c.ky) == c.v.bg); } },
        { "tileIsBackground", false, 1, [](const Ctx& c) { return b(c.v.at(c.x % c.v.w, c.y % c.v.h) == c.v.bg); } },
        { "onSubBorder", false, 1.5, [](const Ctx& c) { int sx = c.x % c.kx, sy = c.y % c.ky; return b(sx == 0 || sy == 0 || sx == c.kx - 1 || sy == c.ky - 1); } },
        { "subDiagonal", false, 1.5, [](const Ctx& c) { return b(c.x % c.kx == c.y % c.ky); } },
        { "subAntiDiagonal", false, 1.5, [](const Ctx& c) { return b(c.x % c.kx == c.kx - 1 - (c.y % c.ky)); } },
        { "onBorder", false, 1.5, [](const Ctx& c) { return b(c.x == 0 || c.y == 0 || c.x == c.v.w * c.kx - 1 || c.y == c.v.h * c.ky - 1); } },
        { "eq(coarse, tile)", false, 1.2, [](const Ctx& c) {
             int a = c.v.at(c.x / c.kx, c.y / c.ky);
             int t = c.v.at(c.x % c.v.w, c.y % c.v.h);
             return b(a != kNone && a != c.v.bg && a == t);
         } },
        { "tileParity", false, 1.2, [](const Ctx& c) { return (c.x / c.v.w + c.y / c.v.h) % 2; } },
        { "subParity", false, 1.2, [](const Ctx& c) { return (c.x % c.kx + c.y % c.ky) % 2; } },
        { "tileXMod2", false, 1.3, [](const Ctx& c) { return (c.x / c.v.w) % 2; } },
        { "tileYMod2", false, 1.3, [](const Ctx& c) { return (c.y / c.v.h) % 2; } },
        { "blockParentEqInner", false, 1.3, [](const Ctx& c) { return b(c.x / c.v.w == c.x % c.v.w && c.y / c.v.h == c.y % c.v.h); } },
        { "coarseNeighbours4", false, 1.4, [](const Ctx& c) {
             int bx = c.x / c.kx, by = c.y / c.ky, n = 0;
             for (int d = 0; d < 4; ++d) {
                 n += c.v.filled(bx + kDx[d], by + kDy[d]);
             }
             return n;
         } },
        { "tileNeighbours4", false, 1.4, [](const Ctx& c) {
             int ix = c.x % c.v.w, iy = c.y % c.v.h, n = 0;
             for (int d = 0; d < 4; ++d) {
                 n += c.v.filled(ix + kDx[d], iy + kDy[d]);
             }
             return n;
         } },
    };
}

std::vector<Feature> fixedFeatures()
{
    return {
        { "atTopLeft", true, 1, [](const Ctx& c) { return c.v.at(c.x, c.y); } },
        { "atTopRight", true, 1, [](const Ctx& c) { return c.v.at(c.v.w - c.kx + c.x, c.y); } },
        { "atBottomLeft", true, 1, [](const Ctx& c) { return c.v.at(c.x, c.v.h - c.ky + c.y); } },
        { "atBottomRight", true, 1, [](const Ctx& c) { return c.v.at(c.v.w - c.kx + c.x, c.v.h - c.ky + c.y); } },
        { "mostColor", true, 1, [](const Ctx& c) { return c.v.most; } },
        { "leastColor", true, 1, [](const Ctx& c) { return c.v.least; } },
        { "mostFrequent", true, 1.2, [](const Ctx& c) { return c.v.mostAll; } },
        { "leastFrequent", true, 1.5, [](const Ctx& c) { return c.v.leastAll; } },
        { "largestObjectColor", true, 1, [](const Ctx& c) { return c.v.largestColor; } },
        { "holeObjectColor", true, 1.1, [](const Ctx& c) {
             int chosen = kNone;
             for (size_t p = 0; p < c.v.partHoles.size(); ++p) {
                 if (c.v.partColor[p] != c.v.bg && c.v.partHoles[p] > 0) {
                     if (chosen == kNone) chosen = c.v.partColor[p];
                     else if (chosen != c.v.partColor[p]) return kNone;
                 }
             }
             return chosen;
         } },
        { "hostOfLeastColor", true, 1.2, [](const Ctx& c) {
             if (c.v.least == kNone) return kNone;
             std::array<int, 10> adj {};
             for (int y = 0; y < c.v.h; ++y) {
                 for (int x = 0; x < c.v.w; ++x) {
                     if (c.v.g[y][x] != c.v.least) continue;
                     for (int d = 0; d < 4; ++d) {
                         int nx = x + kDx[d], ny = y + kDy[d];
                         if (nx >= 0 && ny >= 0 && nx < c.v.w && ny < c.v.h && c.v.g[ny][nx] != c.v.least) {
                             ++adj[c.v.g[ny][nx]];
                         }
                     }
                 }
             }
             int best = kNone;
             for (int col = 0; col < 10; ++col) {
                 if (adj[col] && (best == kNone || adj[col] > adj[best])) {
                     best = col;
                 }
             }
             return best;
         } },
        { "background", true, 1, [](const Ctx& c) { return c.v.bg; } },
        { "x", false, 1, [](const Ctx& c) { return cap(c.x); } },
        { "y", false, 1, [](const Ctx& c) { return cap(c.y); } },
        { "objectCount", false, 1, [](const Ctx& c) { return cap(static_cast<int>(c.v.objSize.size())); } },
        { "colorCount", false, 1, [](const Ctx& c) { return cap(c.v.colors); } },
        { "symmetricX", false, 1, [](const Ctx& c) { return b(c.v.symmetricX()); } },
        { "symmetricY", false, 1, [](const Ctx& c) { return b(c.v.symmetricY()); } },
        { "mostColorCount", false, 2, [](const Ctx& c) { return c.v.most == kNone ? 0 : cap(c.v.counts[c.v.most]); } },
        { "index < mostColorCount", false, 2, [](const Ctx& c) { return b(c.v.most != kNone && c.y * c.kx + c.x < c.v.counts[c.v.most]); } },
        { "index < objectCount", false, 2, [](const Ctx& c) { return b(c.y * c.kx + c.x < static_cast<int>(c.v.objSize.size())); } },
        { "index < colorCount", false, 2, [](const Ctx& c) { return b(c.y * c.kx + c.x < c.v.colors); } },
        { "leastColorConnected", false, 1.2, [](const Ctx& c) {
             if (c.v.least == kNone) return 0;
             int ownerObj = -1;
             for (int y = 0; y < c.v.h; ++y) {
                 for (int x = 0; x < c.v.w; ++x) {
                     if (c.v.g[y][x] == c.v.least) {
                         int oid = c.v.o(x, y);
                         if (ownerObj < 0) ownerObj = oid;
                         else if (ownerObj != oid) return 0;
                     }
                 }
             }
             return ownerObj >= 0 ? 1 : 0;
         } },
        { "anyHole", false, 1.2, [](const Ctx& c) {
             for (int hc : c.v.partHoles)
                 if (hc > 0) return 1;
             return 0;
         } },
    };
}

int cellNonEmpty(const Ctx& c, bool distinct)
{
    auto k = c.v.cellCounts(c.x, c.y);
    int n  = 0;
    for (int i = 0; i < 10; ++i) {
        if (i != c.v.bg && i != c.v.sep) {
            n += distinct ? (k[i] > 0) : k[i];
        }
    }
    return cap(n);
}

std::vector<Feature> cellFeatures()
{
    return {
        { "cellColor", true, 1, [](const Ctx& c) { return c.v.major(c.v.cellCounts(c.x, c.y), false); } },
        { "cellLeastColor", true, 1, [](const Ctx& c) { return c.v.major(c.v.cellCounts(c.x, c.y), true); } },
        { "mostColor", true, 1.5, [](const Ctx& c) { return c.v.most; } },
        { "leastColor", true, 1.5, [](const Ctx& c) { return c.v.least; } },
        { "separator", true, 1, [](const Ctx& c) { return c.v.sep; } },
        { "background", true, 1, [](const Ctx& c) { return c.v.bg; } },
        { "cellCount", false, 1, [](const Ctx& c) { return cellNonEmpty(c, false); } },
        { "cellEmpty", false, 1, [](const Ctx& c) { return b(cellNonEmpty(c, false) == 0); } },
        { "cellColors", false, 1, [](const Ctx& c) { return cellNonEmpty(c, true); } },
        { "cellX", false, 1, [](const Ctx& c) { return cap(c.x); } },
        { "cellY", false, 1, [](const Ctx& c) { return cap(c.y); } },
    };
}

std::array<int, 10> blockOf(const Ctx& c)
{
    std::array<int, 10> k {};
    for (int y = c.y * c.ky; y < (c.y + 1) * c.ky; ++y) {
        for (int x = c.x * c.kx; x < (c.x + 1) * c.kx; ++x) {
            ++k[c.v.at(x, y) % 10];
        }
    }
    return k;
}

std::vector<Feature> downscaleFeatures()
{
    return {
        { "blockColor", true, 1, [](const Ctx& c) { return c.v.major(blockOf(c), false); } },
        { "blockMajority", true, 1, [](const Ctx& c) {
             auto k = blockOf(c);
             return static_cast<int>(std::max_element(k.begin(), k.end()) - k.begin());
         } },
        { "blockLeastColor", true, 1, [](const Ctx& c) { return c.v.major(blockOf(c), true); } },
        { "blockTopLeft", true, 1, [](const Ctx& c) { return c.v.at(c.x * c.kx, c.y * c.ky); } },
        { "mostColor", true, 1.5, [](const Ctx& c) { return c.v.most; } },
        { "mostFrequent", true, 1.5, [](const Ctx& c) { return c.v.mostAll; } },
        { "background", true, 1, [](const Ctx& c) { return c.v.bg; } },
        { "blockEmpty", false, 1, [](const Ctx& c) { auto k = blockOf(c); return b(k[c.v.bg] == c.kx * c.ky); } },
        { "blockMajorityNonBg", false, 1, [](const Ctx& c) { auto k = blockOf(c); return b(c.kx * c.ky - k[c.v.bg] > k[c.v.bg]); } },
        { "blockCount", false, 1.5, [](const Ctx& c) { auto k = blockOf(c); return cap(c.kx * c.ky - k[c.v.bg]); } },
        { "blockUniform", false, 1, [](const Ctx& c) { auto k = blockOf(c); return b(*std::max_element(k.begin(), k.end()) == c.kx * c.ky); } },
    };
}

std::vector<Feature> blockPanelFeatures()
{
    std::vector<Feature> f;
    auto color = [&](std::string n, double c, Fn fn) { f.push_back({ std::move(n), true, c, std::move(fn) }); };
    auto value = [&](std::string n, double c, Fn fn) { f.push_back({ std::move(n), false, c, std::move(fn) }); };

    color("firstBlock", 1, [](const Ctx& c) {
        int total = c.kx * c.ky;
        for (int i = 0; i < total; ++i) {
            int col = panelAt(c, i);
            if (col != kNone && col != c.v.bg) {
                return col;
            }
        }
        return c.v.bg;
    });
    color("lastBlock", 1, [](const Ctx& c) {
        int total = c.kx * c.ky;
        for (int i = total - 1; i >= 0; --i) {
            int col = panelAt(c, i);
            if (col != kNone && col != c.v.bg) {
                return col;
            }
        }
        return c.v.bg;
    });
    for (int i = 0; i < 9; ++i) {
        color("block" + std::to_string(i), 1.2, [i](const Ctx& c) { return panelAt(c, i); });
    }
    color("mirrorBlock1X", 1.3, [](const Ctx& c) { return panelAt(c, 1, true, false); });
    color("mirrorBlock1Y", 1.3, [](const Ctx& c) { return panelAt(c, 1, false, true); });
    color("majorityBlock", 1.2, [](const Ctx& c) {
        std::array<int, 10> cnt {};
        int total = c.kx * c.ky;
        for (int i = 0; i < total; ++i) {
            int col = panelAt(c, i);
            if (col != kNone && col != c.v.bg) {
                ++cnt[col];
            }
        }
        int best = kNone;
        for (int k = 0; k < 10; ++k) {
            if (cnt[k] && (best == kNone || cnt[k] > cnt[best])) {
                best = k;
            }
        }
        return best == kNone ? c.v.bg : best;
    });
    color("minorityBlock", 1.5, [](const Ctx& c) {
        std::array<int, 10> cnt {};
        int total = c.kx * c.ky;
        for (int i = 0; i < total; ++i) {
            int col = panelAt(c, i);
            if (col != kNone && col != c.v.bg) {
                ++cnt[col];
            }
        }
        int best = kNone;
        for (int k = 0; k < 10; ++k) {
            if (cnt[k] && (best == kNone || cnt[k] < cnt[best])) {
                best = k;
            }
        }
        return best == kNone ? c.v.bg : best;
    });
    color("mostColor", 1.2, [](const Ctx& c) { return c.v.most; });
    color("leastColor", 1.2, [](const Ctx& c) { return c.v.least; });
    color("separator", 1.5, [](const Ctx& c) { return c.v.sep; });
    color("background", 1, [](const Ctx& c) { return c.v.bg; });
    color("panelMajor", 1.3, [](const Ctx& c) {
        if (c.x >= c.kx || c.y >= c.ky) {
            return kNone;
        }
        std::array<int, 10> cnt {};
        int sx = c.kx > 1 ? c.sep : 0;
        int sy = c.ky > 1 ? c.sep : 0;
        for (int ly = 0; ly < c.bh; ++ly) {
            for (int lx = 0; lx < c.bw; ++lx) {
                int col = c.sep == 2
                    ? (c.x < static_cast<int>(c.v.cellX.size()) && c.y < static_cast<int>(c.v.cellY.size()) ? c.v.at(c.v.cellX[c.x].first + lx, c.v.cellY[c.y].first + ly) : kNone)
                    : c.v.at(c.x * (c.bw + sx) + lx, c.y * (c.bh + sy) + ly);
                if (col != kNone && col != c.v.bg) {
                    ++cnt[col];
                }
            }
        }
        int best = kNone;
        for (int k = 0; k < 10; ++k) {
            if (cnt[k] && (best == kNone || cnt[k] > cnt[best])) {
                best = k;
            }
        }
        return best == kNone ? c.v.bg : best;
    });

    value("filledBlocks", 1, [](const Ctx& c) {
        int total = c.kx * c.ky, n = 0;
        for (int i = 0; i < total; ++i) {
            int col = panelAt(c, i);
            n += (col != kNone && col != c.v.bg);
        }
        return cap(n);
    });
    value("distinctBlocks", 1.2, [](const Ctx& c) {
        std::array<int, 10> cnt {};
        int total = c.kx * c.ky, n = 0;
        for (int i = 0; i < total; ++i) {
            int col = panelAt(c, i);
            if (col != kNone && col != c.v.bg && !cnt[col]++) {
                ++n;
            }
        }
        return cap(n);
    });
    value("allBlocksEqual", 1.2, [](const Ctx& c) {
        int total = c.kx * c.ky;
        int c0    = panelAt(c, 0);
        for (int i = 1; i < total; ++i) {
            if (panelAt(c, i) != c0) {
                return 0;
            }
        }
        return 1;
    });
    for (int i = 0; i < 4; ++i) {
        value("isBgBlock" + std::to_string(i), 1.2, [i](const Ctx& c) {
            int col = panelAt(c, i);
            return col == kNone ? 2 : b(col == c.v.bg);
        });
    }
    value("isBgMirrorBlock1X", 1.3, [](const Ctx& c) {
        int col = panelAt(c, 1, true, false);
        return col == kNone ? 2 : b(col == c.v.bg);
    });
    value("isBgMirrorBlock1Y", 1.3, [](const Ctx& c) {
        int col = panelAt(c, 1, false, true);
        return col == kNone ? 2 : b(col == c.v.bg);
    });
    for (int i = 0; i < 4; ++i) {
        for (int j = i + 1; j < 4; ++j) {
            value("eqBlock(" + std::to_string(i) + ", " + std::to_string(j) + ")", 1.5, [i, j](const Ctx& c) {
                int a = panelAt(c, i), d = panelAt(c, j);
                return b(a != kNone && d != kNone && a != c.v.bg && a == d);
            });
        }
    }
    value("innerX", 1.5, [](const Ctx& c) { return cap(c.x); });
    value("innerY", 1.5, [](const Ctx& c) { return cap(c.y); });
    value("innerOnBorder", 1.2, [](const Ctx& c) { return b(c.x == 0 || c.y == 0 || c.x == c.bw - 1 || c.y == c.bh - 1); });
    value("innerParity", 1.3, [](const Ctx& c) { return (c.x + c.y) % 2; });
    value("filledParity", 1.1, [](const Ctx& c) {
        int total = c.kx * c.ky, n = 0;
        for (int i = 0; i < total; ++i) {
            int col = panelAt(c, i);
            n += (col != kNone && col != c.v.bg);
        }
        return n % 2;
    });
    value("anyBgBlock", 1.1, [](const Ctx& c) {
        int total = c.kx * c.ky;
        for (int i = 0; i < total; ++i) {
            int col = panelAt(c, i);
            if (col == c.v.bg) {
                return 1;
            }
        }
        return 0;
    });
    return f;
}

const std::vector<Feature>& featuresOf(Frame frame)
{
    static const std::vector<Feature> same = sameFeatures(), scale = scaleFeatures(), fixed = fixedFeatures(), cell = cellFeatures(), down = downscaleFeatures(), blk = blockPanelFeatures();
    switch (frame) {
    case Frame::same:
        return same;
    case Frame::fixed:
        return fixed;
    case Frame::cells:
        return cell;
    case Frame::downscale:
        return down;
    case Frame::blocks:
        return blk;
    default:
        return scale;
    }
}

double costOf(const Feature& f)
{
    auto it = library().find(f.name);
    return it == library().end() ? f.cost : std::max(0.25, f.cost - 0.25 * std::log2(1.0 + it->second));
}

struct Layout
{
    int ow, oh, kx, ky, sep, bw, bh;
};

std::optional<Layout> layout(const Shape& s, const View& v)
{
    switch (s.frame) {
    case Frame::same:
        return Layout { v.w, v.h, 1, 1, 0, v.w, v.h };
    case Frame::scale:
        return Layout { v.w * s.kx, v.h * s.ky, s.kx, s.ky, 0, v.w, v.h };
    case Frame::colorScale:
        if (v.colors < 1) {
            return {};
        }
        return Layout { v.w * v.colors, v.h * v.colors, v.colors, v.colors, 0, v.w, v.h };
    case Frame::fixed:
        return Layout { s.fw, s.fh, s.fw, s.fh, 0, s.fw, s.fh };
    case Frame::cells:
        if (v.cellX.empty()) {
            return {};
        }
        return Layout { static_cast<int>(v.cellX.size()), static_cast<int>(v.cellY.size()), 1, 1, 0, 1, 1 };
    case Frame::downscale:
        if (v.w % s.kx || v.h % s.ky) {
            return {};
        }
        return Layout { v.w / s.kx, v.h / s.ky, s.kx, s.ky, 0, v.w / s.kx, v.h / s.ky };
    case Frame::blocks: {
        if (s.sep == 2) {
            if (v.cellX.empty() || v.cellY.empty()) {
                return {};
            }
            int bw = v.cellX[0].second - v.cellX[0].first + 1;
            int bh = v.cellY[0].second - v.cellY[0].first + 1;
            for (auto& rx : v.cellX) {
                if (rx.second - rx.first + 1 != bw) {
                    return {};
                }
            }
            for (auto& ry : v.cellY) {
                if (ry.second - ry.first + 1 != bh) {
                    return {};
                }
            }
            return Layout { bw, bh, static_cast<int>(v.cellX.size()), static_cast<int>(v.cellY.size()), 2, bw, bh };
        }
        int sx = s.kx > 1 ? s.sep : 0;
        int sy = s.ky > 1 ? s.sep : 0;
        if ((v.w + sx) % s.kx || (v.h + sy) % s.ky) {
            return {};
        }
        int bw = (v.w + sx) / s.kx - sx;
        int bh = (v.h + sy) / s.ky - sy;
        if (bw < 1 || bh < 1) {
            return {};
        }
        for (int bx = 1; bx < s.kx && sx; ++bx) {
            for (int y = 0; y < v.h; ++y) {
                if (v.g[y][bx * (bw + 1) - 1] != v.g[0][bw]) {
                    return {};
                }
            }
        }
        for (int by = 1; by < s.ky && sy; ++by) {
            for (int x = 0; x < v.w; ++x) {
                if (v.g[by * (bh + 1) - 1][x] != v.g[bh][0]) {
                    return {};
                }
            }
        }
        return Layout { bw, bh, s.kx, s.ky, s.sep, bw, bh };
    }
    }
    return {};
}

int H(const Grid& g) { return static_cast<int>(g.size()); }
int W(const Grid& g) { return static_cast<int>(g[0].size()); }

std::vector<Shape> shapes(const Pairs& train)
{
    auto all = [&](const std::function<bool(const Grid&, const Grid&)>& f) {
        return std::all_of(train.begin(), train.end(), [&](auto& p) { return f(p.first, p.second); });
    };
    std::vector<Shape> ret;
    if (all([&](auto& i, auto& o) { return H(i) == H(o) && W(i) == W(o); })) {
        ret.push_back({ Frame::same });
    }
    auto& [i0, o0] = train[0];
    if (W(o0) % W(i0) == 0 && H(o0) % H(i0) == 0) {
        int kx = W(o0) / W(i0), ky = H(o0) / H(i0);
        if ((kx > 1 || ky > 1) && all([&](auto& i, auto& o) { return W(o) == W(i) * kx && H(o) == H(i) * ky; })) {
            ret.push_back({ Frame::scale, kx, ky });
        }
    }
    if (W(i0) % W(o0) == 0 && H(i0) % H(o0) == 0) {
        int kx = W(i0) / W(o0), ky = H(i0) / H(o0);
        if ((kx > 1 || ky > 1) && all([&](auto& i, auto& o) { return W(i) == W(o) * kx && H(i) == H(o) * ky; })) {
            ret.push_back({ Frame::downscale, kx, ky });
        }
    }
    if (all([&](auto& i, auto& o) { View v(i); return v.colors > 1 && W(o) == W(i) * v.colors && H(o) == H(i) * v.colors; })) {
        ret.push_back({ Frame::colorScale });
    }
    if (all([&](auto& i, auto& o) { View v(i); return !v.cellX.empty() && W(o) == static_cast<int>(v.cellX.size()) && H(o) == static_cast<int>(v.cellY.size()); })) {
        ret.push_back({ Frame::cells });
    }
    bool addedSepBlocks = false;
    {
        Shape sepCells { Frame::blocks, 1, 1, 0, 0, 2 };
        if (all([&](auto& i, auto& o) {
                View v(i);
                auto l = layout(sepCells, v);
                return l && l->ow == W(o) && l->oh == H(o) && l->kx * l->ky >= 2;
            })) {
            ret.push_back(sepCells);
            addedSepBlocks = true;
        }
    }
    for (int sep = 1; sep >= 0; --sep) {
        if (sep == 1 && addedSepBlocks) {
            continue;
        }
        for (int ky = 1; ky <= 4; ++ky) {
            for (int kx = 1; kx <= 4; ++kx) {
                if (kx * ky < 2 || kx * ky > 9) {
                    continue;
                }
                Shape bs { Frame::blocks, kx, ky, 0, 0, sep };
                if (all([&](auto& i, auto& o) {
                        View v(i);
                        auto l = layout(bs, v);
                        return l && l->ow == W(o) && l->oh == H(o);
                    })) {
                    ret.push_back(bs);
                }
            }
        }
    }
    if (all([&](auto& i, auto& o) { return W(o) == W(o0) && H(o) == H(o0) && (W(o) < W(i) || H(o) < H(i)); })) {
        ret.push_back({ Frame::fixed, 1, 1, W(o0), H(o0) });
    }
    return ret;
}

struct Data
{
    std::vector<std::vector<int>> values;
    std::vector<uint64_t> copies;
    std::vector<int> out;
    std::vector<int> pair;
    std::vector<char> isFg;
    bool fgInvariant = true;
};

bool sample(const Shape& s, const Grid& in, const Grid* out, int pairIndex, Data& d)
{
    View v(in);
    auto l = layout(s, v);
    if (!l || l->ow < 1 || l->oh < 1 || l->ow > 30 || l->oh > 30) {
        return false;
    }
    if (out && (H(*out) != l->oh || W(*out) != l->ow)) {
        return false;
    }
    auto& fs = featuresOf(s.frame);
    d.values.resize(fs.size());
    for (int y = 0; y < l->oh; ++y) {
        for (int x = 0; x < l->ow; ++x) {
            Ctx c { v, x, y, l->kx, l->ky, l->sep, l->bw, l->bh };
            int o         = out ? (*out)[y][x] : 0;
            uint64_t mask = 0;
            for (size_t f = 0; f < fs.size(); ++f) {
                int val = fs[f].f(c);
                d.values[f].push_back(val);
                if (fs[f].color && val == o && f < 64) {
                    mask |= uint64_t(1) << f;
                }
            }
            bool fg = (s.frame == Frame::same && v.at(x, y) != v.bg);
            if (out && fg && (*out)[y][x] != v.at(x, y)) {
                d.fgInvariant = false;
            }
            d.isFg.push_back(fg ? 1 : 0);
            d.copies.push_back(mask);
            d.out.push_back(o);
            d.pair.push_back(pairIndex);
        }
    }
    return true;
}

int encode(const std::vector<int>& key, const std::vector<std::vector<int>>& values, size_t i)
{
    int k = 0;
    for (int f : key) {
        k = k * kBase + std::clamp(values[f][i], 0, kValMax);
    }
    return k;
}

struct State
{
    std::vector<int> key;
    std::vector<int> ids;
    int cells         = 1;
    int effectiveRows = 1;
    long bad          = 0;
    bool supported    = true;
};

struct CellInfo
{
    uint64_t copies = ~uint64_t(0);
    int constant    = -1;
    uint32_t pairs  = 0;
    int count       = 0;
    int parentId    = 0;
    bool sawFg      = false;
};

int chooseAction(const CellInfo& c)
{
    if (c.copies & 1) {
        return kCopy;
    }
    if (c.constant >= 0) {
        return c.constant;
    }
    if (c.copies) {
        return kCopy + std::countr_zero(c.copies);
    }
    return -1;
}

bool cellMatchesAction(const CellInfo& c, int act)
{
    if (act < 0) {
        return false;
    }
    if (act >= kCopy) {
        int bit = act - kCopy;
        return bit < 64 && ((c.copies >> bit) & 1);
    }
    return c.constant == act;
}

std::optional<State> extend(const Data& d, const State& parent, int f, size_t pairs)
{
    State s;
    s.key = parent.key;
    if (f >= 0) {
        s.key.push_back(f);
    }
    size_t n = d.out.size();
    s.ids.resize(n);
    std::vector<int> slot(static_cast<size_t>(parent.cells) * kBase, -1);
    std::vector<CellInfo> cells;
    cells.reserve(kMaxTable);
    for (size_t i = 0; i < n; ++i) {
        int v   = f >= 0 ? std::clamp(d.values[f][i], 0, kValMax) : 0;
        int pid = parent.ids[i];
        int& id = slot[static_cast<size_t>(pid) * kBase + v];
        if (id < 0) {
            if (cells.size() == kMaxTable) return {};
            id = static_cast<int>(cells.size());
            cells.emplace_back();
            cells.back().parentId = pid;
        }
        s.ids[i]    = id;
        CellInfo& c = cells[id];
        c.copies &= d.copies[i];
        c.constant = c.constant == -1 || c.constant == d.out[i] ? d.out[i] : -2;
        if (s.key.size() == kMaxKey && !c.copies && c.constant == -2) return {};
        c.pairs |= uint32_t(1) << std::min(d.pair[i], 31);
        ++c.count;
    }
    s.cells         = static_cast<int>(cells.size());
    s.effectiveRows = s.cells;

    for (const auto& c : cells) {
        if (!c.copies && c.constant == -2) {
            s.bad += c.count;
        }
    }

    if (s.bad == 0 && f >= 0) {
        std::vector<std::vector<int>> byParent(parent.cells);
        for (int id = 0; id < s.cells; ++id)
            byParent[cells[id].parentId].push_back(id);
        int eff = 0;
        for (int pid = 0; pid < parent.cells; ++pid) {
            auto& kids = byParent[pid];
            if (kids.empty()) {
                continue;
            }
            std::vector<int> unsupported;
            for (int id : kids) {
                if (pairs > 1 && std::popcount(cells[id].pairs) < 2 && !(cells[id].copies & 1)) {
                    unsupported.push_back(id);
                }
            }
            if (!unsupported.empty()) {
                uint64_t uCopies = ~uint64_t(0);
                int uConst       = -1;
                for (int id : unsupported) {
                    uCopies &= cells[id].copies;
                    uConst = (uConst == -1 || uConst == cells[id].constant) ? cells[id].constant : -2;
                }
                CellInfo merged;
                merged.copies   = uCopies;
                merged.constant = uConst;
                int act         = chooseAction(merged);
                if (act < 0) {
                    s.supported = false;
                    break;
                }
                uint32_t unionPairs = 0;
                int matchKids       = 0;
                for (int id : kids) {
                    if (cellMatchesAction(cells[id], act)) {
                        unionPairs |= cells[id].pairs;
                        ++matchKids;
                    }
                }
                if (matchKids < 2 || (pairs > 1 && std::popcount(unionPairs) < 2)) {
                    s.supported = false;
                    break;
                }
                eff += static_cast<int>(kids.size()) - matchKids + 1;
            } else {
                std::map<int, int> actCounts;
                for (int id : kids) {
                    ++actCounts[chooseAction(cells[id])];
                }
                int maxSame = 0;
                for (auto& [act, cnt] : actCounts) {
                    maxSame = std::max(maxSame, cnt);
                }
                eff += maxSame >= 2 ? (static_cast<int>(kids.size()) - maxSame + 1) : static_cast<int>(kids.size());
            }
        }
        s.effectiveRows = eff;
    } else if (f < 0) {
        for (auto& c : cells) {
            if (pairs > 1 && std::popcount(c.pairs) < 2 && !(c.copies & 1)) {
                s.supported = false;
            }
        }
    }
    return s;
}

std::pair<std::map<int, int>, int> tableOfKey(const Data& d, const std::vector<int>& key, size_t pairs, bool* needsFgGuard, int excludePair = -1)
{
    std::map<int, CellInfo> cells;
    for (size_t i = 0; i < d.out.size(); ++i) {
        if (excludePair >= 0 && d.pair[i] == excludePair) {
            continue;
        }
        int fullKey = encode(key, d.values, i);
        CellInfo& c = cells[fullKey];
        c.parentId  = fullKey / kBase;
        c.copies &= d.copies[i];
        c.constant = c.constant == -1 || c.constant == d.out[i] ? d.out[i] : -2;
        c.pairs |= uint32_t(1) << std::min(d.pair[i], 31);
        c.sawFg = c.sawFg || d.isFg[i] != 0;
        ++c.count;
    }
    std::map<int, int> table;
    std::map<int, int> actionRows;
    bool bgOnlyNonCopy = false;

    if (key.empty()) {
        for (auto& [k, c] : cells) {
            int act  = chooseAction(c);
            table[k] = act;
            if (act != kCopy && !c.sawFg) {
                bgOnlyNonCopy = true;
            }
        }
    } else {
        std::map<int, std::vector<int>> byParent;
        for (auto& [k, c] : cells) {
            byParent[k / kBase].push_back(k);
        }
        for (auto& [pid, keys] : byParent) {
            int wildAct = -1;
            std::vector<int> unsupported;
            for (int k : keys) {
                auto& c = cells[k];
                if (pairs > 1 && std::popcount(c.pairs) < 2 && !(c.copies & 1)) {
                    unsupported.push_back(k);
                }
            }
            if (!unsupported.empty()) {
                CellInfo merged;
                for (int k : unsupported) {
                    merged.copies &= cells[k].copies;
                    merged.constant = (merged.constant == -1 || merged.constant == cells[k].constant) ? cells[k].constant : -2;
                }
                wildAct = chooseAction(merged);
            } else if (keys.size() >= 3) {
                std::map<int, int> cnts;
                for (int k : keys) {
                    ++cnts[chooseAction(cells[k])];
                }
                int bestCnt = 1;
                for (auto& [act, cnt] : cnts) {
                    if (cnt > bestCnt || (cnt == bestCnt && cnt >= 2 && act == kCopy)) {
                        bestCnt = cnt;
                        wildAct = act;
                    }
                }
            }
            if (wildAct >= 0) {
                table[pid * kBase + kWild] = wildAct;
                ++actionRows[wildAct];
                bool wildSawFg = false;
                for (int k : keys) {
                    auto& c = cells[k];
                    if (cellMatchesAction(c, wildAct)) {
                        wildSawFg = wildSawFg || c.sawFg;
                    } else {
                        int act  = chooseAction(c);
                        table[k] = act;
                        ++actionRows[act];
                        if (act != kCopy && !c.sawFg) {
                            bgOnlyNonCopy = true;
                        }
                    }
                }
                if (wildAct != kCopy && !wildSawFg) {
                    bgOnlyNonCopy = true;
                }
            } else {
                for (int k : keys) {
                    auto& c  = cells[k];
                    int act  = chooseAction(c);
                    table[k] = act;
                    ++actionRows[act];
                    if (act != kCopy && !c.sawFg) {
                        bgOnlyNonCopy = true;
                    }
                }
            }
        }
    }

    if (needsFgGuard) {
        *needsFgGuard = d.fgInvariant && bgOnlyNonCopy;
    }
    int fallback = -1;
    if (actionRows[kCopy] * 2 >= static_cast<int>(table.size()) && actionRows[kCopy] >= 2) {
        fallback = kCopy;
    } else {
        for (auto& [act, cnt] : actionRows) {
            if (cnt >= 3 && cnt * 2 > static_cast<int>(table.size())) {
                fallback = act;
            }
        }
    }
    return { table, fallback };
}

std::pair<std::map<int, int>, int> tableOf(const Data& d, const State& s, size_t pairs, bool* needsFgGuard)
{
    return tableOfKey(d, s.key, pairs, needsFgGuard, -1);
}

double literalPenalty(int act)
{
    if (act >= kCopy || act < 0) {
        return 0.0;
    }
    if (act <= 1) {
        return 0.05;
    }
    if (act <= 4) {
        return 0.15;
    }
    return 0.25;
}

double rawCoordPenalty(Frame frame, const std::string& name)
{
    if (frame != Frame::same) {
        return 0.0;
    }
    if (name == "x" || name == "y" || name == "fromRight" || name == "fromBottom") {
        return 0.75;
    }
    return 0.0;
}

double lopoPenalty(const Data& d, const std::vector<int>& key, const std::map<int, int>& bestTable, size_t pairCount)
{
    int totalChanged   = 0;
    int totalChangedOk = 0;
    int totalFalsePos  = 0;
    double minPairAcc  = 1.0;

    for (size_t p = 0; p < pairCount; ++p) {
        auto [lopoTable, lopoFallback] = tableOfKey(d, key, pairCount - 1, nullptr, static_cast<int>(p));
        int pairChanged                = 0;
        int pairChangedOk              = 0;
        int pairFalsePos               = 0;
        for (size_t i = 0; i < d.out.size(); ++i) {
            if (d.pair[i] != static_cast<int>(p)) {
                continue;
            }
            int fullKey = encode(key, d.values, i);
            int code    = -1;
            auto it     = lopoTable.find(fullKey);
            if (it != lopoTable.end()) {
                code = it->second;
                if (code < kCopy) {
                    auto bit = bestTable.find(fullKey);
                    if (bit != bestTable.end() && bit->second > kCopy) {
                        code = bit->second;
                    }
                }
            } else if (!key.empty()) {
                int wildKey = (fullKey / kBase) * kBase + kWild;
                auto wit    = lopoTable.find(wildKey);
                if (wit != lopoTable.end()) {
                    code = wit->second;
                } else if (bestTable.count(wildKey)) {
                    int pid  = fullKey / kBase;
                    int same = -1;
                    bool ok  = true;
                    for (auto lb = lopoTable.lower_bound(pid * kBase); lb != lopoTable.end() && lb->first / kBase == pid; ++lb) {
                        if (same == -1) {
                            same = lb->second;
                        } else if (same != lb->second) {
                            ok = false;
                            break;
                        }
                    }
                    if (ok && same >= 0) {
                        code = same;
                    }
                }
                if (code >= 0 && code < kCopy) {
                    auto bwit = bestTable.find(wildKey);
                    if (bwit != bestTable.end() && bwit->second > kCopy) {
                        code = bwit->second;
                    }
                }
            }
            if (code < 0 && lopoFallback >= 0) {
                code = lopoFallback;
            }
            int pred   = code < 0 ? -1 : (code >= kCopy ? d.values[code - kCopy][i] : code);
            int inCol  = d.values[0][i];
            int outCol = d.out[i];
            bool ok    = (pred == outCol);
            if (outCol != inCol) {
                ++pairChanged;
                if (ok) {
                    ++pairChangedOk;
                }
            } else if (!ok) {
                ++pairFalsePos;
            }
        }
        totalChanged += pairChanged;
        totalChangedOk += pairChangedOk;
        totalFalsePos += pairFalsePos;
        int pairDenom = pairChanged + pairFalsePos;
        if (pairDenom > 0) {
            double pairAcc = static_cast<double>(pairChangedOk) / static_cast<double>(pairDenom);
            minPairAcc     = std::min(minPairAcc, pairAcc);
        }
    }

    int totalDenom    = totalChanged + totalFalsePos;
    double lopoAcc    = totalDenom > 0 ? static_cast<double>(totalChangedOk) / static_cast<double>(totalDenom) : 1.0;
    double lopoRecall = totalChanged > 0 ? static_cast<double>(totalChangedOk) / static_cast<double>(totalChanged) : 1.0;
    double pen        = 2.5 * (1.0 - lopoAcc);
    if (lopoRecall < 0.55 || (key.size() >= 3 && lopoAcc < 0.65 && minPairAcc < 0.45)) {
        pen += 20.0;
    }
    if (minPairAcc < 0.25) {
        pen += 6.0;
    }
    return pen;
}

Grid transform(const Grid& g, int t);
Grid cut(const Grid& g, const std::array<int, 4>& r);

struct Box
{
    std::array<int, 4> rect;
    std::array<int, 8> props;
};

const char* kKinds[]      = { "object", "color", "all", "cell", "part", "figure8", "tile", "hole" };
const char* kProperties[] = { "size", "area", "colors", "color", "shape", "symmetries", "repeats", "minority" };
const char* kPicks[]      = { "largest", "smallest", "equal", "unique" };
const char* kTransforms[] = { "", ", mirrored in x", ", mirrored in y", ", rotated 180", ", transposed", ", rotated 90", ", rotated 270", ", anti-transposed" };

std::vector<Box> boxes(const View& v, int kind, bool inner)
{
    std::vector<Box> ret;
    auto subHash = [&](const std::array<int, 4>& r, int onlyLabel, const std::vector<int>* labelGrid) {
        std::string s;
        for (int y = r[1]; y <= r[3]; ++y) {
            for (int x = r[0]; x <= r[2]; ++x) {
                if (labelGrid && (*labelGrid)[y * v.w + x] != onlyLabel) {
                    s += '.';
                } else {
                    s += static_cast<char>('0' + v.g[y][x]);
                }
            }
            s += '/';
        }
        return static_cast<int>(std::hash<std::string> {}(s) % 1000003);
    };
    auto symCount = [&](const std::array<int, 4>& r) {
        Grid sub = cut(v.g, r);
        int cnt  = 0;
        for (int t = 0; t < 8; ++t) {
            if (transform(sub, t) == sub) {
                ++cnt;
            }
        }
        return cnt;
    };
    auto add = [&](std::array<int, 4> r, int size, int colors, int color, int shape) {
        if (inner) {
            r = { r[0] + 1, r[1] + 1, r[2] - 1, r[3] - 1 };
        }
        if (r[0] > r[2] || r[1] > r[3]) {
            return;
        }
        if (shape == 0) {
            shape = subHash(r, -1, nullptr);
        }
        std::array<int, 10> k {};
        for (int y = r[1]; y <= r[3]; ++y) {
            for (int x = r[0]; x <= r[2]; ++x) {
                ++k[v.g[y][x]];
            }
        }
        k[v.bg] = 0;
        int major = static_cast<int>(std::max_element(k.begin(), k.end()) - k.begin());
        int minority = 0;
        for (int i = 0; i < 10; ++i) {
            minority += i == major ? 0 : k[i];
        }
        ret.push_back({ r, { size, (r[2] - r[0] + 1) * (r[3] - r[1] + 1), colors, color, shape, symCount(r), 1, minority } });
    };
    if (kind == 0) {
        for (size_t o = 0; o < v.objSize.size(); ++o) {
            add(v.objBox[o], v.objSize[o], v.objColors[o], v.objColor[o], v.objShape[o]);
        }
    } else if (kind == 1) {
        for (int color = 0; color < 10; ++color) {
            if (color == v.bg || !v.counts[color]) {
                continue;
            }
            std::array<int, 4> r { v.w, v.h, -1, -1 };
            for (int y = 0; y < v.h; ++y) {
                for (int x = 0; x < v.w; ++x) {
                    if (v.g[y][x] == color) {
                        r = { std::min(r[0], x), std::min(r[1], y), std::max(r[2], x), std::max(r[3], y) };
                    }
                }
            }
            add(r, v.counts[color], 1, color, 0);
        }
    } else if (kind == 2) {
        if (v.contentBox[2] >= 0) {
            add(v.contentBox, 0, v.colors, 0, 0);
        }
    } else if (kind == 3) {
        for (size_t cy = 0; cy < v.cellY.size(); ++cy) {
            for (size_t cx = 0; cx < v.cellX.size(); ++cx) {
                auto k     = v.cellCounts(static_cast<int>(cx), static_cast<int>(cy));
                int n      = 0, colors = 0;
                for (int i = 0; i < 10; ++i) {
                    if (i != v.bg && i != v.sep) {
                        n += k[i];
                        colors += k[i] > 0;
                    }
                }
                add({ v.cellX[cx].first, v.cellY[cy].first, v.cellX[cx].second, v.cellY[cy].second }, n, colors, v.major(k, false), 0);
            }
        }
    } else if (kind == 4) {
        for (size_t p = 0; p < v.partSize.size(); ++p) {
            if (v.partColor[p] != v.bg) {
                add(v.partBox[p], v.partSize[p], 1, v.partColor[p], subHash(v.partBox[p], static_cast<int>(p), &v.part));
            }
        }
    } else if (kind == 5) {
        for (size_t fg = 0; fg < v.figSize.size(); ++fg) {
            add(v.figBox[fg], v.figSize[fg], 1, v.figColor[fg], subHash(v.figBox[fg], static_cast<int>(fg), &v.fig));
        }
    } else if (kind == 6) {
        if (!inner) {
            if (v.h > v.w && v.h % v.w == 0) {
                int k = v.h / v.w;
                for (int i = 0; i < k; ++i) {
                    add({ 0, i * v.w, v.w - 1, (i + 1) * v.w - 1 }, v.w * v.w, 1, 0, 0);
                }
            } else if (v.w > v.h && v.w % v.h == 0) {
                int k = v.w / v.h;
                for (int i = 0; i < k; ++i) {
                    add({ i * v.h, 0, (i + 1) * v.h - 1, v.h - 1 }, v.h * v.h, 1, 0, 0);
                }
            }
        }
    } else if (kind == 7) {
        for (size_t p = 0; p < v.partSize.size(); ++p) {
            if (v.partColor[p] == v.bg && !v.partBorder[p]) {
                add(v.partBox[p], v.partSize[p], 1, v.bg, 0);
            }
        }
    }
    for (size_t i = 0; i < ret.size(); ++i) {
        int rep = 0;
        for (size_t j = 0; j < ret.size(); ++j) {
            rep += (ret[i].props[4] == ret[j].props[4]);
        }
        ret[i].props[6] = rep;
    }
    return ret;
}

std::optional<std::array<int, 4>> select(const Crop& c, const View& v)
{
    auto bs = boxes(v, c.kind, c.inner);
    std::vector<int> hits;
    for (size_t i = 0; i < bs.size(); ++i) {
        int p    = bs[i].props[c.property];
        bool hit = false;
        if (c.pick == 2) {
            hit = p == c.value;
        } else if (c.pick == 3) {
            hit = std::count_if(bs.begin(), bs.end(), [&](const Box& o) { return o.props[c.property] == p; }) == 1;
        } else {
            hit = std::all_of(bs.begin(), bs.end(), [&](const Box& o) { return c.pick == 0 ? o.props[c.property] <= p : o.props[c.property] >= p; });
        }
        if (hit) {
            hits.push_back(static_cast<int>(i));
        }
    }
    if (hits.empty()) {
        return {};
    }
    if (hits.size() > 1) {
        Grid ref = cut(v.g, bs[hits[0]].rect);
        for (size_t k = 1; k < hits.size(); ++k) {
            if (cut(v.g, bs[hits[k]].rect) != ref) {
                return {};
            }
        }
    }
    return bs[hits[0]].rect;
}

Grid transform(const Grid& g, int t)
{
    int h = H(g), w = W(g);
    bool swap = t >= 4;
    Grid out(swap ? w : h, std::vector<int>(swap ? h : w));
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

Grid cut(const Grid& g, const std::array<int, 4>& r)
{
    Grid out;
    for (int y = r[1]; y <= r[3]; ++y) {
        out.emplace_back(g[y].begin() + r[0], g[y].begin() + r[2] + 1);
    }
    return out;
}

} // namespace

std::map<std::string, int>& library()
{
    static std::map<std::string, int> lib;
    return lib;
}

std::vector<Crop> solveCrops(const Pairs& train)
{
    std::vector<Crop> ret;
    auto fits = [&](const Crop& c) {
        return std::all_of(train.begin(), train.end(), [&](auto& p) {
            View pv(p.first);
            auto r = select(c, pv);
            return r && transform(cut(p.first, *r), c.transform) == p.second;
        });
    };
    const double kindBias[] = { 0.0, 0.12, 0.02, 0.04, 0.06, 0.05, 0.07, 0.09 };
    const double propBias[] = { 0.0, 0.03, 0.05, 0.15, 0.04, 0.06, 0.06, 0.08 };
    for (int t = 0; t < 8; ++t) {
        for (int kind = 0; kind < 8; ++kind) {
            for (int inner = 0; inner < 2; ++inner) {
                for (int property = 0; property < 8; ++property) {
                    for (int pick = 0; pick < 4; ++pick) {
                        double cost = 2.0 + (t ? 0.35 : 0.0) + (inner ? 0.25 : 0.0) + (pick == 2 ? 0.6 : pick == 3 ? 0.08 : 0.0) + kindBias[kind] + propBias[property];
                        Crop c { kind, inner == 1, property, pick, 0, t, cost };
                        if (pick == 2) {
                            if (property != 3) {
                                continue;
                            }
                            View v(train[0].first);
                            std::set<int> values;
                            for (auto& bx : boxes(v, kind, c.inner)) {
                                values.insert(bx.props[3]);
                            }
                            for (int value : values) {
                                c.value = value;
                                if (fits(c)) {
                                    ret.push_back(c);
                                }
                            }
                        } else if (fits(c)) {
                            ret.push_back(c);
                        }
                    }
                }
            }
        }
    }
    std::stable_sort(ret.begin(), ret.end(), [](const Crop& a, const Crop& b) { return a.cost < b.cost; });
    return ret;
}

std::optional<Grid> predict(const Crop& c, const Grid& in)
{
    View v(in);
    auto r = select(c, v);
    if (!r) {
        return {};
    }
    return transform(cut(in, *r), c.transform);
}

std::string text(const Crop& c)
{
    std::string s = std::string("crop to the box ") + (c.inner ? "inside " : "") + "of the " + kKinds[c.kind] + " with ";
    s += c.pick == 2 ? std::string(kProperties[c.property]) + " " + std::to_string(c.value) : std::string(kPicks[c.pick]) + " " + kProperties[c.property];
    return s + kTransforms[c.transform];
}

Palette::Palette(const Grid& input)
{
    rank.fill(-1);
    color.fill(-1);
    std::array<int, 10> counts {};
    std::vector<int> order;
    for (const auto& row : input)
        for (int c : row)
            if (!counts[c]++) order.push_back(c);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return counts[a] > counts[b]; });
    int most = static_cast<int>(std::max_element(counts.begin(), counts.end()) - counts.begin());
    color[0] = background(counts, H(input) * W(input), most);
    rank[color[0]] = 0;
    int next = 1;
    for (int c : order) {
        if (c == color[0]) continue;
        rank[c] = next;
        color[next++] = c;
    }
}

static std::optional<Grid> remap(Grid grid, const std::array<int, 10>& mapping)
{
    for (auto& row : grid)
        for (int& c : row) {
            if (c < 0 || c >= 10 || mapping[c] < 0) return {};
            c = mapping[c];
        }
    return grid;
}

std::optional<Grid> Palette::encode(Grid grid) const { return remap(std::move(grid), rank); }
std::optional<Grid> Palette::decode(Grid grid) const { return remap(std::move(grid), color); }

std::optional<Pairs> byFrequency(const Pairs& train)
{
    Pairs pairs;
    for (const auto& [in, out] : train) {
        Palette palette(in);
        auto source = palette.encode(in);
        auto target = palette.encode(out);
        if (!source || !target) return {};
        pairs.emplace_back(std::move(*source), std::move(*target));
    }
    if (pairs == train) return {};
    return pairs;
}

std::vector<Program> solve(const Pairs& train)
{
    std::vector<Program> ret;
    for (const Shape& sh : shapes(train)) {
        Data d;
        bool ok = true;
        for (size_t p = 0; p < train.size() && ok; ++p) {
            ok = sample(sh, train[p].first, &train[p].second, static_cast<int>(p), d);
        }
        if (!ok) {
            continue;
        }
        auto& fs      = featuresOf(sh.frame);
        int isBgIndex = -1;
        if (sh.frame == Frame::same) {
            for (size_t f = 0; f < fs.size(); ++f) {
                if (fs[f].name == "isBackground") {
                    isBgIndex = static_cast<int>(f);
                    break;
                }
            }
        }
        std::vector<char> useful(fs.size(), 0);
        for (size_t f = 0; f < fs.size(); ++f) {
            for (size_t i = 1; i < d.out.size() && !useful[f]; ++i) {
                useful[f] = d.values[f][i] != d.values[f][0];
            }
        }
        std::map<std::vector<int>, size_t> partitions;
        for (size_t f = 0; f < fs.size(); ++f) {
            if (!useful[f] || !fs[f].grouped) {
                continue;
            }
            std::vector<int> canon(d.out.size());
            std::map<int, int> relabel;
            for (size_t i = 0; i < d.out.size(); ++i) {
                int v    = d.values[f][i];
                canon[i] = fs[f].color ? v : relabel.emplace(v, static_cast<int>(relabel.size())).first->second;
            }
            canon.push_back(fs[f].color ? 1 : 0);
            auto [it, fresh] = partitions.emplace(std::move(canon), f);
            if (!fresh) {
                size_t& keep = it->second;
                if (fs[f].cost < fs[keep].cost) {
                    useful[keep] = 0;
                    keep         = f;
                } else {
                    useful[f] = 0;
                }
            }
        }
        auto buildKeyState = [&](const std::vector<int>& ordKey) -> std::optional<State> {
            State cur;
            cur.ids.assign(d.out.size(), 0);
            if (ordKey.empty()) {
                return extend(d, cur, -1, train.size());
            }
            for (int fk : ordKey) {
                auto nxt = extend(d, cur, fk, train.size());
                if (!nxt) {
                    return {};
                }
                cur = std::move(*nxt);
            }
            return cur;
        };
        std::set<std::vector<int>> seen;
        double bestShapeCost = 1e18;
        auto record = [&](const std::vector<int>& rawKey) {
            std::vector<int> sorted = rawKey;
            std::sort(sorted.begin(), sorted.end());
            if (!seen.insert(sorted).second) {
                return;
            }
            std::optional<State> bestS;
            std::map<int, int> bestTable;
            int bestFallback = -1;
            bool bestFgGuard = false;
            size_t tries     = std::max<size_t>(1, rawKey.size());
            for (size_t lastIdx = 0; lastIdx < tries; ++lastIdx) {
                std::vector<int> perm;
                if (!rawKey.empty()) {
                    for (size_t j = 0; j < rawKey.size(); ++j) {
                        if (j != lastIdx) {
                            perm.push_back(rawKey[j]);
                        }
                    }
                    perm.push_back(rawKey[lastIdx]);
                }
                auto st = buildKeyState(perm);
                if (!st || st->bad || !st->supported) {
                    continue;
                }
                bool fgG         = false;
                auto [tbl, fall] = tableOf(d, *st, train.size(), &fgG);
                if (!bestS || tbl.size() < bestTable.size()) {
                    bestS        = std::move(*st);
                    bestTable    = std::move(tbl);
                    bestFallback = fall;
                    bestFgGuard  = fgG;
                }
            }
            if (!bestS) {
                return;
            }
            double cost = static_cast<double>(bestTable.size());
            for (auto& [tk, tv] : bestTable) {
                if (!bestS->key.empty() && (tk % kBase) == kWild) {
                    cost += 0.35;
                }
                cost += literalPenalty(tv);
            }
            for (int f : bestS->key) {
                cost += 0.5 * costOf(fs[f]) + rawCoordPenalty(sh.frame, fs[f].name);
            }
            if (sh.frame == Frame::blocks) {
                cost += (sh.sep == 0 ? 0.6 : 0.2);
            }
            if (sh.frame == Frame::same && bestTable.size() > 2 && train.size() >= 2) {
                cost += lopoPenalty(d, bestS->key, bestTable, train.size());
            }
            std::vector<int> chosenKey = bestS->key;
            bool needGuard = bestFgGuard && isBgIndex >= 0 && chosenKey.size() < kMaxKey && std::find(chosenKey.begin(), chosenKey.end(), isBgIndex) == chosenKey.end();
            double finalCost = cost + (needGuard ? 0.45 : 0.0);
            bestShapeCost    = std::min(bestShapeCost, finalCost);
            ret.push_back({ sh, chosenKey, std::move(bestTable), bestFallback, finalCost });
            if (needGuard) {
                std::vector<int> gKey = { isBgIndex };
                gKey.insert(gKey.end(), chosenKey.begin(), chosenKey.end());
                auto guarded = buildKeyState(gKey);
                if (guarded && !guarded->bad && guarded->supported) {
                    auto [gTable, gFallback] = tableOf(d, *guarded, train.size(), nullptr);
                    bestShapeCost            = std::min(bestShapeCost, cost - 0.15);
                    ret.push_back({ sh, gKey, std::move(gTable), gFallback, cost - 0.15 });
                }
            }
        };
        State root;
        root.ids.assign(d.out.size(), 0);
        auto start = extend(d, root, -1, train.size());
        if (!start) {
            continue;
        }
        if (!start->bad && start->supported) {
            record(start->key);
            continue;
        }
        std::vector<State> beam { *start };
        std::set<std::vector<int>> expanded;
        size_t beamLimit = d.out.size() > 1500 ? 10 : (d.out.size() > 800 ? 14 : kBeam);
        for (size_t depth = 0; depth < kMaxKey && !beam.empty(); ++depth) {
            std::vector<State> next;
            for (const State& s : beam) {
                for (size_t f = 0; f < fs.size(); ++f) {
                    if (!useful[f] || std::find(s.key.begin(), s.key.end(), static_cast<int>(f)) != s.key.end()) {
                        continue;
                    }
                    std::vector<int> sorted = s.key;
                    sorted.push_back(static_cast<int>(f));
                    std::sort(sorted.begin(), sorted.end());
                    if (!expanded.insert(sorted).second) {
                        continue;
                    }
                    auto child = extend(d, s, static_cast<int>(f), train.size());
                    if (!child || child->cells == s.cells) {
                        continue;
                    }
                    if (!child->bad) {
                        record(child->key);
                    } else {
                        next.push_back(std::move(*child));
                    }
                }
            }
            if (depth + 1 == kMaxKey || bestShapeCost <= 3.2 || (depth >= 1 && bestShapeCost <= 5.5)) {
                break;
            }
            std::sort(next.begin(), next.end(), [](const State& a, const State& b) {
                return a.bad != b.bad ? a.bad < b.bad : a.effectiveRows < b.effectiveRows;
            });
            if (next.size() > beamLimit) {
                next.resize(beamLimit);
            }
            beam = std::move(next);
        }
    }
    std::stable_sort(ret.begin(), ret.end(), [](auto& a, auto& b) { return a.cost < b.cost; });
    return ret;
}

std::vector<Program> proposePartial(const Pairs& train, int limit)
{
    std::vector<Program> ret;
    if (train.empty() || limit <= 0) {
        return ret;
    }
    for (const auto& [in, out] : train) {
        if (H(in) != H(out) || W(in) != W(out) || H(in) > 30 || W(in) > 30) {
            return ret;
        }
    }
    Shape sh { Frame::same };
    Data d;
    for (size_t p = 0; p < train.size(); ++p) {
        if (!sample(sh, train[p].first, &train[p].second, static_cast<int>(p), d)) {
            return ret;
        }
    }
    size_t n = d.out.size();
    int totalDiff = 0;
    std::vector<int> pairDiff(train.size(), 0);
    for (size_t i = 0; i < n; ++i) {
        if (d.values[0][i] != d.out[i]) {
            ++totalDiff;
            ++pairDiff[d.pair[i]];
        }
    }
    if (totalDiff == 0) {
        return ret;
    }
    auto& fs = featuresOf(Frame::same);
    int isBgIndex = -1;
    for (size_t f = 0; f < fs.size(); ++f) {
        if (fs[f].name == "isBackground") {
            isBgIndex = static_cast<int>(f);
            break;
        }
    }
    struct Scored
    {
        double score;
        Program prog;
        std::vector<uint64_t> sig;
    };
    std::vector<Scored> cands;
    std::set<std::vector<uint64_t>> seenSig;

    auto tryKey = [&](const std::vector<int>& key) {
        std::map<int, CellInfo> cells;
        std::map<int, int> changedCnt;
        std::map<int, uint32_t> changedPairs;
        for (size_t i = 0; i < n; ++i) {
            int k = encode(key, d.values, i);
            auto& c = cells[k];
            c.copies &= d.copies[i];
            c.constant = (c.constant == -1 || c.constant == d.out[i]) ? d.out[i] : -2;
            c.pairs |= uint32_t(1) << std::min(d.pair[i], 31);
            ++c.count;
            if (d.values[0][i] != d.out[i]) {
                ++changedCnt[k];
                changedPairs[k] |= uint32_t(1) << std::min(d.pair[i], 31);
            }
        }
        std::map<int, int> tbl;
        for (const auto& [k, c] : cells) {
            int act = chooseAction(c);
            if (act < 0 || act == kCopy) {
                continue;
            }
            if (changedCnt[k] == 0) {
                continue;
            }
            if (train.size() >= 2 && std::popcount(changedPairs[k]) < 2) {
                continue;
            }
            tbl[k] = act;
        }
        if (tbl.empty() || tbl.size() > 8) {
            return;
        }
        std::vector<int> fixedPair(train.size(), 0);
        int totalFixed = 0;
        std::vector<uint64_t> sig((n + 63) / 64, 0);
        for (size_t i = 0; i < n; ++i) {
            int k = encode(key, d.values, i);
            auto it = tbl.find(k);
            if (it == tbl.end()) {
                continue;
            }
            int act = it->second;
            int pred = act >= kCopy ? d.values[act - kCopy][i] : act;
            if (pred != d.out[i]) {
                return;
            }
            if (d.values[0][i] != d.out[i]) {
                ++fixedPair[d.pair[i]];
                ++totalFixed;
                sig[i >> 6] |= uint64_t(1) << (i & 63);
            }
        }
        if (totalFixed < std::max(1, totalDiff / 10) || totalFixed >= totalDiff) {
            return;
        }
        for (size_t p = 0; p < train.size(); ++p) {
            if (pairDiff[p] > 0 && fixedPair[p] == 0) {
                return;
            }
        }
        if (!seenSig.insert(sig).second) {
            return;
        }
        double cost = 0.85 + 0.35 * static_cast<double>(key.size()) + 0.15 * static_cast<double>(tbl.size());
        for (int f : key) {
            cost += 0.25 * costOf(fs[f]);
        }
        double score = -static_cast<double>(totalFixed) / static_cast<double>(totalDiff) + 0.04 * cost;
        cands.push_back({ score, Program { sh, key, std::move(tbl), kCopy, cost }, std::move(sig) });
    };

    for (size_t f = 0; f < fs.size(); ++f) {
        if (rawCoordPenalty(Frame::same, fs[f].name) > 0.0) {
            continue;
        }
        int fi = static_cast<int>(f);
        if (fi != isBgIndex) {
            tryKey({ fi });
            if (isBgIndex >= 0) {
                tryKey({ isBgIndex, fi });
            }
        }
    }

    std::stable_sort(cands.begin(), cands.end(), [](const Scored& a, const Scored& b) { return a.score < b.score; });
    for (int i = 0; i < static_cast<int>(cands.size()) && i < limit; ++i) {
        ret.push_back(std::move(cands[i].prog));
    }
    return ret;
}

std::optional<Grid> predict(const Program& p, const Grid& in, const std::function<std::optional<int>(int)>& lookup, bool allowFallback, bool* usedFallback)
{
    Data d;
    if (!sample(p.shape, in, nullptr, 0, d)) {
        return {};
    }
    View v(in);
    auto l = layout(p.shape, v);
    Grid out(l->oh, std::vector<int>(l->ow, 0));
    if (usedFallback) {
        *usedFallback = false;
    }
    for (int i = 0; i < l->oh * l->ow; ++i) {
        int fullKey = encode(p.key, d.values, i);
        auto code   = lookup(fullKey);
        if (!code && !p.key.empty()) {
            code = lookup((fullKey / kBase) * kBase + kWild);
        }
        if (!code) {
            if (!allowFallback || p.fallback < 0) {
                return {};
            }
            code = p.fallback;
            if (usedFallback) {
                *usedFallback = true;
            }
        }
        int color = *code >= kCopy ? d.values[*code - kCopy][i] : *code;
        if (color < 0 || color > 9) {
            return {};
        }
        out[i / l->ow][i % l->ow] = color;
    }
    return out;
}

std::vector<std::string> featureNames(const Program& p)
{
    auto& fs = featuresOf(p.shape.frame);
    std::vector<std::string> names;
    for (int f : p.key) {
        names.push_back(fs[f].name);
    }
    for (auto& [k, v] : p.table) {
        if (v > kCopy) {
            names.push_back(fs[v - kCopy].name);
        }
    }
    return names;
}

std::string text(const Program& p)
{
    auto& fs             = featuresOf(p.shape.frame);
    const char* frames[] = { "same size", "scaled", "scaled by color count", "fixed size", "one pixel per cell", "downscaled", "blocks" };
    std::string s        = std::string("for each output pixel (") + frames[static_cast<int>(p.shape.frame)] + "): color := table[";
    for (size_t i = 0; i < p.key.size(); ++i) {
        s += (i ? ", " : "") + fs[p.key[i]].name;
    }
    s += "] {";
    for (auto& [k, v] : p.table) {
        std::string ks = (!p.key.empty() && (k % kBase) == kWild) ? (std::to_string(k / kBase) + ":*") : std::to_string(k);
        s += " " + ks + ":" + (v >= kCopy ? fs[v - kCopy].name : std::to_string(v));
    }
    return s + " }";
}

} // namespace features
} // namespace cli
} // namespace infocell
