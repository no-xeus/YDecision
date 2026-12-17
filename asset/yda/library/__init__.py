"""yda.library: production authoring sources shared by every asset kind (Production Authoring SDK, PA4-PA6).

  store       content-addressed blob store (sha256) outside the repository; originals are never altered
  net         polite HTTP for the providers: unique User-Agent, retries, Retry-After, offline mode
  providers   Poly Haven and ambientCG adapters, plus a local `fixture` provider for tests
  materials   search, preview, acquire, manifests (ydmat/1), licence and provenance checks, normalised texture sets
  texset      projecting a normalised texture set onto texels at physical scale (triplanar or one axis)
  catalog     reusable component manifests (ydcomp/1) and deterministic metadata search

Manifests are small JSON files committed under asset/library/; the texture bytes they name live in the store
($YD_LIBRARY, default ~/.cache/yd/library), so a fresh clone fetches them again by hash and an offline machine
rebuilds from what it has. The engine runtime never reads any of this.
"""
