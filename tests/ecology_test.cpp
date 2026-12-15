#include "ecology.h"
#include <chrono>
#include <sstream>
#include <iostream>
#include <stdexcept>

static void check(bool ok) {
    if (!ok) throw std::runtime_error("ecology regression");
}
static std::string snapshot(const Ecology& e) {
    std::ostringstream o;
    e.save(o);
    return o.str();
}
int main() {
    Ecology a(1e6);
    a.clock.acceleration = 10;
    for (int i = -32; i < 32; ++i)
        for (int j = -32; j < 32; ++j) a.set({128,i,j}, {20,3,1,7,.25});
    a.set(Ecology::nearest({1,1,0}),{10});
    check(std::abs(a.sample({1,1+1e-10,0}).water_mm-10)<1e-6);
    check(std::abs(a.sample({1,1-1e-10,0}).water_mm-10)<1e-6);
    Ecology b = a;
    auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 360; ++i) a.advance(3000000, 100);
    while (a.advance(0,100)) {}
    auto updated = std::chrono::steady_clock::now();
    auto data = snapshot(a);
    auto saved = std::chrono::steady_clock::now();
    std::cout << "12291 updates ms " << std::chrono::duration<double,std::milli>(updated-start).count()
              << " save ms " << std::chrono::duration<double,std::milli>(saved-updated).count() << " bytes " << data.size() << '\n';
    check(b.advance(1080000000,5) == 5);
    Ecology resumed(1e6);
    std::istringstream input(snapshot(b));
    check(resumed.load(input));
    while (resumed.advance(0,19)) {}
    check(snapshot(resumed)==data && resumed.sample({1,0,0}).water_mm == 26);
    for (auto bad : {data.substr(0,data.size()/2), data+"junk", std::string("YDREG 2 1000000 0 1 0")}) {
        std::istringstream in(bad);
        check(!resumed.load(in) && snapshot(resumed)==data);
    }
}
