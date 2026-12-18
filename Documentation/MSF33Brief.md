# MSF-33 production brief (REV 01): implementation report

The brief is the user's `MSF-33_Claude_Production_Brief.pdf` (local, not committed). Its figures were extracted to
`build/refcrops/brief/` (local only): Figure 1 is the original Sonda Aerospace sheet, byte-identical in content to
`Spacecraft/References/msf33_threeview.png` (752 × 1063); Figure 2 a generated modelling sheet (interpretive rear and
underside; never traced in preference to Figure 1); Figure 3 a generated cockpit concept (aesthetic and layout only).

Ground rules taken from the brief: source precedence Figure 1 > reconciled master > generated sheets > proposed
numbers; no push or merge without explicit authorisation (commits stay local); game art only. Markings are original:
the sheet's real-organisation markings ("United States Airforce", "AS 285") are not reproduced (Spacecraft/CODEX.md).
Third-party concept: distribution rights unconfirmed, so nothing built from it is distribution-ready.

## A · Inspect and baseline (2026-12-18)

* Branch `feature/production-authoring` (local worktree `.YD-author`), on top of the study branch
  `asset/msf33-reference-study`. The study as built: `build/assets/craft/msf33_study/` from `tools/build_msf33.py` and
  `tools/msf33/*.py` (generator), last generator commit `bfb13cf` (P4c/P5b). Shape tables are hand-typed curves in
  `tools/msf33/airframe.py` (`CORE_W`, `CORE_TOP`, `BELLY`, `CHINE`, `SPINE`, nacelle, wing and fin tables), length
  17.85 m, span 14.1 m.
* SDK inventory used: `asset/blender/ydb` lofts with per-key sharpness, guides, Coons patches, sweeps, exact union,
  panel gaps, hatches, seals; `yda` recipes with LODs, trim/atlas textures, glazing surfaces, collision (now including
  authored `proxies`); ship definitions with joints, controls and procedures (SpacecraftSDK.md); engine pictures
  (`yd --asset-assembly ... --assembly-shot`, `--craft-inspect`).
* Baseline captures: `python3 -B tools/build_msf33.py --out build/msf33_brief/baseline --views --view-size 1024
  --view-list front,top,left --reference-sheet <sheet>` (staged apart from the live package).
* Fit against Figure 1: `python3 -B tools/production_authoring/msf33_fit.py study build/assets/craft/msf33_study/msf33_study.ship.json`.
  Every placed asset is rasterised per view, each view normalised by its own extent (the sheet draws each view at its
  own scale) and aligned at a visible landmark (nose tip in top and side, mid wing-tips in front):

| View | IoU | Only in Figure 1 | Only in the model |
|---|---|---|---|
| Top | 0.895 | 0.010 | 0.106 |
| Side | 0.625 | 0.279 | 0.154 |
| Front | 0.576 | 0.353 | 0.123 |

Shape errors against Figure 1 (pictures `build/msf33_brief/fit_study_{top,left,front}.png`), with their generator cause:

1. Side: the whole upper line is low, from the nose over the canopy and along the spine to the fin
   (`CORE_TOP`, `SPINE`; Benchmark A measured the nose tip 0.42 m high and the forebody fuller).
2. Side: the aft belly hangs below the sheet's, and the nozzles end short of the sheet's (`BELLY`, nacelle table).
3. Side: the fin is smaller than the sheet's (`FIN_ROOT`, `FIN_TIP`).
4. Front: the fins stand outboard of the sheet's and cant more (`FIN_*` x). The centre crown is far below the sheet's,
   partly real (item 1) and partly the front view's perspective from above (lateral positions only are trusted there).
5. Rest pose has the gear stowed; the sheet shows it down (definition rest pose, not geometry).
6. Top: close; the forebody is a little wide (`CORE_W`, `CHINE`). Correction to an earlier remark: the outer wing is
   right in kind. Its leading and trailing edges both run forward to the clipped tip, as the brief says, and the study
   already traces it (the top-view error is under 2% of the sheet's area along the wing).

Scale reconciliation: Figure 1's top view gives span/length 0.782 (brief: 0.779, 14.80 / 19.00 m). Its side and front
views agree on a gear-down height of 0.257 × length, 4.89 m at 19.00 m, against the brief's proposed 4.20 m. The
original is ranked above proposed numbers, so the master takes 19.00 × 14.80 m and about 4.9 m gear down (to fix
once the gear is posed down and measured), recorded as a deviation from the proposed 4.20 m.

## B · Master manifest (measured)

`cd tools && python3 -B -m msf33.master SHEET` writes `tools/msf33/master.json` (ydmaster/1): the side view's upper
and lower lines and the top view's half-width every 0.0025 of length, the brief's 15 stations, the ground line (wheel
bottoms) and front-view fin tips, in the generator's frame (length 17.9 m, so shape is fixed before the one scale to
19.00 m). Gear legs and wheels are bridged out of the lower line and marked `bridged` (u 0.12–0.175 nose leg, 0.28–0.335
nose wheel well, 0.60–0.67 main gear, 0.73–0.785 across the ventral fin, which is an interpretation).

