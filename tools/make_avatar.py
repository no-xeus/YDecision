"""Makes the avatar with MPFB (MakeHuman, CC0) and writes assets/avatar/avatar.glb.

    ~/Projects/avatar/blender.sh --background --python tools/make_avatar.py

Garments are objects of their own. The skin below each is cut out as Skin_<garment>: show that when the garment
comes off. Undershorts are part of the body.
"""
import os
import addon_utils
import bmesh
import bpy
import numpy as np

addon_utils.enable("bl_ext.user_default.mpfb", default_set=True)
from bl_ext.user_default.mpfb.services.humanservice import HumanService
from bl_ext.user_default.mpfb.services.locationservice import LocationService

HEIGHT = 1.80
LOOK = {"gender": 1.0, "age": 0.54, "muscle": 0.68, "weight": 0.47, "proportions": 0.7, "height": 0.5,
        "cupsize": 0.5, "firmness": 0.5, "race": {"asian": 0.0, "caucasian": 1.0, "african": 0.0}}
SKIN = "young_caucasian_male"
SHIRT = (0.42, 0.13, 0.06)     # colour; its own picture has a logo on it
SUIT, SHOES, HAIR = "male_casualsuit06", "shoes06", "short02"

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DATA = LocationService.get_user_data()


def asset(kind, name, ext="mhclo"):
    return os.path.join(DATA, kind, name, name + "." + ext)


def tall(body):
    """Metres from sole to crown, without the helper geometry."""
    group = body.vertex_groups["body"].index
    mesh = body.evaluated_get(bpy.context.evaluated_depsgraph_get()).data
    zs = [v.co.z for v in mesh.vertices if any(g.group == group for g in v.groups)]
    return max(zs) - min(zs)


def human():
    """The height slider isn't in metres, so close in on it."""
    low, high = 0.3, 0.9
    for _ in range(9):
        LOOK["height"] = (low + high) / 2
        body = HumanService.create_human(macro_detail_dict=LOOK, feet_on_ground=False)
        got = tall(body)
        low, high = (LOOK["height"], high) if got < HEIGHT else (low, LOOK["height"])
        bpy.data.objects.remove(body, do_unlink=True)
    body = HumanService.create_human(macro_detail_dict=LOOK, feet_on_ground=True)
    print("height slider %.3f: %.3f m" % (LOOK["height"], tall(body)))
    return body


def build():
    for o in list(bpy.data.objects):
        bpy.data.objects.remove(o, do_unlink=True)
    body = human()
    rig = HumanService.add_builtin_rig(body, "game_engine")
    HumanService.set_character_skin(asset("skins", SKIN, "mhmat"), body, skin_type="GAMEENGINE")

    def wear(kind, name, what):
        return HumanService.add_mhclo_asset(asset(kind, name), body, asset_type=what, subdiv_levels=0,
                                            material_type="GAMEENGINE")
    parts = {"Suit": wear("clothes", SUIT, "Clothes"), "Shoes": wear("clothes", SHOES, "Clothes"),
             "Hair": wear("hair", HAIR, "Hair"), "Eyes": wear("eyes", "low-poly", "Eyes"),
             "Brows": wear("eyebrows", "eyebrow001", "Eyebrows"),
             "Lashes": wear("eyelashes", "eyelashes01", "Eyelashes")}
    return body, rig, parts


def settle(obj):
    """Shape keys and masks become plain mesh; the skeleton stays a modifier."""
    bpy.context.view_layer.objects.active = obj
    if obj.data.shape_keys:
        obj.shape_key_add(name="now", from_mix=True)
        for k in list(obj.data.shape_keys.key_blocks)[:-1]:
            obj.shape_key_remove(k)
        obj.shape_key_remove(obj.data.shape_keys.key_blocks[0])
    for m in list(obj.modifiers):
        if m.type != "ARMATURE":
            obj.modifiers.remove(m)


def in_group(obj, name):
    g = obj.vertex_groups.get(name)
    if g is None:
        raise RuntimeError("%s has no group %s" % (obj.name, name))
    return {v.index for v in obj.data.vertices if any(x.group == g.index and x.weight > 0.5 for x in v.groups)}


