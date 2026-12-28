#include "check.hpp"
#include "miles/packet.hpp"
#include "miles/picture.hpp"
#include <cstring>

using namespace miles;

namespace {
/// Upright test scene: bright top left corner, red right half.
struct Buffer {
    int w, h, step;
    std::vector<uint8_t> y, uv;
    Picture p;
};

Buffer make(int up_w, int up_h, int rotation, bool interleaved) {
    Buffer b;
    const bool turned = rotation == 90 || rotation == 270;
    b.w = turned ? up_h : up_w;
    b.h = turned ? up_w : up_h;
    b.step = interleaved ? 2 : 1;
    const int ys = b.w + 13, cw = b.w / 2, ch = b.h / 2, us = cw * b.step + 7;
    b.y.assign(static_cast<size_t>(ys * b.h), 0);
    b.uv.assign(static_cast<size_t>(us * ch * 2 + 8), 128);
    uint8_t* u = b.uv.data();
    uint8_t* v = interleaved ? u + 1 : u + us * ch;
    for (int j = 0; j < b.h; ++j) for (int i = 0; i < b.w; ++i) {
        int ux = i, uy = j;                       // buffer -> upright
        if (rotation == 90)  { ux = b.h - 1 - j; uy = i; }
        if (rotation == 180) { ux = b.w - 1 - i; uy = b.h - 1 - j; }
        if (rotation == 270) { ux = j; uy = b.w - 1 - i; }
        b.y[static_cast<size_t>(j * ys + i)] = (ux < up_w / 4 && uy < up_h / 4) ? 250 : 80;
        const int c = (j / 2) * us + (i / 2) * b.step;
        if (ux >= up_w / 2) { u[c] = 100; v[c] = 220; }
    }
    b.p.t = 5;
    b.p.cam = {up_w, up_h, 500, 500, up_w / 2.0f - 0.5f, up_h / 2.0f - 0.5f};
    b.p.rotation = rotation;
    b.p.width = b.w; b.p.height = b.h;
    b.p.y_stride = ys; b.p.uv_stride = us; b.p.uv_step = b.step;
    return b;
}
} // namespace

int main() {
    for (int rotation : {0, 90, 180, 270}) for (bool nv : {false, true}) for (int side : {640, 200}) {
        Buffer b = make(320, 180, rotation, nv);
        b.p.y = b.y.data(); b.p.u = b.uv.data();
        b.p.v = nv ? b.p.u + 1 : b.p.u + b.p.uv_stride * (b.h / 2);
        Image o;
        CHECK(convert(b.p, side, o));
        const int k = side == 640 ? 1 : 2;
        CHECK(o.width() == 320 / k && o.height() == 180 / k);
        Image plain;
        CHECK(convert(b.p, side, plain, false) && plain.rgb.empty() && plain.gray == o.gray);
        auto g = [&](int x, int y) { return o.gray[static_cast<size_t>(y * o.width() + x)]; };
        auto c = [&](int x, int y, int n) { return o.rgb[static_cast<size_t>((y * o.width() + x) * 3 + n)]; };
        CHECK(g(5, 5) == 250);                               // corner is top left in every rotation
        CHECK(g(o.width() - 5, 5) == 80 && g(5, o.height() - 5) == 80 && g(o.width() - 5, o.height() - 5) == 80);
        CHECK(c(o.width() - 5, 50, 0) > 190 && c(o.width() - 5, 50, 1) < 60);   // red half
        CHECK(c(5, o.height() - 5, 0) == 80 && c(5, o.height() - 5, 2) == 80);  // neutral half
        NEAR(o.cam.fx, 500.0 / k, 1e-3);
        NEAR(o.cam.cx, o.width() / 2.0 - 0.5, 1e-3);
    }
    Picture bad;
    Image o;
    CHECK(!convert(bad, 640, o));

    LiveState s;
    s.tracks.resize(30);
    for (size_t i = 0; i < 30; ++i) { s.tracks[i].id = static_cast<uint32_t>(i + 1); s.tracks[i].x = static_cast<float>(i); }
    s.lead_id = 3;
    std::vector<double> out(static_cast<size_t>(kPacketSize) + 1, 77.0);
    Overlay over;
    over.bodies.resize(30);
    for (Overlay::Body& b : over.bodies) { b.solid = b.sure = true; b.corners[7] = {0.3f, 0.4f}; b.arrow[1] = {0.5f, 0.6f}; }
    over.bodies[1].solid = false;
    over.lights.resize(20);
    over.lights[7] = {{0.1f, 0.2f, 0.3f, 0.4f}, LightColour::GREEN, true, false};
    over.left.resize(99);
    over.right.resize(5);
    over.right[4] = {{0.7f, 0.8f}, 0.9f, true};
    s.tracks[0].heading = 1;
    s.tracks[2].heading = 2;
    s.tracks[2].heading_sigma = 0.1f;
    pack(s, over, 100, 100, out.data());
    CHECK(out[static_cast<size_t>(kPacketSize)] == 77.0);    // stays inside its memory
    CHECK(out[PK_TRACK_COUNT] == kPacketTracks);
    CHECK(out[PK_LEAD_DISTANCE] == 2);
    const auto field = [&](int track, int f) { return out[static_cast<size_t>(PK_HEAD_SIZE + track * TF_SIZE + f)]; };
    CHECK(std::isnan(field(0, TF_HEADING)) && field(2, TF_HEADING) == 2 && field(23, TF_SURE) == 1);
    NEAR(field(23, TF_CORNERS + 14), 0.3, 1e-6);
    NEAR(field(23, TF_ARROW + 3), 0.6, 1e-6);
    CHECK(std::isnan(field(1, TF_CORNERS)) && std::isnan(field(1, TF_ARROW + 3)));
    CHECK(out[PK_LIGHT_COUNT] == kPacketLights && out[PK_LEFT_COUNT] == kPacketEdge && out[PK_RIGHT_COUNT] == 5);
    const double* light = out.data() + kPacketLightsAt + 7 * LF_SIZE;
    CHECK(light[LF_COLOUR] == static_cast<double>(LightColour::GREEN) && light[LF_OURS] == 1 && light[LF_SURE] == 0);
    NEAR(light[LF_Y1], 0.4, 1e-6);
    const double* edge = out.data() + kPacketEdgesAt + (kPacketEdge + 4) * EF_SIZE;
    CHECK(edge[EF_OPEN] == 1);
    NEAR(edge[EF_V], 0.8, 1e-6);
    CHECK(std::isnan(out[PK_SPEED]) && std::isnan(out[PK_HEADWAY]) && std::isnan(out[PK_LEAD_TTC]));
    return REPORT();
}
