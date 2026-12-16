#!/usr/bin/env python3
"""Spacecraft SDK S10 benchmark fixtures, generated deterministically:

  bench_hybrid_40   ~40 m dual-environment walkable vessel: two decks, two sectors, wings, ramp hold, keel crawlway
  bench_capital_400 ~400 m capital structural prototype: eight 50 m sectors, four decks and a keel maintenance tunnel,
                    connected corridors with sector bulkheads, stairs and lifts per sector, a two-deck hangar,
                    armoury, ammunition store, engineering, bridge

Scale and architecture benchmarks, not designs: rooms are representative boxes placed along the corridors, the rest
of the hull volume is structure. Every room that exists is reachable and validated; nothing claims finished interiors.
Values are test presets (preset "test"); no faction, manufacturer or lore. Usage:
  python3 -B tools/craft_bench.py OUT_DIR          (CTest regenerates into the build tree and checks the committed copies)
"""
import json, os, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import craft_format

CATALOG = '../catalog/test_parts.json'
TYPES = [
    {'id': 'bench_wing', 'family': 'aero_surface', 'mass_kg': 2400, 'size': [12.0, 0.4, 6.0],
     'capabilities': {'area_m2': 70, 'normal': [0, 1, 0], 'set_deg': 2, 'aspect_ratio': 5, 'cd0': 0.015, 'stall_deg': 14}},
    {'id': 'bench_fin', 'family': 'aero_surface', 'mass_kg': 400, 'size': [0.3, 4.0, 3.0],
     'capabilities': {'area_m2': 12, 'normal': [1, 0, 0], 'control': 'yaw', 'control_deg': 20, 'aspect_ratio': 2}},
    {'id': 'bench_elevator', 'family': 'aero_surface', 'mass_kg': 300, 'size': [8.0, 0.2, 2.0],
     'capabilities': {'area_m2': 16, 'normal': [0, 1, 0], 'set_deg': -3, 'control': 'pitch', 'control_deg': 20, 'aspect_ratio': 4}},
]


class Ship:
    def __init__(self, sid, name, env, size_class, dims, crew):
        self.d = {'format': 'ydship/1', 'id': sid, 'name': name, 'preset': 'test',
                  'provenance': 'Spacecraft SDK S10 benchmark fixture from tools/craft_bench.py; representative spaces only, '
                                'not a design. No faction or manufacturer assigned.',
                  'role': 'benchmark', 'environment': env, 'size_class': size_class,
                  'dimensions': dict(zip(('length', 'width', 'height'), dims)), 'crew': crew, 'catalogs': [CATALOG],
                  'structure': [], 'sectors': [], 'decks': [], 'compartments': [], 'openings': [], 'components': [],
                  'connections': []}

    def box(self, a, b): return {'min': [round(x, 3) for x in a], 'max': [round(x, 3) for x in b]}
    def sector(self, i, a, b): self.d['sectors'].append({'id': i, 'box': self.box(a, b)})
    def deck(self, i, y, h, sector=None):
        x = {'id': i, 'floor_y': y, 'height': h}
        if sector: x['sector'] = sector
        self.d['decks'].append(x)

    def room(self, i, kind, deck, a, b, **kw):
        r = {'id': i, 'kind': kind, 'deck': deck, 'volumes': [self.box(a, b)]}
        r.update(kw)
        self.d['compartments'].append(r)
        return i

    def opening(self, i, kind, a, b, at, w, h, **kw):
        o = {'id': i, 'kind': kind, 'between': [a, b], 'at': [round(x, 3) for x in at], 'size': {'width': w, 'height': h}}
        o.update(kw)
        self.d['openings'].append(o)

    def part(self, i, t, at, room=None, **kw):
        c = {'id': i, 'type': t, 'at': [round(x, 3) for x in at]}
        if room: c['compartment'] = room
        c.update(kw)
        self.d['components'].append(c)
        return i

    def damage(self, i, room, a, b, components=(), connections=()):
        """A damage region with the tug's layer stack (test materials), so hits, breaches and repairs can be shown."""
        layers = [{'kind': 'armour', 'material': 'test_plate', 'thickness_m': 0.02}, {'kind': 'structure', 'material': 'test_alloy', 'thickness_m': 0.012},
                  {'kind': 'utility', 'material': 'test_routing', 'thickness_m': 0.1}, {'kind': 'insulation', 'material': 'test_foam', 'thickness_m': 0.05},
                  {'kind': 'finish', 'material': 'test_panel', 'thickness_m': 0.01}]
        self.d.setdefault('damage_regions', []).append({'id': i, 'box': self.box(a, b), 'compartment': room, 'layers': layers,
                                                        'components': list(components), 'connections': list(connections)})

    def link(self, i, net, a, b, **kw):
        k = {'id': i, 'network': net, 'from': a, 'to': b}
        k.update(kw)
        self.d['connections'].append(k)


