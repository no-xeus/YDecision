"""MSF-33 cockpit layout rules (tools/msf33/cockpit.py): the nose seen over the coaming, controls within reach, panel
instruments apart, console controls on their panels, and the seat putting the SDK's eye on the design eye."""
import math
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from msf33 import cockpit as c   # noqa: E402

# Reach from the nearer shoulder, metres (1.8 m pilot, estimate): hands-on controls nearer than switches on the panel.
REACH = {"stick": 0.70, "throttle": 0.60, "lever": 0.80, "breakers": 0.70, "console": 0.82, "panel": 0.87}


class Layout(unittest.TestCase):
    def test_nose_seen_over_the_coaming(self):
        coaming, nose = c.sightline()
        self.assertGreater(coaming, nose, "the coaming hides the nose")
        self.assertLess(coaming, 20.0, "over-nose view steeper than 20 deg")

    def test_reach(self):
        kinds = {x["id"]: x["kind"] for x in c.controls()}
        for cid, d in c.reach().items():
            k = kinds[cid]
            group = k if k in ("stick", "throttle", "lever", "breakers") else ("panel" if cid.startswith(("master", "mfd")) else "console")
            self.assertLessEqual(d, REACH[group], f"{cid} ({group}) {d} m from the shoulder")

    def test_panel_instruments_apart(self):
        # Gauges with their bezels and screws, the two displays with their adapters, the gear handle's lamps and slot.
        circles = [(u, v, d / 2 + 0.008) for _, u, v, d, _ in c.GAUGES]
        boxes = [(s * c.MFD["u"], c.MFD["v"], c.MFD["size"] / 2 + 0.015) for s in (-1, 1)]
        for i, (u, v, r) in enumerate(circles):
            for (u2, v2, r2) in circles[i + 1:]:
                self.assertGreater(math.hypot(u - u2, v - v2), r + r2 - 1e-9, f"gauges at {u},{v} and {u2},{v2} overlap")
            for (bu, bv, h) in boxes:
                dx, dy = max(abs(u - bu) - h, 0), max(abs(v - bv) - h, 0)
                self.assertGreater(math.hypot(dx, dy), r - 1e-9, f"gauge at {u},{v} on a display")
            self.assertLess(abs(u) + r, c.PANEL["w"] / 2 - 0.016 + 1e-9)
            self.assertLess(abs(v) + r, c.PANEL["h"] / 2 - 0.016 + 1e-9)
        for (bu, bv, h) in boxes:
            gu, gv = c.GEAR_HANDLE["u"], c.GEAR_HANDLE["v"]
            self.assertTrue(abs(gu - bu) > h or abs(gv - bv) > h + 0.07, "the gear handle stands on a display")

    def test_console_controls_on_their_panels(self):
        half_u, half_v = 0.29 / 2, (c.CONSOLE["pitch"] - 0.004) / 2
        for (side, k), (_, items) in c.CONSOLE_LAYOUT.items():
            self.assertLess(k, c.CONSOLE["panels"])
            p = c.console_plate(side, k)
            for kind, cid in items:
                if kind == "breakers":
                    continue
                entry = next(x for x in c.controls() if x["id"] == cid)
                d = [entry["at"][i] - p.o[i] for i in range(3)]
                u = sum(d[i] * p.u[i] for i in range(3))
                v = sum(d[i] * p.v[i] for i in range(3))
                self.assertLess(abs(u), half_u, cid)
                self.assertLess(abs(v), half_v, cid)

    def test_unique_ids(self):
        ids = [x["id"] for x in c.controls()]
        self.assertEqual(len(ids), len(set(ids)))
        names = [p["name"] for p in c.parts()]
        self.assertEqual(len(names), len(set(names)), "part names repeat")

    def test_seat_puts_the_eye_on_the_design_eye(self):
        at = c.seat_at()
        eye = (at[0], at[1] + 1.15, at[2] + 0.05)        # Vessel::seat: eyes = at + (0, 1.15, 0.05) for an upright seat
        self.assertLess(math.dist(eye, c.EYE), 1e-6)


if __name__ == "__main__":
    unittest.main()
