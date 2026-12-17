#pragma once

#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace infocell {
namespace cells {
class World;
}
namespace arc {

nlohmann::json deriveNotions(cells::World& w, const std::string& trainingDir, const std::vector<std::string>& taskIds);

} // namespace arc
} // namespace infocell
