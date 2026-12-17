# Context, not exported: the study's compiled cockpit (tub, panel, consoles, seat, inceptors, control pieces) at its
# ship placements, read only (ydb.native), and the shared player body seated at the design eye.
import json, os
REPO = os.path.normpath(os.path.join(ws.path, '..', '..', '..'))
SHIP = os.path.join(REPO, 'build', 'assets', 'craft', 'msf33_study', 'msf33_study.ship.json')
ctx = bpy.data.collections.new('context'); bpy.context.scene.collection.children.link(ctx)
study = ydb.native.ship_assets(SHIP, select=lambda i: i.startswith('msf33_cockpit') or i.startswith('piece_'), collection=ctx)
body = ydb.figure.Body()
R = json.load(open(os.path.join(ws.path, 'references', 'reach.json')))   # tools/production_authoring/msf33_cockpit_reach.py
st = R['seat']
# The design eye puts the pelvis 0.275 m inside the seat back; the pose is drawn resting on the cushions instead
pilot, _ = ydb.figure.onto_seat(ydb.figure.seated(body, R['study_estimate']['eye']), st['back_origin'], st['recline'],
                                st['back_face'], st['pan_top'], st['pan_z'])
pilot_ob = ydb.figure.add_to_scene(pilot, 'pilot', ctx)
pilot_ob.data.materials.append(material('pilot'))
