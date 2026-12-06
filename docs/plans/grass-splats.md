# Grass as Gaussian splats — a second ground-cover mode in `vr`

**Status (December 2026): implemented**, results in [06 §5.15](../06-vegetation.md). Deviations from this plan: the
quadtree is selected on the CPU (like the terrain) instead of a compute pass, and drawn with a direct mesh-task
dispatch per leaf; the depth pyramid is built with full-screen fragment passes (no compute infrastructure yet); the
fragment test drops coverage below 8 % to bound overdraw; the coarse-level morph uses coverage 1 − (1 − c)^(1/n) per
child instead of a reduced opacity, and the tufts thin out to ~2 per far splat in the 20–30 m band. Not done: splat
shadows (step 8), the real asset.

## Context

Ground cover v1 ([06 §5.14](../06-vegetation.md)) draws Poly Haven scans as meshes (0–3 m), crossed stripes with baked
side views (3–25 m), hemi-octahedral impostors (to 120 m) and a baked top view on the terrain. The task: a second mode
in which the **grass** is drawn as Gaussian splats, switchable at runtime against v1, at **≥ 100 FPS** (≤ 10.0 ms
GPU) on the current setup (RTX 4060, 1920 × 1080).

In this mode no impostors are used: the far range gets its own low-frequency splat model.

The grass asset itself is a separate investigation (§ "Asset questions" below). Until it is done, a **dummy grass
model** with a realistic splat budget stands in for it, generated in code.

No splat code exists in `vr` yet: [splat-pass.md](splat-pass.md) planned a general splat pass (PLY loading, sorted
reference, OIT), but none of it is built. This plan builds only what grass needs, along the runtime path chosen in
[09](../09-gaussian-splatting.md): **stochastic opaque splats + TAA, no sorting**. The sorted / OIT paths of
splat-pass.md remain separate work.

## Baseline (measured December 2026)

`build/vr.exe data/cooked/terrain.vrh --cam … --frames 200 --novsync`, GPU ms:

| Camera | Total | Shadows | Terrain | Trees | Cover | `--nocover` total |
|---|---|---|---|---|---|---|
| meadow, prone (`709065 5511040 0 300 -2 --stance 2`) | 9.84 | 0.77 | 0.76 | 5.59 | 2.36 | — |
| meadow, standing (`709065 5511040 0 300 -6 --stance 0`) | 10.17 | 0.75 | 1.02 | 5.61 | 2.44 | 7.67 |
| forest edge, standing (`709030 5511060 0 300 -4 --stance 0`) | 16.80 | 1.65 | 1.89 | 6.45 | 6.49 | 9.90 |

Consequences for the target:

- **Meadow:** everything except ground cover costs 7.7 ms, so the splat grass (plus the remaining v1 species, the
  impostors and its shadow share) must stay **≤ 2.0 ms** to reach 10.0 ms with a small margin. That is ~20 % below
  today's v1 cover cost.
- **Forest edge:** without any ground cover the frame is already 9.9 ms (trees 6.5 ms). 100 FPS there is **not
  reachable by the grass mode alone**; it needs the tree step that 06 §5.13 already lists as the biggest cost gain
  (HiZ occlusion + per-meshlet culling), or a lower tree distance. **Decision proposed:** the 100 FPS acceptance
  applies to the two meadow cameras; the forest edge is measured and reported, and its target moves to the tree
  culling step. (Open: confirm, or make tree culling a prerequisite of this plan.)

## Decisions

