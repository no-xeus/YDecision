// What the cockpit screens show (src/cockpit_displays.h), CPU only: the panel fixture (craft/ships/test_panel) on the
// ground, cold and dark, brought up switch by switch through Vessel::use, each page painted from its state. Writes the
// pictures to the build tree (cockpit_<page>.ppm) for a look by eye.
#include "cockpit_displays.h"
#include "travel.h"

#include <cstdio>
#include <set>

using glm::dvec3;
static int failed = 0;
static void check(bool ok, const char* what, double value) {
    printf("%s  %s (%g)\n", ok ? "ok  " : "FAIL", what, value);
    failed += !ok;
}
static void run(Sim& s, double seconds) {
    for (int i = 0; i < int(seconds / Sim::STEP + 0.5); ++i) s.step();
}
static void write(const Canvas& c, const std::string& name) {
    const std::string path = std::string(YD_BUILD) + "/cockpit_" + name + ".ppm";
    if (FILE* f = fopen(path.c_str(), "wb")) {
        fprintf(f, "P6 %d %d 255\n", c.w, c.h);
        for (uint32_t p : c.px) {
            const unsigned char rgb[3] = {uint8_t(p), uint8_t(p >> 8), uint8_t(p >> 16)};
            fwrite(rgb, 1, 3, f);
        }
        fclose(f);
    }
}
static int lit(const Canvas& c, int threshold = 120) {   // pixels bright enough to be symbology or text
    int n = 0;
    for (uint32_t p : c.px) n += std::max({int(p & 255), int((p >> 8) & 255), int((p >> 16) & 255)}) >= threshold;
    return n;
}

int main() {
    // The canvas alone.
    {
        Canvas c;
        c.resize(64, 32);
        c.clear(rgba(0, 0, 0));
        check(lit(c) == 0, "a cleared canvas is dark", lit(c));
        const float w = c.text(2, 2, "AB12", 1, rgba(255, 255, 255));
        check(w == 23 && lit(c) > 30, "text draws 5x7 glyphs six pixels apart, pixels lit", lit(c));
        Canvas d;
        d.resize(64, 32);
        d.clear(rgba(0, 0, 0));
        d.line(0, 16, 64, 16, 2, rgba(255, 255, 255));
        check(lit(d) >= 120 && lit(d) <= 200, "a 2 px line across 64 px lights about 128", lit(d));
    }

    const World world;
    const Body& planet = world.bodies[0];
    const dvec3 site = level(planet, glm::normalize(dvec3(-0.7, 0.3, 0.6)), 300);
    const dvec3 ground = planet.pos + site * (planet.radius + planet.height(site));
    const dvec3 north = glm::normalize(glm::cross(site, glm::cross(dvec3(0, 1, 0), site)));
    std::string why;
    auto v = Vessel::open(std::string(YD_CRAFT) + "/ships/test_panel.ship.json", "", why);
    if (!v) { printf("cannot open test_panel: %s\n", why.c_str()); return 1; }
    v->set_down(world, ground, north);
    Vessel* h = v.get();
    Sim s(world);
    s.put_craft(std::move(v));
    run(s, 1);
    const int mfd = h->def().find("display", "mfd");
    check(mfd >= 0 && h->screens().size() == 1, "the fixture has one screen", double(h->screens().size()));
    Canvas c;
    check(!displays::paint(*h, world, mfd, c) && lit(c, 1) == 0 && c.w == 256, "cold and dark: the screen is blank", lit(c, 1));
    auto control = [&](const char* id, int dir = 1) { return h->use({Vessel::Use::Control, h->def().find("control", id), "", dir}); };
    printf("   %s\n", control("battery_master").c_str());
    run(s, 0.5);
    check(!displays::paint(*h, world, mfd, c), "battery alone: the avionics are still off, the screen blank", 0);
    printf("   %s\n", control("avionics_power").c_str());
    run(s, 0.5);
    check(displays::paint(*h, world, mfd, c) && displays::page(*h, mfd) == "systems", "avionics on: the screen shows its first page, systems", 0);
    write(c, "systems");
    const int sys_lit = lit(c);
    check(sys_lit > 800, "systems page carries readable text, bright pixels", sys_lit);

    // The page rotary steps through checklist and flight, then wraps.
    std::set<std::vector<uint32_t>> seen{c.px};
    for (const char* want : {"checklist", "flight"}) {
        control("page");
        run(s, 0.1);
        check(displays::paint(*h, world, mfd, c) && displays::page(*h, mfd) == want, (std::string("page rotary selects ") + want).c_str(), 0);
        write(c, want);
        seen.insert(c.px);
    }
    check(seen.size() == 3, "each page differs from the others", double(seen.size()));
    control("page");
    run(s, 0.1);
    check(displays::page(*h, mfd) == "systems", "the rotary wraps back to systems", 0);

    // The checklist follows the procedure: steps done marked, the APU next once the avionics are on.
    control("page");
    run(s, 0.1);
    const craft::Scope at{h->def(), h->systems().state(), h->systems().snapshot(), h->flight(), h->panel()};
    const int before = h->panel()->current(at, 0);
    displays::paint(*h, world, mfd, c);
    const auto checklist_before = c.px;
    printf("   %s\n", control("auto_start").c_str());
    run(s, 10);
    const craft::Scope later{h->def(), h->systems().state(), h->systems().snapshot(), h->flight(), h->panel()};
    displays::paint(*h, world, mfd, c);
    write(c, "checklist_done");
    check(h->panel()->current(later, 0) > before && c.px != checklist_before, "the assisted start-up advances and the checklist page shows it",
          h->panel()->current(later, 0));

    // The flight page in level flight: its horizon divides sky above from ground below on the screen.
    control("page");
    run(s, 0.1);
    displays::paint(*h, world, mfd, c);
    const uint32_t top = c.px[size_t(c.w) * (c.h / 4) + c.w / 2], low = c.px[size_t(c.w) * (c.h * 3 / 5) + c.w / 2];
    check(((top >> 16) & 255) > (top & 255) && (low & 255) > ((low >> 16) & 255), "flight page: sky (blue) above, ground (brown) below the aircraft symbol", 0);

    // Everything unpowered again: the screen goes dark.
    control("avionics_power");
    run(s, 0.5);
    check(!displays::paint(*h, world, mfd, c) && lit(c, 1) == 0, "avionics off: the screen goes blank", lit(c, 1));

    printf(failed ? "%d FAILED\n" : "all passed\n", failed);
    return failed ? 1 : 0;
}