def plant(s, tag, room, x0, z0, bus, radiator_at):
    """A reactor with its fuel, a coolant loop to an outside radiator, power into `bus`."""
    # Service space of the reactor: 1.2 m each side, 1.4 m fore and aft; fuel and pump sit beyond it along z.
    s.part(f'reactor_{tag}', 'test_reactor_s', [x0, 0, z0], room)
    s.part(f'fuel_cell_{tag}', 'test_fuel_cell', [x0, 0, z0 - 1.8], room)
    s.part(f'cool_pump_{tag}', 'test_coolant_pump', [x0, 0, z0 + 1.8], room)
    s.part(f'radiator_{tag}', 'test_radiator', radiator_at)
    s.link(f'fuel_{tag}', 'reactor_fuel', f'fuel_cell_{tag}.out', f'reactor_{tag}.fuel')
    s.link(f'cool_a_{tag}', 'coolant', f'reactor_{tag}.cool_out', f'cool_pump_{tag}.in')
    s.link(f'cool_b_{tag}', 'coolant', f'cool_pump_{tag}.out', f'radiator_{tag}.in', concealed=True)
    s.link(f'cool_c_{tag}', 'coolant', f'radiator_{tag}.out', f'reactor_{tag}.cool_in', concealed=True)
    s.link(f'power_{tag}', 'power', f'reactor_{tag}.out', f'{bus}.in')
    s.link(f'pump_power_{tag}', 'power', f'{bus}.out', f'cool_pump_{tag}.power')


def drive(s, tag, room, at, bus, tanks, radiator_at, pumps_at=None):
    """A main thruster fed from `tanks` through a pump and valve, cooled by its own loop. Pumps in `room` at `pumps_at`
    (x, z of the first; the others follow 1.4 m aft), else ahead of the thruster."""
    px, pz = pumps_at or (at[0], at[2] - 7.8)
    s.part(f'engine_{tag}', 'test_main_thruster', at)
    s.part(f'feed_pump_{tag}', 'test_pump', [px, 0, pz + 2.8], room)
    s.part(f'feed_valve_{tag}', 'test_valve', [px, 0, pz + 1.4], room)
    s.part(f'engine_cool_pump_{tag}', 'test_coolant_pump', [px, 0, pz], room)
    s.part(f'engine_radiator_{tag}', 'test_radiator', radiator_at)
    for t in tanks: s.link(f'feed_{t}_{tag}', 'propellant', f'{t}.out', f'feed_pump_{tag}.in', concealed=True)
    s.link(f'feed_{tag}', 'propellant', f'feed_pump_{tag}.out', f'engine_{tag}.propellant', isolator=f'feed_valve_{tag}')
    s.link(f'engine_cool_a_{tag}', 'coolant', f'engine_{tag}.cool_out', f'engine_cool_pump_{tag}.in')
    s.link(f'engine_cool_b_{tag}', 'coolant', f'engine_cool_pump_{tag}.out', f'engine_radiator_{tag}.in', concealed=True)
    s.link(f'engine_cool_c_{tag}', 'coolant', f'engine_radiator_{tag}.out', f'engine_{tag}.cool_in', concealed=True)
    for p in (f'engine_{tag}', f'feed_pump_{tag}', f'feed_valve_{tag}', f'engine_cool_pump_{tag}'):
        s.link(f'{bus}_{p}', 'power', f'{bus}.out', f'{p}.power')
    s.link(f'data_engine_{tag}', 'data', 'flight_computer.data', f'engine_{tag}.data')


def powered(s, bus, part):
    s.link(f'{bus}_{part}', 'power', f'{bus}.out', f'{part}.power')


