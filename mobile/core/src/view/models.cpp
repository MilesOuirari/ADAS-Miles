#include "models.hpp"

#include <cstring>

namespace miles::view {
namespace {

constexpr uint32_t kMagic = 0x314D564Du;          // "MVM1"
constexpr size_t   kShadowBytes = static_cast<size_t>(kShadowWidth) * kShadowLength;

class Reader {
public:
    explicit Reader(const std::vector<uint8_t>& d) : data_(d) {}
    bool bytes(void* to, size_t n) {
        if (n > data_.size() - at_) return false;
        if (n) std::memcpy(to, data_.data() + at_, n);
        at_ += n;
        return true;
    }
    template <class T> bool value(T& v) { return bytes(&v, sizeof(T)); }
    template <class T> bool list(std::vector<T>& v, uint32_t count) {
        if (count > (data_.size() - at_) / sizeof(T)) return false;
        v.resize(count);
        return bytes(v.data(), count * sizeof(T));
    }
    bool finished() const { return at_ == data_.size(); }
private:
    const std::vector<uint8_t>& data_;
    size_t at_ = 0;
};

bool sane(const Model& m) {
    for (const float v : {m.size.x, m.size.y, m.size.z}) if (!(v > 0.1f && v < 30.0f)) return false;
    for (size_t i = 0; i < m.bones.size(); ++i) {
        const Bone& b = m.bones[i];
        if (b.joint > Joint::CRANK || (i > 0 && b.parent >= i)) return false;
        for (const float v : {b.pivot.x, b.pivot.y, b.pivot.z, b.radius}) if (!std::isfinite(v)) return false;
        if (b.joint == Joint::WHEEL || b.joint == Joint::STEERED_WHEEL) if (!(b.radius > 0.05f)) return false;
    }
    for (const Lod& l : m.lods) {
        if (l.indices.size() % 3 || l.vertices.size() > 65536) return false;
        for (const uint16_t i : l.indices) if (i >= l.vertices.size()) return false;
        for (const Vertex& v : l.vertices)
            if (v.bone >= m.bones.size() || v.material > static_cast<uint8_t>(Material::SOFT)) return false;
    }
    return true;
}

} // namespace

bool readModels(const std::vector<uint8_t>& data, ModelFile& out) {
    Reader r(data);
    uint32_t magic = 0, count = 0;
    if (!r.value(magic) || !r.value(count) || magic != kMagic || count != kModelCount) return false;
    for (Model& m : out.models) {
        uint32_t bones = 0;
        if (!r.value(m.size) || !r.value(bones) || bones < 1 || bones > kMaxBones || !r.list(m.bones, bones)) return false;
        for (Lod& l : m.lods) {
            uint32_t vertices = 0, indices = 0;
            if (!r.value(vertices) || !r.value(indices) || !r.list(l.vertices, vertices) || !r.list(l.indices, indices)) return false;
        }
        if (!r.list(m.shadow, kShadowBytes) || !sane(m)) return false;
    }
    return r.finished();
}

std::vector<uint8_t> writeModels(const ModelFile& file) {
    std::vector<uint8_t> out;
    const auto put = [&out](const void* p, size_t n) {
        const auto* b = static_cast<const uint8_t*>(p);
        out.insert(out.end(), b, b + n);
    };
    const auto number = [&put](size_t v) { const auto n = static_cast<uint32_t>(v); put(&n, sizeof n); };
    number(kMagic);
    number(kModelCount);
    for (const Model& m : file.models) {
        put(&m.size, sizeof m.size);
        number(m.bones.size());
        put(m.bones.data(), m.bones.size() * sizeof(Bone));
        for (const Lod& l : m.lods) {
            number(l.vertices.size());
            number(l.indices.size());
            put(l.vertices.data(), l.vertices.size() * sizeof(Vertex));
            put(l.indices.data(), l.indices.size() * sizeof(uint16_t));
        }
        put(m.shadow.data(), m.shadow.size());
    }
    return out;
}

} // namespace miles::view
