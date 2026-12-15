// Feed the Blender clothing check actual motions and resolved visible triangle ranges.
#include "figure.h"
#include "travel.h"
#include <fstream>
#include <iomanip>

int main(int argc, char** argv) {
    if (argc != 2) return 1;
    std::ofstream out(argv[1]);
    out << std::setprecision(9);
    const auto& mesh = body_file();
    World world;
    Sim sim(world);
    const auto cam = places(world)[3].cam;
    const auto up = glm::normalize(cam.pos - world.bodies.front().pos);
    sim.enter(cam.pos - up * Sim::EYES, cam.forward());
    for (int action = 0; action < 3; ++action) {
        if (action == 1) sim.want({{0, 1}, {}, true});
        if (action == 2) {
            sim.want({});
            sim.put_ship(cam.pos, cam.forward(), 900);
            sim.board();
        }
        for (int i = 0; i < 120; ++i) sim.advance(1.0 / 60);
        for (const auto& who : people()) {
            Figure f;
            f.look = who.look;
            for (int i = 0; i < 60; ++i) f.follow(sim, sim.person(), {}, false, 1.0 / 60);
            const Pose& pose = f.pose();
            const auto mask = mesh.hides(pose.wears);
            const auto shape = BUILD_SHAPES[size_t(pose.build)];
            out << who.name << '\n' << action << ' ' << shape.x << ' ' << shape.y << ' ' << shape.z << ' ' << shape.w << '\n';
            for (const auto& m : pose.moved)
                for (int col = 0; col < 4; ++col)
                    for (int row = 0; row < 3; ++row) out << m[col][row] << ' ';
            out << '\n';
            for (const auto& p : mesh.parts)
                if (pose.visible(p, mask, false)) out << int(p.slot) << ' ' << p.first << ' ' << p.count << ' ';
            out << '\n';
        }
    }
    out.close();
    return out.fail();
}