| Question | Choice | Why |
|---|---|---|
| What becomes splats | the two grass species (`grass_medium_01/02`), near + mid range (0–25 m) | they are 88 of ~94 instances / m² in meadows; herbs, nettle, fern stay v1 meshes / stripes in their near / mid ranges for now |
| Far range | **no impostors in this mode.** A separate **far model** (25–120 m): per ground cell a few wide, flat, fairly opaque splats carrying the habitat's mean colour, height and coverage, without blade-level detail (no high-frequency noise to resolve); it stands for the whole habitat mix (grasses and herbs), so the v1 impostor pass is skipped entirely | one representation family from 0 to 120 m, no view snapping, real lighting; low frequency keeps the stochastic coverage stable at distance ([09](../09-gaussian-splatting.md) "uniformly low α" failure mode avoided by opaque splats) |
| Beyond 120 m | the baked top view on the terrain stays (it is terrain shading, not an impostor) | the far model morphs into it (below); rebaking the top view from the splat models is a later step |
| Rendering | stochastic opaque splats: per fragment `α = o·G(d)`, keep if `α > ξ`, ξ = blue noise ⊕ hash(splat id); writes colour, depth, motion; TAA averages | the [09](../09-gaussian-splatting.md) runtime decision; no sort, fits the existing forward pass, exact motion vectors |
| Raster | task + mesh shader like `ground_cover.slang`: task shader per cell places tufts by the same hash and densities, mesh shader emits one quad (4 vertices, 2 triangles) per splat, 64 splats per workgroup | same placement as v1 (A/B shows only the representation change), mesh-shader path already required for ground cover |
| Projection | EWA 2D covariance per splat in the mesh shader (with the editor's Jacobian clamp), quad to the α ≥ 1/255 radius | proven in the splat editor; clamp avoids screen-filling splats beside the camera |
| Depth | splat centre depth per quad (flat), reversed Z, depth test + write | grass splats are small; per-fragment ray–ellipsoid depth only if intersections look wrong |
| Draw order | cells near → far (task shader order), so early depth test rejects hidden fragments | discard disables early depth *write*, the early *test* still culls |
| Shading | material splats: albedo, roughness, transmission; normal = shortest axis, two-sided, lit with `shaders/common.slang` (sun, sky, fog, cascaded shadows lookup), greenness recolour like v1 | same look path as v1 meshes |
| Shadows | phase 2: same stochastic test in the nearest cascade, splats with ≥ 0.35 m tufts like v1 | keep the first measurements clean |
| Wind | per tuft: bend each blade chain about its root with the existing gust function; motion = this frame − previous frame | v1 does the same per vertex |
| LOD transitions | **morphing, not crossfading:** every splat of a level has a parent in the next coarser level, and across a transition band its parameters move continuously to the parent's; only one set of splats is drawn at any distance (§ "Transitions") | no double drawing in the bands, no dither between two models; the same idea as the CDLOD morphing of the terrain ([12](../12-terrain.md)) |
| Mode switch | key **M** and `--coversplats`; overlay shows mode, visible tufts, splats, splat ms | A/B on the same frame |

### Dummy grass model (until the asset investigation)

Generated at load in C from the splat editor's construction rules (`tool_chain` + radial copies,
`tools/splat_editor/js/splats.js`): one tuft = blades as chains of elongated, flat splats along quadratic Béziers,
seeded variation in height, lean, bend and colour. Exported once as `.splats` so it can be inspected and edited in the
browser editor; later the real asset replaces the generator with a loader of the same layout.

| LOD | Projected tuft height | Blades × splats | Splats / tuft | How it is made |
|---|---|---|---|---|
| 0 | > 60 px | 10 × 6 | 60 | generator |
| 1 | 20–60 px | 6 × 4 | 24 | merge: pairs of chain segments, then whole blades (moment-matched, [16](../16-splat-count-reduction.md)) |
| 2 | 6–20 px | 3 × 2 | 6 | merge of LOD 1 |
| 3 | < 6 px | 1–2 | 2 | merge of LOD 2: one or two flat "clump" splats carrying the tuft's coverage |

The levels are built from LOD 0 by merging, so each splat of level k records its parent in level k + 1 (an index per
splat, 1 byte).

Hardness: Gaussian edge mode (h = 0) first; generalized / cut-off modes from the editor are a later experiment.

**Far model (25–120 m), separate from the tuft LODs.** Ground cells of 2 m (4 m beyond 60 m) on the same hash grid as
the placement; per cell 3–4 flat splats lying in the sward surface (normal tilted up to ~30° from vertical, seeded),
sized to overlap their neighbours, opacity high (≥ 0.8) so the coverage is stable without much TAA work. Colour, height
and coverage come from the habitat weights of the vegetation mask (the same mix the v1 densities describe) and from
`meadow_height` / `meadow_dryness` / greenness, so it matches the near grass on average. The cell splats are the
parents of the tufts' LOD 3 splats in that cell (each LOD 3 splat → the nearest cell splat).

### Transitions: splats morph into their parents

At any distance only one set of splats is drawn. Inside a transition band (a range of projected size at the end of
each LOD, a distance band for tuft → far model) a morph factor t goes 0 → 1, and every child splat moves towards its
parent:

