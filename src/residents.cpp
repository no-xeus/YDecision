#include "residents.h"
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

using glm::dvec3;

Residents::Residents(const World& world, const std::vector<Place>& sites, const std::string& folder) : world_(world) {
    if (!folder.empty()) {
        progress_file_ = (std::filesystem::path(folder) / "dispatch.txt").string();
        int stage;
        if (std::ifstream in(progress_file_); in >> stage && stage >= 0 && stage <= 3) delivery_ = stage;
    }
    auto add = [&](size_t site, const char* id, const char* name, double side, double distance, double radius, double phase) {
        const Camera& cam = sites.at(site).cam;
        const Body& ground = world.nearest(cam.pos);
        const dvec3 up = glm::normalize(cam.pos - ground.pos);
        const dvec3 right = glm::normalize(glm::cross(cam.forward(), up)), forward = glm::cross(up, right);
        const dvec3 home = cam.pos + forward * distance + right * side;
        for (const auto& who : people()) {
            if (std::string_view(who.name) != name) continue;
            Wardrobe wardrobe{id, name, {}, who.look, who.look, who.look};
            if (!folder.empty()) {
                wardrobe.path = (std::filesystem::path(folder) / ("resident-" + wardrobe.id + ".txt")).string();
                if (std::ifstream in(wardrobe.path); in)
                    wardrobe.saved = wardrobe.current = Look::read({std::istreambuf_iterator<char>(in), {}}, who.look);
            }
            actors_.push_back({ground, home, forward, right, radius, phase, wardrobe, Figure{}});
            return;
        }
        throw std::runtime_error(std::string("Missing resident preset ") + name);
    };
    add(3, "planet-01", "Ship technician", -1.6, 5, 0, 0);
    add(3, "planet-02", "Lift mechanic", 3.25, 5.4, 1.65, 3.14);
    add(5, "moon-01", "Federation officer", 1.6, 5, 0, 2);
    add(5, "moon-02", "Full replacement", -3.25, 5.4, 1.65, 0);
    add(6, "rail-01", "Itinerant grower", -1.6, 5, 0, 1);
    add(6, "rail-02", "Pathfinder", 1.7, 5.4, 1.0, 3.14);
    add(7, "transit-01", "Commuter", -1.6, 5, 0, 1);
    add(7, "transit-02", "Courier", 3.25, 5.4, 1.65, 3.14);
}

bool Residents::Wardrobe::save() {
    failed = path.empty() || !current.save(path);
    if (!failed) saved = current;
    return !failed;
}

static constexpr double RANGE = 65;

std::vector<Residents::Wardrobe*> Residents::nearby(const dvec3& eye) {
    std::vector<Wardrobe*> result;
    for (auto& actor : actors_)
        if (glm::length(actor.home - eye) <= RANGE) result.push_back(&actor.wardrobe);
    return result;
}

