#include "menu.h"
#include <algorithm>
#include <cmath>
#include <imgui.h>

using glm::dvec3;
using glm::vec3;
static constexpr int ACROSS = 144, DOWN = 72;
static constexpr double PI = 3.14159265358979;

// The chart has the north on top; x and y run from 0 to 1.
static dvec3 from_chart(double x, double y) {
    const double east = (x - 0.5) * 2 * PI, north = (0.5 - y) * PI;
    return {std::cos(north) * std::cos(east), std::sin(north), -std::cos(north) * std::sin(east)};
}
static glm::dvec2 to_chart(const dvec3& d) {
    return {std::atan2(-d.z, d.x) / (2 * PI) + 0.5, 0.5 - std::asin(glm::clamp(d.y, -1.0, 1.0)) / PI};
}

Menu::Menu(const World& world, std::string file) : world_(world), file_(std::move(file)), own_(load_spots(world, file_)), charts_(world.bodies.size()) {}

void Menu::show(const Sim& sim, const Camera& cam) {
    open = true;
    const Spot s = here(world_, sim, cam);
    if (to_.body != s.body || to_.name.empty()) to_ = s;
    to_.name = "here";
}

void Menu::chart(const Sim& sim, const Camera& cam) {
    const Body& b = world_.bodies[size_t(to_.body)];
    auto& c = charts_[size_t(to_.body)];
    const dvec3 sun = glm::normalize(-b.pos);
    if (c.empty()) {
        std::vector<double> h(ACROSS * DOWN);
        for (int y = 0; y < DOWN; ++y)
            for (int x = 0; x < ACROSS; ++x)
                for (int k = 0; k < 9; ++k)   // the middle of a square, not one peak in it
                    h[size_t(y * ACROSS + x)] += b.height(from_chart((x + (k % 3 + 0.5) / 3) / ACROSS, (y + (k / 3 + 0.5) / 3) / DOWN)) / 9;
        const auto [lo, hi] = std::minmax_element(h.begin(), h.end());
        const vec3 low = b.kind == Kind::Planet ? vec3(0.36f, 0.25f, 0.15f) : vec3(0.22f), high = b.kind == Kind::Planet ? vec3(0.95f, 0.88f, 0.78f) : vec3(0.75f);
        for (int y = 0; y < DOWN; ++y)
            for (int x = 0; x < ACROSS; ++x) {
                const double at = h[size_t(y * ACROSS + x)], west = h[size_t(y * ACROSS + (x + ACROSS - 1) % ACROSS)];
                const double slope = glm::clamp((at - west) / (*hi - *lo) * 1.2, -0.25, 0.25);
                const double day = glm::dot(from_chart((x + 0.5) / ACROSS, (y + 0.5) / DOWN), sun);
                const float light = float((0.3 + 0.7 * glm::smoothstep(-0.1, 0.25, day)) * (0.85 + slope));
                c.push_back(glm::clamp(glm::mix(low, high, float((at - *lo) / (*hi - *lo))) * light, 0.0f, 1.0f));
            }
    }
    const float wide = ImGui::GetContentRegionAvail().x, tall = wide / 2;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImDrawList* d = ImGui::GetWindowDrawList();
    d->PrimReserve(ACROSS * DOWN * 6, ACROSS * DOWN * 4);
    for (int y = 0; y < DOWN; ++y)
        for (int x = 0; x < ACROSS; ++x) {
            const vec3 p = c[size_t(y * ACROSS + x)] * 255.0f;
            d->PrimRect({at.x + wide * float(x) / ACROSS, at.y + tall * float(y) / DOWN}, {at.x + wide * float(x + 1) / ACROSS, at.y + tall * float(y + 1) / DOWN},
                        IM_COL32(int(p.x), int(p.y), int(p.z), 255));
        }
    ImGui::InvisibleButton("chart", {wide, tall});
    if (ImGui::IsItemClicked()) {
        const ImVec2 m = ImGui::GetMousePos();
        to_.dir = from_chart((m.x - at.x) / wide, (m.y - at.y) / tall);
        if (to_.at == Spot::Ground) to_.dir = level(b, to_.dir, 2000);
        to_.facing = glm::cross(dvec3(0, 1, 0), to_.dir);   // along the ground to the east
        to_.name = "chosen";
    }
    auto mark = [&](const dvec3& dir, ImU32 color, const char* text, float size) {
        const glm::dvec2 p = to_chart(dir);
        const ImVec2 q{at.x + float(p.x) * wide, at.y + float(p.y) * tall};
        d->AddCircleFilled(q, size + 1.5f, IM_COL32(0, 0, 0, 200));
        d->AddCircleFilled(q, size, color);
        if (!*text) return;
        const ImVec2 t{std::min(q.x + size + 4, at.x + wide - ImGui::CalcTextSize(text).x - 3), q.y - ImGui::GetTextLineHeight() / 2};
        d->AddText({t.x + 1, t.y + 1}, IM_COL32(0, 0, 0, 255), text);
        d->AddText(t, color, text);
    };
    for (const Spot& s : own_)
        if (s.body == to_.body) mark(s.dir, IM_COL32(255, 220, 90, 255), s.name.c_str(), 3);
    if (const ShipState h = sim.ship(); sim.has_ship() && &world_.nearest(h.pos) == &b) mark(glm::normalize(h.pos - b.pos), IM_COL32(255, 150, 60, 255), "", 4);
    if (&world_.nearest(cam.pos) == &b) mark(glm::normalize(cam.pos - b.pos), IM_COL32(120, 230, 255, 255), "you", 3);
    const glm::dvec2 p = to_chart(to_.dir);
    const ImVec2 q{at.x + float(p.x) * wide, at.y + float(p.y) * tall};
    d->AddCircle(q, 9, IM_COL32(255, 60, 40, 255), 0, 2);
    d->AddLine({q.x - 14, q.y}, {q.x - 5, q.y}, IM_COL32(255, 60, 40, 255), 2);
    d->AddLine({q.x + 5, q.y}, {q.x + 14, q.y}, IM_COL32(255, 60, 40, 255), 2);
}

