#pragma once
// Inside of Proxy, for sim.cpp and proxy.cpp only.
#include "proxy.h"
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>

struct Proxy::Jolt {
    JPH::ShapeRefC shape;
};
void start_jolt();   // the factory and types, once; sim.cpp
