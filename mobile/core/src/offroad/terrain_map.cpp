// Placeholder: lets everything link until the real files are there. Replace it completely.
#include "offroad/terrain_fit.hpp"
namespace miles {
namespace offroad { bool fitDepth(const GroundLook&, const SlamView&, const std::array<float, 2>&, FittedDepth&) { return false; } }
struct TerrainMap::Impl {};
TerrainMap::TerrainMap() : impl_(new Impl) {}
TerrainMap::~TerrainMap() = default;
bool TerrainMap::add(const GroundLook&, const SlamView&) { return false; }
void TerrainMap::add(const SlamView&) {}
void TerrainMap::drove(const SlamPose&, float, float) {}
void TerrainMap::clear() {}
std::shared_ptr<const TerrainSheet> TerrainMap::sheet() const { return nullptr; }
TerrainView terrainAhead(const TerrainSheet&, const SlamPose&, float, float) { return {}; }
} // namespace miles