- **mean:** `μ(t) = lerp(μ_child, μ_parent, t)`;
- **covariance:** `Σ(t) = lerp(Σ_child, Σ_parent, t)` (a lerp of two SPD matrices stays SPD, so no special care with
  rotations); the mesh shader works from Σ directly, the EWA projection does not need scale + quaternion;
- **colour, material:** lerp;
- **opacity:** the n siblings of one parent must cover like the parent when they coincide at t = 1. With independent
  stochastic tests, n copies of opacity a cover 1 − (1 − a)ⁿ, so the target is `a_n = 1 − (1 − α_parent)^(1/n)`
  and `α(t) = lerp(α_child, a_n, t)`.

At t = 1 the n coinciding children are replaced by their parent alone. Both have the same expected coverage, colour
and shape, so nothing pops; only the stochastic noise pattern changes for one frame, which TAA hides (the per-splat
hash in ξ changes from the children's ids to the parent's).

The same rule covers the two hand-overs that are not tuft LODs:

- **tufts → far model (20–30 m):** the v1 thinning keeps removing tufts with distance and enlarging the survivors
  (scale compensation; the removed ones shrink to zero opacity first, so no pop), and the survivors' LOD 3 splats morph
  towards their cell splats; beyond 30 m only the cell splats remain.
- **far model → terrain (100–120 m):** the cell splats flatten onto the terrain (the normal-axis sigma → 0, height →
  ground) and their colour moves to the top-view colour under them, so they become indistinguishable from the terrain
  shading and are then dropped.

Parents come from the merge, so the morph needs no per-frame search: one parent index per splat, the cell splat chosen
by position.

### Space partitioning and ordering

Grass is generated every frame, so the partitioning is a **procedural hierarchy over the ground**, not a stored
structure: nothing per tuft is kept between frames. Its job is to spend GPU work only on visible, needed splats, keep
the mesh workgroups full, and feed the rasteriser front to back so the depth test rejects hidden fragments early.

**What v1 does today (the baseline to beat).** A full square dispatch grid around the camera per layer
(`gc_cells`, `as_gc`): every cell is a task workgroup that tests itself (bounding sphere vs frustum, distance) and
mostly exits. With a ~90° view, ≥ 75 % of the workgroups are launched for nothing, and the cells are processed in grid
order, not by distance.

**Proposed: a ground quadtree selected per frame, consumed indirectly.**

| Level | Node | Selection | Output |
|---|---|---|---|
| quadtree | 64 m root nodes split to 2 m leaves near the camera, larger leaves with distance (leaf size ∝ distance, as in the terrain CDLOD, [12](../12-terrain.md)) | compute pass over the visible part only: frustum test of the node box (terrain min / max height of the node + sward height), distance range, **HiZ occlusion** against the previous frame's depth pyramid (reprojected), coverage > 0 from the vegetation mask | compact list of visible leaves (node id, size, LOD band), count in an indirect buffer |
| leaf → tufts | task shader per visible leaf | per-tuft frustum / occlusion test (sphere), tuft LOD and morph factor from projected size | packs tufts so that one mesh workgroup gets ~64 splats (LOD 0: 1 tuft; LOD 3: ~32 tufts) |
| tuft → splats | mesh shader | EWA quad per splat; tiny splats (< 1 px after morphing) are not emitted | quads |
| far cells | the same quadtree, leaves beyond 25 m emit their cell splats directly | | |

- **Indirect launch** (`vkCmdDrawMeshTasksIndirectEXT` with the count from the selection): the number of task
  workgroups equals the number of visible leaves, no idle groups. The node count stays roughly constant with view
  distance because leaves grow with distance (log-polar density of nodes).
- **Leaf size vs LOD band:** a leaf never straddles two LOD bands, so a task workgroup works with one LOD and one morph
  range; this keeps the tuft packing uniform.
- **Occlusion:** grass behind hills, trees and buildings is the largest avoidable cost at the forest edge. Node-level HiZ
  is cheap (one texture fetch per node at the right mip). The grass is drawn after terrain and trees (as now), so the
  depth buffer of the current frame also rejects grass fragments early.
- **Shadows:** the nearest cascade runs the same selection with the light's frustum (no HiZ), and only leaves within the
  splat-shadow distance.

**Ordering, not sorting.** The stochastic path needs no per-splat sort ([09](../09-gaussian-splatting.md)); order
matters only for early depth rejection and is coarse:

