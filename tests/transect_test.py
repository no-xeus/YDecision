"""The centre sample must see the tunnel ceiling and upper walkable roof."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

tool, recipe, directory = sys.argv[1:]


def run(path, samples=129, success=True):
    result = subprocess.run([tool, path, directory, '128', str(samples)], capture_output=True)
    if success:
        result.check_returncode()
        return json.loads(result.stdout)
    assert result.returncode and json.loads(result.stderr)['geometry_error']


data = run(recipe)
assert data == run(recipe) and data['format'] == 'yd-transect/1'
points = data['samples']
assert len(points) == 129
assert points[0]['cleared'] and points[0]['first_rock_m'] is None
assert not points[-1]['cleared']
assert 3.5 < points[64]['first_rock_m'] < 4.5
assert 5.6 < points[64]['top_rock_m'] < 6
assert points[64]['cleared'] and points[64]['water_m'] == 0
run(recipe, 1026, False)
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp) / 'bad.json'
    area = json.loads(Path(recipe).read_text())
    for bad in ([dict(offset=[0,0], turn=0, half=[-1,2])],
                area['clearings'] * 31, [dict(half=[2,2])]):
        area['clearings'] = bad
        path.write_text(json.dumps(area))
        run(path, success=False)
