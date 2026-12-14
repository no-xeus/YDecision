#include "renderer.h"
#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <stdexcept>

using glm::dvec3;
using Clock = std::chrono::steady_clock;

struct Options {
    std::string shots, descent;
    VkExtent2D size{1600, 900};
    bool vsync = true, validate = false;
};

// The places of keys 1 to 6 and of --shots.
struct Place {
    const char* name;
    Camera cam;
};
// The highest ground found within `spread` radians around a direction.
static dvec3 peak(const Body& b, const dvec3& around, double spread) {
    const dvec3 a = glm::normalize(glm::cross(around, dvec3(0.3, 1, 0.2))), c = glm::cross(around, a);
    dvec3 best = around;
    for (int i = 0; i < 4000; ++i) {   // a sunflower spiral
        const double r = spread * std::sqrt(i / 4000.0), t = i * 2.39996323;
        const dvec3 d = glm::normalize(around + (a * std::cos(t) + c * std::sin(t)) * r);
        if (b.height(d) > b.height(best)) best = d;
    }
    return best;
}
// The most level ground within `spread` metres, for standing and piling things up.
static dvec3 level(const Body& b, const dvec3& around, double spread) {
    const dvec3 a = glm::normalize(glm::cross(around, dvec3(0.3, 1, 0.2))), c = glm::cross(around, a);
    dvec3 best = around;
    double least = 1e30;
    for (int i = 0; i < 1500; ++i) {
        const double r = spread / b.radius * std::sqrt(i / 1500.0), t = i * 2.39996323;
        const dvec3 d = glm::normalize(around + (a * std::cos(t) + c * std::sin(t)) * r);
        double lo = 1e30, hi = -1e30;
        for (int k = 0; k < 9; ++k) {
            const double h = b.height(glm::normalize(d + (a * double(k % 3 - 1) + c * double(k / 3 - 1)) * (7 / b.radius)));
            lo = std::min(lo, h), hi = std::max(hi, h);
        }
        if (hi - lo < least) least = hi - lo, best = d;
    }
    return best;
}
// Looks at a peak from `away` metres off, where the sun is to one side and the ground lowest.
static Camera before(const Body& b, const dvec3& top, double away, double above, double down) {
    const dvec3 sun = glm::normalize(-b.pos), side = glm::normalize(glm::cross(top, sun)), front = glm::cross(side, top);
    dvec3 best = top;
    double lowest = 1e30;
    for (int i = -8; i <= 8; ++i) {
        const double t = (i < 0 ? -1 : 1) * (0.9 + std::abs(i) * 0.08);
        const dvec3 d = glm::normalize(top + (front * std::cos(t) + side * std::sin(t)) * (away / b.radius));
        if (b.height(d) < lowest) lowest = b.height(d), best = d;
    }
    if (above < 10) best = level(b, best, 2000);
    return camera_at(b, best, above, top - best, down);
}
static std::vector<Place> places(const World& w) {
    const Body &p = w.bodies[0], &m = w.bodies[1];
    const dvec3 sun = glm::normalize(-p.pos), north(0, 1, 0), side = glm::normalize(glm::cross(sun, north));
    const dvec3 day = glm::normalize(sun + side * 0.9 + north * 0.35), late = glm::normalize(sun * 0.75 + side + north * 0.2);
    std::vector<Place> out;
    Camera c;
    c.pos = p.pos + glm::normalize(sun + side * 0.9 + north * 0.3) * 3.2e6;
    c.look_along(p.pos - c.pos, north);
    out.push_back({"planet from space", c});
    out.push_back({"planet, 40 km up", before(p, peak(p, day, 0.3), 150e3, 40e3, 0.30)});
    const dvec3 top = peak(p, late, 0.25);
    out.push_back({"planet, 1500 m up", before(p, top, 30e3, 1500, 0.05)});
    out.push_back({"planet, standing", before(p, top, 14e3, 1.7, -0.10)});
    const dvec3 msun = glm::normalize(-m.pos), facing = glm::normalize(p.pos - m.pos);
    const dvec3 msite = glm::normalize(facing * 0.22 + glm::normalize(msun - facing * glm::dot(msun, facing)) * 0.5 + glm::cross(msun, facing) * 0.8);
    out.push_back({"moon from space", c});
    out.back().cam.pos = m.pos + glm::normalize(msun + glm::cross(msun, north) * 0.9) * 8.0e5;
    out.back().cam.look_along(m.pos - out.back().cam.pos, north);
    out.push_back({"moon, standing, planet in the sky", camera_at(m, level(m, msite, 2000), 1.7, facing, -0.12)});
    return out;
}

