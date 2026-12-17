#pragma once
// Cockpit panels (SpacecraftSDK.md "Cockpit panels"): the controls a person works and what each position does in the
// simulation, gauge needles and switch levers posed as joints, lamps and screens tied to state, and procedures:
// checklists the pilot follows by hand, or that an assisted run operates step by step with the same checks. CPU only,
// no Vulkan: the game draws what this says.
//
// Expressions are short text read at load: terms joined by `&` (and), alternatives by `|` (or, lower precedence), each
// term `[!]name[:subject][ op number]` with op one of < <= > >= == !=. A term without op holds when its value is not 0.
//   component: on powered working level temp fill condition output draw generated        (on:battery, temp:apu<900)
//   compartment: pressure room_temp o2 co2 · joint: joint · opening: open shut · control: control guard
//   switch: switch · alert: alert (how many alerts with that code) · procedure: running done
//   ship: generated_w demand_w served_w battery_w battery (stored share) alerts time, and from flight (Flight below)
//   airspeed altitude clearance vertical_speed heading pitch roll aoa g q mass thrust propellant outside_pa speed
//   seated weight_on_wheels; clock_s clock_m (the ship's clock, wrapping at 60); a bare number is itself.
#include "systems.h"

#include <optional>

namespace craft {

struct Flight {                     // what the systems do not know: the game's last step (Vessel::readings)
    double airspeed = 0, altitude = 0, clearance = 0, vertical_speed = 0, heading = 0, pitch = 0, roll = 0, aoa = 0;
    double g = 1, q = 0, mass = 0, thrust = 0, propellant = 0, outside_pa = 0, speed = 0;
    bool seated = false, weight_on_wheels = false;
};

struct Term {
    std::string name, subject;
    int index = -1;                 // the subject resolved (component, compartment, joint, opening, control, procedure)
    std::string op;                 // "" truthy, or < <= > >= == !=
    double value = 0, constant = 0;
    bool negate = false;
};
struct Expression {
    std::string text;
    std::vector<std::vector<Term>> any;   // or of ands; empty: always true
    bool empty() const { return any.empty(); }
};
// "" parses to the empty (always true) expression. On failure `why` starts with PANEL_EXPR or PANEL_REF.
std::optional<Expression> parse_expression(const Definition& d, const std::string& text, std::string& why);

class Panel;
struct Scope {                      // what an expression is read against
    const Definition& d;
    const State& s;
    const Snapshot& sn;
    const Flight& f;
    const Panel* panel = nullptr;   // procedures (running, done); null: 0
};
double value(const Scope& at, const Term& t);
bool holds(const Scope& at, const Expression& e, std::string* why = nullptr);   // why: the first term that failed
double number(const Scope& at, const Expression& e);   // a lone term's value, else 1 or 0

// The parts and switches controls own, set from their positions (fresh() uses it: as built is as the controls say).
void apply_controls(const Definition& d, State& s);
// PANEL_EXPR, PANEL_REF, PANEL_POSITION, PANEL_OWNER (see schema codes); FOLLOW_SCHEDULE for a gauge scale out of order.
void check_panel(const Definition& d, std::vector<Diagnostic>& out);

class Panel {
public:
    explicit Panel(const Definition& d);

    // A person works control `c`: dir +1 (E) forward, -1 back. A guarded switch lifts its guard first and shuts it as
    // it goes off; a two-position switch flips; a rotary or lever steps (forward wraps past the last position on a
    // rotary); a button is pressed and springs back. Returns what happened, for the screen, or "REFUSED: why".
    std::string operate(Systems& sys, const Flight& f, int c, int dir = 1);
    // Straight to a position (assisted runs, tests). A guarded switch lifts its guard on the way. Refusals as operate.
    std::string set(Systems& sys, const Flight& f, int c, int position);
    int position(const State& s, int c) const;
    bool guard(const State& s, int c) const;

    // After Systems::step: buttons spring back, effects reach their parts and switches, levers and needles are posed,
    // lamps are read, and an assisted run takes its next step.
    void step(Systems& sys, const Flight& f, double dt);

    double lamp(int indicator) const { return lamps_[size_t(indicator)]; }   // 0 dark .. 1 lit, after step()
    bool powered(int display) const { return screens_[size_t(display)]; }
    int page(const State& s, int display) const;                       // index into its pages
    // A pilot input a control commands (Effect "command"): position / (positions - 1), the first such control.
    std::optional<double> command(const State& s, const std::string& input) const;
    int owner(int component) const;                                    // the first control owning a part, -1 none

    // Procedures. An assisted run operates each step's control once its needs hold and waits for its done; it fails
    // when either takes longer than the step's wait (a missing prerequisite or a fault), and stops there.
    struct Run {
        int procedure = -1, step = 0;
        double waited = 0, pace = 0;
        bool active = false, failed = false, finished = false;
        std::string status;          // what it is doing or why it stopped
    };
    std::string run(const Systems& sys, const Flight& f, int procedure);   // "" started; refusal otherwise
    void stop(const std::string& why);
    const Run& running() const { return run_; }
    bool step_done(const Scope& at, int procedure, int step) const;
    int current(const Scope& at, int procedure) const;                 // first step not done; steps.size() when all are
    std::string waiting_for(const Scope& at, int procedure) const;     // the current step's unmet need, "" none
    double pace_s = 0.6;            // an assisted run operates one control at most this often

    // What happened, for sound and the screen: switch, guard, button, refused, lamp_on, lamp_off, step, finished, failed.
    struct Event { std::string kind, subject, detail; int position = 0; };
    std::vector<Event> take_events() { std::vector<Event> e; e.swap(events_); return e; }

    const Expression& reads(int joint) const { return reads_[size_t(joint)]; }
    const Definition& definition() const { return d_; }

private:
    const Definition& d_;
    std::vector<Expression> enable_, when_, lamp_power_, screen_power_, reads_, gauge_power_;
    std::vector<std::vector<Expression>> needs_, done_;
    std::vector<double> lamps_, held_;
    std::vector<char> screens_;
    Run run_;
    std::vector<Event> events_;
    void effects(Systems& sys);
    void pose(Systems& sys, const Scope& at, double dt);
    void advance(Systems& sys, const Flight& f, double dt);
    void press(Systems& sys, const Flight& f, int c);
};

}  // namespace craft
