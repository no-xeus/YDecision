#include "look.h"
#include "../models/federation.inc"
#include "figure.h"
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace {
constexpr const char* PLACES[SLOTS] = {"helmet", "neck", "torso", "waist", "hips", "pack", "upper-arm-left", "upper-arm-right", "forearm-left", "forearm-right", "hand-left", "hand-right",
                                       "thigh-left", "thigh-right", "shin-left", "shin-right", "foot-left", "foot-right", "face", "hair", "top", "sleeve-left", "sleeve-right", "trousers", "leg-left", "leg-right", "wrap", "headwear", "implant", "harness", "guards", "scarf"};
void must(Look& l, Slot s, std::string_view kind) {
    if (!l.put(s, kind)) throw std::runtime_error("models/body.mesh has no " + std::string(PLACES[s]) + " called " + std::string(kind));
}
Look living(std::string_view who) {
    Look l;
    for (int s = Torso; s <= ShinRight; ++s)
        if (s != Pack) must(l, Slot(s), "human");
    l.face(who);
    return l;
}
Look machine() {
    Look l;
    for (int s = Torso; s <= FootRight; ++s)
        if (s != Pack) must(l, Slot(s), "open");
    return l;
}
}   // namespace

bool Look::put(Slot s, std::string_view kind) {
    if (kind == "none") {
        if ((s >= Torso && s <= FootRight) && s != Pack) return false;
        wears[s] = -1;
        return true;
    }
    const auto& k = body_file().kinds[s];
    for (size_t i = 0; i < k.size(); ++i)
        if (k[i] == kind) return wears[s] = int(i), true;
    return false;
}
const std::string& Look::name(Slot s) const {
    static const std::string none = "none";
    const auto& k = body_file().kinds[s];
    return wears[s] >= 0 && wears[s] < int(k.size()) ? k[size_t(wears[s])] : none;
}
void Look::face(std::string_view who) {
    must(*this, Face, who);
    must(*this, Hair, who);
    for (const auto& [n, t] : body_file().tones)
        if (n == who) tone = t;
}
void Look::scan(bool on) {
    scanned = on;
    if (on) tone = {0.565f, 0.345f, 0.262f};   // the cheek in models/portrait.bin, linear
    else if (wears[Face] >= 0) face(std::string(name(Face)));
}
void Look::clothes(std::string_view kind) {
    for (Slot s : {Top, SleeveLeft, SleeveRight, Trousers, LegLeft, LegRight}) must(*this, s, kind);
    for (Slot s : {FootLeft, FootRight}) must(*this, s, kind == "uniform" ? "uniform boot" : "boot");
}

std::array<int, SLOTS> Look::now(bool air, bool seated) const {
    auto w = wears;
    // Without a face the head is a closed shell, on a neck to go with it.
    const bool enclosed = w[Face] < 0, sealed = enclosed || helmet == Sealed::Always || (helmet == Sealed::WithoutAir && !air);
    w[Helmet] = sealed ? 0 : -1;
    w[NeckPart] = enclosed ? 0 : -1;
    if (sealed) w[Headwear] = w[Implant] = w[Scarf] = -1;
    if (w[Headwear] >= 0) w[Hair] = -1;
    if (seated) w[Harness] = w[Wrap] = -1;
    if (sealed && !enclosed) w[Pack] = 0;
    if (seated) w[Pack] = -1;   // it hangs behind the seat
    return w;
}

std::string Look::written() const {
    std::ostringstream o;
    o.precision(std::numeric_limits<float>::max_digits10);
    for (int s = 0; s < SLOTS; ++s)
        if (s != Helmet && s != NeckPart) o << PLACES[s] << '\t' << name(Slot(s)) << '\n';
    for (size_t i = 0; i < dyes.size(); ++i) {
        const auto& d = dyes[i];
        o << DYE_NAMES[i] << '\t' << d.r << ' ' << d.g << ' ' << d.b << ' ' << d.a << '\n';
    }
    o << "features\t" << features.x << ' ' << features.y << ' ' << features.z << ' ' << features.w << '\n';
    o << "finishing\t" << finishing.x << ' ' << finishing.y << ' ' << finishing.z << ' ' << finishing.w << '\n';
    o << "portrait\t" << (scanned ? "scan" : "none") << '\n';
    o << "stature\t" << stature << '\n';
    o << "build\t" << BUILD_NAMES[size_t(build)] << '\n';
    o << "tone\t" << tone.r << ' ' << tone.g << ' ' << tone.b << "\nsealed\t" << int(helmet) << '\n';
    return o.str();
}
bool Look::save(const std::string& path) const {
    const std::string temp = path + ".tmp";
    std::ofstream out(temp);
    if (!out) return false;
    out << written();
    out.close();
    std::error_code error;
    if (out) {
        std::filesystem::rename(temp, path, error);
        if (!error) return true;
    }
    std::filesystem::remove(temp, error);
    return false;
}

