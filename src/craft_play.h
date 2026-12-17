#pragma once
// The SDK benchmark ships in play (Spacecraft SDK S6b/S10): a selector for the four test vessels, the helm, the pilot's
// instruments, what a person aboard can use, and the ship's benchmark geometry handed to the asset stream as props.
// The legacy craft (sim.cpp, hull.cpp) is untouched and keeps its own keys and display; an SDK ship stands beside it.
#include "assets.h"
#include "cockpit_displays.h"
#include "camera.h"
#include "screens.h"
#include "sim.h"
#include "vessel.h"

#include <SDL3/SDL_scancode.h>
#include <string>
#include <unordered_map>
#include <vector>

struct CraftPlay {
    std::string ships, dressings, saves;            // craft/ships, build/assets/craft/<id>, <pref>/craft (own files)
    static constexpr const char* BENCH[4] = {"test_aircraft", "test_tug", "bench_hybrid_40", "bench_capital_400"};
    static constexpr const char* LABEL[4] = {"12 m atmospheric aircraft", "22 m vacuum tug", "40 m hybrid", "400 m capital (structure)"};
    // Every ship that can be put in play: the four benchmark vessels first (in BENCH order), then any other ship with a
    // built dressing folder (dressings/<id>/dressing.json). Its definition is the one generated beside the dressing
    // (dressings/<id>/<id>.ship.json, e.g. tools/build_msf33.py) or else ships/<id>.ship.json.
    struct Entry { std::string id, label, definition, dressing; };
    const std::vector<Entry>& catalog();

    Vegetation* vegetation = nullptr;               // trees the ships hit (src/vegetation.h); null: none
    std::string said;                               // the last thing that happened, for the screen
    double said_until = 0;
    glm::dvec2 round{0.35, 0.2};                    // the chase view's turn

    // On the ground beside the legacy craft (or the person), or in orbit with the person at the helm.
    bool spawn(Sim& sim, const World& w, int which, bool orbit, const Camera& cam, double now);
    void remove(Sim& sim);
    bool save(const Sim& sim, double now);
    bool resume(Sim& sim, const World& w, int which, double now);

    void panel(Sim& sim, const World& w, const Camera& cam, double now);   // inside the info window
    // A key pressed. True when it was the ship's. `slept`: seconds the ship's time went on (sleep, work).
    bool key(Sim& sim, const World& w, SDL_Scancode k, bool& outside, double now, double& slept);
    // A mouse button while seated aboard (the helm's keys are taken): left steps the cockpit control under the
    // crosshair forward, right steps it back. False when no control is there.
    bool click(Sim& sim, bool back, double now);
    // Every frame while at the helm: throttle held on W/S, yaw on A/D, roll on Q/E, the stick on the mouse.
    void helm(Sim& sim, const bool* keys, const glm::dvec2& stick, double dt);
    bool at_helm(const Sim& sim) const;
    Camera chase(const Sim& sim, const World& w) const;

    void props(Assets& as, const Sim& sim, const Camera& view, VkExtent2D screen, std::vector<Prop>& out);
    void flames(const Sim& sim, std::vector<Thing>& out) const;   // thrusters, venting air, failed parts' lamps, lit panel lamps
    // The ship's displays on their surfaces (src/screens.h), repainted from its state at most `hz` times a second.
    void screens(const Sim& sim, const World& w, double now, std::vector<ScreenView>& out, double hz = 20);
    void marks(const Sim& sim, std::vector<Thing>& out) const;    // holes, scorch, patches: boxes among the things
    void display(const World& w, const Sim& sim, const Camera& view, const glm::dvec2& stick, bool outside) const;
    std::string hint(const Sim& sim) const;         // what E and R would do where one looks

    const std::unordered_map<std::string, uint32_t>& assets_used() const { return ids_; }
    struct Frame { size_t pieces = 0, held = 0, required = 0, unready = 0, sets = 0, rooms = 0; double step_ms = 0; std::vector<std::string> waiting; } frame;

private:
    std::unordered_map<std::string, uint32_t> ids_;   // asset file -> Assets number
    std::vector<Canvas> canvases_;                  // by display
    std::vector<char> lit_;                         // by display: painted and powered
    uint64_t version_ = 0;
    double painted_ = -1e9;
    const Vessel* painted_for_ = nullptr;
    int which_ = -1;
    std::vector<Entry> catalog_;
    std::string scanned_;                           // the dressings folder the catalog was made from
    void say(const std::string& s, double now, double for_s = 5) { said = s, said_until = now + for_s; }
};
