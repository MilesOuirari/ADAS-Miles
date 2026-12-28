#include "posts.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace world {
namespace {

constexpr int kWidestMast = 4;             ///< Columns; what is wider is an arm across, a gantry or a mislabelled patch
constexpr int kLeastRows  = 3;
constexpr int kLower      = 6;             ///< Rows from its foot that tell where it stands; a bent arm would pull the middle aside
constexpr int kHole       = 2;             ///< Thin masts have holes of this many rows

/// Connected cells of one kind: a plate or the head of a lamp.
struct Patch {
    int   left = 1 << 20, right = -1, top = 1 << 20, bottom = -1, cells = 0;
    float columns = 0;
    bool  plate = false;                   ///< Else the head of a lamp
    bool  used = false;                    ///< Belongs to a mast
    float middle() const { return columns / static_cast<float>(cells); }
};

/// The label field while things are taken out of it.
struct Field {
    explicit Field(const SceneLook& l) : look(l), w(l.columns), h(l.rows), owner(l.surface.size(), -1) {}

    Surface at(int r, int c) const { return static_cast<Surface>(look.surface[index(r, c)]); }
    size_t index(int r, int c) const { return static_cast<size_t>(r * w + c); }

    void patches() {
        std::vector<int> open;
        for (int start = 0; start < w * h; ++start) {
            const Surface kind = static_cast<Surface>(look.surface[static_cast<size_t>(start)]);
            if (owner[static_cast<size_t>(start)] >= 0 || (kind != Surface::SIGN && kind != Surface::LAMP)) continue;
            Patch p;
            p.plate = kind == Surface::SIGN;
            const int id = static_cast<int>(found.size());
            owner[static_cast<size_t>(start)] = id;
            open.assign(1, start);
            while (!open.empty()) {
                const int r = open.back() / w, c = open.back() % w;
                open.pop_back();
                p.left = std::min(p.left, c); p.right = std::max(p.right, c); p.top = std::min(p.top, r); p.bottom = std::max(p.bottom, r);
                p.columns += static_cast<float>(c);
                ++p.cells;
                for (int rr = std::max(0, r - 1); rr <= std::min(h - 1, r + 1); ++rr) for (int cc = std::max(0, c - 1); cc <= std::min(w - 1, c + 1); ++cc)
                    if (owner[index(rr, cc)] < 0 && at(rr, cc) == kind) { owner[index(rr, cc)] = id; open.push_back(rr * w + cc); }
            }
            found.push_back(p);
        }
    }

    /// Cells of a mast in row r that go on from column c: false if there are none.
    bool run(int r, int c, int& left, int& right) const {
        for (int at_c : {c, c - 1, c + 1}) {
            if (at_c < 0 || at_c >= w || at(r, at_c) != Surface::POLE) continue;
            left = right = at_c;
            while (left > 0 && at(r, left - 1) == Surface::POLE) --left;
            while (right + 1 < w && at(r, right + 1) == Surface::POLE) ++right;
            return true;
        }
        return false;
    }

    const SceneLook& look;
    const int w, h;
    std::vector<int>   owner;              ///< Of every cell: its patch
    std::vector<Patch> found;
};

} // namespace

std::vector<Upright> findUprights(const SceneLook& look) {
    std::vector<Upright> out;
    Field f(look);
    f.patches();
    std::vector<char> done(look.surface.size());
    const auto carries = [](Upright& u, Patch& p) {
        p.used = true;
        u.top = std::min(u.top, static_cast<float>(p.top) - 0.5f);
        if (!p.plate) { u.lamp = true; return; }
        u.plate_top = u.plate ? std::min(u.plate_top, static_cast<float>(p.top) - 0.5f) : static_cast<float>(p.top) - 0.5f;
        u.plate_bottom = u.plate ? std::max(u.plate_bottom, static_cast<float>(p.bottom) + 0.5f) : static_cast<float>(p.bottom) + 0.5f;
        u.plate_width = std::max(u.plate ? u.plate_width : 0, static_cast<float>(p.right - p.left + 1));
        u.plate = p.cells >= 2;
    };
    // Every mast is followed upwards from its foot, so that others and plates behind it stay apart.
    for (int r0 = f.h - 1; r0 >= 0; --r0) for (int c0 = 0; c0 < f.w; ++c0) {
        if (done[f.index(r0, c0)] || f.at(r0, c0) != Surface::POLE) continue;
        Upright u;
        u.top = static_cast<float>(f.h);
        float  middle = 0, low = 0, weight = 0;
        int    rows = 0, last = r0, foot = c0;
        bool   second = false;
        for (int r = r0, c = c0; r >= 0 && last - r <= kHole; --r) {
            int left, right;
            if (f.run(r, c, left, right)) {
                bool fresh = false;
                for (int k = left; k <= right; ++k) { fresh = fresh || !done[f.index(r, k)]; done[f.index(r, k)] = 1; }
                if (!fresh) break;
                if (right - left >= kWidestMast) {
                    if (rows == 0) break;
                    // An arm: the lamps at it belong to the mast, plates above the road are things of their own.
                    for (int k = std::max(0, left - 1); k <= std::min(f.w - 1, right + 1); ++k) for (int rr = std::max(0, r - 1); rr <= std::min(f.h - 1, r + 1); ++rr) {
                        const int id = f.owner[f.index(rr, k)];
                        if (id >= 0 && f.at(rr, k) == Surface::LAMP) carries(u, f.found[static_cast<size_t>(id)]);
                    }
                } else {
                    middle = static_cast<float>(left + right) / 2;
                    c = static_cast<int>(std::lround(middle));
                    if (r0 - r < kLower) {
                        const float score = static_cast<float>(look.score[f.index(r, c)]) + 1;
                        low += score * middle;
                        weight += score;
                    }
                    if (rows == 0) foot = c;
                }
                ++rows;
                last = r;
            } else if (const int id = f.owner[f.index(r, c)]; id >= 0) {
                Patch& p = f.found[static_cast<size_t>(id)];
                if (rows == 0 || (p.used && !p.plate)) break;
                if (p.used) { second = true; break; }             // large plates stand on two masts
                carries(u, p);
                last = p.top;                                     // the mast may go on above it
                r = p.top;
            }
        }
        if (second || (rows < kLeastRows && !(rows > 0 && u.plate))) continue;
        u.mast = rows >= kLeastRows;
        u.column = low / weight;
        u.top = std::min(u.top, static_cast<float>(last) - 0.5f);
        u.cut = u.top < 0;
        u.low = static_cast<float>(r0);
        if (r0 + 1 < f.h) {
            // Something may cover its foot; only ground right below it proves that this is the foot.
            const Surface below = f.at(r0 + 1, foot);
            if (below <= Surface::GREEN) u.foot = static_cast<float>(r0) + 0.5f;
            u.beside = below == Surface::SIDEWALK || below == Surface::GREEN;
        }
        out.push_back(u);
    }
    for (Patch& p : f.found) {
        if (p.used || (p.plate && p.cells < 2)) continue;
        Upright u;
        u.top = static_cast<float>(f.h);
        carries(u, p);
        u.column = p.middle();
        u.cut = p.top == 0;
        u.low = static_cast<float>(p.bottom);
        out.push_back(u);
    }
    return out;
}

} // namespace world
} // namespace miles