Look Look::read(const std::string& text, const Look& otherwise) {
    Look l = otherwise;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t tab = line.find('\t');
        if (tab == std::string::npos) continue;
        const std::string place = line.substr(0, tab), what = line.substr(tab + 1);
        std::istringstream v(what);
        glm::vec3 t;
        int h;
        if (place == "features" || place == "finishing") {
            glm::vec4 values;
            if (v >> values.x >> values.y >> values.z >> values.w)
                (place == "features" ? l.features : l.finishing) = glm::clamp(values, -1.0f, 1.0f);
        } else if (place == "portrait") {
            l.scanned = what == "scan";
        } else if (place == "stature") {
            float height;
            if (v >> height) l.stature = glm::clamp(height, -.065f, .065f);
        } else if (place == "build") {
            for (size_t i = 0; i < std::size(BUILD_NAMES); ++i)
                if (what == BUILD_NAMES[i]) l.build = Build(i);
        } else if (place == "tone") {
            if (v >> t.r >> t.g >> t.b) l.tone = glm::clamp(t, 0.0f, 1.0f);   // not a number fails to read
        } else if (place == "sealed") {
            if (v >> h && h >= 0 && h <= 2) l.helmet = Sealed(h);
        } else {
            for (size_t i = 0; i < l.dyes.size(); ++i) {
                glm::vec4 d;
                if (place == DYE_NAMES[i] && (v >> d.r >> d.g >> d.b >> d.a))
                    l.dyes[i] = glm::clamp(d, 0.0f, 1.0f);
            }
            for (int s = 0; s < SLOTS; ++s)
                if (place == PLACES[s]) l.put(Slot(s), what);
        }
    }
    return l;
}

