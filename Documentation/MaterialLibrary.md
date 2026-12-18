# Material library

External PBR materials for `.yda` assets, with provenance, hashes and physical scale. Only what an asset needs is acquired;
nothing is mirrored. The engine never downloads: it reads the compiled `.yda`.

## Providers

| Provider | API | Licence | Terms that matter |
|---|---|---|---|
| Poly Haven | `api.polyhaven.com` (`/assets`, `/info/{id}`, `/files/{id}`, `/search`) | CC0 | A unique User-Agent (ours: `YDecision-yd-asset/1.0 (local game asset authoring tool)`); no scraping or bulk mirroring; software using the live API credits Poly Haven to its users. Dimensions in mm |
| ambientCG | `ambientcg.com/api/v3/assets` | CC0 1.0 | Read-only API; downloads are zips per resolution and format (`1K-PNG`). Dimensions are often missing |
| Fixture | `asset/tests/library/` or `$YD_FIXTURE_LIBRARY` | test | Deterministic local sets for tests; never online |

Requests retry 429/502/503/504 with backoff, refuse everything but `file://` under `YD_OFFLINE=1`, and report a provider
that is down as a diagnostic (`PROVIDER_UNAVAILABLE`), not an exception.

## Store and manifests

* Bytes: content-addressed store at `$YD_LIBRARY` (default `~/.cache/yd/library`): `blobs/ab/<sha256>`, read only;
  `processed/` holds decoded texel arrays keyed by source hashes and processor version; `previews/` holds thumbnails.
  Not committed. `yd-asset material fetch ID` brings bytes back from the recorded URL and checks the hash.
* Manifests: `asset/library/materials/<id>.json` (schema `ydmat/1`), committed. `id` is `ph_`/`acg_`/`fx_` plus the
  provider id. Each records provider, title, URL, licence, authors, acquisition time and purpose; per channel the file,
  sha256, bytes, pixel size, bit depth and colour space; the archive it came from; normal convention (gl/dx);
  `coverage_m` and where that came from (`provider` or `assigned`); defaults used for missing channels.
* `verify` codes: `PROVENANCE`, `LICENCE` (unknown provenance or licence: not distribution-ready), `HASH`, `MISSING`,
  `CORRUPT`, `SCALE` (no physical coverage: usable only with an explicit `tile_m`).

## Decoding rules

Albedo is sRGB and is linearised; roughness, metalness, AO, height and normals are data. DirectX normals have green
flipped to OpenGL. `arm` packs AO, roughness and metal. A missing channel is filled from documented defaults (AO 1,
metal 0, opacity 1, flat normal, mid height) and listed under `made`; nothing is invented silently.

## Using a material in a recipe

```json
"materials": {"hull": {"source": "acg_metal027", "metal": 0.0, "albedo_scale": 0.8,
                       "layers": [{"type": "edge_wear", "to": "bare_steel"}, {"type": "grime"}]}}
```

Keys: `source`, `projection` (`triplanar` default, or `x`/`y`/`z`), `tile_m`, `rotate` (deg), `offset` (m), `sharpness`,
`tint`, `albedo_scale`, `rough_scale`, `rough_offset`, `metal` (override), `normal_strength`, `height_m`, and the usual
`layers`, `variation`, `scale`. Unknown keys are refused. The source is projected at its physical size (a 2.5 m tile covers
2.5 m), filtered to the asset's texel through a pyramid, and its normal is blended with the layers' height normal. The
material cache key includes the source channel hashes, so a different download rebuilds and an unchanged one does not.

## Credits by asset

`yd-asset material credits [--asset A] [--out SHEET.md] [--json]` lists, for every asset, the external materials it
uses and who made them, then each material once with a suggested credit line. Where the credits go (in-game credits,
a licence file, a store page) is the creator's decision, made from this list or case by case.

* **Where uses come from:**
  * built `.yda` files, whose META `materials[]` keep `source`, `provider`, `page`, `licence` and `authors`
    (builds since 2026-12-18);
  * recipes (`materials.<name>.source`);
  * workspace recipes under `build/workspaces/*/recipes`;
  * workspace definitions not yet built.
* **Creators:** the manifest's `authors`, as the provider's API gives them. Poly Haven names its authors.
  ambientCG's API has no author field and the site publishes every asset as ambientCG
  (docs.ambientcg.com/api/v3/assets, `include` values), so the list says "none named: ambientCG publishes as itself".
  Nothing is guessed.
* **Licence:** CC0 1.0 requires no credit. ambientCG: "You don't need to give credit but I would of course appreciate
  it" (docs.ambientcg.com/license); its suggested line is used.
* **Unknown sources:** a source id with no manifest is listed as `PROVENANCE_UNKNOWN` (exit 1). Such an asset is
  never distribution-ready.

On 2026-12-18: 12 assets use 5 materials. Rough Linen is by Rico Cilliers and colormass (Poly Haven); Fabric 086,
Metal 009, Metal 027 and Rubber 004 are from ambientCG. No unknown sources.

## Acquired for Benchmark B (2026-12-17, 1K PNG, CC0)

| id | Purpose | Coverage | Note |
|---|---|---|---|
| `acg_metal027` | Aerospace coating base | 1.0 m (assigned) | Metallic in the scan; used with `metal: 0` as paint |
| `acg_metal009` | Exposed brushed metal | 1.0 m (assigned) | Colour map 0.29 linear, below steel's ~0.55: scaled 1.85 to pass `METAL_ALBEDO` |
| `acg_rubber004` | Rubber seals, grips | 0.75 m (provider) | |
| `ph_rough_linen` | Woven fabric | 0.271 × 0.271 m (provider) | 1024 × 1026 px maps |
| `acg_fabric086` | Insulation blanket base | 0.5 m (assigned) | |

Store use after acquisition: 34 blobs, 147.5 MiB. Glazing has no imported material: no scan of clear glass means anything.
