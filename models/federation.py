"""Read the same display swatches as the runtime and shader."""
from pathlib import Path

palette = {}
for line in Path(__file__).with_suffix('.inc').read_text().splitlines():
    if line.startswith('#define '):
        _, name, rgb = line.split(maxsplit=2)
        palette[name] = tuple(map(int, rgb.split(',')))

NAVY = palette['IPF_NAVY']
SILVER = palette['IPF_SILVER']
