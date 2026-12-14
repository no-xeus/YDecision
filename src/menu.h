#pragma once
// The map to jump from: pick a body, a place on it, how high, and how to arrive.
#include "travel.h"
#include <optional>

class Menu {
public:
    bool open = false;

    Menu(const World& world, std::string file);   // where the user's own places are kept
    struct Order {
        Spot to;
        Way way;
    };
    void show(const Sim& sim, const Camera& cam);      // opens, with the body one is at
    std::optional<Order> draw(const Sim& sim, const Camera& cam);

private:
    void chart(const Sim& sim, const Camera& cam);

    const World& world_;
    std::string file_;
    std::vector<Spot> own_;
    std::vector<std::vector<glm::vec3>> charts_;       // of each body, made when first seen
    Spot to_;
    int way_ = 1;
    float high_ = 2000;
    char name_[48] = "";
    bool unsaved_ = false;
};
