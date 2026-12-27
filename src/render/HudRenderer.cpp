#include "render/HudRenderer.hpp"
#include "hud/Canvas.hpp"
#include "hud/Motion.hpp"

#include <cmath>
#include <string>

namespace adas::render {

using namespace hud;

namespace {

// ─── Palette ───────────────────────────────────────────────────────────────

constexpr Color kInk    = rgb(0x0A0E14);          ///< Backing of all text
constexpr Color kWhite  = rgb(0xFFFFFF);
constexpr Color kQuiet  = rgb(0xC4CCD6);          ///< Secondary text
constexpr Color kBlue   = rgb(0x2F7BFF);          ///< The car's intention
constexpr Color kAmber  = rgb(0xFFB020);          ///< Caution
constexpr Color kRed    = rgb(0xFF3B30);          ///< Emergency
constexpr Color kAlarm  = rgb(0xB5140C);          ///< Emergency backing: white text on it has 6.6:1
constexpr Color kGrey   = rgb(0x59626E);          ///< Inactive
constexpr Color kSign   = rgb(0xD21F1B);          ///< Ring of the speed-limit sign

constexpr float32 kPanelAlpha = 0.78f;            ///< White text keeps > 9:1 even over a white scene

// ─── Metrics, in reference pixels (1280 × 720) ─────────────────────────────

constexpr float32 kMargin      = 24.0f;           ///< Screen edge to panel
constexpr float32 kPadding     = 18.0f;           ///< Panel edge to content
constexpr float32 kCorner      = 18.0f;
constexpr float32 kWingHeight  = 122.0f;          ///< Speed and distance panels
constexpr float32 kSpeedWidth  = 284.0f;
constexpr float32 kLeadWidth   = 250.0f;
constexpr float32 kHintsWidth  = 192.0f;
constexpr float32 kHintsHeight = 132.0f;
constexpr float32 kStateGap    = 16.0f;           ///< State line to the panels beside it

constexpr float32 kTwoPi = 6.2831853f;

// ─── Behaviour ─────────────────────────────────────────────────────────────

constexpr float32 kSceneFade     = 0.5f;          ///< [s] fade from black after a scenario change
constexpr float32 kHintsVisible  = 8.0f;          ///< [s] from the start of the session
constexpr float32 kHintsFade     = 1.2f;          ///< [s]
constexpr float32 kPulseHz       = 1.2f;          ///< Emergency band; below the 2 Hz comfort limit
constexpr float32 kIndicatorHz   = 1.5f;          ///< Lane-change arrow, like a turn signal
constexpr float32 kOverLimitOn   = 5.0f;          ///< [km/h] above the limit
constexpr float32 kOverLimitOff  = 3.0f;
constexpr float32 kCloseGapOn    = 1.0f;          ///< [s] time gap considered too close
constexpr float32 kCloseGapOff   = 1.2f;
constexpr float32 kRollingSpeed  = 5.0f;          ///< [km/h] below this a time gap means nothing
constexpr float32 kGaugeSeconds  = 3.0f;          ///< Full scale of the gap gauge
constexpr float32 kGaugeMinRange = 20.0f;         ///< [m] full scale never shrinks below this

enum class Alert : uint8 { NONE, WARNING, EMERGENCY };

/// The alert is about the vehicle ahead (as opposed to a fault in the car itself).
boolean isCollisionAlert(AdasState s) {
    return s == AdasState::AEB_WARNING || s == AdasState::AEB_ACTIVE;
}

Alert alertOf(AdasState s) {
    switch (s) {
        case AdasState::AEB_WARNING: return Alert::WARNING;
        case AdasState::AEB_ACTIVE:
        case AdasState::SAFE_STOP:   return Alert::EMERGENCY;
        default:                     return Alert::NONE;
    }
}

Icon iconOf(AdasState s) {
    switch (s) {
        case AdasState::CRUISE:            return Icon::CRUISE;
        case AdasState::FOLLOWING:         return Icon::FOLLOW;
        case AdasState::STOPPING:          return Icon::STOP;
        case AdasState::LANE_CHANGE_LEFT:  return Icon::LANE_LEFT;
        case AdasState::LANE_CHANGE_RIGHT: return Icon::LANE_RIGHT;
        case AdasState::AEB_WARNING:
        case AdasState::AEB_ACTIVE:
        case AdasState::SAFE_STOP:         return Icon::WARNING;
        default:                           return Icon::WHEEL_OFF;
    }
}

/// Wording for a state that arrives without a headline.
const char* fallbackHeadline(AdasState s) {
    switch (s) {
        case AdasState::CRUISE:            return "Cruising";
        case AdasState::FOLLOWING:         return "Following";
        case AdasState::STOPPING:          return "Stopping";
        case AdasState::LANE_CHANGE_LEFT:  return "Changing lane left";
        case AdasState::LANE_CHANGE_RIGHT: return "Changing lane right";
        case AdasState::AEB_WARNING:       return "Collision warning";
        case AdasState::AEB_ACTIVE:        return "Emergency braking";
        case AdasState::SAFE_STOP:         return "Safe stop";
        default:                           return "Autopilot off";
    }
}

const char* leadLabel(ObjectClass c) {
    switch (c) {
        case ObjectClass::BUS:        return "Bus ahead";
        case ObjectClass::TRUCK:      return "Truck ahead";
        case ObjectClass::BIKE:       return "Motorcycle ahead";
        case ObjectClass::PEDESTRIAN: return "Pedestrian ahead";
        default:                      return "Car ahead";
    }
}

std::string seconds(int tenths) {
    return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + " s";
}

} // namespace

// ═══════════════════════════════════════════════════════════════════════════
//  Implementation
// ═══════════════════════════════════════════════════════════════════════════

struct HudRenderer::Impl {
    Canvas canvas;