const std::vector<Someone>& people() {
    static const std::vector<Someone> all = [] {
        std::vector<Someone> p;
        {   // sleeves rolled up over a replaced forearm, a patched knee, a rag in the pocket
            Look l = living("Adisa");
            l.clothes("work");
            must(l, SleeveLeft, "work rolled"), must(l, SleeveRight, "work rolled");
            must(l, ForearmLeft, "enamel"), must(l, HandLeft, "enamel");
            p.push_back({"Ship technician", "hangar", l});
        }
        {
            Look l = living("Teodor");
            l.clothes("work");
            must(l, SleeveRight, "work rolled"), must(l, LegLeft, "work cut");
            must(l, ForearmRight, "enamel"), must(l, HandRight, "open");
            must(l, ThighLeft, "open"), must(l, ShinLeft, "open"), must(l, FootLeft, "open");
            l.dyes[0] = {0.24f, 0.29f, 0.23f, 1};
            l.dyes[1] = {0.19f, 0.22f, 0.19f, 1};
            l.build = Build::Broad;
            l.stature = .05f;
            must(l, Harness, "field");
            l.features = {.43f,.25f,.2f,.21f};
            l.finishing = {-.6f,.52f,-.5f,.14f};
            p.push_back({"Lift mechanic", "industrial district", l});
        }
        {   // a familiar face on a replaced body, and the wrap they are known by
            Look l = machine();
            l.face("Maren");
            must(l, Wrap, "grower");
            l.features = {-.25f,.34f,.18f,.18f};
            l.finishing = {.25f,-.32f,.11f,.22f};
            p.push_back({"Itinerant grower", "reclaimed rail line", l});
        }
        {
            Look l = living("Adisa");
            l.clothes("uniform");
            l.build = Build::Athletic;
            must(l, Headwear, "peak");
            must(l, Wrap, "mantle");
            l.dyes[2] = glm::vec4(glm::vec3(IPF_NAVY) / 255.0f, 1);
            l.features = {.82f,-.16f,.48f,.6f};
            l.finishing = {.4f,.55f,-.1f,-.1f};
            p.push_back({"Federation officer", "IPFF", l});
        }
        {
            Look l = machine();
            must(l, Pack, "open");
            must(l, Guards, "ceramic");
            p.push_back({"Full replacement", "enclosed shell", l});
        }
        {
            Look l = living("Maren");
            l.clothes("work");
            for (Slot s : {SleeveLeft, SleeveRight}) must(l, s, "work rolled");
            for (Slot s : {ForearmLeft, ForearmRight, HandLeft, HandRight}) must(l, s, "enamel");
            must(l, LegRight, "work cut");
            must(l, ShinRight, "guarded");
            must(l, FootRight, "open");
            l.dyes[0] = {0.16f, 0.17f, 0.18f, 1};
            l.dyes[1] = {0.32f, 0.34f, 0.36f, 1};
            l.build = Build::Compact;
            l.stature = -.055f;
            must(l, Harness, "field");
            must(l, Implant, "temple");
            l.features = {.84f,.48f,-.83f,-.60f};
            l.finishing = {-.8f,.59f,-.82f,.9f};
            p.push_back({"Salvager", "repair yard", l});
        }
        {
            Look l = living("Teodor");
            l.clothes("work");
            for (Slot s : {Top, SleeveLeft, SleeveRight}) must(l, s, "transit");
            l.build = Build::Lean;
            l.stature = .025f;
            must(l, Implant, "temple");
            l.dyes[0] = {0.10f, 0.24f, 0.26f, 1};
            l.dyes[1] = {0.20f, 0.23f, 0.24f, 1};
            l.features = {-.93f,-.63f,-.7f,-.45f};
            l.finishing = {.25f,-.5f,.45f,.34f};
            p.push_back({"Courier", "transit district", l});
        }
        {
            Look l = living("Rin");
            l.clothes("work");
            for (Slot s : {Top, SleeveLeft, SleeveRight}) must(l, s, "shell");
            must(l, ForearmRight, "inlaid");
            must(l, LegRight, "work cut");
            must(l, ShinRight, "inlaid");
            l.dyes[0] = {0.82f, 0.87f, 0.86f, 1};
            l.dyes[1] = {0.14f, 0.19f, 0.24f, 1};
            l.build = Build::Athletic;
            l.features = {-.41f,.42f,.34f,-.47f};
            l.finishing = {-.51f,-.2f,-.4f,1};
            p.push_back({"Commuter", "transit district", l});
        }
        {
            Look l = living("Maren");
            l.clothes("uniform");
            for (Slot s : {Top, SleeveLeft, SleeveRight}) must(l, s, "parka");
            must(l, Headwear, "storm");
            l.dyes[0] = {0.20f, 0.25f, 0.23f, 1};
            l.dyes[1] = {0.13f, 0.14f, 0.16f, 1};
            l.build = Build::Compact;
            l.stature = -.055f;
            l.features = {-.85f,-.67f,.93f,-.53f};
            l.finishing = {-.4f,.05f,-.35f,.48f};
            p.push_back({"Surveyor", "highland station", l});
        }
        {
            Look l = living("Adisa");
            l.clothes("work");
            for (Slot s : {SleeveLeft, SleeveRight}) must(l, s, "work rolled");
            must(l, Wrap, "desert");
            must(l, Scarf, "sirocco");
            must(l, ForearmLeft, "inlaid");
            l.build = Build::Lean;
            l.stature = .025f;
            l.dyes[1] = {0.27f, 0.22f, 0.17f, 1};
            l.dyes[2] = {0.65f, 0.48f, 0.29f, 1};
            l.features = {-.69f,.48f,-.37f,-.38f};
            l.finishing = {-.4f,-.38f,.25f,.91f};
            p.push_back({"Pathfinder", "rail settlement", l});
        }
        return p;
    }();
    return all;
}