def hybrid():
    s = Ship('bench_hybrid_40', 'Dual-environment walkable vessel (SDK S10 benchmark)', 'both', 'medium', (40, 34, 10),
             {'min': 2, 'max': 6, 'passengers': 4})
    s.d['types'] = TYPES
    s.d['aero'] = {'front_m2': 30, 'side_m2': 120, 'top_m2': 300, 'cd_front': 0.3, 'cd_side': 0.9, 'cd_top': 1.1}
    s.d['structure'] = [{'id': 'hull', 'box': s.box([-4, -1.6, -20], [4, 6.2, 18]), 'mass_kg': 60000, 'hollow': 0.1},
                        {'id': 'engine_frame', 'box': s.box([-5, -1, 14], [5, 4, 20]), 'mass_kg': 8000}]
    s.sector('fore', [-4.5, -2, -21], [4.5, 7, -2])
    s.sector('aft', [-4.5, -2, -2], [4.5, 7, 21])
    s.deck('keel', -1.4, 1.0)
    s.deck('lower', 0, 2.6)
    s.deck('upper', 2.8, 2.6)
    W = 1.1   # corridor half width
    # Upper deck: cockpit, corridor, quarters, mess. Lower deck: corridor, hold, engine room, airlock. Keel crawlway.
    s.room('cockpit', 'cockpit', 'upper', [-2.5, 2.8, -18], [2.5, 5.4, -13])
    s.room('corridor_upper', 'corridor', 'upper', [-W, 2.8, -13], [W, 5.4, 6])
    s.room('quarters_port', 'quarters', 'upper', [-3.8, 2.8, -12], [-W, 5.4, -6])
    s.room('quarters_starboard', 'quarters', 'upper', [W, 2.8, -12], [3.8, 5.4, -6])
    s.room('mess', 'mess', 'upper', [-3.8, 2.8, -5], [-W, 5.4, 1])
    s.room('galley', 'galley', 'upper', [W, 2.8, -5], [3.8, 5.4, 1])
    s.room('corridor_lower', 'corridor', 'lower', [-W, 0, -13], [W, 2.6, 6])
    s.room('airlock', 'airlock', 'lower', [W, 0, -12], [3.6, 2.6, -9.5])
    s.room('medical', 'medical', 'lower', [-3.8, 0, -12], [-W, 2.6, -7])
    s.room('hold', 'cargo', 'lower', [-3.8, 0, 6], [3.8, 2.6, 16], cargo_clearance=[2.4, 2.2, 3.0])
    s.room('engine_room', 'engine_room', 'lower', [W, 0, -6], [3.8, 2.6, 6])
    s.room('crawlway', 'maintenance', 'keel', [-0.8, -1.4, -13], [0.8, -0.4, 14], crawl=True)
    door = dict(seals=True, normally='open', fail='shut')
    s.opening('cockpit_door', 'door', 'cockpit', 'corridor_upper', [0, 3.8, -13], 0.9, 2.0, **door)
    for r, x, z in (('quarters_port', -W, -9), ('quarters_starboard', W, -9), ('mess', -W, -2), ('galley', W, -2)):
        s.opening(f'{r}_door', 'door', 'corridor_upper', r, [x, 3.8, z], 0.9, 2.0, **door)
    s.opening('stair', 'stair', 'corridor_lower', 'corridor_upper', [0, 2.7, 2], 1.0, 2.1)
    s.opening('lift', 'lift', 'corridor_lower', 'corridor_upper', [0, 2.7, -10], 1.2, 2.1)
    s.opening('medical_door', 'door', 'corridor_lower', 'medical', [-W, 1, -9], 0.9, 2.0, **door)
    s.opening('engine_door', 'door', 'corridor_lower', 'engine_room', [W, 1.1, -0.25], 2.0, 2.2, **door)   # reactors leave this way
    s.opening('hold_door', 'door', 'corridor_lower', 'hold', [0, 1.2, 6], 2.0, 2.4, **door)
    s.opening('lock_inner', 'airlock_door', 'corridor_lower', 'airlock', [W, 1, -10.75], 0.9, 2.0, seals=True)
    s.opening('lock_outer', 'airlock_door', 'airlock', 'exterior', [3.6, 1, -10.75], 0.9, 2.0, seals=True)
    s.opening('ramp', 'ramp', 'hold', 'exterior', [0, 1.25, 16], 3.0, 2.4, seals=True)
    s.opening('crawl_hatch_fore', 'shaft_hatch', 'corridor_lower', 'crawlway', [0, -0.2, -11], 0.8, 0.8)
    s.opening('crawl_hatch_aft', 'shaft_hatch', 'hold', 'crawlway', [0, -0.2, 12], 0.8, 0.8)
    # Systems.
    s.part('helm', 'test_helm', [0, 2.8, -16.5], 'cockpit')
    s.part('flight_computer', 'test_flight_computer', [1.6, 3.4, -17], 'cockpit')
    s.part('bus', 'test_bus', [1.5, 0, 5.6], 'engine_room')
    s.part('battery', 'test_battery', [3.3, 0, 5.5], 'engine_room')
    s.link('battery_bus', 'power', 'battery.io', 'bus.in')
    plant(s, 'a', 'engine_room', 2.45, -3.0, 'bus', [-6, 4.6, 10])
    plant(s, 'b', 'engine_room', 2.45, 2.5, 'bus', [6, 4.6, 10])
    s.part('tank_port', 'test_propellant_tank', [-3, -0.8, 8])
    s.part('tank_starboard', 'test_propellant_tank', [3, -0.8, 8])
    drive(s, 'port', 'hold', [-2.4, 1, 19], 'bus', ['tank_port', 'tank_starboard'], [-6, 4.6, 0])
    drive(s, 'starboard', 'hold', [2.4, 1, 19], 'bus', ['tank_port', 'tank_starboard'], [6, 4.6, 0])
    s.part('jump_drive', 'test_jump_drive', [-3, 4.4, 10])
    s.part('gravity', 'test_gravity', [0, -0.3, -3])
    s.part('o2_recycler', 'test_o2_recycler', [-3.2, 2.8, 0.4], 'mess')
    s.part('nanotech', 'test_nanotech', [1.6, 0, -5.4], 'engine_room')
    s.part('attitude_wheels', 'test_reaction_wheel', [-3, 4.4, 12], params={'torque_nm': 1.5e6})
    s.damage('engine_room_starboard', 'engine_room', [3.5, 0, -5.5], [4.1, 2.6, 5.5], ['battery'], ['battery_bus'])
    for p in ('flight_computer', 'jump_drive', 'gravity', 'o2_recycler', 'nanotech', 'attitude_wheels'): powered(s, 'bus', p)
    s.link('data_bus', 'data', 'flight_computer.data', 'bus.data')
    for b in ('quarters_port', 'quarters_starboard'):
        s.part(f'bunk_{b}', 'test_bunk', [(-2.9 if 'port' in b else 2.9), 2.8, -9], b)
    s.part('wing_port', 'bench_wing', [-10.5, 1.0, 2])
    s.part('wing_starboard', 'bench_wing', [10.5, 1.0, 2])
    s.part('fin', 'bench_fin', [0, 8.2, 16])
    s.part('elevator', 'bench_elevator', [0, 6.4, 18])
    return s


