/// The file with the 3D models: complete, within the budget of a phone, and refused when damaged.
#include "../../src/view/models.hpp"
#include "check.hpp"
#include <cstring>
#include <fstream>
#include <iterator>
#include <random>
#include <string>

using namespace miles::view;

namespace {

std::vector<uint8_t> shipped() {
    const std::string here = __FILE__;
    std::ifstream in(here.substr(0, here.find_last_of("/\\") + 1) + "../../../android/app/src/main/assets/view/models.bin", std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

void content(const std::vector<uint8_t>& data) {
    CHECK(data.size() > 100000 && data.size() < 4u << 20);
    ModelFile file;
    CHECK(readModels(data, file));
    // Budget near / far in triangles; the own car is seen from close by.
    const size_t most[kModelCount][2] = {{25000, 7000}, {14000, 4000}, {14000, 4000}, {14000, 4000}, {14000, 4000}, {14000, 4000}, {14000, 4000}, {14000, 4000}};
    for (int m = 0; m < kModelCount; ++m) {
        const Model& model = file.models[m];
        CHECK(!model.bones.empty() && model.bones.size() <= kMaxBones);
        CHECK(model.size.x > 0.4f && model.size.x < 13 && model.size.y > 1 && model.size.y < 4 && model.size.z > 0.4f && model.size.z < 2.7f);
        for (int l = 0; l < 2; ++l) {
            const Lod& lod = model.lods[l];
            CHECK(lod.indices.size() / 3 > 200 && lod.indices.size() / 3 < most[m][l]);
            V3 low{99, 99, 99}, high{-99, -99, -99};
            for (const Vertex& v : lod.vertices) {
                const V3 p{v.pos[0] * kPositionUnit, v.pos[1] * kPositionUnit, v.pos[2] * kPositionUnit};
                low  = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
                high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
            }
            NEAR(low.y, 0, 0.03);                                          // stands on the ground, not in it
            NEAR(high.y, model.size.y, 0.06);
            CHECK(std::fabs(low.x + high.x) < 0.25f);                      // the middle is above the origin
        }
        CHECK(model.lods[1].indices.size() < model.lods[0].indices.size());
        // The shadow is dark in the middle and gone at the border, so no edge can be seen.
        const auto shade = [&](int x, int y) { return model.shadow[static_cast<size_t>(y * kShadowWidth + x)]; };
        int border = 0;
        for (int x = 0; x < kShadowWidth; ++x) border = std::max<int>(border, std::max(shade(x, 0), shade(x, kShadowLength - 1)));
        for (int y = 0; y < kShadowLength; ++y) border = std::max<int>(border, std::max(shade(0, y), shade(kShadowWidth - 1, y)));
        CHECK(border <= 2);
        CHECK(shade(kShadowWidth / 2, kShadowLength / 2) > 30);
    }
    CHECK(writeModels(file) == data);
}

void damaged(const std::vector<uint8_t>& data) {
    ModelFile file;
    CHECK(!readModels({}, file));
    CHECK(!readModels({1, 2, 3}, file));
    bool refused = true;
    for (size_t n = 0; n < data.size(); n += 1 + data.size() / 397) refused = refused && !readModels({data.begin(), data.begin() + static_cast<std::ptrdiff_t>(n)}, file);
    CHECK(refused);
    std::vector<uint8_t> longer = data;
    longer.push_back(0);
    CHECK(!readModels(longer, file));

    // Whatever is accepted has indices inside its vertices and bones that exist.
    std::mt19937 random(3);
    bool safe = true;
    for (int round = 0; round < 60; ++round) {
        std::vector<uint8_t> d = data;
        const size_t reach = round % 2 ? d.size() : 4000;                  // sizes stand near the beginning
        for (int k = 0; k < 6; ++k) d[random() % reach] = static_cast<uint8_t>(random());
        ModelFile f;
        if (!readModels(d, f)) continue;
        for (const Model& m : f.models) for (const Lod& l : m.lods) {
            for (const uint16_t i : l.indices) safe = safe && i < l.vertices.size();
            for (const Vertex& v : l.vertices) safe = safe && v.bone < m.bones.size();
        }
    }
    CHECK(safe);
}

} // namespace

int main() {
    const std::vector<uint8_t> data = shipped();
    content(data);
    if (!data.empty()) damaged(data);
    return REPORT();
}
