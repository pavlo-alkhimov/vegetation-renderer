# 16 — Splat count reduction: literature survey

State: December 2026. Collects the publications on Gaussian splatting where **fewer splats** is a goal ("compaction",
as opposed to "compression" = smaller files), and draws conclusions for our authored / procedural splats
([09](09-gaussian-splatting.md), [14](14-procedural-plants.md), [15](15-procedural-content.md), the splat editor in
`tools/splat_editor/`).

Figures are the authors' own, mostly novel-view benchmarks on captured scenes (Mip-NeRF 360, Tanks & Temples, Deep
Blending) against vanilla 3DGS, which typically has 1–6 M Gaussians per scene. Rows marked 2026 were found by web
search after the main survey and checked only against abstracts or summaries. Links are given where they were verified;
the other entries are cited by title and venue.

## 1. Post-hoc pruning (score → remove → fine-tune)

| Paper | Venue | Criterion | Reported reduction |
|---|---|---|---|
| LightGaussian | NeurIPS 2024 | global significance (hit count × opacity × volume), SH distillation, VQ | ~66 % fewer, 15× smaller |
| Reducing the Memory Footprint of 3DGS (Papantonakis et al.) | I3D 2024 | redundant / overlapping Gaussians, adaptive SH | ~50 % fewer, ~27× less memory |
| RadSplat | 2024 | max ray contribution (NeRF prior) | ~10× fewer, 900+ FPS |
| [Trimming the Fat](https://arxiv.org/html/2406.18214v1) | 2024 | gradient-based importance, iterative | up to 75 % fewer, ~50× compression |
| [LP-3DGS](https://arxiv.org/pdf/2405.18784) | NeurIPS 2024 | learned pruning ratio | ratio found automatically |
| [PUP 3D-GS](https://openaccess.thecvf.com/content/CVPR2025/papers/Hanson_PUP_3D-GS_Principled_Uncertainty_Pruning_for_3D_Gaussian_Splatting_CVPR_2025_paper.pdf) | CVPR 2025 | Fisher / Hessian sensitivity, 2 rounds (80 % + 50 %) | 90 % fewer |
| [Speedy-Splat](https://openaccess.thecvf.com/content/CVPR2025/papers/Hanson_Speedy-Splat_Fast_3D_Gaussian_Splatting_with_Sparse_Pixels_and_Sparse_CVPR_2025_paper.pdf) | CVPR 2025 | soft (during training) + hard pruning | 10.6× fewer, ~6.7× faster rendering |
| [Gaussian Herding (optimal transport)](https://arxiv.org/html/2506.09534v2) | 2025 | global merge instead of delete | 10 % kept, negligible loss |
| [LMnOP](https://arxiv.org/pdf/2611.30102) ([summary](https://radiancefields.com/papers/lmnop-pruning-3d-gaussian-splatting-via-leave-many-out-importance)) | 2026 | leave-many-out importance (loss when removed together with random others) | best in 16 of 18 metrics at 90 % / 99 % removal |
| [Object-centric 2DGS](https://arxiv.org/html/2501.08174v1) | 2025 | occlusion-aware | ~2× fewer; 80–90 % of occluded removed |

## 2. Density control: grow fewer in the first place (often with a budget)

| Paper | Venue | Idea | Reported reduction |
|---|---|---|---|
| Mini-Splatting / Mini-Splatting2 | ECCV 2024 / 2024 | blur split, depth reinitialisation, sampling-based simplification | ~0.2–0.5 M Gaussians, ~5–7× fewer |
| Revising Densification (Rota Bulò et al.) | ECCV 2024 | pixel-error densification, opacity correction, explicit cap | count controllable |
| 3DGS-MCMC | NeurIPS 2024 | fixed budget, relocation, opacity / scale L1 | better quality at equal count |
| Taming 3DGS | SIGGRAPH Asia 2024 | score-guided densification to a budget | ~4–5× fewer at 3DGS quality |
| [SteepGS](https://openaccess.thecvf.com/content/CVPR2025/html/Wang_Steepest_Descent_Density_Control_for_Compact_3D_Gaussian_Splatting_CVPR_2025_paper.html) | CVPR 2025 | provable split rule, minimal offspring | ~50 % fewer (Deep Blending 2.6–3.3 M → 1.4–1.5 M) |
| [ConeGS](https://arxiv.org/pdf/2511.06810) | 2025 | pixel-cone error-guided densification, opacity penalty | sparse without a budget |
| [LiteGS](https://arxiv.org/pdf/2503.01199v2) | 2025 | training / pruning pipeline | ~⅓ of the primitives |
| [Birth-Death Structural Learning](https://neurips.cc/virtual/2026/poster/155061) | NeurIPS 2026 | variational birth / death score on top of MCMC | ~200 k vs ~263 k; largest gains at tight budgets |
| [SPARE-GS](https://arxiv.org/abs/2607.16624) | 2026 | global budget optimisation, regional quotas | budget-exact |
| [Polarized opacity prior](https://arxiv.org/html/2608.22344v1) | 2026 | stops runaway growth early, importance-sampled budget | strict budget |
| [Error-driven density control (sparse views)](https://scholars.wlu.ca/cgi/viewcontent.cgi?article=4055&context=etd) | thesis 2026 | error-driven growth with a hard cap | ~14 k primitives, 6–21× fewer |
| [BudgetSplat](https://arxiv.org/html/2611.06593) | 2026 | feed-forward, user-set keep ratio | ~45 % fewer than FreeSplat at a 25 % budget |

## 3. Learned masks and sparsity

| Paper | Venue | Idea | Reported reduction |
|---|---|---|---|
| Compact 3DGS (Lee et al.) | CVPR 2024 | learnable mask, hash-grid colour, residual VQ | ~2.5× fewer |
| EAGLES; Compact3D (Navaneet et al.) | ECCV 2024 | quantised attributes + opacity pruning | moderate |
| EfficientGS | 2024 | selective densification, pruning, SH distillation | several × fewer |
| MaskGaussian | CVPR 2025 | probabilistic masks | ~60 % fewer |
| GaussianSpa | CVPR 2025 | sparsity as constrained optimisation | ~10× fewer |
| [Gradient-Driven Natural Selection](https://arxiv.org/html/2511.16980) | 2025 | learnable pruning without hand-made criteria | large, more uniform distribution |
| [Optimized Minimal Gaussians (OMG)](https://arxiv.org/html/2503.16924v1) | 2025 | local-distinctiveness pruning + small neural field | ~0.4–0.6 M, < 5 MB, 600+ FPS |
| [OMG-4D](https://arxiv.org/html/2510.03857v1) | 2025 | sample / prune / merge for dynamic scenes | significant |

## 4. Richer primitives (each one covers more)

| Paper | Venue | Idea | Effect |
|---|---|---|---|
| GES (Generalized Exponential Splatting) | CVPR 2024 | sharper kernel | ~50 % less memory |
| [Deformable Beta Splatting](https://arxiv.org/html/2501.18630v2) | SIGGRAPH 2025 | bounded, deformable Beta kernel | 45 % of the parameters, 1.5× faster |
| 3D Convex Splatting | CVPR 2025 | smooth convexes; hard edges, flat surfaces | fewer primitives there |
| 3D Half-Gaussian Splatting | 2024 | split kernel | quality-oriented |
| Textured Gaussians, BBSplat, [Nexels](https://arxiv.org/pdf/2512.13796) | 2025 | texture per primitive | fewer primitives but more overdraw, often slower |

## 5. Anchors and neural decoders

Scaffold-GS (CVPR 2024), HAC (ECCV 2024), Octree-GS (2024, LOD), OMG: the stored primitives are fewer, the cost moves
into a decoder.

## 6. Surveys and benchmarks

- [3DGS.zip](https://arxiv.org/html/2407.09510v5): defines the compaction / compression split, comparison tables.
- [Compression in 3DGS: a survey](https://arxiv.org/pdf/2502.19457).
- [KISS-GS](https://arxiv.org/pdf/2608.26948) (2026): simple baseline, side-by-side comparison of compaction methods.

## 7. Analysis

1. **Most Gaussians are redundant.** All families agree that on captured scenes 80–90 % of vanilla 3DGS Gaussians can
   be removed for ~0.1–0.3 dB PSNR (10×: PUP, Speedy-Splat, GaussianSpa, RadSplat, Herding). Beyond ~90 % per-Gaussian
   scores fail: Gaussians redundant one by one but needed jointly are removed together and leave holes. LMnOP targets
   exactly this (99 % regime); merging (Herding, OMG-4D) degrades more gracefully than deleting.
2. **Controlling growth beats pruning afterwards.** The 2025–26 trend moves from pruning a bloated model to not
   creating it (Taming, MCMC, SteepGS, Birth-Death, SPARE-GS): the budget becomes a first-class parameter, training is
   cheaper and quality at a given count is better. Pruning remains the tool for existing models.
3. **The simple score is hard to beat.** Accumulated or maximum blending weight (α·T over many views) is used in some
   form by LightGaussian, RadSplat, Taming and Speedy-Splat: cheap and robust. Hessian / Fisher (PUP) and leave-many-out
   (LMnOP) pay off mainly at extreme ratios.
4. **Speed scales with count, but not linearly.** Speedy-Splat: 10.6× fewer Gaussians, 6.7× faster. Rendering time
   follows pixel coverage, overdraw and sorting; large faint Gaussians cost far more than their share of the count.
   Textured primitives cut the count but raise overdraw and can be slower.
5. **Caveats.** All results are novel-view PSNR on captured scenes with differently tuned baselines; none evaluates
   authored or procedural content. The 2026 figures come from abstracts. Cross-paper comparisons are rough; 3DGS.zip and
   KISS-GS give the fairest side-by-side tables.

## 8. Consequences for this project

Our splats are authored or procedural, not fitted to photos, so the photometric training loops do not apply directly.
What transfers:

- **Contribution pruning as a tool.** Render a plant from many views, accumulate α·T per splat, drop the splats below a
  threshold or below a budget rank. Usable as an editor tool (*Prune*) and as a step in the recipe pipeline.
- **Budget-first generation.** Taming / MCMC applied to recipes: every plant and LOD gets a splat budget and the
  generators fit it by construction instead of being pruned afterwards (fits the recipe system of
  [15](15-procedural-content.md)).
- **Merging for LOD.** Herding-style moment-matched merging (two Gaussians → one with the same mean and covariance) is a
  natural distance-LOD operator for vegetation and better than deleting.
- **Richer kernels.** The editor's generalized edge mode is close to GES / DBS, and convex splatting shows that hard
  kernels suit leaves. But the editor's Compare showed that hard edges on curved blades needed 3× more splats (the kink
  problem). Deformable Beta kernels, or a per-splat bend parameter, would handle curves without the extra splats: the
  most relevant primitive paper for us.
- **Stochastic path ([09](09-gaussian-splatting.md)).** With stochastic transparency the frame cost follows covered
  pixels × layers more than the count, so pruning large faint splats matters more than small opaque ones (point 4).