def capital():
    L, SEC, DECKS, PITCH, H = 400.0, 8, 4, 3.4, 3.0
    s = Ship('bench_capital_400', 'Capital structural prototype (SDK S10 benchmark)', 'vacuum', 'flagship', (400, 88, 40),
             {'min': 40, 'max': 400, 'passengers': 0})
    s.d['structure'] = [{'id': 'keel_spine', 'box': s.box([-12, -3, -200], [12, 14, 200]), 'mass_kg': 6.0e7, 'hollow': 0.3},
                        {'id': 'flight_deck', 'box': s.box([-44, -3, -60], [-12, 8, 60]), 'mass_kg': 1.5e7, 'hollow': 0.6},
                        {'id': 'engine_block', 'box': s.box([-20, -6, 170], [20, 18, 200]), 'mass_kg': 2.0e7, 'hollow': 0.2}]
    seclen = L / SEC
    W = 1.2
    s.deck('keel', -1.4, 1.0)
    for k in range(DECKS): s.deck(f'd{k}', k * PITCH, H)
    door = dict(seals=True, normally='open', fail='shut')
    for i in range(SEC):
        z0, z1 = -L / 2 + i * seclen, -L / 2 + (i + 1) * seclen
        s.sector(f's{i}', [-44, -3, z0], [44, 20, z1])
        # Keel tunnel: a crawl way the length of the sector, hatches into the next sector's and up into the corridor.
        s.room(f'keel_{i}', 'maintenance', 'keel', [-0.8, -1.4, z0], [0.8, -0.4, z1], crawl=True)
        if i: s.opening(f'keel_hatch_{i}', 'shaft_hatch', f'keel_{i - 1}', f'keel_{i}', [0, -0.9, z0], 0.8, 0.8, seals=True)
        s.opening(f'keel_access_{i}', 'shaft_hatch', f'corridor_{i}_0', f'keel_{i}', [0, -0.2, z0 + 6], 0.8, 0.8)
        for k in range(DECKS):
            y = k * PITCH
            c = s.room(f'corridor_{i}_{k}', 'corridor', f'd{k}', [-W, y, z0], [W, y + H, z1])
            if i: s.opening(f'bulkhead_{i}_{k}', 'door', f'corridor_{i - 1}_{k}', c, [0, y + 1, z0], 1.2, 2.1, **door)
            if k:
                s.opening(f'stair_{i}_{k}', 'stair', f'corridor_{i}_{k - 1}', c, [0, y - 0.2, z0 + 12], 1.2, 2.1)
                s.opening(f'lift_{i}_{k}', 'lift', f'corridor_{i}_{k - 1}', c, [0, y - 0.2, z0 + 30], 1.4, 2.1)
            # Representative side rooms, 8 m along the corridor; kinds by sector and deck.
            for side, sx in (('p', -1), ('s', 1)):
                for j, zr in enumerate((z0 + 4, z0 + 36)):
                    if i in (3, 4) and side == 'p' and k < 2: continue   # the hangar is here
                    if i == 7 and k == 0: continue                        # engineering
                    kind = room_kind(i, k, side, j)
                    rid = f'{kind}_{i}_{k}_{side}{j}'
                    a, b = (sorted([sx * W, sx * 9.0]))
                    s.room(rid, kind, f'd{k}', [a, y, zr], [b, y + H, zr + 8])
                    s.opening(f'{rid}_door', 'door', c, rid, [sx * W, y + 1, zr + 4], 0.9, 2.0, **door)
                    furnish(s, rid, kind, sx, y, zr)
    # Hangar: two decks high on the port side of sectors 3 and 4, open to space through a large door.
    hz0, hz1 = -L / 2 + 3 * seclen + 2, -L / 2 + 5 * seclen - 2
    s.room('hangar', 'hangar', 'd0', [-40, 0, hz0], [-W, PITCH + H, hz1], cargo_clearance=[14, 5, 18])
    s.opening('hangar_door_3', 'door', 'corridor_3_0', 'hangar', [-W, 1, hz0 + 10], 2.0, 2.4, **door)
    s.opening('hangar_door_4', 'door', 'corridor_4_0', 'hangar', [-W, 1, hz1 - 10], 2.0, 2.4, **door)
    s.opening('hangar_gallery', 'door', 'corridor_3_1', 'hangar', [-W, PITCH + 1, hz0 + 20], 0.9, 2.0, **door)
    s.opening('hangar_space_door', 'door', 'hangar', 'exterior', [-40, 3.2, 0], 40.0, 6.0, seals=True)
    s.room('airlock_fore', 'airlock', 'd0', [W, 0, -L / 2 + 20], [5, H, -L / 2 + 24])
    s.opening('lock_fore_inner', 'airlock_door', 'corridor_0_0', 'airlock_fore', [W, 1, -L / 2 + 22], 0.9, 2.0, seals=True)
    s.opening('lock_fore_outer', 'airlock_door', 'airlock_fore', 'exterior', [5, 1, -L / 2 + 22], 0.9, 2.0, seals=True)
    # Engineering: two long rooms either side of sector 7's corridor, each with an outboard removal hatch.
    ez0 = -L / 2 + 7 * seclen
    for side, sx in (('port', -1), ('starboard', 1)):
        a, b = sorted([sx * W, sx * 9.0])
        s.room(f'engine_{side}', 'engine_room', 'd0', [a, 0, ez0 + 4], [b, H, ez0 + 48])
        s.opening(f'engine_{side}_door', 'door', 'corridor_7_0', f'engine_{side}', [sx * W, 1.1, ez0 + 26], 2.0, 2.2, **door)
        s.opening(f'engine_{side}_hatch', 'hatch', f'engine_{side}', 'exterior', [sx * 9.0, 1.1, ez0 + 26], 2.0, 2.2, seals=True)
    s.part('helm', 'test_helm', [3, 3 * PITCH, -L / 2 + 6], 'bridge_0_3_s0')
    s.part('flight_computer', 'test_flight_computer', [5, 3 * PITCH + 0.6, -L / 2 + 7], 'bridge_0_3_s0')
    s.part('main_bus', 'test_bus', [2.0, 0, ez0 + 44], 'engine_starboard')
    s.part('battery', 'test_battery', [2.2, 0, ez0 + 46], 'engine_starboard')
    s.link('battery_bus', 'power', 'battery.io', 'main_bus.in')
    for n in range(4):
        sx = -1 if n % 2 else 1
        plant(s, f'r{n}', 'engine_port' if sx < 0 else 'engine_starboard', sx * 5.1, ez0 + 10 + 12 * (n // 2), 'main_bus',
              [sx * 42, 8 + 2 * n, 150 + n * 9])
    prev = 'main_bus'
    for i in reversed(range(SEC)):
        z0 = -L / 2 + i * seclen
        b = s.part(f'bus_{i}', 'test_bus', [W - 0.35, 0, z0 + 46], f'corridor_{i}_0')
        s.link(f'chain_{i}', 'power', f'{prev}.out', f'{b}.in')
        prev = b
        g = s.part(f'gravity_{i}', 'test_gravity', [0, -2.2, z0 + 25])
        o = s.part(f'o2_{i}', 'test_o2_recycler', [-W + 0.45, 0, z0 + 42], f'corridor_{i}_0')
        for p in (g, o): powered(s, b, p)
    tanks = []
    for n in range(4):
        t = s.part(f'tank_{n}', 'test_propellant_tank', [(-1 if n % 2 else 1) * 16, 2 + (n // 2) * 4, 160])
        tanks.append(t)
    for n in range(4):
        sx = -1 if n % 2 else 1
        drive(s, f'm{n}', 'engine_port' if sx < 0 else 'engine_starboard', [sx * (6 + 6 * (n // 2)), 6, 198.5], 'main_bus', tanks,
              [sx * 42, 0 + 2 * n, 110 + 9 * n], pumps_at=(sx * (3.0 + 4.0 * (n // 2)), ez0 + 34))
    s.part('jump_drive', 'test_jump_drive', [0, 15, 150])
    s.part('nanotech', 'test_nanotech', [0, 15, 140])
    s.part('attitude_wheels', 'test_reaction_wheel', [0, 15, 130], params={'torque_nm': 4e9})
    s.damage('engine_port_outboard', 'engine_port', [-9.6, 0, 156], [-8.6, 3, 176])
    for p in ('flight_computer', 'jump_drive', 'nanotech', 'attitude_wheels'): powered(s, 'main_bus', p)
    s.link('data_bus', 'data', 'flight_computer.data', 'main_bus.data')
    return s


def room_kind(i, k, side, j):
    if i == 0 and k == 3: return 'bridge'
    if i == 7 and k == 1: return 'utility'
    if i == 2 and k == 0: return 'armoury' if side == 'p' else 'ammunition'
    if i == 5 and k == 0: return 'ammunition' if side == 'p' else 'armoury'
    if i == 1 and k == 2: return 'galley' if j == 0 else 'mess'
    if i == 6 and k == 2: return 'medical'
    if k == 1 and i in (5, 6): return 'storage'
    return 'quarters'


def furnish(s, rid, kind, sx, y, zr):
    if kind == 'quarters':
        for n in range(3): s.part(f'bunk_{rid}_{n}', 'test_bunk', [sx * 8.4, y, zr + 1.2 + n * 2.6], rid)
    elif kind in ('mess', 'galley'):
        for n in range(2): s.part(f'seat_{rid}_{n}', 'test_seat', [sx * 7.6, y, zr + 2 + n * 3], rid)


def main(out):
    os.makedirs(out, exist_ok=True)
    for s in (hybrid(), capital()):
        with open(os.path.join(out, s.d['id'] + '.ship.json'), 'w') as f:
            f.write(craft_format.render(craft_format.parse(json.dumps(s.d)), 0, 150) + '\n')


if __name__ == '__main__':
    main(sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), '..', 'craft', 'ships'))
