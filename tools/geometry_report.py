"""Summarise native --only geometry and --descent captures. Keep the last 64 settled frames."""
import json
from pathlib import Path
import sys


def report(folder):
    result = {}
    for path in sorted(folder.glob("*.jsonl")):
        rows = [json.loads(line) for line in path.read_text().splitlines()]
        flight = path.stem == "descent"
        samples = rows if flight else rows[-64:]
        if len(samples) != (1320 if flight else 64) or (not flight and any(x['missing'] for x in samples)):
            raise ValueError(f"incomplete {path}")
        def percentiles(key):
            values = sorted(x[key] for x in samples)
            return [round(values[round((len(values)-1)*q)], 4) for q in (.5, .95, .99)]
        draws = rows[-1]['patches']
        result[path.stem] = dict(
            frames=len(rows), eye=rows[-1]['eye'], cpu_ms=percentiles('cpu_ms'),
            wall_ms=percentiles('wall_ms'), gpu_ms=percentiles('gpu_ms'),
            terrain_draws=draws, vertices=4485*draws, triangles=8704*draws,
            peak_vram=max(x['vram_bytes'] for x in rows), peak_resident=max(x['resident'] for x in rows),
            uploaded_bytes=sum(x['uploaded'] for x in rows)*4485*40,
            pending_frames=sum(bool(x['missing']) for x in rows), peak_pending=max(x['missing'] for x in rows),
            settle_render_ms=None if flight else round(sum(x['wall_ms'] for x in rows[:-64]), 3))
    if len(result) != 46:
        raise ValueError("expected 45 views and a descent")
    return result


if __name__ == "__main__":
    print(json.dumps(report(Path(sys.argv[1])), indent=2))
