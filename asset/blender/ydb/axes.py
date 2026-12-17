"""Ship and asset axes (x right, y up, z back: -z is the front) against Blender's (x right, y forward, z up).

glTF exported with export_yup=True turns Blender (x, y, z) into (x, z, -y), which is exactly ship space: a model built
nose along +Y in Blender arrives nose along -z in the asset, with no further rotation. tools/craft_blender.py uses
the same mapping.
"""


def to_blender(p):
    """ship (x, y, z) -> Blender (x, -z, y)"""
    return (p[0], -p[2], p[1])


def to_ship(b):
    """Blender (x, y, z) -> ship (x, z, -y)"""
    return (b[0], b[2], -b[1])
