"""Summarise native --only geometry and --descent captures. Keep the last 64 settled frames."""
import json
import math
from pathlib import Path


LOCAL = {f"geometry-local-{i}" for i in range(5)}


def validate_frames(rows):
    for i, frame in enumerate(rows):
        if frame.get("frame") != i or "resident" not in frame or any(isinstance(v, float) and not math.isfinite(v) for v in frame.values()):
            raise ValueError(f"invalid sample {i}")
        if "admitted_ms" in frame and (not 1 <= frame["dispatches"] <= 16 or
                                        frame["admitted_ms"] < frame["latency_ms"] or
                                        bool(frame["stones"]) != bool(frame["stone_calls"]) or
                                        frame["stone_calls"] > frame["stones"] or
                                        frame["draw_calls"] < frame["patches"] + frame["stone_calls"]):
            raise ValueError(f"inconsistent streaming or draw counters at frame {i}")
        for key, limit in (("resident", 4096), ("patches", frame["resident"]), ("uploaded", 64),
                           ("pending", 384), ("stones", 16384), ("stone_calls", 2), ("flora_patches", 2048), ("plants", 216000),
                           ("grass_detail", min(512, frame.get("plants", 0)))):
            if not 0 <= frame.get(key, 0) <= limit:
                raise ValueError(f"{key} outside budget at frame {i}")


def report(folder, *, flight_only=False):
    result = {}
    for path in sorted(folder.glob("*.jsonl")):
        rows = [json.loads(line) for line in path.read_text().splitlines()]
        validate_frames(rows)
        flight = path.stem in ("descent", "turns")
        samples = rows if flight else rows[-64:]
        if len(samples) != {"descent":1320, "turns":240}.get(path.stem, 64) or (not flight and any(x['missing'] for x in samples)):
            raise ValueError(f"incomplete {path}")
        def percentiles(key):
            values = sorted(x[key] for x in samples)
            return [round(values[round((len(values)-1)*q)], 4) for q in (.5, .95, .99)]
        draws = rows[-1]['patches']
        result[path.stem] = dict(
            frames=len(rows), eye=rows[-1]['eye'], cpu_ms=percentiles('cpu_ms'),
            wall_ms=percentiles('wall_ms'), gpu_ms=percentiles('gpu_ms'),
            peak_draws=max(x["patches"] for x in rows), terrain_draws=draws, vertices=4485*draws, triangles=8704*draws,
            peak_vram=max(x['vram_bytes'] for x in rows), peak_resident=max(x['resident'] for x in rows),
            uploaded_bytes=sum(x['uploaded'] for x in rows)*4485*40,
            pending_frames=sum(bool(x['missing']) for x in rows), peak_pending=max(x['missing'] for x in rows),
            settle_render_ms=None if flight else round(sum(x['wall_ms'] for x in rows[:-64]), 3))
        entry = result[path.stem]
        if "rotation" in rows[-1]:
            entry.update(rotation=rows[-1]["rotation"], fov=rows[-1]["fov"])
        if "admitted_ms" in rows[-1]:
            entry.update(peak_queue_to_staging_ms=max(x["admitted_ms"] for x in rows),
                         peak_gpu_copy_ms=max(x["gpu_copy_ms"] for x in rows),
                         draw_calls=rows[-1]["draw_calls"], dispatches=rows[-1]["dispatches"],
                         peak_draw_calls=max(x["draw_calls"] for x in rows),
                         peak_dispatches=max(x["dispatches"] for x in rows),
                         stones=rows[-1]["stones"], stone_calls=rows[-1]["stone_calls"],
                         peak_asset_geometry_bytes=max(x["asset_geometry_bytes"] for x in rows),
                         peak_asset_pending=max(x["asset_pending"] for x in rows),
                         asset_refused=rows[-1]["asset_refused"])
        if "plants" in rows[-1]:
            installed = sum(x["uploaded"] for x in rows)
            entry.update(
                visible_plants=rows[-1]["plants"], peak_plants=max(x["plants"] for x in rows),
                flora_indirect_draws=(5 if "grass_detail" in rows[-1] else 4) if rows[-1]["flora_patches"] else 0,
                peak_grass_detail=max((x.get("grass_detail", 0) for x in rows)) if "grass_detail" in rows[-1] else None,
                flora_dispatches=int(bool(rows[-1]["flora_patches"])),
                pending_high=max(x["pending"] for x in rows),
                worker_ms_per_patch=round(sum(x["build_ms"] for x in rows)/installed, 4) if installed else None,
                peak_worker_latency_ms=round(max(x["latency_ms"] for x in rows), 4),
                peak_staging_ms=round(max(x["staging_ms"] for x in rows), 4),
                split_children=sum(x["split_children"] for x in rows),
                merged_parents=sum(x["merged_parents"] for x in rows))
    if flight_only:
        if set(result) != {"descent", "turns"}:
            raise ValueError("expected only descent and turns")
        return result
    if set(result) == LOCAL:
        return result
    if len(result) != 47:
        raise ValueError("expected 45 views, descent and turns")
    return result


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--flight", action="store_true", help="require exactly one descent and reversal")
    args = parser.parse_args()
    print(json.dumps(report(args.folder, flight_only=args.flight), indent=2))