Generator body against the manifest, where the two describe the same thing (ahead of the canopy and the wing roots):

| u | Figure 1 depth | Generator depth | Figure 1 half-width | Generator half-width |
|---|---|---|---|---|
| 0.05 | 0.71 m | 0.47 m | 0.40 m | 0.52 m |
| 0.10 | 1.17 m | 0.75 m | 0.60 m | 0.79 m |
| 0.15 | 1.55 m | 0.96 m | 0.69 m | 1.00 m |
| 0.20 | 1.77 m (with canopy) | 1.17 m (body) | 0.81 m | 1.15 m |

So the study's forebody is too shallow (about 0.64 of the sheet's depth) and too wide in plan (up to 0.34 m a side): it
reads as a flat slab where the sheet has a deeper, narrower nose with a low tip and a rising upper line. Aft of u 0.2
the silhouettes include the canopy, nacelles, fins and wings, so those rows are compared after the master parts exist.
Front view: fin tips at ±0.108 of span from the centre, 0.152 of span above the wing tips.

## B · Step 1: forebody, cowl and windscreen base (2026-12-18)

Whole-model side profile (`tools/production_authoring/msf33_profile.py SHIP`, every asset placed, aligned at the nose
tip) showed the study's depth right from the canopy to the fins (u 0.25–0.65, within 0.1 m) but the whole body 0.44 m low
against the nose tip: the error was the forebody, whose tip sat on the chine half-way up the side. `tools/msf33/airframe.py`
forebody tables (z < -4.0) now follow `master.json`: `CHINE_Y` drops the tip 0.44 m, `CORE_TOP` rises to a 0.74 m cowl
at the windscreen front (`CANOPY_TOP` front 0.74, was 0.36), `BELLY` reaches full depth by z -7.2, `CHINE` is the
sheet's plan half-width, `CORE_W` about 0.8 of it so the chine stays a sharp lip (a core as wide as the chine read as a
cone in the engine). Aft of z -4.0 and the cockpit interior (z > -5.3) nothing changed.

Built staged: `python3 -B tools/build_msf33.py --out build/msf33_brief/p1` (all pieces PASS or WARN as before; definition
0 errors, 0 warnings). The live package `build/assets/craft/msf33_study` is unchanged.

| | Study | Step 1 |
|---|---|---|
| Top IoU | 0.895 | 0.921 |
| Side IoU | 0.635 | 0.845 |
| Front IoU | 0.577 | 0.577 |
| Side upper line, u 0.05 / 0.10 / 0.15 | −0.24 / −0.51 / −0.71 m | +0.03 / −0.00 / −0.00 m |
| Side lower line, u 0.10 / 0.20 | −0.09 / −0.38 m | −0.01 / 0.00 m |
| Side, mean upper / lower error | 0.47 / 0.35 m | 0.17 / 0.13 m |
| Exterior LOD 0 triangles (engine, outside) | 42,130 | 42,012 |

(The fit now includes the windscreen glass and gear, placed at the origin; the first baseline omitted them: side
0.625 → 0.635, front 0.576 → 0.577.)

Checks: CTest 50/50 (with `msf33_cockpit_layout`, `msf33_definition`); `yd --validate --craft-inspect` on the staged
package (`build/msf33_brief/p1_assets`, links to `build/assets` with only `craft/msf33_study` replaced): 0 validation
messages; pictures `build/msf33_brief/inspect_{study,p1}/`. Seen from the front, the nose is now tall and narrow, coming
to a low point under a high cowl, as the sheet's front view shows.

Consequence for the cockpit: the hull cowl now bounds the view over the nose at 4.7° down from the design eye
(0, 0.93, −3.98) and 5.3° from the seated eye, against 9.9° / 10.5°. The cockpit's own glareshield already limits the
seated eye at 22.9° in both, so the visible view does not change; the eye, seat and glareshield are settled in the
cockpit step (Benchmark C).

Still open in the side and front views: the fins (too small, too far outboard), the aft belly and nacelle keels
(0.3–0.8 m low at u 0.8–0.9), the fin trailing edge and nozzles short of the sheet at u 0.95, and the gear down pose
for heights.

## B · Rebuild and validate the shape: plan

* A master landmark and section manifest measured from Figure 1 at the brief's normalised stations (and finer where
  the profile breaks), each value marked measured or interpreted.
* An SDK workspace `msf33_master` lofting the untextured master shell, canopy, wings, fins, nacelles and a gear proxy
  through it (the Benchmark A method), fitted with `msf33_fit.py` against the same gates; target IoU and landmark
  error ≤ 2% of the view's length or span at reliable landmarks.
* Then reconcile the cockpit (Benchmark C: the current seat, eye and controls do not fit the shared body) against the
  new canopy before detailing; keep asset ids, joints and controls of `msf33_study.ship.json`.
