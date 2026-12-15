# 17 — Grass as a function: literature survey

State: December 2026. Collects the work related to the plan [plans/grass-volume.md](plans/grass-volume.md): render a
lawn as a hull (extruded map polygon) and find the grass inside it per pixel by evaluating a function, instead of
drawing grass geometry, splats or impostors.

The motivation is the way fractals are rendered: **the visual complexity of the image is decoupled from the
complexity of its description and of the work per pixel.** A few lines of formula produce unbounded detail, and the
cost per pixel is bounded by how much of that detail the pixel can show. The question for this survey: which parts of
that are already known for grass and vegetation, which are missing, and what has to be given up (mainly freedom of
control) to get them.

Marks: **✓** = title, authors and venue matched against web search results (December 2026; link given where found).
The papers themselves were not read: contributions and figures come from abstracts, summaries or memory. Entries
without the mark were not, or only partly, confirmed and must be checked before they are cited elsewhere.

## 0. The fractal principle, split into properties

| # | Property | In fractal rendering | Grass counterpart |
|---|---|---|---|
| P1 | Compact generator | IFS / escape-time formula, a few parameters | blade shape + placement rules + a small authored region tree; nothing per blade stored |
| P2 | Lazy evaluation | the object exists only where a ray asks for it | blades exist only in the cells a ray crosses |
| P3 | Detail bounded by footprint | recursion / iteration stops when the element is smaller than the pixel (cone or footprint test) | exact blades near; clumps, then statistics, then a BRDF as the footprint grows |
| P4 | Conservative bounds for skipping | distance estimator / Lipschitz bound → sphere tracing; bounding volumes per recursion level | max-height / density mipmaps over the cell grid; empty and above-the-tips space skipped |
| P5 | Prefiltering of the unresolved remainder | antialiasing of the attractor by its density / coverage (Hart & DeFanti 1991) | coverage, depth distribution, orientation and colour of the sub-pixel grass, as statistics |
| P6 | Control | almost none: parameters change everything at once | the requirement here: at least region-level artistic control |

P2–P5 decide the cost; P1 decides the memory; P6 is what is traded. The sections below are ordered by which
property they inform.

## 1. Fractal, implicit and procedural rendering (P1–P5)