def split(obj, pick):
    """Moves every face into the object pick(face) names. Normals are kept, so the cuts don't show."""
    bpy.context.view_layer.objects.active = obj
    obj.data.normals_split_custom_set([tuple(n.vector) for n in obj.data.corner_normals])
    names = [pick(f) for f in obj.data.polygons]
    out = {}
    for name in sorted(set(n for n in names if n)):
        new = obj.copy()
        new.data = obj.data.copy()
        new.name = new.data.name = name
        bpy.context.collection.objects.link(new)
        bm = bmesh.new()
        bm.from_mesh(new.data)
        bm.faces.ensure_lookup_table()
        bmesh.ops.delete(bm, geom=[bm.faces[i] for i, n in enumerate(names) if n != name], context="FACES")
        bm.to_mesh(new.data)
        bm.free()
        out[name] = new
    bpy.data.objects.remove(obj, do_unlink=True)
    return out


def islands(mesh):
    """For each vertex, a number shared by everything it is joined to."""
    up = list(range(len(mesh.vertices)))

    def find(a):
        while up[a] != a:
            up[a] = up[up[a]]
            a = up[a]
        return a
    for e in mesh.edges:
        up[find(e.vertices[0])] = find(e.vertices[1])
    return [find(i) for i in range(len(up))]


def material(name, mhmat, rough, tint=None, clip=False):
    """Plain picture + normal map, which is all glTF carries over."""
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nodes, links = m.node_tree.nodes, m.node_tree.links
    out = nodes["Principled BSDF"]
    out.inputs["Roughness"].default_value = rough
    if tint:
        out.inputs["Base Color"].default_value = tint
        return m
    here = os.path.dirname(mhmat)
    maps = {}
    for line in open(mhmat, encoding="utf-8"):
        word = line.split()
        if len(word) == 2 and word[0] in ("diffuseTexture", "normalmapTexture"):
            maps[word[0]] = os.path.normpath(os.path.join(here, word[1]))
    print(name, {k: os.path.basename(v) for k, v in maps.items()})
    for kind, path in maps.items():
        if not os.path.exists(path):
            print("  missing", path)
            continue
        image = bpy.data.images.load(path)
        if max(image.size) > 2048:
            image.scale(2048, 2048)
        tex = nodes.new("ShaderNodeTexImage")
        tex.image = image
        if kind == "diffuseTexture":
            links.new(tex.outputs["Color"], out.inputs["Base Color"])
            if clip:
                links.new(tex.outputs["Alpha"], out.inputs["Alpha"])
        else:
            image.colorspace_settings.name = "Non-Color"
            bump = nodes.new("ShaderNodeNormalMap")
            links.new(tex.outputs["Color"], bump.inputs["Color"])
            links.new(bump.outputs["Normal"], out.inputs["Normal"])
    return m


def plain(name, mhmat, colour):
    """One colour, shaded by the garment's own folds."""
    m = material(name, mhmat, 0.9)
    tex = next(n for n in m.node_tree.nodes if n.type == "TEX_IMAGE" and n.image.colorspace_settings.name != "Non-Color")
    ao = bpy.data.images.load(mhmat.replace(".mhmat", "_ao.png"))
    ao.scale(1024, 1024)
    px = np.empty(1024 * 1024 * 4, dtype=np.float32)
    ao.pixels.foreach_get(px)
    px = px.reshape(-1, 4)
    shade = px[:, :1].copy()
    px[:, :3] = shade * np.array([c ** (1 / 2.2) for c in colour], dtype=np.float32)
    px[:, 3] = 1
    new = bpy.data.images.new(name + "_colour", 1024, 1024)
    new.pixels.foreach_set(px.ravel())
    new.pack()
    tex.image = new
    return m


def skin_with(obj, *mats):
    obj.data.materials.clear()
    for m in mats:
        obj.data.materials.append(m)