std::vector<const Pose*> Residents::update(const dvec3& eye, double time, double dt) {
    bodies_.clear();
    std::vector<const Pose*> poses;
    for (auto& a : actors_) {
        if (glm::length(a.home - eye) > RANGE) {
            if (a.active) a.figure.start_over();
            a.active = false;
            continue;
        }
        // Wait when the player blocks a route, without jumping forward when it clears.
        bool stopped = false;
        if (a.active && a.radius > 0) {
            const double trial = a.phase + (time - a.waited) * 0.72;
            const dvec3 next = a.home + a.radius * (a.right * std::cos(trial) + a.forward * std::sin(trial));
            const dvec3 delta = eye - next, up = glm::normalize(a.home - a.ground.pos);
            stopped = std::abs(glm::dot(delta, up)) < 1.8 && glm::length(delta - up * glm::dot(delta, up)) < .88;
            if (stopped) a.waited += dt;
        }
        const double angle = a.phase + (time - a.waited) * 0.72;
        const dvec3 radial = a.right * std::cos(angle) + a.forward * std::sin(angle);
        const dvec3 tangent = a.forward * std::cos(angle) - a.right * std::sin(angle);
        Person me;
        me.up = glm::normalize(a.home + a.radius * radial - a.ground.pos);
        me.feet = a.ground.pos + me.up * (a.ground.radius + a.ground.height(me.up));
        me.eyes = me.feet + me.up * Sim::EYES;
        me.going = me.wish = me.vel = tangent * (stopped ? 0.0 : 0.72 * a.radius);
        me.on_ground = true;
        me.air = world_.air(me.eyes);
        me.grip = a.ground.pull;
        dvec3 facing = a.radius > 0 ? tangent : -a.forward + a.right * (0.4 * std::sin(time + a.phase));
        const dvec3 visitor = eye - me.eyes;
        const dvec3 level = visitor - me.up * glm::dot(me.up, visitor);
        if ((stopped || a.radius == 0) && glm::length(visitor) < 3 && glm::length(level) > .2)
            facing = level;
        me.rot = glm::quatLookAt(glm::normalize(facing), me.up);
        bodies_.push_back(me);
        a.last = me.eyes;
        a.figure.look = a.wardrobe.current;
        poses.push_back(&a.figure.on_surface(a.ground, me, dt));
        a.active = true;
    }
    return poses;
}

const Residents::Wardrobe* Residents::facing(const Person& player) const {
    if (player.aboard || player.seated) return nullptr;
    const dvec3 look = player.rot * dvec3(0,0,-1);
    const Wardrobe* found = nullptr;
    double best = 2.8;
    for (const auto& a : actors_) {
        if (!a.active) continue;
        const dvec3 delta = a.last - player.eyes - player.up * .23;
        const double d = glm::length(delta);
        if (d < best && glm::dot(look, delta) > .84 * d) {
            best = d;
            found = &a.wardrobe;
        }
    }
    return found;
}

const char* Residents::objective() const {
    if (delivery_ == 1) return "Take the pump seal to the grower at the rail settlement [7]";
    if (delivery_ == 2) return "Bring the signed receipt to the technician [4]";
    return nullptr;
}

std::string Residents::advance_delivery(int stage, const char* reply) {
    delivery_ = stage;
    if (progress_file_.empty()) return reply;
    const auto temp = progress_file_ + ".tmp";
    std::ofstream out(temp);
    out << stage << '\n';
    out.close();
    std::error_code error;
    if (out) {
        std::filesystem::rename(temp, progress_file_, error);
        if (!error) return reply;
        std::filesystem::remove(temp, error);
    }
    return std::string(reply) + " (Could not save dispatch progress.)";
}

std::string Residents::talk(const Wardrobe& who) {
    if (who.id == "planet-01") {
        if (delivery_ == 2) {
            return advance_delivery(3, "Receipt logged. The settlement has water again. Thanks for the run.");
        }
        if (delivery_ == 3) return "The new seal is holding. Good work.";
        return advance_delivery(1, "The growers need this seal for their pump. Take it to the rail settlement.");
    }
    if (who.id == "rail-01") {
        if (delivery_ == 1) {
            return advance_delivery(2, "A perfect fit. Give this signed receipt to the technician.");
        }
        return delivery_ == 0 ? "The pump leaks. Ask the technician at landing site 4 for a seal." : "Water is flowing again.";
    }
    if (who.id == "planet-02") return "The technician handles dispatch. Check beside the service bench.";
    if (who.id == "rail-02") return "The grower keeps the pumps running. Look by the bench.";
    if (who.id == "transit-01") return "The rail settlement is past the ridge. Take the stop marked 7.";
    if (who.id == "transit-02") return "I carry dispatches between the port and these apartments.";
    if (who.id == "moon-01") return "Welcome to the lunar post. Keep the centre lane clear for arrivals.";
    return "Dock inspection underway. Speak to the officer at the gate.";
}