| Work | Venue | What it contributes |
|---|---|---|
| J. Kajiya — New techniques for ray tracing procedurally defined objects | SIGGRAPH 1983 | ray tracing fractal surfaces and prisms by lazy subdivision: the earliest form of "trace a hull, refine inside" |
| J. Amanatides — Ray tracing with cones | SIGGRAPH 1984 | the pixel footprint as a cone along the ray: the stop criterion of P3 |
| K. Perlin, E. Hoffert — Hypertexture | SIGGRAPH 1989 | a density function in a shell around a surface, ray-marched: fur, fire, eroded shapes. The direct ancestor of the hull idea |
| J. C. Hart, D. Sandin, L. Kauffman — Ray tracing deterministic 3-D fractals | SIGGRAPH 1989 | distance estimators for fractals (P4) |
| **✓** J. C. Hart, T. DeFanti — Efficient antialiased rendering of 3-D linear fractals | SIGGRAPH 1991 ([link](https://history.siggraph.org/?p=120575)) | bounding volumes per IFS level, ray–attractor intersection to a tolerance, and **antialiasing of an object that aliases at every resolution** (P3 + P5) |
| J. C. Hart — The object instancing paradigm for linear fractal modeling | Graphics Interface 1992 | recursive instancing graphs as fractal models; link from IFS to scene graphs |
| T. Duff — Interval arithmetic and recursive subdivision for implicit functions and CSG | SIGGRAPH 1992 | conservative range bounds of a function over a box (P4 without a distance estimator) |
| J. C. Hart — Sphere tracing | The Visual Computer 1996 | Lipschitz bound → safe step; the core loop of SDF rendering |
| B. Keinert et al. — Enhanced sphere tracing | STAG 2014 | over-relaxation, fewer steps |
| E. Galin et al. — Segment tracing using local Lipschitz bounds | Eurographics 2020 | larger safe steps from local bounds: matters because thin blades give tiny global bounds |
| **✓** M. Keeter — Massively parallel rendering of complex closed-form implicit surfaces | SIGGRAPH 2020 ([link](https://www.mattkeeter.com/research/mpr/)) | interval evaluation over tiles **prunes the expression per region** before per-pixel evaluation; scales to thousands of operations. The model for "a tree of primitives that is cheap per pixel because most of it is pruned per cell" |
| **✓** B. Venu, A. Bosak, J. R. Padrón-Griffe — Procedural multiscale geometry modeling using implicit functions | CGF 44(7), PG 2025 ([link](https://arxiv.org/abs/2504.09553)) | hypertexture-inspired: particulate, fibrous, porous and layered structures synthesised **on the fly by sphere tracing, without precomputation**; adaptive step length from SDF gradients. The closest recent work to the idea in spirit (not real-time vegetation) |
| I. Quilez — articles on domain repetition, SDF raymarching, terrain and forest images ([sdfrepetition](https://iquilezles.org/articles/sdfrepetition), [raymarchingdf](https://iquilezles.org/articles/raymarchingdf)) | web | hashed per-cell content by domain repetition, and its pitfall: content crossing cell borders needs the neighbour cells evaluated too |
| M. Christensen — Distance estimated 3D fractals (Syntopia blog series) | web, 2011 | practical DE fractals, iteration limits by pixel size |

**Note on SDFs for grass.** Sphere tracing needs a distance bound; for a field of 4 mm blades the bound near the
sward is a few millimetres, so a ray grazing the tips takes hundreds of steps. SDF tracing suits the clump and sward
levels (smooth, thick) better than single blades; blades want analytic ray–primitive tests inside a cell grid (DDA),
as in the plan. Segment tracing and interval pruning reduce, not remove, this problem.

## 2. Plants generated during ray tracing (P1, P2)

| Work | Venue | What it contributes |
|---|---|---|
| G. Gardner — Simulation of natural scenes using textured quadric surfaces | SIGGRAPH 1984 | trees as textured ellipsoids with procedural translucency: complexity entirely in the function, geometry trivial |
| W. Reeves, R. Blau — Approximate and probabilistic algorithms for shading and rendering structured particle systems | SIGGRAPH 1985 | grass and trees as stochastic particles with statistical shading (the "André and Wally B." meadow) |
| J. Snyder, A. Barr — Ray tracing complex models containing surface tessellations | SIGGRAPH 1987 | instancing hierarchies for ray tracing plants |
| M. Gervautz, C. Traxler — Representation and realistic rendering of natural phenomena with cyclic CSG graphs | The Visual Computer 1996 ([project](https://cg.tuwien.ac.at/research/rendering/csg-graphs/Publications.html)) | parametric rewriting systems (L-systems) turned into **cyclic CSG graphs traced directly**: the description stays as small as the grammar, only visible paths are expanded, rays are transformed per recursion step. The fractal principle applied to plants |
| C. Traxler, M. Gervautz — Efficient ray tracing of complex natural scenes | Fractal 1997 ([pdf](https://erzherzog.cg.tuwien.ac.at/research/rendering/csg-graphs/Papers/NaturalScenes.pdf)) | plants grown together with a fractal terrain in the same graph; bounding boxes and a 3D grid for cyclic graphs |
| **✓** O. Deussen et al. — Realistic modeling and rendering of plant ecosystems | SIGGRAPH 1998 | approximate instancing: similar plants replaced by representatives (the memory side of P1) |
| A. Dietrich, C. Colditz, O. Deussen, P. Slusallek — Realistic and interactive visualization of high-density plant ecosystems | NPH 2005 | interactive ray tracing of instanced ecosystems with billions of triangles |
| Saarland — multi-level instancing for ray tracing forests | IEEE RT 2006 ([pdf](https://publikationen.sulb.uni-saarland.de/bitstream/20.500.11880/25910/1/MLI_RT2006.pdf)) | procedural scene descriptions evaluated during rendering; nested instances |
| **✓** R. L. Cook, J. Halstead, M. Planck, D. Ryu — Stochastic simplification of aggregate detail | SIGGRAPH 2007 ([link](https://graphics.pixar.com/library/StochasticSimplification)) | render a random subset of many small elements and alter them statistically (area, contrast) so the aggregate looks the same: P5 for counts, the theory behind density thinning with width compensation |

## 3. Volumetric textures, shells and hulls (the closest family to the idea)

| Work | Venue | What it contributes |
|---|---|---|
| J. Kajiya, T. Kay — Rendering fur with three dimensional textures | SIGGRAPH 1989 | *texels*: a 3D texture of density + orientation + lighting model mapped in a shell over a surface, ray-marched. Fur, and the hair shading model still in use |
| F. Neyret — A general and multiscale model for volumetric textures | Graphics Interface 1995 | multiscale (mipmapped) texels: reflectance and density filtered per level (P5) |
| **✓** F. Neyret — Synthesizing verdant landscapes using volumetric textures | EGWR 1996 ([HAL](https://hal.archives-ouvertes.fr/inria-00073845)) | **forests and lawns** as texels mapped over terrain, one ray per pixel, conversion of 3D models into texels. The idea of this plan, 30 years ago, offline |
| F. Neyret — Modeling, animating, and rendering complex scenes using volumetric textures | IEEE TVCG 1998 | animation of texels by deforming the shell; the full method |
| A. Meyer, F. Neyret — Interactive volumetric textures | EGWR 1998 | texels rendered as slices with the z-buffer, real time on 1998 hardware |
| J. Lengyel, E. Praun, A. Finkelstein, H. Hoppe — Real-time fur over arbitrary surfaces | I3D 2001 | shells + fins: the cheap game version of texels |
| P. Decaudin, F. Neyret — Rendering forest scenes in real-time | EGSR 2004 | forests as aperiodic tiling of volumetric texture cells rendered with slices |
| X. Wang et al. — Generalized displacement maps | EGSR 2004 | precomputed distance-to-surface in a shell, view-dependent, for non-heightfield meso-structure |
| S. Porumbescu et al. — Shell maps | SIGGRAPH 2005 | bijective map between a shell over a surface and a texture space: how to trace in "shell space" over curved ground |
| F. Policarpo, M. Oliveira — Relief mapping of non-height-field surface details | I3D 2006 | per-pixel ray march in a few depth layers: the real-time ancestor of tracing inside a thin shell |
| A. Tevs, I. Ihrke, H.-P. Seidel — Maximum mipmaps for fast, accurate and scalable dynamic height field rendering | I3D 2008 | max-mip pyramid for empty-space skipping (P4) |
| P. Decaudin, F. Neyret — Volumetric billboards | CGF 2009 | volumes in hull slabs, sorted, for forests and clouds |
| E. Bruneton, F. Neyret — Real-time realistic rendering and lighting of forests | Eurographics 2012 | prefiltered forest appearance (view- and light-dependent coverage, hot spot, shadowing) from near to far: the P5 model for the far level |
| T. Thonat et al. — Tessellation-free displacement mapping for ray tracing | SIGGRAPH Asia 2021 | ray tracing displaced surfaces directly in a prism hull with min/max hierarchies |
| **✓** G. Bhokare, E. Montalvo, E. Diaz, C. Yuksel — Real-time hair rendering with hair meshes | SIGGRAPH 2024 ([link](https://www.cemyuksel.com/research/hairmesh_rendering)) | strands **generated in shaders at render time** from a coarse hull mesh + a few styling parameters (mesh shaders), with LOD; 100 characters × 100 k strands in 2 ms on an RTX 4090. The artist controls the hull, the shader the detail: the control split wanted here |
| **✓** L. Lipp, A. Jarabo, M. Wimmer, L. Bode — High-performance real-time implicit strand-based hair rendering via software rasterization | I3D 2026, PACMCGIT 9(4) ([arXiv](https://arxiv.org/abs/2607.04230)) | same hair-mesh input, implicit strands, deferred software raster with strand filtering and reconstruction; reported 4× faster than the mesh-shader version at ~4× MSAA quality. Strands are still generated and rasterized, not found by tracing rays in the hull: evidence for detail generated at render time and against the hardware triangle path for thin fibres, not for per-pixel tracing |

## 4. Grass: multi-representation and procedural systems

| Work | Venue | What it contributes |
|---|---|---|
| **✓** F. Perbet, M.-P. Cani — Animating prairies in real-time | I3D 2001 | **three levels: geometry near, volumetric textures mid, 2D texture far**, blended while the camera moves; wind as primitives travelling over the prairie |
| S. Guerraz, F. Perbet, D. Raulo, F. Faure, M.-P. Cani — A procedural approach to animate interactive natural sceneries | CASA 2003 | the same with interaction |
| B. Bakay, P. Lalonde, W. Heidrich — Real time animated grass | Eurographics 2002 (short) | shells for grass |
| **✓** M. Shah, J. Konttinen, S. Pattanaik — Real-time rendering of realistic-looking grass | GRAPHITE 2005 | BTF + view-dependent depth map synthesising a grass surface texture: the far level as a measured appearance function |
| R. Habel, M. Wimmer, S. Jeschke — Instant animated grass | WSCG 2007 ([pdf](https://dspace5.zcu.cz/bitstream/11025/1419/1/Habel.pdf)) | **implicitly defined grass slices composited front to back in a fragment shader**, no billboard geometry: a per-pixel grass function on 2007 hardware |
| **✓** K. Boulanger, S. Pattanaik, K. Bouatouch — Rendering grass in real time with dynamic lighting | IEEE CG&A 29(1) 2009 | geometry near + lit volume slices beyond, per-pixel lighting and shadows, grass density management for arbitrarily shaped patches (lawn polygons) |
| Z. Fan et al. — Simulation and rendering for millions of grass blades | I3D 2015 | tiles instanced from a small blade patch on the GPU |
| K. Jahrmann, M. Wimmer — Responsive real-time grass rendering for general 3D scenes | I3D 2017 | per-blade Bézier physics, the reference for the geometric approach |
| E. Wohllaib — Procedural grass in Ghost of Tsushima | GDC 2021 | clump-driven blade parameters from Voronoi cells: the procedural rules the near level should reuse |
| **✓** B. Kuth et al. — Real-time procedural generation with GPU work graphs | HPG 2024 / PACMCGIT ([link](https://coburggraphicslab.github.io/publication/Kuth24RPG.html)) | biomes and dense grass tiles generated each frame by work graphs, LOD by patch density; the geometric alternative at its most dynamic |
| Real-time GPU tree generation | HPG 2025 ([link](https://diglib.eg.org/items/93fc78c0-71fa-4511-8564-a7e5268bf27a)) | trees generated on the GPU per frame instead of baked meshes |

No 2023–2026 paper on per-pixel (hull-traced) grass at terrain scale was found (two extended searches). Recent grass
work is geometric (mesh shaders, work graphs) or Gaussian.

## 5. Prefiltering and aggregate appearance (P5: what replaces sub-pixel blades)

| Work | Venue | What it contributes |
|---|---|---|
| E. Heitz, F. Neyret — Representing appearance and pre-filtering subpixel data in sparse voxel octrees | HPG 2012 | correct filtering of occupancy + appearance in voxels, correlation-aware |
| E. Heitz, J. Dupuy, C. Crassin, C. Dachsbacher — The SGGX microflake distribution | SIGGRAPH 2015 | compact, filterable orientation distribution for fibre-like media (blades at the mid level) |
| G. Loubet, F. Neyret — Hybrid mesh-volume LoDs for all-scale pre-filtering of complex 3D assets | Eurographics 2017 | keep macro geometry as mesh, turn sub-pixel detail into a volume: exactly the near → mid split |
| B. Bitterli et al. — A radiative transfer framework for non-exponential media | SIGGRAPH Asia 2018 | transmittance through correlated media (grass clumps, vertical structure) is not exponential |
| D. Vicini, W. Jakob, A. Kaplanyan — A non-exponential transmittance model for volumetric scene representations | SIGGRAPH 2021 | a practical non-exponential model for LOD volumes |
| P. Weier et al. — Neural prefiltering for correlation-aware levels of detail | SIGGRAPH 2023 | learned prefiltered LOD that keeps correlation effects (the coverage-vs-view-angle of grass) |
| **✓** S. Diolatzis, J. Novák, F. Rousselle, J. Granskog, M. Aittala, R. Ramamoorthi — MesoGAN: generative neural reflectance shells | CGF 2023 ([link](https://research.nvidia.com/labs/rtr/publication/diolatzis2023mesogan)) | a **thin neural volumetric shell over a surface** with a StyleGAN texture + learned height; multi-scale (filterable), conditioned on artistic parameters (fibre length, density). The neural version of the hull idea; cost and control are the open points |
| **✓** L. Stadter, N. Hofmann, M. Stamminger — Neural volumetric level of detail for path tracing | VMV 2024 ([link](https://diglib.eg.org/items/1dd1ca8c-c74e-4a33-a2e8-38d02bc88bd6)) | neural sparse-volume LOD demonstrated on dense foliage |
| **✓** Y. Zhou, T. Huang, R. Ramamoorthi, P. Sen, L.-Q. Yan — Appearance-preserving scene aggregation for level-of-detail rendering | ACM TOG 2024/25 ([arXiv](https://arxiv.org/abs/2409.03761)) | *ABSDF*: the far-field appearance of all surfaces in a voxel, including view-dependent occlusion; shown on forests. The formal model for the mid / far statistics |

## 6. Self-similarity in data structures (the fractal analogy on the memory side)

| Work | Venue | What it contributes |
|---|---|---|
| M. Barnsley — Fractals everywhere | book, 1988 | IFS; the fern as the textbook case of a plant from four affine maps |
| V. Kämpe, E. Sintorn, U. Assarsson — High resolution sparse voxel DAGs | SIGGRAPH 2013 | identical subtrees shared: repeated structure costs nothing |
| **✓** A. J. Villanueva, F. Marton, E. Gobbetti — SSVDAGs: symmetry-aware sparse voxel DAGs | I3D 2016, JCGT 2017 ([pdf](https://www.crs4.it/vic/data/papers/i3d2016-symmetry-dags.pdf)) | subtrees shared up to mirror transforms: ~0.05 bit / voxel on 100 G voxels |
| **✓** Molenaar, Eisemann — Transform-aware sparse voxel DAGs | 2025 ([link](https://repository.tudelft.nl/record/uuid:205bde25-3ece-492c-848c-96e3fa38940c)) | sharing under more transforms and approximate similarity: the closest data-structure analogue of an IFS |

Relevance: a lawn as a DAG of a few blade / clump / patch "tiles" under transforms is P1 without hashing; it gives
exact authored repetition control but visible repetition unless the transform set is rich.

## 7. Control over procedural functions (P6)

| Work | Venue | What it contributes |
|---|---|---|
| M. Cohen, J. Shade, S. Hiller, O. Deussen — Wang tiles for image and texture generation | SIGGRAPH 2003 | aperiodic tiling from a few tiles, also for plant distributions |
| S. Lefebvre, F. Neyret — Pattern based procedural textures | I3D 2003 | texture elements placed on the fly by a procedural *pattern* with user control, evaluated per pixel: the control model nearest to the plan's region layer |
| S. Lefebvre, S. Hornus, F. Neyret — Texture sprites | I3D 2005 | sprites stored in an octree over the surface, evaluated per pixel: authored placement + per-pixel evaluation |
| J. Kopf, D. Cohen-Or, O. Deussen, D. Lischinski — Recursive Wang tiles for real-time blue noise | SIGGRAPH 2006 | infinite, density-controlled point sets, evaluable locally and hierarchically (placement with P2 + P3) |
| A. Lagae et al. — A survey of procedural noise functions | CGF 2010 | noise as the basis of placement and variation fields; filtering of noise (P5 for textures) |
| E. Heitz, F. Neyret — High-performance by-example noise using a histogram-preserving blending operator | HPG 2018 | by-example stochastic tiling: artist-provided example, procedural infinite extension |
| J.-D. Génevaux et al. — Terrain modelling from feature primitives | CGF 2015 | **a construction tree of primitives with blend operators, evaluated as a function, with acceleration for per-point evaluation**: the authoring + evaluation model of the plan's region tree, for terrain |
| **✓** F. Grosbellet, A. Peytavie, É. Guérin, É. Galin, S. Mérillou, B. Beneš — Environmental objects for authoring procedural scenes | CGF 2016 ([link](https://perso.liris.cnrs.fr/egalin/Articles/2016-environmental-objects.pdf)) | objects carry scalar fields (influence on surroundings) + procedural effects (grass tufts, leaves, snow); scale ratio > 10⁴ between smallest detail and scene |
| **✓** É. Guérin et al. — Efficient modeling of entangled details for natural scenes | PG 2016 | many grass tufts, stones, leaves generated with control |
| M. Gaillard et al. — Dendry: a procedural model for dendritic patterns | I3D 2019 | a fractal-like local function with control points, evaluable at any point without global state |
| A. Emilien et al. — WorldBrush | SIGGRAPH 2015 | interactive example-based brushing of procedural distributions |
| J. Gain et al. — EcoBrush | CGF (Eurographics) 2017 | brushing ecosystem distributions with statistics preserved |
| **✓** M. Riso, É. Michel, A. Paris, V. Deschaintre, M. Gaillard, F. Pellacini — Direct manipulation of procedural implicit surfaces | SIGGRAPH Asia 2024, TOG 43(6) | strokes in the viewport → parameters via automatic differentiation: control of a procedural implicit model *after* it is written |

## 8. Analysis

**The idea is old; the setting is new.** Texels over terrain for lawns and forests (Neyret 1996), three-level
prairies (Perbet & Cani 2001), per-pixel implicit grass slices (Habel 2007) and geometry + volume slices for arbitrary
grass patches (Boulanger 2009) cover most of the concept. What none of them had: a 2026 GPU budget (~3 k instructions
per pixel at 1080p within 1.5 ms, see the plan), hash-based content instead of a stored, tiled 3D texture, prefiltering
theory for correlated media (§5), and an authored region tree evaluated per cell (§7). The recent hair work (§3: hair
meshes, implicit strands) shows that "coarse hull + parameters, detail generated at render time" is practical for thin
fibres. It does not show that tracing them per pixel is fast: both methods generate strands and rasterize them, so
their cost still grows with the number of strands drawn. Whether per-pixel tracing pays off for grass is open; the
plan's step 1 benchmark has to answer it.

**Where the fractal analogy holds and where it breaks.**

- Holds for P2 (lazy evaluation in the cells the ray crosses), P4 (max-height mips as the distance bound) and P5
  (statistics instead of sub-pixel blades): these decide the cost, and they transfer directly.
- Breaks for P1 / P3 as *recursion*: grass is not self-similar over many scales. There are about three levels
  (blade → clump → sward), not an infinite cascade, so the "fractal" gain is not infinite detail but **constant cost
  per pixel** and correct filtering. Trees are more self-similar (branching, Gervautz & Traxler, IFS), so the analogy
  is stronger for crowns and needle sprays than for grass.
- SDF / sphere tracing, the usual fractal machinery, is a poor fit for single blades (tiny distance bounds near thin
  geometry, §1 note). Analytic tests in a 2D cell DDA fit better; SDFs fit clumps and the sward envelope.

**What is given up for the decoupling** (P6): per-blade identity and exact placement (only region-level control and
seeds), interaction that needs per-blade state (trampling must be a field, not a simulation), stateful wind (must be a
stateless function of position and time), species that cannot be expressed in the function (flowers, rosettes stay
instances), and some lighting effects inside the sward that the statistics approximate. Rendering-side gains: no
overdraw, shading once per pixel, real depth for compositing, cost independent of grass density.

**Candidate formulations** (to be decided by the plan's step 1 benchmark):

| | Formulation | Near | Mid / far | Control | Main risk |
|---|---|---|---|---|---|
| A | Texel shells (Neyret, Decaudin): a tileable 3D texture of the sward traced in shell space, with aperiodic tiling | weak (resolution of the texel) | good, filterable mips | per tile set + region blend | repetition, memory, near quality |
| B | Hashed analytic blades in a cell DDA + per-cell statistics (the plan) | good | statistics (SGGX / ABSDF-like) baked from the near function | region tree + seeds | grazing-angle cost, level matching |
| C | SDF of clumps / sward with sphere tracing (Quilez-style, Venu 2025) | blades poor, clumps good | good | primitive tree (Génevaux) | step count near thin geometry |
| D | Neural shell (MesoGAN, neural LOD) | moderate | very good | conditioning parameters only | inference cost, training pipeline, weak control |
| E | Hybrid: geometric or splat grass 0–3 m, B or A beyond | best | as B / A | as now near, region tree beyond | two systems to match |

B with E as the fallback is what the plan follows; A is the reference for the mid level if the per-cell statistics do
not converge under TAA; C is worth a short experiment for the clump level; D is a watch item.

**For other vegetation.** The same split applies to tree crowns (hull = crown envelope, function = branch / leaf
clusters by hash, statistics for the far crown: Gardner 1984, Decaudin & Neyret 2004, Bruneton & Neyret 2012) and to
needle sprays, where self-similarity is real and cyclic-graph or DAG instancing (§2, §6) applies.

## 9. Reading order

1. Neyret 1996 (verdant landscapes) and Neyret 1998 (TVCG): the full concept.
2. Perbet & Cani 2001; Boulanger et al. 2009; Habel et al. 2007: grass-specific levels and per-pixel slices.
3. Bhokare et al. 2024; Lipp et al. 2026: the modern hull-to-detail pipeline and its numbers.
4. Hart & DeFanti 1991; Amanatides 1984; Keeter 2020: footprint-bounded evaluation, pruning a function per region.
5. Loubet & Neyret 2017; Zhou et al. 2024/25; Heitz et al. 2015: what the mid / far levels must store.
6. Génevaux et al. 2015; Lefebvre & Neyret 2003; Grosbellet et al. 2016: control over a function.
7. Gervautz & Traxler 1996; Cook et al. 2007: plants as lazily traced grammars; statistical simplification.
8. Venu et al. 2025; Diolatzis et al. 2023: current implicit / neural shells.