std::optional<Menu::Order> Menu::draw(const Sim& sim, const Camera& cam) {
    std::optional<Order> order;
    if (!open) return order;
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos({screen.x / 2, screen.y / 2}, ImGuiCond_Appearing, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({std::min(720.0f, screen.x - 20), 0});
    ImGui::Begin("Go to", &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings);

    for (size_t i = 0; i < world_.bodies.size(); ++i) {
        const Body& b = world_.bodies[i];
        if (i) ImGui::SameLine();
        if (ImGui::RadioButton(b.name, to_.body == int(i)) && to_.body != int(i)) {
            to_.body = int(i);
            // Somewhere in daylight, until one picks a place.
            to_.dir = glm::normalize(glm::normalize(-b.pos) + dvec3(0, 0.3, 0.6));
            if (to_.at == Spot::Ground) to_.dir = level(b, to_.dir, 2000);
            to_.facing = glm::cross(dvec3(0, 1, 0), to_.dir);
        }
    }
    const Body& b = world_.bodies[size_t(to_.body)];
    ImGui::SameLine(0, 30);
    ImGui::TextDisabled("%.2f m/s2, %s", b.pull, b.air.density > 0 ? "with air" : "no air");
    chart(sim, cam);

    int at = to_.at;
    ImGui::RadioButton("on the ground", &at, Spot::Ground);
    ImGui::SameLine();
    ImGui::RadioButton("in the air", &at, Spot::Air);
    ImGui::SameLine();
    ImGui::RadioButton("in orbit", &at, Spot::Orbit);
    if (at != to_.at) {
        to_.at = Spot::At(at);
        if (at == Spot::Ground) to_.dir = level(b, to_.dir, 2000);
    }
    if (to_.at == Spot::Air) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1);
        ImGui::SliderFloat("##high", &high_, 50, 100000, "%.0f m up", ImGuiSliderFlags_Logarithmic);
    } else if (to_.at == Spot::Orbit) {
        ImGui::SameLine();
        ImGui::TextDisabled("%.0f km up, falling round it", orbit_height(b) / 1000);
    }
    static const char* const ways[] = {"fly freely", "on foot", "on foot, ship beside me", "in my ship"};
    for (int i = 0; i < 4; ++i) {
        if (i) ImGui::SameLine();
        ImGui::RadioButton(ways[i], &way_, i);
    }
    if (ImGui::Button("Go", {-1, 34})) {
        to_.above = to_.at == Spot::Ground ? 0 : to_.at == Spot::Air ? high_ : orbit_height(b);
        order = Order{to_, Way(way_)};
    }

    ImGui::SeparatorText("My places");
    int gone = -1;
    if (!own_.empty() && ImGui::BeginChild("own", {0, std::min(own_.size(), size_t(6)) * ImGui::GetFrameHeightWithSpacing()})) {
        for (size_t i = 0; i < own_.size(); ++i) {
            const Spot& s = own_[i];
            ImGui::PushID(int(i));
            if (ImGui::Button("go")) order = Order{s, Way(way_)};
            ImGui::SameLine();
            if (ImGui::Button("forget")) gone = int(i);
            ImGui::SameLine();
            ImGui::Text("%s", s.name.c_str());
            ImGui::SameLine();
            ImGui::TextDisabled("%s, %s", world_.bodies[size_t(s.body)].name, s.at == Spot::Ground ? "on the ground" : s.at == Spot::Air ? "in the air" : "in orbit");
            ImGui::PopID();
        }
    }
    if (!own_.empty()) ImGui::EndChild();
    if (gone >= 0) {
        own_.erase(own_.begin() + gone);
        unsaved_ = !save_spots(world_, file_, own_);
    }
    ImGui::SetNextItemWidth(260);
    const bool entered = ImGui::InputTextWithHint("##name", "name of where I am now", name_, sizeof name_, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if (ImGui::Button("keep this place") || entered) {
        Spot s = here(world_, sim, cam);
        s.name = name_[0] ? name_ : "place " + std::to_string(own_.size() + 1);
        own_.push_back(s);
        unsaved_ = !save_spots(world_, file_, own_);
        name_[0] = 0;
    }
    if (unsaved_) ImGui::TextColored({1, 0.5f, 0.3f, 1}, "could not write %s", file_.c_str());
    ImGui::End();
    if (order) open = false;
    return order;
}