static glm::vec3 paint(uint32_t i) {
    static const glm::vec3 c[] = {{0.45f, 0.30f, 0.13f}, {0.10f, 0.22f, 0.36f}, {0.50f, 0.12f, 0.06f}, {0.34f, 0.36f, 0.36f}, {0.12f, 0.28f, 0.16f}, {0.62f, 0.46f, 0.08f}};
    return c[i % std::size(c)];
}
// A pyramid of crates on the ground `ahead` metres before a camera, with a few balls on top.
static void pile(Sim& sim, const World& w, const Camera& c, double ahead) {
    const Body& b = w.nearest(c.pos);
    const dvec3 up = glm::normalize(c.pos - b.pos);
    dvec3 front = c.forward() - up * glm::dot(c.forward(), up);
    front = glm::length(front) > 1e-3 ? glm::normalize(front) : glm::normalize(glm::cross(up, dvec3(0.3, 1, 0.2)));
    const dvec3 right = glm::cross(front, up), mid = c.pos + front * ahead;
    const glm::dquat rot = glm::normalize(glm::quat_cast(glm::dmat3(right, up, -front)));
    auto ground = [&](const dvec3& p) { return glm::normalize(p - b.pos); };
    double high = -1e30;
    for (int x = -2; x <= 2; ++x) high = std::max(high, b.height(ground(mid + right * double(x))));
    const dvec3 base = b.pos + ground(mid) * (b.radius + high);
    constexpr float H = 0.45f;
    uint32_t n = 0;
    for (int row = 0; row < 5; ++row)
        for (int i = 0; i < 5 - row; ++i, ++n)
            sim.add({.pos = base + right * ((i - (4 - row) * 0.5) * (2 * H + 0.06)) + up * (H + 0.02 + row * (2 * H + 0.005)), .rot = rot, .half = glm::vec3(H), .color = paint(n * 7 + row), .density = 150});
    for (int i = 0; i < 3; ++i)
        sim.add({.kind = Thing::Ball, .pos = base + right * (i * 1.3 - 4.5) + up * (0.5 + i), .half = glm::vec3(0.3f + 0.1f * i), .color = paint(i + 2), .density = 200});
}
static uint32_t hurl(Sim& sim, const Camera& c, Thing::Kind kind, double speed) {
    static uint32_t n = 0;
    ThingSpec s;
    s.kind = kind;
    s.half = glm::vec3(kind == Thing::Ball ? 0.2f : 0.25f);
    s.pos = c.pos + c.forward() * 1.0;
    s.vel = c.vel + c.forward() * speed;
    s.rot = c.rot;
    s.color = paint(++n);
    s.density = kind == Thing::Ball ? 1200 : 300;
    return sim.add(s);
}

static void save_png(const std::string& path, VkExtent2D s, const std::vector<uint8_t>& rgba) {
    SDL_Surface* f = SDL_CreateSurfaceFrom(int(s.width), int(s.height), SDL_PIXELFORMAT_RGBA32, const_cast<uint8_t*>(rgba.data()), int(s.width) * 4);
    const bool ok = f && SDL_SavePNG(f, path.c_str());
    SDL_DestroySurface(f);
    if (!ok) throw std::runtime_error("cannot write " + path + ": " + SDL_GetError());
}

// Pictures of every place, each taken once its ground is complete.
static void shots(const Options& o, const World& world) {
    std::filesystem::create_directories(o.shots);
    Gpu gpu(nullptr, o.size, false, o.validate);
    Renderer r(gpu, world);
    int n = 0;
    struct Shot {
        std::string name;
        Scene scene;
    };
    std::vector<Shot> all;
    const auto spots = places(world);
    for (const Place& p : spots) all.push_back({p.name, {p.cam, {}, nullptr}});
    Person people[2];
    for (int k = 0; k < 2; ++k) {
        // Someone stands before a pile and has thrown a ball into it.
        Camera c = spots[k ? 5 : 3].cam;
        const Body& b = world.nearest(c.pos);
        const dvec3 up = glm::normalize(c.pos - b.pos), sun = glm::normalize(-c.pos);
        const dvec3 low = glm::normalize(sun - up * glm::dot(sun, up)), across = glm::cross(up, low);
        c.look_along(glm::normalize(across - low * 0.5 - up * 0.12), up);
        Sim sim(world);
        sim.enter(c.pos - up * Sim::EYES, c.forward());
        pile(sim, world, c, 8);
        for (int i = 0; i < 180; ++i) sim.step();
        hurl(sim, c, Thing::Ball, 16);
        for (int i = 0; i < 75; ++i) sim.step();
        people[k] = sim.person();
        c.pos = people[k].eyes;
        all.push_back({k ? "moon, a ball into crates" : "planet, a ball into crates", {c, sim.things(), &people[k]}});
    }
    for (const Shot& p : all) {
        const auto t0 = Clock::now();
        int settled = 0;
        while (settled < 3) {
            r.draw(p.scene, [](VkCommandBuffer) {});
            settled = r.stats.missing ? 0 : settled + 1;
            if (Clock::now() - t0 > std::chrono::seconds(30)) throw std::runtime_error(("ground never completes: " + p.name));
        }
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
        std::vector<uint8_t> rgba;
        gpu.read_back(rgba);
        const std::string path = o.shots + "/" + std::to_string(++n) + ".png";
        save_png(path, gpu.size, rgba);
        printf("%s  %-34s %4zu patches, complete after %4.0f ms, %.2f ms on the card\n", path.c_str(), p.name.c_str(), r.stats.patches, ms, gpu.gpu_ms);
    }
}