def finish(body, rig, parts):
    rig.name = rig.data.name = "Rig"
    for o in [body, *parts.values()]:
        settle(o)
    bones = rig.data.bones
    suit = parts.pop("Suit")
    piece = islands(suit.data)
    tops = {}
    for v in suit.data.vertices:
        tops[piece[v.index]] = max(tops.get(piece[v.index], -1), v.co.z)
    print("suit pieces, highest point:", sorted(round(z, 2) for z in tops.values()))
    chest = bones["spine_03"].head_local.z
    waist = max(z for z in tops.values() if z < chest) - 0.035     # a little below the top of the trousers
    thigh, knee = bones["thigh_l"].head_local.z, bones["calf_l"].head_local.z
    hem = thigh + (knee - thigh) * 0.42

    under_suit, under_shoes = in_group(body, "Delete." + SUIT), in_group(body, "Delete." + SHOES)
    real = in_group(body, "body")
    hands = {g.index for g in body.vertex_groups if g.name.startswith(("upperarm", "lowerarm", "hand", "clavicle", "thumb", "index", "middle", "ring", "pinky"))}

    skin = material("Skin", asset("skins", SKIN, "mhmat"), 0.55)
    shorts = material("Undershorts", "", 0.9, tint=(0.02, 0.022, 0.03, 1))
    skin_with(body, skin, shorts)
    mesh = body.data

    def arm(v):
        return sum(g.weight for g in mesh.vertices[v].groups if g.group in hands) > 0.5
    for f in mesh.polygons:
        z = sum(mesh.vertices[v].co.z for v in f.vertices) / len(f.vertices)
        f.material_index = 1 if hem < z < waist and not any(arm(v) for v in f.vertices) else 0

    def region(f):
        vs = f.vertices
        if not all(v in real for v in vs):
            return None
        if all(v in under_shoes for v in vs):
            return "Skin_Shoes"
        if all(v in under_suit for v in vs):
            z = sum(mesh.vertices[v].co.z for v in vs) / len(vs)
            return "Skin_Shirt" if z > waist or any(arm(v) for v in vs) else "Skin_Trousers"
        return "Skin"
    out = split(body, region)

    skin_with(suit, material("Denim", asset("clothes", SUIT, "mhmat"), 0.9))
    out.update(split(suit, lambda f: "Shirt" if tops[piece[f.vertices[0]]] > chest else "Trousers"))
    for v, n in [(v, v.normal.copy()) for v in out["Shirt"].data.vertices]:
        v.co += n * 0.004     # loose enough that no skin comes through
    skin_with(out["Shirt"], plain("Shirt", asset("clothes", SUIT, "mhmat"), SHIRT))

    looks = {"Shoes": (asset("clothes", SHOES, "mhmat"), 0.6, False), "Hair": (asset("hair", HAIR, "mhmat"), 0.95, True),
             "Eyes": (os.path.join(DATA, "eyes", "materials", "brownlight.mhmat"), 0.08, False),
             "Brows": (asset("eyebrows", "eyebrow001", "mhmat"), 0.8, True),
             "Lashes": (asset("eyelashes", "eyelashes01", "mhmat"), 0.8, True)}
    for name, o in parts.items():
        o.name = o.data.name = name
        path, rough, clip = looks[name]
        skin_with(o, material(name, path, rough, clip=clip))
        out[name] = o

    deform = {b.name for b in bones}
    for o in out.values():
        for g in list(o.vertex_groups):
            if g.name not in deform:
                o.vertex_groups.remove(g)
        o.parent = rig
        print("%-14s %5d faces" % (o.name, len(o.data.polygons)))
    return out


if __name__ == "__main__":
    body, rig, parts = build()
    finish(body, rig, parts)
    to = os.path.join(ROOT, "assets", "avatar")
    os.makedirs(to, exist_ok=True)
    bpy.ops.wm.save_as_mainfile(filepath=os.path.expanduser("~/Projects/avatar/avatar.blend"))
    bpy.ops.export_scene.gltf(filepath=os.path.join(to, "avatar.glb"), export_format="GLB", export_animations=False,
                              export_influence_nb=4, export_image_format="AUTO", export_yup=True)
