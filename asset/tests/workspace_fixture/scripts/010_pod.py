# A 1.2 m pod along ship -z (Blender +Y). Each section is the x >= 0 half: keel (key 0), chine (key 1), crown (key 2).
# The chine is a crease at the back (sharpness 1) and fades to a smooth curve at the front (0): the angular-to-curved transition.
S = ydb.surface
secs = []
for st, w, h, sharp in ((-0.6, 0.20, 0.16, 1.0), (-0.2, 0.22, 0.18, 1.0), (0.2, 0.18, 0.16, 0.4), (0.55, 0.06, 0.07, 0.0)):
    secs.append(S.Section([[0, -h * 0.6], [w, 0.0], [0, h]], sharp=[0, sharp, 0], station=st))
pod = S.loft('pod.shell', secs, span_samples=8, between=6, mirror_x=True, tip=(0, 0.0, 0.62), collection=piece('pod'))
pod.data.materials.append(material('skin'))
landmark('nose_tip', (0, 0.0, -0.62))
landmark('chine_aft', (0.20, 0.0, 0.6))
socket('mount', (0, 0.16, 0.0), (0, 1, 0))