// Flies from space to the ground at 60 steps a second and says how well it kept up.
static void descent(const Options& o, const World& world) {
    std::filesystem::create_directories(o.descent);
    Gpu gpu(nullptr, o.size, false, o.validate);
    Renderer r(gpu, world);
    const Body& b = world.bodies[0];
    const dvec3 sun = glm::normalize(-b.pos), side = glm::normalize(glm::cross(sun, dvec3(0, 1, 0)));
    Camera c = camera_at(b, sun * 0.5 + side, 3e6, sun, 0);
    c.look_along(b.pos - c.pos, dvec3(0, 1, 0));
    for (int i = 0; i < 60; ++i) r.draw({c, {}, nullptr}, [](VkCommandBuffer) {});

    const int frames = 60 * 22;
    const double dt = 1 / 60.0;
    std::vector<double> cpu, card;
    size_t worst_missing = 0;
    int waiting = 0;
    auto next = Clock::now();
    for (int i = 0; i < frames; ++i) {
        // Down, then pulling up until the horizon is ahead.
        const double alt = b.altitude(c.pos);
        const dvec3 up = glm::normalize(c.pos - b.pos), ahead = glm::normalize(sun - up * glm::dot(sun, up));
        const double tilt = glm::smoothstep(std::log(3e6), std::log(300.0), std::log(std::max(alt, 1.0)));
        const double down = glm::mix(1.5, 0.12, tilt);
        c.look_along(ahead * std::cos(down) - up * std::sin(down), up);
        Camera::Input in;
        const dvec3 want = glm::normalize(ahead * 0.35 - up);
        in.move = alt > 30 ? glm::inverse(c.rot) * want : glm::inverse(c.rot) * ahead;
        c.step(world, in, dt);
        const auto t0 = Clock::now();
        r.draw({c, {}, nullptr}, [](VkCommandBuffer) {});
        cpu.push_back(std::chrono::duration<double, std::milli>(Clock::now() - t0).count());
        card.push_back(gpu.gpu_ms);
        worst_missing = std::max(worst_missing, r.stats.missing);
        waiting += r.stats.missing > 0;
        if (i % 120 == 0) {
            std::vector<uint8_t> rgba;
            gpu.read_back(rgba);
            char name[64];
            snprintf(name, sizeof name, "/descent_%02d.png", i / 120);
            save_png(o.descent + name, gpu.size, rgba);
            printf("%5.1f s  %10.0f m up, %4zu patches, %3zu awaited\n", i * dt, b.altitude(c.pos), r.stats.patches, r.stats.missing);
            next = Clock::now();
        }
        next += std::chrono::microseconds(16667);   // as a 60 Hz screen would
        std::this_thread::sleep_until(next);
    }
    std::sort(cpu.begin(), cpu.end());
    std::sort(card.begin(), card.end());
    auto at = [](auto& v, double q) { return v[size_t(double(v.size() - 1) * q)]; };
    printf("processor ms: middle %.2f, 99%% %.2f, worst %.2f\n", at(cpu, 0.5), at(cpu, 0.99), cpu.back());
    printf("card ms:      middle %.2f, 99%% %.2f, worst %.2f\n", at(card, 0.5), at(card, 0.99), card.back());
    printf("frames that waited for finer ground: %d of %d, most patches awaited %zu\n", waiting, frames, worst_missing);
}