    // ─── Layout [px] ───────────────────────────────────────────────────
    float32 u      = 1.0f;                        ///< One reference pixel (1280 × 720)
    float32 left   = 0.0f, right = 0.0f;          ///< Outer edges of the panels
    float32 top    = 0.0f, bottom = 0.0f;
    float32 center = 0.0f;
    float32 scenario_width = 0.0f;

    // ─── Animation ─────────────────────────────────────────────────────
    float32 session   = 0.0f;                     ///< [s] since the first image
    float32 run_age   = 0.0f;                     ///< [s] since this run started
    Alert   alert     = Alert::NONE;              ///< Current or, while fading out, last alert
    float32 alert_on  = 0.0f;                     ///< 1 the moment an alert starts, then fades
    float32 alert_age = 0.0f;                     ///< [s] for the pulse
    float32 band_on   = 0.0f;                     ///< Frame around the image, only while the car still rolls
    float32 banner    = 0.0f;                     ///< State line grown to banner size
    std::string headline;
    float32 headline_age = 0.0f;                  ///< [s]
    float32 panel_width  = 0.0f;                  ///< [px], 0 = not laid out yet
    boolean state_at_top = false;                 ///< Where the state line currently sits
    boolean state_in_own_row = false;             ///< Too long for the gap between the panels
    float32 state_on     = 1.0f;                  ///< Fades it out and in when it moves
    SteadyNumber speed, lead_speed;
    int          gap = 0;
    SteadyNumber time_tenths;                     ///< Time gap or, in a collision alert, TTC [0.1 s]
    Threshold    over_limit, close_gap;
    float32 speed_digits = 1.0f;                  ///< Eased digit count, places the unit
    float32 over = 0.0f, close = 0.0f;
    float32 lead_on = 0.0f;                       ///< Lead vehicle instruments faded in
    uint32  lead_id = 0;
    float32 gauge = 0.0f, gauge_second = 0.0f;    ///< Lead position and one second, as parts of the scale
    ObjectClass lead_class = ObjectClass::CAR;

    void layOut(const RenderFrame& f);
    void animate(const RenderFrame& f);
    void draw(const RenderFrame& f, const ProjectFn& project);

    void drawLeadTag(const RenderFrame& f, const ProjectFn& project);
    void drawAlertBand();
    void drawPanel(float32 x, float32 y, float32 w, float32 h);
    void drawSpeed(const RenderFrame& f);
    void drawState(const RenderFrame& f);
    void drawLead(const RenderFrame& f);
    void drawScenario(const RenderFrame& f);
    void drawHints();

