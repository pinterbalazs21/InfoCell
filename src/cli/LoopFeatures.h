#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace infocell {
namespace cli {
namespace features {

using Grid  = std::vector<std::vector<int>>;
using Pairs = std::vector<std::pair<Grid, Grid>>;

struct Palette
{
    explicit Palette(const Grid& input);
    std::optional<Grid> encode(Grid grid) const;
    std::optional<Grid> decode(Grid grid) const;

private:
    std::array<int, 10> rank;
    std::array<int, 10> color;
};

std::optional<Pairs> byFrequency(const Pairs& train);

enum class Frame
{
    same,
    scale,
    colorScale,
    fixed,
    cells,
    downscale,
    blocks
};

struct Shape
{
    Frame frame = Frame::same;
    int kx      = 1;
    int ky      = 1;
    int fw      = 0;
    int fh      = 0;
    int sep     = 0;
};

struct Program
{
    Shape shape;
    std::vector<int> key;
    std::map<int, int> table;
    int fallback = -1;
    double cost  = 0;
};

struct Crop
{
    int kind      = 0;
    bool inner    = false;
    int property  = 0;
    int pick      = 0;
    int value     = 0;
    int transform = 0;
    double cost   = 0;
};

constexpr int kCopy = 100;

std::vector<Crop> solveCrops(const Pairs& train);
std::optional<Grid> predict(const Crop& c, const Grid& in);
std::string text(const Crop& c);

std::vector<Program> solve(const Pairs& train);
std::vector<Program> proposePartial(const Pairs& train, int limit = 6);
std::optional<Grid> predict(const Program& p, const Grid& in, const std::function<std::optional<int>(int)>& lookup, bool allowFallback, bool* usedFallback = nullptr);
std::string text(const Program& p);
std::vector<std::string> featureNames(const Program& p);

std::map<std::string, int>& library();

} // namespace features
} // namespace cli
} // namespace infocell