- **Leaves front to back:** the selection writes leaves into distance buckets (e.g. 16 rings, log-spaced) and the
  indirect list is the concatenation of the buckets: a counting sort of a few thousand entries, no full sort. Near
  grass is rasterised first, so the far grass behind it fails the depth test before shading.
- **Inside a leaf:** tufts in stratified order with the traversal direction picked from the view direction (four
  quadrant orders), so tufts nearer the camera come first; inside a tuft, blades and chain segments root → tip are
  emitted in an order chosen by the view side (two variants), cheap and good enough.
- **Front-to-back is what makes overdraw affordable:** a fragment that fails the early depth test costs almost
  nothing; one that passes runs the Gaussian test and, if kept, the shading. With a depth-ordered stream the shaded
  fragments per pixel approach one per visible layer.

**Shading once per pixel (next lever, after this plan).** If shading dominates after the ordering is in place, the
splats write only depth + splat id (`vis64` kind 5 of [05](../05-frame-pipeline.md)) and a resolve pass shades each pixel
once: cost independent of overdraw. Not in this plan, but the data layout keeps splat ids addressable for it.

**Counters to measure all this** (overlay and `--frames` summary): nodes visited / visible / occluded, tufts per LOD,
splats emitted, and fragment-shader invocations from a pipeline-statistics query (`VK_QUERY_TYPE_PIPELINE_STATISTICS`,
plus task / mesh invocations from `VK_EXT_mesh_shader`), so overdraw and the effect of the ordering are numbers,
not guesses.

### Budget derivation (meadow, standing, ~90° horizontal FOV)

| Ring | Visible ground | Tufts (88 / m², v1 thinning) | LOD | Splats |
|---|---|---|---|---|
| 0–3 m | ~7 m² | ~0.6 k | 0 | ~40 k |
| 3–10 m | ~73 m² | ~6.4 k | 1 | ~155 k |
| 10–25 m | ~420 m² | ~9 k (thinned) | 2–3 | ~55 k |
| 25–120 m | ~11 000 m² | ~1.6 k cells of 2–4 m | far model | ~6 k |
| **total** | | | | **~260 k** |

260 k splats are cheap in the geometry stage; the cost is **fragments × overdraw**, worst when prone (eye 0.35 m:
near blades cover the lower half of the screen several layers deep). Working budget: ≤ 1.5 ms for the splat grass
and far model, leaving ≤ 0.5 ms for the remaining v1 species (near / mid only; no impostor pass in this mode). Step 2 sweeps the dummy's splat count to
measure the real ms-per-splat and ms-per-overdraw curves before the look is tuned.

## Work

**New files**

| File | Contents |
|---|---|
| `src/grass_splats.cpp` | dummy tuft generator (4 LODs), GPU buffers, pipelines, per-frame record; `.splats` export for the editor |
| `shaders/grass_splats.slang` | `cs_gs_select` (ground quadtree: frustum, distance, HiZ, distance buckets → indirect leaf list), `as_gs` (leaf → tufts, same hash / densities as `as_gc`, tuft packing), `ms_gs` (LOD, morph, wind, EWA quads), `fs_gs` (stochastic test, material shading, motion) |

**Modified**

- `src/gpu_shared.h` — `GsSplat` record (32 B: position f32×3, scale f16×3, quaternion snorm8×4, albedo + opacity
  RGBA8, roughness / transmission / blade / LOD bytes), `GsScene { splats, lod_offset[4], lod_count[4] }`, pointer in
  `PushConstants`.
- `shaders/ground_cover.slang` — in splat mode `as_gc` skips the two grass species (one flag in `FrameConstants`), so
  the remaining species keep their v1 near / mid path unchanged.
- `src/viewer.cpp` — draw after the ground cover (`:619`), before the sky; in splat mode the impostor dispatch
  (`pipe_imp`) is not recorded; timestamp query; overlay line.
- `src/platform_sdl.cpp` — key **M**, `--coversplats`, help text.
- `src/vk.cpp`, `src/vk_functions.cpp` — compute pipelines and dispatch, `vkCmdDrawMeshTasksIndirectCountEXT`,
  pipeline-statistics queries (whatever of these does not exist yet).
- **Depth pyramid (HiZ)** — new shared infrastructure: a compute pass building min/max mips of the previous frame's
  depth after the scene pass; reprojected test in the selection. The trees can use it too (06 §5.13 step 3).