    Color alertColor() const { return alert == Alert::WARNING ? kAmber : kRed; }
};

// ─── Layout ────────────────────────────────────────────────────────────────

void HudRenderer::Impl::layOut(const RenderFrame& f) {
    const float32 w = static_cast<float32>(f.width), h = static_cast<float32>(f.height);
    u = std::min(h / 720.0f, w / 960.0f);
    if (u < 1.0f) u = 0.4f + 0.6f * u;            // small windows: shrink the layout less than the text can bear

    // Beyond 21:9 the instruments stay within reach of the eye instead of the edge.
    const float32 usable = std::min(w, h * 2.4f);
    const float32 inset  = 0.5f * (w - usable);
    left   = inset + kMargin * u;
    right  = w - inset - kMargin * u;
    top    = kMargin * u;
    bottom = h - kMargin * u;
    center = 0.5f * w;
}

// ─── Animation ─────────────────────────────────────────────────────────────

void HudRenderer::Impl::animate(const RenderFrame& f) {
    const float32 dt   = std::clamp(f.dt, 0.0f, 0.1f);   // a long stall must not skip the transitions
    const boolean snap = f.new_run;
    session += dt;
    run_age  = snap ? 0.0f : run_age + dt;

    // Alerts appear at once and leave slowly.
    const Alert now = alertOf(f.hud.state);
    if (now != Alert::NONE) {
        if (now != alert || alert_on < 1.0f) alert_age = 0.0f;
        alert    = now;
        alert_on = 1.0f;
        ease(banner, 1.0f, dt, 0.03f);
    } else {
        ease(alert_on, 0.0f, dt, 0.22f);
        ease(banner, 0.0f, dt, 0.10f);
        if (alert_on < 0.01f || snap) { alert_on = 0.0f; alert = Alert::NONE; }
        if (snap) banner = 0.0f;
    }
    alert_age += dt;
    // The frame stands for braking right now. Once the car stands, the banner alone says why.
    if (now != Alert::NONE && f.ego.speed_kph > 1.0f) band_on = 1.0f;
    else if (snap)                                    band_on = 0.0f;
    else                                              ease(band_on, 0.0f, dt, 0.30f);

    const std::string text = f.hud.headline.empty() ? fallbackHeadline(f.hud.state) : f.hud.headline;
    if (text != headline) { headline = text; headline_age = 0.0f; }
    else                  { headline_age += dt; }

    // Below the ego car, except from above: there the car itself is at the lower edge.
    const boolean at_top = f.camera == CameraMode::BIRDS_EYE;
    if (snap || now != Alert::NONE) {
        state_at_top = at_top;
        state_on     = 1.0f;
    } else {
        ramp(state_on, at_top == state_at_top ? 1.0f : 0.0f, dt, 0.15f);
        if (state_on <= 0.0f) state_at_top = at_top;
    }

    speed.update(std::max(0.0f, f.ego.speed_kph), snap);
    const float32 digits = static_cast<float32>(std::to_string(speed.value()).size());
    if (snap || digits > speed_digits) speed_digits = digits;    // make room at once
    else ease(speed_digits, digits, dt, 0.05f);

    const boolean limited = f.ego.speed_limit > 0.0f;
    const boolean fast = over_limit.update(limited ? f.ego.speed_kph - f.ego.speed_limit : 0.0f,
                                           kOverLimitOn, kOverLimitOff, snap);
    ramp(over, fast ? 1.0f : 0.0f, dt, snap ? 0.0f : 0.2f);

    // Lead vehicle. Once it is gone the last values fade out within 0.15 s.
    if (f.hud.lead_id != 0) {
        const boolean fresh = f.hud.lead_id != lead_id || snap;
        const float32 v     = std::max(0.0f, f.ego.speed_kph) / 3.6f;
        const float32 range = std::max(kGaugeSeconds * v, kGaugeMinRange);
        lead_id = f.hud.lead_id;
        if (fresh) lead_class = ObjectClass::CAR;
        gap = f.hud.gap_metres;
        lead_speed.update(std::max(0.0f, f.hud.lead_speed_kph), fresh);
        time_tenths.update(isCollisionAlert(f.hud.state) ? 10.0f * std::clamp(f.hud.ttc, 0.0f, kNoTtc)
                                                         : static_cast<float32>(f.hud.gap_tenths), fresh);
        gauge        = std::clamp(f.hud.lead_gap / range, 0.0f, 1.0f);
        gauge_second = v / range;
        for (size_t i = 0; i < f.objects.count; ++i) {
            if (f.objects.objects[i].id == lead_id) lead_class = f.objects.objects[i].class_id;
        }
    }
    ramp(lead_on, f.hud.lead_id != 0 ? 1.0f : 0.0f, dt, snap ? 0.0f : 0.15f);

    const boolean rolling = f.ego.speed_kph > 2.0f * kRollingSpeed;
    const boolean tight   = close_gap.update(f.hud.lead_id != 0 && rolling ? f.hud.time_gap : kGaugeSeconds,
                                             kCloseGapOn, kCloseGapOff, snap);
    ramp(close, tight ? 1.0f : 0.0f, dt, snap ? 0.0f : 0.15f);
}

// ─── Drawing ───────────────────────────────────────────────────────────────

void HudRenderer::Impl::draw(const RenderFrame& f, const ProjectFn& project) {
    canvas.begin(f.width, f.height);

    drawLeadTag(f, project);

    // The scene change happens behind this; the instruments stay readable above it.
    const float32 black = 1.0f - smoothstep(0.0f, kSceneFade, run_age);
    canvas.rect(0.0f, 0.0f, canvas.width(), canvas.height(), rgb(0x000000, black));

    drawAlertBand();
    drawScenario(f);
    drawHints();
    drawSpeed(f);
    drawLead(f);
    drawState(f);

    canvas.end();
}

void HudRenderer::Impl::drawPanel(float32 x, float32 y, float32 w, float32 h) {
    canvas.rect(x, y, w, h, kInk.withAlpha(kPanelAlpha), kCorner * u);
}

/// A narrow frame: whoever has to brake has to see the road and the traffic.
void HudRenderer::Impl::drawAlertBand() {
    const float32 opacity = alert_on * band_on;
    if (opacity < 0.01f) return;
    const boolean emergency = alert == Alert::EMERGENCY;
    const float32 wave  = 0.5f + 0.5f * std::cos(kTwoPi * kPulseHz * alert_age);
    const float32 line  = emergency ? 0.65f + 0.35f * wave : 0.90f;
    const Color   color = alertColor();
    canvas.setOpacity(opacity);
    canvas.edgeBand((emergency ? 8.0f : 5.0f) * u, (emergency ? 55.0f : 35.0f) * u,
                    color.withAlpha(line), color.withAlpha(emergency ? 0.30f : 0.20f));
    canvas.setOpacity(1.0f);
}

// ─── Lower left: speed, limit, autopilot ───────────────────────────────────

void HudRenderer::Impl::drawSpeed(const RenderFrame& f) {
    const float32 y0 = bottom - kWingHeight * u;
    drawPanel(left, y0, kSpeedWidth * u, kWingHeight * u);
    const float32 x0 = left + kPadding * u, x1 = left + (kSpeedWidth - kPadding) * u;

    const float32 baseline = y0 + 72.0f * u;
    const TextStyle number{ Face::DISPLAY, 76.0f * u, mix(kWhite, kAmber, over), Align::LEFT, true };
    canvas.text(std::to_string(speed.value()), x0 - 4.0f * u, baseline, number);
    canvas.text("km/h", x0 + speed_digits * canvas.textWidth("0", number) + 6.0f * u, baseline,
                { Face::TEXT, 16.0f * u, kQuiet });

    const int limit = static_cast<int>(std::lround(f.ego.speed_limit));
    if (limit > 0) {
        const float32 r  = (22.0f + 2.5f * over) * u;
        const float32 cx = x1 - 22.0f * u, cy = y0 + 44.0f * u;
        canvas.disc(cx, cy, r + 4.5f * u, kAmber.withAlpha(over));
        canvas.disc(cx, cy, r, kWhite);
        canvas.ring(cx, cy, r * 0.845f, r * 0.21f, kSign);
        const float32 size = r * (limit >= 100 ? 0.76f : 0.98f);
        canvas.text(std::to_string(limit), cx, cy + 0.364f * size,
                    { Face::DISPLAY, size, rgb(0x101010), Align::CENTER });
    }

    const boolean on   = f.ego.autopilot_engaged && f.hud.state != AdasState::INACTIVE;
    const float32 y    = y0 + 103.0f * u;
    const float32 r    = 11.0f * u;
    canvas.disc(x0 + r, y - 5.0f * u, r, on ? kBlue : kGrey);
    canvas.icon(on ? Icon::WHEEL : Icon::WHEEL_OFF, x0 + r, y - 5.0f * u, 15.0f * u, kWhite);
    const float32 tx = x0 + 2.0f * r + 8.0f * u;
    const float32 tw = canvas.text(on ? "Autopilot" : "Autopilot off", tx, y, { Face::STRONG, 15.0f * u, kWhite });

    TextStyle note{ Face::TEXT, 15.0f * u, kQuiet, Align::RIGHT, true };
    if (over > 0.5f) {
        note.color = kAmber;
        canvas.text(std::to_string(std::max(0, speed.value() - limit)) + " km/h over", x1, y, note);
    } else if (on && f.hud.set_speed_kph > 0.0f) {
        note.align   = Align::LEFT;
        note.tabular = false;
        canvas.text("set " + std::to_string(std::lround(f.hud.set_speed_kph)) + " km/h", tx + tw + 8.0f * u, y, note);
    }
}

// ─── Lower centre: what the car is doing ───────────────────────────────────

void HudRenderer::Impl::drawState(const RenderFrame& f) {
    struct Size { float32 pad, icon, gap, head, sub, height, corner; };
    constexpr Size kLine   = { 13.0f, 36.0f, 12.0f, 20.0f, 14.5f, 62.0f, kCorner };
    constexpr Size kBanner = { 22.0f, 52.0f, 18.0f, 32.0f, 18.0f, 90.0f, 22.0f };
    const boolean emergency = alert == Alert::EMERGENCY;

    const auto widthFor = [&](const Size& z) {
        const float32 text = std::max(canvas.textWidth(headline, { Face::STRONG, z.head * u }),
                                      canvas.textWidth(f.hud.detail, { Face::TEXT, z.sub * u, {}, Align::LEFT, true }));
        return text + (2.0f * z.pad + z.icon + z.gap + 5.0f) * u;
    };
    // Centred on the road where possible, but never into the panels on either side: on narrow
    // screens it moves over first, then the banner grows less, then it gets a row of its own.
    float32 lo = left + (state_at_top ? scenario_width : kSpeedWidth * u) + kStateGap * u;
    float32 hi = right - ((state_at_top ? kHintsWidth : kLeadWidth) + kStateGap) * u;
    const float32 small = widthFor(kLine), large = widthFor(kBanner);
    state_in_own_row = small > hi - lo - (state_in_own_row ? 24.0f * u : 0.0f);
    if (state_in_own_row) { lo = left; hi = right; }
    const float32 limit = hi - lo;
    const float32 grow  = banner * std::clamp((limit - small) / std::max(1.0f, large - small), 0.0f, 1.0f);
    const auto at = [&](float32 Size::* m) { return (kLine.*m + (kBanner.*m - kLine.*m) * grow) * u; };
    const float32 pad  = at(&Size::pad), icon = at(&Size::icon), gutter = at(&Size::gap);
    const float32 room = std::max(60.0f * u, limit - 2.0f * pad - icon - gutter - 5.0f * u);

    TextStyle head{ Face::STRONG, at(&Size::head), kWhite };
    TextStyle sub{ Face::TEXT, at(&Size::sub), emergency ? mix(kQuiet, kWhite, alert_on) : kQuiet, Align::LEFT, true };
    if (alert == Alert::WARNING) head.color = mix(kWhite, kAmber, alert_on);
    head.size *= std::clamp(room / std::max(1.0f, canvas.textWidth(headline, head)), 0.8f, 1.0f);
    const std::string line1 = canvas.fit(headline, head, room);
    const std::string line2 = canvas.fit(f.hud.detail, sub, room);

    const float32 target = std::max(canvas.textWidth(line1, head), canvas.textWidth(line2, sub)) +
                           2.0f * pad + icon + gutter + 5.0f * u;
    if (panel_width <= 0.0f || f.new_run || alertOf(f.hud.state) != Alert::NONE) {
        panel_width = target;
    } else {
        ease(panel_width, target, std::clamp(f.dt, 0.0f, 0.1f), 0.05f);
        panel_width = std::max(panel_width, target - pad);      // the text never leaves the panel
    }

    const float32 h  = at(&Size::height);
    const float32 x  = std::max(lo, std::min(center - 0.5f * panel_width, hi - panel_width));
    const float32 row = state_in_own_row ? ((state_at_top ? kHintsHeight : kWingHeight) + kStateGap) * u : 0.0f;
    const float32 y  = state_at_top ? top + row : bottom - h - row;
    const float32 cy = y + 0.5f * h;
    Color backing = kInk.withAlpha(kPanelAlpha);
    if (emergency) backing = mix(backing, kAlarm.withAlpha(0.96f), alert_on);
    canvas.setOpacity(state_on);
    canvas.rect(x, y, panel_width, h, backing, at(&Size::corner));

    // New wording settles in from just below, the old one is gone at once. Alerts do not wait.
    const AdasState s = f.hud.state;
    const boolean urgent = alertOf(s) != Alert::NONE;
    const float32 in = f.new_run || urgent ? 1.0f : smoothstep(0.0f, 0.14f, headline_age);
    canvas.setOpacity(state_on * (0.3f + 0.7f * in));
    const float32 ix = x + pad + 0.5f * icon;
    if (urgent) {
        canvas.icon(iconOf(s), ix, cy, icon, emergency ? kWhite : kAmber);
    } else {
        const boolean arrow = s == AdasState::LANE_CHANGE_LEFT || s == AdasState::LANE_CHANGE_RIGHT;
        const float32 blink = arrow && f.ego.indicator != 0
                                  ? 0.7f + 0.3f * std::cos(kTwoPi * kIndicatorHz * headline_age) : 1.0f;
        canvas.disc(ix, cy, 0.5f * icon, s == AdasState::INACTIVE ? kGrey : kBlue);
        canvas.icon(iconOf(s), ix, cy, 0.64f * icon, kWhite.withAlpha(blink));
    }
    const float32 tx    = x + pad + icon + gutter;
    const float32 slide = (1.0f - in) * 4.0f * u;
    if (line2.empty()) {
        canvas.text(line1, tx, cy + 0.36f * head.size + slide, head);
    } else {
        // Both lines as one block, optically centred on the icon
        const float32 leading = 0.62f * head.size + 0.64f * sub.size;
        const float32 y1 = cy + 0.5f * (0.727f * head.size - leading);
        canvas.text(line1, tx, y1 + slide, head);
        canvas.text(line2, tx, y1 + leading + slide, sub);
    }
    canvas.setOpacity(1.0f);
}

// ─── Lower right: distance to the lead vehicle ─────────────────────────────

void HudRenderer::Impl::drawLead(const RenderFrame& f) {
    if (lead_on <= 0.0f) return;
    canvas.setOpacity(lead_on);
    const float32 y0 = bottom - kWingHeight * u;
    drawPanel(right - kLeadWidth * u, y0, kLeadWidth * u, kWingHeight * u);
    const float32 x0 = right - (kLeadWidth - kPadding) * u, x1 = right - kPadding * u;
    const boolean danger = isCollisionAlert(f.hud.state);
    const Color   accent = danger ? alertColor() : mix(kBlue, kAmber, close);

    canvas.text(leadLabel(lead_class), x0, y0 + 29.0f * u, { Face::STRONG, 15.0f * u, kWhite });
    canvas.text(std::to_string(lead_speed.value()) + " km/h", x1, y0 + 29.0f * u,
                { Face::TEXT, 15.0f * u, kQuiet, Align::RIGHT, true });

    const float32 baseline = y0 + 74.0f * u;
    const float32 w = canvas.text(std::to_string(gap), x0 - 2.0f * u, baseline,
                                  { Face::DISPLAY, 42.0f * u, kWhite, Align::LEFT, true });
    canvas.text("m", x0 + w + 5.0f * u, baseline, { Face::TEXT, 16.0f * u, kQuiet });

    std::string time;
    if (time_tenths.value() < 100) {
        if (danger)                                  time = "TTC " + seconds(time_tenths.value());
        else if (f.ego.speed_kph > kRollingSpeed)    time = seconds(time_tenths.value()) + " gap";
    }
    const Color time_color = danger ? kWhite : mix(kWhite, kAmber, close);
    canvas.text(time, x1, baseline, { Face::STRONG, 16.0f * u, time_color, Align::RIGHT, true });

    // Gauge: the ego car, the lead car, and one rail section per second between them.
    const float32 car = 27.0f * u, y = y0 + 98.0f * u;
    const float32 r0  = x0 + car + 5.0f * u, r1 = x1 - car - 5.0f * u;
    const float32 end = r0 + gauge * (r1 - r0);
    canvas.icon(Icon::CAR_TOP, x0 + 0.5f * car, y, car, kBlue);
    const float32 slit = 3.0f * u * smoothstep(0.12f, 0.22f, gauge_second);   // slow: seconds too short to tell apart
    const auto rail = [&](float32 from, float32 to, const Color& c) {
        if (to > from) canvas.rect(from, y - 2.0f * u, to - from, 4.0f * u, c, 1.5f * u);
    };
    const float32 beyond = end + car + 10.0f * u;
    for (float32 from = r0, to; from < x1; from = to) {
        to = slit > 0.0f ? std::min(x1, from + gauge_second * (r1 - r0)) : x1;
        const float32 stop = to < x1 ? to - slit : to;
        rail(from, std::min(stop, end), accent);
        rail(std::max(from, beyond), stop, kWhite.withAlpha(0.28f));
    }
    canvas.icon(Icon::CAR_TOP, end + 5.0f * u + 0.5f * car, y, car, danger ? accent : kWhite);
    canvas.setOpacity(1.0f);
}

/// Distance label standing above the lead vehicle in the scene.
void HudRenderer::Impl::drawLeadTag(const RenderFrame& f, const ProjectFn& project) {
    if (f.hud.lead_id == 0) return;
    const ObjectData* lead = nullptr;
    for (size_t i = 0; i < f.objects.count; ++i) {
        if (f.objects.objects[i].id == f.hud.lead_id) lead = &f.objects.objects[i];
    }
    if (!lead) return;

    // From above, "over the roof" is on top of the car: stand in front of it instead.
    const float32 ahead = f.camera == CameraMode::BIRDS_EYE ? 0.5f * lead->length + 1.0f : 0.0f;
    const glm::vec3 p = project(lead->s + ahead, lead->d, lead->height + 0.3f);
    if (!(p.z >= 0.0f)) return;

    const auto fadeInside = [this](float32 v, float32 lo, float32 hi) {
        return smoothstep(lo, lo + 24.0f * u, v) * (1.0f - smoothstep(hi - 24.0f * u, hi, v));
    };
    const float32 distance = f.hud.lead_gap;
    const float32 visible = lead_on *
        smoothstep(4.0f, 6.0f, distance) * (1.0f - smoothstep(100.0f, 120.0f, distance)) *
        fadeInside(p.x, 40.0f * u, canvas.width() - 40.0f * u) *
        fadeInside(p.y, 130.0f * u, canvas.height() - 170.0f * u);
    if (visible <= 0.0f) return;

    const boolean danger = isCollisionAlert(f.hud.state);
    const boolean red    = danger && alert == Alert::EMERGENCY;
    const std::string label = std::to_string(gap) + " m";
    const TextStyle style{ Face::STRONG, 14.0f * u, danger && !red ? kAmber : kWhite, Align::CENTER, true, false };
    const float32 w = canvas.textWidth(label, style) + 18.0f * u, h = 24.0f * u;
    const float32 y = p.y - h - 10.0f * u;
    canvas.setOpacity(visible);
    canvas.rect(p.x - 0.5f * w, y, w, h, red ? kAlarm.withAlpha(0.92f) : kInk.withAlpha(0.74f), 0.5f * h);
    canvas.rect(p.x - u, y + h, 2.0f * u, 9.0f * u, red ? kAlarm.withAlpha(0.92f) : kInk.withAlpha(0.74f));
    canvas.text(label, p.x, y + 0.5f * h + 5.0f * u, style);
    canvas.setOpacity(1.0f);
}

// ─── Upper left: scenario ──────────────────────────────────────────────────

void HudRenderer::Impl::drawScenario(const RenderFrame& f) {
    const float32 pad = kPadding * u, x0 = left + pad;
    const float32 room = 0.5f * (right - left) - 2.0f * pad;
    const boolean cycling = f.auto_cycle && f.scenario.duration > 0.0f;

    const TextStyle count{ Face::TEXT, 15.0f * u, kQuiet, Align::LEFT, true };
    const TextStyle name{ Face::STRONG, 20.0f * u, kWhite };
    const TextStyle about{ Face::TEXT, 14.5f * u, kQuiet };
    const TextStyle mode{ Face::STRONG, 13.0f * u, kWhite };
    const TextStyle note{ Face::TEXT, 13.0f * u, kQuiet, Align::LEFT, true };

    const std::string number = std::to_string(static_cast<int>(f.scenario.type) + 1) + "/" +
                               std::to_string(static_cast<int>(ScenarioType::COUNT));
    const float32 indent       = canvas.textWidth(number, count) + 9.0f * u;
    const std::string title    = canvas.fit(f.scenario.name, name, room - indent);
    const std::string subtitle = canvas.fit(f.scenario.description, about, room);
    const float32 width = std::max({ indent + canvas.textWidth(title, name), canvas.textWidth(subtitle, about),
                                     190.0f * u });

    scenario_width = width + 2.0f * pad;
    drawPanel(left, top, scenario_width, (cycling ? 104.0f : 94.0f) * u);
    canvas.text(number, x0, top + 33.0f * u, count);
    canvas.text(title, x0 + indent, top + 33.0f * u, name);
    canvas.text(subtitle, x0, top + 55.0f * u, about);

    const float32 y = top + 79.0f * u, x = x0 + 16.0f * u;
    canvas.icon(cycling ? Icon::PLAY : Icon::HOLD, x0 + 5.0f * u, y - 4.7f * u, 12.0f * u, kWhite);
    if (!cycling) {
        canvas.text("stays on this scenario", x + canvas.text("Hold", x, y, mode) + 7.0f * u, y, note);
        return;
    }
    const float32 remaining = std::max(0.0f, f.scenario.duration - f.scenario.elapsed);
    canvas.text("next in " + std::to_string(static_cast<int>(std::ceil(remaining))) + " s",
                x + canvas.text("Auto", x, y, mode) + 7.0f * u, y, note);
    const float32 done = std::clamp(f.scenario.elapsed / f.scenario.duration, 0.0f, 1.0f);
    canvas.rect(x0, top + 88.0f * u, width, 3.0f * u, kWhite.withAlpha(0.25f), 1.5f * u);
    canvas.rect(x0, top + 88.0f * u, width * done, 3.0f * u, kWhite, 1.5f * u);
}

// ─── Upper right: keys ─────────────────────────────────────────────────────

void HudRenderer::Impl::drawHints() {
    const float32 visible = 1.0f - smoothstep(kHintsVisible, kHintsVisible + kHintsFade, session);
    if (visible <= 0.0f) return;
    canvas.setOpacity(visible);

    struct Hint { const char* label; std::array<const char*, 2> keys; };
    constexpr std::array<Hint, 4> kHints = { { { "Scenario",    { "P", "N" } },
                                               { "Camera",      { "C", nullptr } },
                                               { "Restart",     { "R", nullptr } },
                                               { "Auto / hold", { "Space", nullptr } } } };
    const float32 width = kHintsWidth * u, pad = kPadding * u;
    drawPanel(right - width, top, width, kHintsHeight * u);
    const TextStyle label{ Face::TEXT, 14.0f * u, kQuiet };
    const TextStyle cap{ Face::STRONG, 13.0f * u, kWhite, Align::CENTER };
    float32 y = top + 14.0f * u;
    for (const Hint& hint : kHints) {
        float32 x = right - pad;
        for (auto it = hint.keys.rbegin(); it != hint.keys.rend(); ++it) {
            if (!*it) continue;
            const float32 w = std::max(22.0f * u, canvas.textWidth(*it, cap) + 14.0f * u);
            canvas.rect(x - w, y, w, 22.0f * u, kWhite.withAlpha(0.20f), 5.0f * u);
            canvas.text(*it, x - 0.5f * w, y + 15.5f * u, cap);
            x -= w + 5.0f * u;
        }
        canvas.text(hint.label, right - width + pad, y + 16.0f * u, label);
        y += 27.5f * u;
    }
    canvas.setOpacity(1.0f);
}

// ═══════════════════════════════════════════════════════════════════════════
//  Public interface
// ═══════════════════════════════════════════════════════════════════════════

HudRenderer::HudRenderer() : impl_(std::make_unique<Impl>()) {}
HudRenderer::~HudRenderer() = default;

bool HudRenderer::init() { return impl_->canvas.init(); }

void HudRenderer::render(const RenderFrame& frame, const ProjectFn& project) {
    if (frame.width <= 0 || frame.height <= 0) return;
    impl_->layOut(frame);
    impl_->animate(frame);
    impl_->draw(frame, project);
}

} // namespace adas::render