static std::string metres(double m) {
    char s[48];
    if (m < 10e3)
        snprintf(s, sizeof s, "%.1f m", m);
    else if (m < 1e7)
        snprintf(s, sizeof s, "%.1f km", m / 1e3);
    else
        snprintf(s, sizeof s, "%.0f km", m / 1e3);
    return s;
}

struct Window {   // goes last, after everything that draws into it
    SDL_Window* window = nullptr;
    ~Window() {
        if (window) SDL_DestroyWindow(window);
        SDL_Quit();
    }
};

static void play(const Options& o, const World& world) {
    Window w;
    if (!SDL_Init(SDL_INIT_VIDEO)) throw std::runtime_error(SDL_GetError());
    w.window = SDL_CreateWindow("YD", int(o.size.width), int(o.size.height), SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!w.window) throw std::runtime_error(SDL_GetError());
    Gpu gpu(w.window, o.size, o.vsync, o.validate);
    Renderer r(gpu, world);

    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui_ImplSDL3_InitForVulkan(w.window);
    ImGui_ImplVulkan_InitInfo ii{};
    ii.ApiVersion = VK_API_VERSION_1_3;
    ii.Instance = gpu.instance;
    ii.PhysicalDevice = gpu.physical;
    ii.Device = gpu.device;
    ii.QueueFamily = gpu.family;
    ii.Queue = gpu.queue;
    ii.DescriptorPoolSize = 16;
    ii.MinImageCount = 2;
    ii.ImageCount = std::max(gpu.image_count, 2u);
    ii.UseDynamicRendering = true;
    ii.MinAllocationSize = 1024 * 1024;
    const VkFormat format = gpu.format;
    ii.PipelineInfoMain.PipelineRenderingCreateInfo = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    ii.PipelineInfoMain.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
    ii.PipelineInfoMain.PipelineRenderingCreateInfo.pColorAttachmentFormats = &format;
    ii.CheckVkResultFn = [](VkResult e) { vk_check(e, "Dear ImGui"); };
    ImGui_ImplVulkan_Init(&ii);

    const auto spots = places(world);
    Camera cam = spots[0].cam;
    Sim sim(world);
    auto land = [&] { sim.enter(cam.pos - glm::normalize(-world.gravity(cam.pos)) * Sim::EYES, cam.forward()); };
    bool run = true, held = false, info = true;
    auto hold = [&](bool on) {
        held = on;
        SDL_SetWindowRelativeMouseMode(w.window, on);
    };
    auto last = Clock::now();
    double smooth = 1 / 60.0;
    while (run) {
        Camera::Input in;
        Walk walk;
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            ImGui_ImplSDL3_ProcessEvent(&e);
            switch (e.type) {
            case SDL_EVENT_QUIT: run = false; break;
            case SDL_EVENT_WINDOW_FOCUS_LOST: hold(false); break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                if (held)
                    hurl(sim, cam, e.button.button == SDL_BUTTON_RIGHT ? Thing::Box : Thing::Ball, 14);
                else if (!ImGui::GetIO().WantCaptureMouse)
                    hold(true);
                break;
            case SDL_EVENT_MOUSE_MOTION:
                if (held) in.look += glm::dvec2(e.motion.xrel, e.motion.yrel) * 0.0018;
                break;
            case SDL_EVENT_MOUSE_WHEEL: cam.speed_scale = std::clamp(cam.speed_scale * std::pow(1.2, e.wheel.y), 0.05, 20.0); break;
            case SDL_EVENT_KEY_DOWN:
                if (e.key.repeat) break;
                if (e.key.scancode == SDL_SCANCODE_ESCAPE) {
                    if (held) hold(false);
                    else run = false;
                }
                if (e.key.scancode == SDL_SCANCODE_F) {
                    if (sim.present()) sim.leave();
                    else land();
                }
                if (e.key.scancode == SDL_SCANCODE_SPACE) walk.jump = true;
                if (e.key.scancode == SDL_SCANCODE_B) pile(sim, world, cam, 8);
                if (e.key.scancode == SDL_SCANCODE_C) sim.clear();
                if (e.key.scancode == SDL_SCANCODE_F1) info = !info;
                if (e.key.scancode == SDL_SCANCODE_F11) SDL_SetWindowFullscreen(w.window, !(SDL_GetWindowFlags(w.window) & SDL_WINDOW_FULLSCREEN));
                if (e.key.scancode >= SDL_SCANCODE_1 && e.key.scancode < SDL_SCANCODE_1 + int(spots.size())) {
                    const double scale = cam.speed_scale;
                    cam = spots[e.key.scancode - SDL_SCANCODE_1].cam;
                    cam.speed_scale = scale;
                    // On one's feet in the places to stand, flying in the others.
                    if (cam.pos == spots[3].cam.pos || cam.pos == spots[5].cam.pos) land();
                    else sim.leave();
                }
                break;
            default: break;
            }
        }
        const auto now = Clock::now();
        const double dt = std::min(std::chrono::duration<double>(now - last).count(), 0.1);
        last = now;
        smooth += (dt - smooth) * 0.05;

        const bool* k = SDL_GetKeyboardState(nullptr);
        auto axis = [&](SDL_Scancode plus, SDL_Scancode minus) { return double(k[plus]) - double(k[minus]); };
        in.move = {axis(SDL_SCANCODE_D, SDL_SCANCODE_A), axis(SDL_SCANCODE_SPACE, SDL_SCANCODE_LCTRL), axis(SDL_SCANCODE_S, SDL_SCANCODE_W)};
        in.roll = axis(SDL_SCANCODE_E, SDL_SCANCODE_Q);
        in.fast = k[SDL_SCANCODE_LSHIFT];
        if (sim.present()) {
            walk.move = {in.move.x, -in.move.z};
            walk.look = in.look;
            walk.run = in.fast;
            sim.want(walk);
        } else {
            cam.step(world, in, dt);
        }
        sim.advance(dt);
        Person me;
        if (sim.present()) {
            me = sim.person();
            cam.pos = me.eyes;
            cam.rot = me.rot;
            cam.vel = me.vel;
        }

        ImGui_ImplVulkan_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        if (info) {
            const Body& b = world.nearest(cam.pos);
            ImGui::SetNextWindowPos({12, 12});
            ImGui::SetNextWindowBgAlpha(0.45f);
            ImGui::Begin("info", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
            ImGui::Text("%s, %s above the ground", b.name, metres(b.altitude(cam.pos)).c_str());
            ImGui::Text("speed %s/s  (wheel: x%.2f)", metres(glm::length(cam.vel)).c_str(), cam.speed_scale);
            ImGui::Text("gravity %.2f m/s2, %s", glm::length(world.gravity(cam.pos)), !sim.present() ? "flying" : me.on_ground ? "on foot" : "falling");
            ImGui::Text("%zu things, %zu moving, physics %.2f ms a step", sim.stats.things, sim.stats.awake, sim.stats.ms);
            ImGui::Text("%.0f frames/s, card %.1f ms", 1 / smooth, gpu.gpu_ms);
            ImGui::Text("%zu patches, %zu awaited, %zu kept", r.stats.patches, r.stats.missing, r.stats.resident);
            ImGui::SliderFloat("exposure", &r.exposure, 0.2f, 50, "%.1f", ImGuiSliderFlags_Logarithmic);
            ImGui::TextDisabled("F: fly / on foot   WASD, Space, Shift: move, jump, run\nclick: look, then throw a ball, right: a crate\nB: pile of crates   C: clear   flying: Space Ctrl up down, Q E roll\n1-6: places   F1: this   F11: full screen   Esc: mouse, then quit");
            ImGui::End();
        }
        ImGui::Render();
        if (!r.draw({cam, sim.things(), sim.present() ? &me : nullptr}, [](VkCommandBuffer cmd) { ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), cmd); })) SDL_Delay(10);
    }
    vkDeviceWaitIdle(gpu.device);
    ImGui_ImplVulkan_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
}

int main(int argc, char** argv) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        const char* next = i + 1 < argc ? argv[i + 1] : nullptr;
        if (a == "--shots" && next) o.shots = argv[++i];
        else if (a == "--descent" && next) o.descent = argv[++i];
        else if (a == "--size" && next && sscanf(next, "%ux%u", &o.size.width, &o.size.height) == 2 && o.size.width && o.size.height) ++i;
        else if (a == "--no-vsync") o.vsync = false;
        else if (a == "--validate") o.validate = true;
        else {
            fprintf(stderr, "yd [--size 1600x900] [--no-vsync] [--validate] [--shots folder | --descent folder]\n");
            return 2;
        }
    }
    try {
        const World world;
        if (!o.shots.empty()) shots(o, world);
        else if (!o.descent.empty()) descent(o, world);
        else play(o, world);
    } catch (const std::exception& e) {
        fprintf(stderr, "%s\n", e.what());
        return 1;
    }
    if (Gpu::complaints) fprintf(stderr, "%d complaints from the validation layer\n", Gpu::complaints);
    return Gpu::complaints != 0;
}