- `src/vr.cpp`, `build.sh`, `build.bat` — include and shader entry points.
- `docs/06-vegetation.md` (§5.14 + a new subsection), `docs/09-gaussian-splatting.md` — results, measured numbers.

## Steps (each ends visible and measured)

1. **Generator + export.** Dummy tuft with 4 LODs; `vr --export-grass grass.splats`; open in the editor, check shape
   and LOD reductions in all four presentations.
2. **Raw splat raster.** Mesh-shader quads, stochastic test, unlit albedo, LOD 0 everywhere, no wind. Measure ms
   against splat count (sweep 20 / 60 / 120 splats per tuft) and the overdraw heatmap at the three cameras.
3. **Partitioning + ordering.** Ground quadtree selection with indirect launch, distance buckets, front-to-back
   order; then HiZ occlusion (depth pyramid of the previous frame, reprojected). Counters in the overlay. Compare
   fragment invocations and ms with the order reversed (back to front) to measure what the ordering buys.
4. **Placement + LOD.** Same hash and densities as v1, mid-range thinning with scale compensation, 4 LODs built by
   merging with parent indices, morph bands between them, near → far order. Measure; this is where the ≤ 1.5 ms
   budget is decided.
5. **Shading.** Material lighting, cascaded shadow lookup, greenness recolour; compare against v1 at the same camera
   (screenshots side by side).
6. **Far model, impostors off.** Cells, flat opaque splats from the habitat mix; tuft LOD 3 splats morph into them at
   20–30 m, and they morph into the terrain's top view at 100–120 m; compare against v1 impostors at the same cameras (ms, stability while
   walking, look at both hand-overs).
7. **Wind + motion vectors.** Check TAA for smearing while walking and in wind.
8. **Shadows cast by splats** (nearest cascade), then a pass over the remaining budget.
9. **Docs and numbers.**

## Verification

```sh
./build.sh release
build/vr data/cooked/terrain.vrh --cam 709065 5511040 0 300 -2 --stance 2 --frames 200 --novsync --coversplats
build/vr data/cooked/terrain.vrh --cam 709065 5511040 0 300 -6 --stance 0 --frames 200 --novsync --coversplats
build/vr data/cooked/terrain.vrh --cam 709030 5511060 0 300 -4 --stance 0 --frames 200 --novsync --coversplats
```

- **Performance (acceptance):** both meadow cameras ≤ 10.0 ms GPU average with `--coversplats`; report the forest
  edge and the v1 numbers of the same run next to them.
- **A/B:** same frame, key M; coverage and colour of the meadow comparable to v1 (screenshots); no visible seam at
  the 20–30 m hand-over from tufts to the far model or at 100–120 m into the top view; no impostor draw in splat mode
  (overlay / timestamps).
- **Stability:** TAA converges within ~8 frames standing still; no shimmer when walking (record with `--shot` series);
  LOD morphs without pops (record a slow walk away from a tuft and compare frames at each band edge).
- **Partitioning:** task workgroups launched ≈ visible leaves (no idle groups); node counts stay roughly constant
  when the camera rises; fragment-shader invocations per pixel in the grass area front to back vs back to front
  (expected several × fewer); occluded leaves at the forest edge counted and not drawn.
- **Validation layer clean** (`--validation`); the mode is unavailable, not broken, without `VK_EXT_mesh_shader`.

## Asset questions (separate investigation, before the dummy is replaced)

1. **Source:** hand-made in the splat editor, generated by a recipe ([14](../14-procedural-plants.md) /
   [15](../15-procedural-content.md)), or fitted offline to mesh renders ([09](../09-gaussian-splatting.md) "Offline
   uses")? Captured splats are out (licence, baked lighting).
2. **How many models:** species (v1 has 2 grasses among 8 species) × variants per species (v1: 53 variants in total)
   needed to avoid visible repetition at meadow densities.
3. **How many versions:** number of LODs, splats per LOD, and whether LODs are authored, merged automatically or
   pruned by contribution ([16](../16-splat-count-reduction.md)).
4. **What each splat carries:** material parameters, blade / bone index for wind, season and dryness response.
5. **Far model:** authored per habitat, or derived from the near models (merging / averaging, [16](../16-splat-count-reduction.md));
   whether the terrain's top view is rebaked from the splat models.
