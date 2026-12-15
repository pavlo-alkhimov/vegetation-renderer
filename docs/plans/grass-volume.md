# Grass as a traced volume — research plan for a third ground-cover mode

**Status (December 2026): research plan, nothing built.** Working name *grass volume*, prefix `gv_` in code.

## Idea

A lawn (meadow, pasture, mown lawn) is not populated with plants. It is one **hull**: its map polygon extruded from the
terrain up to the tallest grass it contains (plus a wind margin). The rasteriser draws only the hull; per pixel, the
fragment shader follows the view ray through the hull and evaluates a **grass function** to find the first surface it
hits (depth, normal, material, motion). No march through a density field is required: the function is evaluated
cell by cell, and how it answers depends on the pixel's footprint:

- near: exact blades (ray against a few hashed blade ribbons per cell);
- mid: a prefiltered, statistical description of the same blades (where blades are sub-pixel);
- far: a surface with a view-dependent grass BRDF (what the terrain's top view already approximates).

All three are derived from one source, so they agree on average (coverage per view elevation, colour, depth) and the
hand-overs are invisible. Placement is **not purely procedural**: an authored 2D partitioning of the lawn (regions,
strokes, points with parameters) drives the function; the hash only fills in detail.

Why it can be fast: the cost is pixels × (cells per ray) × (work per cell), **independent of the amount of grass**, and
each pixel is shaded exactly once. The splat mode (§5.15) is overdraw-bound (1.99 ms of its cost is the stochastic
test); v1 meshes are fragment-bound on overlapping alpha-tested strips. This mode has no overdraw inside the lawn.

## Goal and acceptance

Same cameras and target as [grass-splats.md](grass-splats.md): RTX 4060, 1920 × 1080, **≥ 100 FPS (≤ 10.0 ms GPU)** on
the two meadow cameras, everything else unchanged. The rest of the frame costs ~7.7 ms there, so the grass volume
(plus the remaining v1 herbs) has **≤ 2.0 ms**, working budget **≤ 1.5 ms** for the volume. The forest edge is
tree-bound (9.9 ms without ground cover) and is reported, not accepted ([06 §5.15](../06-vegetation.md)).

Quality: at least on par with v1 meshes and the splat mode in side-by-side screenshots at the three cameras, no
popping at the hand-overs, TAA-stable when walking, real parallax and depth (objects stand *in* the grass).

## Feasibility estimate (to be confirmed in step 1)

| Quantity | Value | Consequence |
|---|---|---|
| Hull pixels, standing on a meadow | ~50–60 % of 2.07 Mpx ≈ 1.1 M | the volume is a full-screen-class pass |
| Ideal instruction budget | 3072 lanes × 2.46 GHz × 1.5 ms / 1.1 M px ≈ 10 k instr / px | at 25–35 % efficiency (divergence, latency) **~2.5–3.5 k instr / px** |
| One ray–blade test (ribbon as 2–3 planar quads) | ~60–100 instr | **~25–40 blade tests per pixel** plus traversal, on average |
| Pixel footprint | ~1 mm at 1 m, ~11 mm at 10 m (60° vertical FOV) | a 4 mm blade is sub-pixel beyond ~4 m: exact blades only near; beyond that the prefiltered level is not optional, it is required for correct anti-aliasing |
| Horizontal path through a 0.5 m sward, eye 1.75 m | 2.6 m at 10 m distance, 5.7 m at 20 m, 28 m at 100 m | long grazing paths are the cost risk; mitigations: early termination, max-height skipping, coarser levels at distance |
| Mean free path in dense grass (n blades/m², width w) | 1 / (n·w): 300 / m² × 4 mm → ~0.8 m | dense grass ends rays early; the worst case is sparse, tall grass and the tips layer at grazing angles |

## Research questions

1. **Hull:** explicit extruded polygon mesh per lawn vs. a terrain-following *shell* drawn by the terrain's own CDLOD
   patches (offset by the local max grass height) and clipped by a polygon mask/SDF. The second shares terrain LOD and
   avoids hull/terrain mismatch on undulating ground; the first is the literal idea and handles lawns as objects.
2. **Ray parameterisation:** trace in world space with the terrain height per step, or in *shell space*
   (x, z, height above terrain), linearised per cell. Error on slopes and at CDLOD morphs.
3. **Acceleration structure:** per lawn a 2D cell grid (0.25–0.5 m) with a max-height / max-density mip pyramid
   (maximum mipmaps, Tevs et al. 2008) for skipping empty space and the layer above the tips; DDA over it.
4. **Grass function, near:** blade shape and its intersection: quadratic Bézier ribbon approximated by 2–3 planar
   quads vs. bilinear patches vs. a curve-ribbon solver; clumping (Voronoi clumps à la Ghost of Tsushima); blades per
   cell and the cost/quality curve.
5. **Grass function, mid:** what is prefiltered. Candidates: (a) per-cell statistics (blade-area density by height,
   orientation distribution as SGGX microflakes, mean colour by height) sampled stochastically (hit depth drawn from the
   transmittance, TAA averages); (b) a tileable, mipmapped 3D texel of the blades (Neyret's volumetric textures)
   addressed in shell space; (c) blade *bundles* (clumps as one ribbon/tube each) — a coarser instance of the near
   function. Correlation matters: grass transmittance is not exponential (clumps, vertical structure), see Bitterli et
   al. 2018, Weier et al. 2023.
6. **Grass function, far:** the terrain top view with a view-dependent coverage/colour term (ground hidden toward
   grazing angles, hot spot), fitted to the mid level.
7. **Hand-overs:** where (by footprint, not distance), and how: per-pixel stochastic selection inside a band vs.
   making the mid level a strict superset of the near level so the switch is a continuous parameter.
8. **Artistic control:** the authoring model (below) and its compilation to GPU data; how much the hash may vary
   without breaking authored intent.
9. **Dynamics:** wind as a per-cell shear/bend of the blade curves (analytic, so motion vectors stay exact); trampling
   and mowing as per-cell parameter edits; seasons via the existing greenness/dryness functions.
10. **Lighting:** sun shadows received at the hit (cascade lookup), self-shadowing inside the sward (short transmittance
    estimate toward the sun through the cell statistics), translucency, ambient occlusion from depth in the sward;
    shadows *cast* by the volume onto terrain and objects (statistical transmittance into the shadow map, or none at
    first).
11. **Camera inside the hull** (prone, eye 0.35 m in 0.6 m grass): no front face exists; rays start at the near
    plane. Detect per frame and draw back faces / a full-screen variant.
12. **Coexistence:** herbs (v1 meshes), trees, rocks and characters inside the lawn: the volume pass runs after the
    opaque scene and every ray ends at the scene depth, so they occlude and are occluded correctly.

## Authoring model (artistic control)

Three layers, coarse to fine; only the first two are authored.

| Layer | Content | Storage | Edited by |
|---|---|---|---|
| Lawn | polygon (from the map or drawn) + lawn type preset: mown lawn, meadow, pasture, dry steppe; species mix, height and density ranges, blade shape parameters, clumping | a few hundred bytes per lawn, text file with UTM polygons (vector overrides of [15](../15-procedural-content.md)) | map import / hand |
| Regions | a 2D partitioning of the lawn: polygons, strokes and points with parameter overrides — paths (worn, short), tall edges along fences, flower patches, mowing stripes with direction, wet hollows, bare spots; blending widths | k-d / BSP tree of primitives, kilobytes; compiled at load to a per-lawn parameter quadtree texture (cell params: height, density, species weights, lean direction + amount, dryness) | hand (later in a browser editor next to the plant / splat editors) |
| Detail | blade positions, shapes, colours inside each cell | nothing: hash of (cell, index) as in v1 and splat mode | — |

The compiled parameter grid is also the acceleration structure of research question 3 (max height and density
mips are computed from it), so authoring and tracing share one partitioning.

## Decisions to make during the research (with the default to try first)

| Question | First try | Alternative |
|---|---|---|
| Hull | explicit per-lawn mesh: triangulated polygon top following the terrain at 2 m resolution + side walls, offset by the max grass height of the region | terrain-shell via CDLOD patches + polygon mask |
| Entry / exit | front faces give entry; exit = first of: terrain height crossing, scene depth (opaque objects), side wall (polygon SDF test), max ray length | back-face depth pre-pass |
| Depth output | conservative depth (`SV_DepthLessEqual` under reversed Z: hits are behind the hull face), so early depth still rejects hull fragments behind trees | plain `SV_Depth` |
| Near grass | blade = 3 planar quads along a quadratic Bézier, tapered; 8–16 candidate blades per 0.25 m cell after clumping | bilinear patches; mesh blades for 0–3 m (hybrid, see kill criteria) |
| Mid grass | per-cell statistics + stochastic hit sampling (fits the TAA path the splat mode already relies on) | 3D texel volume; blade bundles |
| Deriving levels | mid and far statistics baked at load by Monte Carlo over the near function per lawn type (rays at many elevations/azimuths) | analytic moments |
| Shading | lit at the hit with `shaders/common.slang` (sun, cascades, sky, fog), greenness/dryness as v1; translucency from the blade's back side | resolve pass via `vis64` kind |
| Mode switch | key **M** cycles meshes → splats → volume; `--covervolume` | — |

## Work (files, when the steps get there)

| File | Contents |
|---|---|
| `data/lawns/*.lawn` (new) | text: lawn polygons (UTM), preset, region primitives; a few hand-made lawns around the meadow cameras first |
| `src/grass_volume.cpp` (new) | lawn loading, hull triangulation on the terrain, region tree → parameter grid + max mips, Monte Carlo bake of the mid/far statistics, pipelines, per-frame record, counters |
| `shaders/grass_volume.slang` (new) | `vs_gv` / `fs_gv` (hull raster, entry/exit, DDA, near / mid evaluation, shading, depth + motion), debug views |
| `src/gpu_shared.h` | `GvLawn`, `GvCell` layouts; lawn table pointer in `PushConstants` |
| `src/viewer.cpp` | draw after opaque scene and v1 herbs, before sky; timestamp; overlay line |
| `shaders/terrain.slang` | far level: view-dependent grass term inside lawn polygons; hand-over band |
| `src/platform_sdl.cpp`, `build.sh`, `build.bat`, `src/vr.cpp` | key, flags, entry points |
| `docs/06-vegetation.md`, `docs/07-techniques-survey.md`, `docs/references.md` | results, survey rows, references |

## Steps (each ends visible and measured)

0. **Literature pass** (short, before code): confirm and read the references below, note what each does about
   prefiltering, hand-overs, and cost per pixel; add rows to [07](../07-techniques-survey.md). Output: one page of
   findings appended to this plan, possibly changing the "first try" column.
1. **Cost microbenchmark.** Full-screen pass over the meadow camera views: fixed-step loop with N synthetic blade tests
   per pixel (N = 8 … 64), measure ms and instruction throughput; confirms or kills the feasibility table. If 32 tests
   per pixel exceed 1.5 ms, the near level shrinks (fewer candidates per cell) or becomes the hybrid (kill criteria).
2. **Hull + empty traversal.** Hand-made `.lawn` files, hull mesh on the terrain, entry/exit, DDA over the cell grid
   with max-height skipping; debug views: path length, cells visited, exit reason. Camera-inside case. Measure the
   pass without any grass function.
3. **Authoring layer v0.** Region tree → parameter grid (height, density, lean, species weights) and mips; debug view
   of each parameter; a path, a tall edge and mowing stripes in the test lawn.
4. **Near grass.** Hashed, clumped blades per cell, ray–ribbon intersection, nearest hit, depth + normal + blade
   coordinate out, unlit; then shading (sun, shadow lookup, sky, fog, greenness). Screenshots against v1 and splats.
   This step decides whether exact blades reach the 1.5 ms budget in the 0–N m range.
5. **Wind and motion vectors.** Per-cell bend of the blade curves with the existing gust function; previous-frame
   evaluation for exact motion; TAA check while walking and in wind.
6. **Mid level.** Monte Carlo bake of the per-cell / per-lawn-type statistics from the near function; stochastic hit
   sampling; hand-over band by footprint. Measure coverage-vs-elevation agreement between levels (render both in the
   band, difference image), TAA noise, cost at grazing angles.
7. **Far level.** View-dependent grass term in the terrain shading inside lawn polygons, fitted to the mid level;
   hand-over band; the hull is no longer drawn beyond it.
8. **Lighting.** Self-shadowing in the sward, translucency, AO by depth in the sward; then shadows cast by the volume
   (statistical) into the nearest cascade.
9. **Comparison and decision.** Three modes side by side at the three cameras: ms, overlay counters, screenshot
   series while walking, FLIP against a supersampled v1-mesh reference of the same lawn (the reference path tracer of
   [08](../08-validation-roadmap.md) when it exists). Write up in [06](../06-vegetation.md) whether the volume
   replaces, complements (mid/far behind near meshes or splats) or loses against the splat mode.

## Kill / pivot criteria

- Step 1: > 1.5 ms for 32 blade tests per pixel on the standing view → no exact blades beyond a few metres; plan
  becomes **hybrid**: near 0–3 m from the existing meshes or splats, the volume for 3–120 m only.
- Step 4: grazing-angle cost does not converge (cells per ray > ~20 on average at the standing camera after
  max-height skipping) → bring the mid level closer, or cap the path and let the mid level answer.
- Step 6: the levels cannot be made to match within a visible tolerance (difference image, walking series) → keep
  only near + far with a wider stochastic band, or fall back to splats for the mid range.
- Any step: TAA cannot converge the stochastic mid level within ~8 frames standing still → pre-filter more (bundles,
  3D texel) instead of sampling.

## Verification

```sh
./build.sh release
build/vr data/cooked/terrain.vrh --cam 709065 5511040 0 300 -2 --stance 2 --frames 300 --novsync --covervolume
build/vr data/cooked/terrain.vrh --cam 709065 5511040 0 300 -6 --stance 0 --frames 300 --novsync --covervolume
build/vr data/cooked/terrain.vrh --cam 709030 5511060 0 300 -4 --stance 0 --frames 300 --novsync --covervolume
```

- Performance: both meadow cameras ≤ 10.0 ms GPU (median of 3 interleaved runs, as in §5.15); forest edge reported.
- Counters (overlay and `--frames` summary): hull pixels, cells per ray (mean, p95), blade tests per pixel, exits by
  reason, pixels per level; pipeline-statistics fragment invocations.
- A/B/C on the same frame with key M; hand-overs without seams in slow walk-away series; validation layer clean;
  unavailable (not broken) without the features it needs.

## References to check in step 0

- J. Kajiya, T. Kay — Rendering fur with three dimensional textures, SIGGRAPH 1989 (texels).
- F. Neyret — Modeling, animating, and rendering complex scenes using volumetric textures, IEEE TVCG 1998;
  A. Meyer, F. Neyret — Interactive volumetric textures, EGWR 1998.
- J. Lengyel, E. Praun, A. Finkelstein, H. Hoppe — Real-time fur over arbitrary surfaces, I3D 2001 (shells + fins).
- S. Porumbescu et al. — Shell maps, SIGGRAPH 2005; X. Wang et al. — Generalized displacement maps, EGSR 2004.
- F. Policarpo, M. Oliveira — Relief mapping of non-height-field surface details, I3D 2006.
- A. Tevs, I. Ihrke, H.-P. Seidel — Maximum mipmaps for fast, accurate, and scalable dynamic height field rendering, I3D 2008.
- K. Boulanger, S. Pattanaik, K. Bouatouch — Rendering grass in real time with dynamic lighting, IEEE CG&A 2009
  (geometry near, volume slices mid, BTF far: the closest prior work to the three levels here).
- P. Decaudin, F. Neyret — Volumetric billboards, CGF 2009; C. Crassin et al. — GigaVoxels, I3D 2009.
- E. Bruneton, F. Neyret — Real-time realistic rendering and lighting of forests, EG 2012.
- E. Heitz et al. — The SGGX microflake distribution, SIGGRAPH 2015.
- G. Loubet, F. Neyret — Hybrid mesh-volume LoDs for all-scale pre-filtering of complex 3D assets, EG 2017.
- B. Bitterli et al. — A radiative transfer framework for non-exponential media, SIGGRAPH Asia 2018.
- E. Wohllaib — Procedural grass in Ghost of Tsushima, GDC 2021 (clumping, blade shape).
- T. Thonat et al. — Tessellation-free displacement mapping for ray tracing, SIGGRAPH Asia 2021.
- P. Weier et al. — Neural prefiltering for correlation-aware levels of detail, SIGGRAPH 2023.
- G. Bhokare et al. — Real-time hair rendering with hair meshes, SIGGRAPH 2024 (strands traced inside hull prisms in
  the fragment shader: the same "raster a hull, trace inside" structure).
