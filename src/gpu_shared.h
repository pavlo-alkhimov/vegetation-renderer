// GPU-visible structs, included by C++ and Slang (docs/01: one definition of every GPU struct).
// Only 4-byte scalars and 16-byte vectors, so std430 and scalar layout agree.
#pragma once

#ifdef __SLANG__
typedef uint     u32;
typedef int      i32;
typedef float    f32;
typedef uint64_t u64;
typedef float4   v4;
#define GPU_PTR(T) T*
#else
typedef struct { f32 x, y, z, w; } v4;
#define GPU_PTR(T) u64
#endif

// Terrain patch: TERRAIN_PATCH_QUADS^2 quads, i.e. 128 triangles (docs/12).
#define TERRAIN_PATCH_QUADS 8
#define TERRAIN_MAX_LEVELS  16

#define DEBUG_SHADED  0
#define DEBUG_LOD     1
#define DEBUG_CONTOUR 2
#define DEBUG_NORMALS 3
#define DEBUG_UNLIT    4    // albedo only (gallery)
#define DEBUG_ALPHA    5    // coverage: opaque white, alpha-tested away dark (gallery)
#define DEBUG_UV       6    // texture coordinates as colour (gallery)
#define DEBUG_OVERDRAW 7    // additive count of rasterized fragments (gallery, blending pipelines)

struct TerrainNode {
    u32 gx, gz;             // grid sample of the patch's min corner (x east, z north)
    u32 level;              // vertex step = 1 << level samples
    u32 pad;
};

// Bindless texture slots.
#define TEX_HEIGHT 0
#define TEX_MASK   1        // RG8: r = forest (canopy) density, g = ground-cover density; covers the terrain extent
#define TEX_GC     2        // per ground-cover species s: TEX_GC + 2s albedo (sRGB + alpha), + 2s + 1 surface (ground_cover_file.h)
#define TEX_COVER   40      // baked ground-cover top view per habitat h (meadow, edge, floor): TEX_COVER + 2h colour
                            // (sRGB, premultiplied by coverage, a = coverage), + 2h + 1 surface (normal xz, height, -)
#define TEX_IMPOSTOR 46     // ground-cover impostor atlas: colour (sRGB, premultiplied, a = coverage), + 1 normal
#define TEX_STRIPE   48     // ground-cover stripe side-view atlas: colour (sRGB, premultiplied), + 1 normal (instance frame)
#define TEX_SCENE   64      // frame targets (recreated with the swapchain): scene colour (tonemapped, RGBA16F),
#define TEX_MOTION  65      // motion (uv of this frame - uv of the previous frame, RG16F),
#define TEX_DEPTH   66      // depth (D32, reversed Z),
#define TEX_HISTORY 67      // TAA history, 2 images (ping-pong): TEX_HISTORY + 0/1
#define TEX_FROZEN  69      // gallery background: the last world frame
#define TEX_HIZ     70      // depth pyramid of the last frame (R32F, farthest depth per texel = min in reversed Z), one
#define HIZ_MAX_MIPS 12     // slot per mip: TEX_HIZ + m; mip 0 = half the screen

// Samplers (bindless sampler array).
#define SAMPLER_LINEAR_CLAMP 0
#define SAMPLER_ANISO_REPEAT 1  // trilinear + anisotropic, wrapping (ground-cover atlases)
#define SAMPLER_COUNT        2

// Sun shadows: cascaded shadow map, D32 array, reversed Z (larger = closer to the sun).
#define SHADOW_CASCADES 4
#define SHADOW_SIZE     2048

// Vegetation baseline (docs/06 §5, "baseline" section): trees as meshlets via task + mesh shaders.
#define TREE_LODS            4
#define TREE_MESHLET_VERTS   64
#define TREE_MESHLET_TRIS    124
#define TREE_CHUNK           32     // instances per task workgroup
#define TREE_CELL            256.0  // placement cell = render-origin cell (docs/02)

#define MAT_BARK      0
#define MAT_LEAF      1             // broadleaf card: a few procedural leaves
#define MAT_NEEDLE    2             // conifer spray card
#define MAT_CLUSTER   3             // LOD2 crown card: blob of foliage
#define MAT_BILLBOARD 4             // LOD3 crossed quads: whole-tree silhouette

#define VEG_TREES 1u                // FrameConstants.veg_flags
#define VEG_COVER 2u

struct TreeVertex {                 // 24 B, model space (metres, y up, origin at the stem base)
    f32 x, y, z;
    u32 normal;                     // snorm 10:10:10
    u32 uv;                         // 2 x u16, value / 1024
    u32 attr;                       // material 0-7 | ao 8-15 | sway weight 16-23 | card seed 24-31
};

struct TreeMeshlet {                // ≤ TREE_MESHLET_VERTS vertices, ≤ TREE_MESHLET_TRIS triangles
    u32 vertex_offset;              // into the vertex array
    u32 triangle_offset;            // into the triangle array (u32 = 3 x u8 local indices)
    u32 vertex_count;
    u32 triangle_count;
};

struct TreeType {                   // one species variant
    u32 meshlet_first[TREE_LODS];
    u32 meshlet_count[TREE_LODS];
    v4 leaf_color;                  // rgb albedo, w unused
    v4 bark_color;                  // rgb albedo, w = height (m)
    v4 bounds;                      // xyz = sphere centre (model space), w = radius
    v4 shape;                       // x = crown base / height, y = 1 conifer, z = crown radius / height,
                                    // w = trunk radius / crown radius
};

struct TreeInstance {               // 16 B
    f32 x, y, z;                    // x, z relative to the cell corner; y above the terrain's height_min
    u32 packed;                     // type 0-7 | yaw 8-15 | scale 16-23 (0.6 + v / 255 * 0.8) | tint 24-31
};

struct TreeChunk {                  // ≤ TREE_CHUNK consecutive instances of one cell; one task workgroup
    u32 first;
    u32 count;
    f32 ox, oz;                     // cell corner relative to the render origin
};

// Ground cover (all small non-woody plants): Poly Haven scans (ground_cover_file.h) as meshlets, placed every frame from the
// vegetation mask by hash (nothing stored). Two layers in one dispatch (SV_GroupID.z): dense small cells near the
// camera for species with a short draw distance (grasses, low forbs), coarse cells further out for the tall ones.
// One task workgroup per cell, GC_CELL_SLOTS candidates.
#define GC_LODS          3
#define GC_MAX_SPECIES   16
#define GC_MAX_VARIANTS  256
#define GC_CELL_SLOTS    32
#define GC_LAYERS        2
// Ranges (all x the ground-cover distance factor, FrameConstants.veg.y): near = complete meshes up to GC_NEAR_DISTANCE
// (interaction, real parallax), mid = two crossed curved stripes with baked side views up to each species' reach
// (GcSpecies.shape.z, ~GC_MID_DISTANCE), far = impostors to GC_IMP_DISTANCE, then the terrain's baked top view.
#define GC_NEAR_DISTANCE 3.0     // m: mesh -> stripe switch (dithered +-17 %)
#define GC_MID_DISTANCE  25.0    // m: end of the dense layer (stripes at full density to ~60 % of it)
#define GC_TALL_REACH    30.0    // m: species reaching further (nettle, fern) belong to layer 1
#define GC_LOD_STRIPE    3       // GcVsOut lod value of stripe fragments
// Stripe side views: 2 per variant (from +z and +x in the instance frame), GC_STRIPE_FRAME px, one atlas.
#define GC_STRIPE_FRAME  128
#define GC_STRIPE_ATLAS_W 2048
#define GC_STRIPE_ATLAS_H 1024
#define GC_HABITATS      3       // meadow, forest edge, forest floor
#define GC_BAKE_TILE     6.0     // m, side of the baked top-view tile (a multiple of both layer cells)
#define GC_BAKE_SIZE     2048    // texels
// Mid field: one hemi-octahedral impostor per variant (GC_IMP_FRAMES^2 views of the upper hemisphere, GC_IMP_FRAME px each),
// all variants in one atlas of GC_IMP_GRID^2 variant tiles. Placed in GC_IMP_CELL cells up to GC_IMP_DISTANCE.
#define GC_IMP_FRAMES    8
#define GC_IMP_FRAME     64
#define GC_IMP_GRID      8       // up to 64 variants
#define GC_IMP_ATLAS     (GC_IMP_GRID * GC_IMP_FRAMES * GC_IMP_FRAME)
#define GC_IMP_CELL      2.0     // m
#define GC_IMP_DISTANCE  120.0   // m
static const float GC_LAYER_CELL[GC_LAYERS] = {0.6f, 2.0f};    // m

struct GcVariant {               // 48 B
    u32 meshlet_first[GC_LODS];
    u32 meshlet_count[GC_LODS];
    u32 species;
    f32 height;                     // m at scale 1, base at y = 0
    f32 radius;                     // m, horizontal
    f32 bound;                      // m, radius of the bounding sphere around (0, height / 2, 0): impostor frames
    u32 pad[2];
};

struct GcSpecies {               // 48 B
    u32 first_variant, variant_count;
    u32 albedo_tex, surface_tex;    // bindless indices
    v4 habitat;                     // cover per m²: x meadow, y forest edge, z forest floor;
                                    // w = flags as float: + 1 alpha-tested cards, + 2 follows the meadow height
    v4 shape;                       // x, y = scale range; z = draw distance (m); w = wind response (0 rigid .. 1)
};

struct GcScene {                 // static, written once at load
    GPU_PTR(GcVariant) variants;
    GPU_PTR(GcSpecies) species;
    GPU_PTR(TreeMeshlet) meshlets;
    GPU_PTR(TreeVertex) vertices;   // uv = 2 x unorm16 mapping [-4, 4]
    GPU_PTR(u32) triangles;
    u32 species_count;
    u32 pad;
};

// Grass as Gaussian splats (docs/plans/grass-splats.md): a second ground-cover mode. Tufts of splats near the camera,
// a separate low-frequency far model of flat splats per ground cell, no impostors. Stochastic opaque splats (docs/09):
// a fragment is kept if the Gaussian's alpha exceeds a per-pixel threshold; TAA averages. LOD transitions morph every
// splat into its parent in the next coarser level, so only one set is drawn at any distance.
#define GS_LODS          4
#define GS_MAX_VARIANTS  8
#define GS_MAX_LEAVES    8192
#define GS_BASE_CELL     0.6     // m: placement grid (as ground-cover layer 0), GS_SLOTS candidates per cell
#define GS_SLOTS         32
#define GS_TASK_TUFTS    192     // tufts per task workgroup (one quadtree leaf)
#define GS_GROUP_SPLATS  64      // splats per mesh workgroup (4 vertices, 2 triangles each)
#define GS_FAR_START     20.0    // m (x distance factor): tufts' coarsest level morphs into the far model ...
#define GS_FAR_END       30.0    // ... until here; beyond only the far model
#define GS_FAR_CELL      2.4     // m: far-model cell (4 flat splats each)
#define GS_FADE_START    100.0   // m: the far model flattens onto the terrain's top view ...
#define GS_FADE_END      120.0   // ... and is gone here
#define GS_LEAF_TUFTS    0u
#define GS_LEAF_FAR      1u
#define GS_NO_PARENT     0xffffffffu

struct GsSplat {                 // 64 B, model space of a tuft (metres at scale 1, y up, base at the origin)
    f32 x, y, z;
    u32 color;                   // rgb albedo (sRGB 8 bit), a = opacity
    f32 c00, c01, c02, c11, c12, c22;   // covariance (m²)
    u32 parent;                  // index (into the splat array) of the parent in the next coarser level; GS_NO_PARENT
    u32 attr;                    // children (as a parent) 0-7 | wind weight 8-15 | blade 16-23
    u32 normal;                  // snorm 10:10:10, the shortest axis
    u32 pad[3];
};

struct GsVariant {               // one tuft variant: GS_LODS levels, each a run of splats
    u32 first[GS_LODS];
    u32 count[GS_LODS];
    v4 info;                     // x = height (m at scale 1), y = radius, zw unused
};

struct GsLeaf {                  // one quadtree leaf this frame, front to back
    f32 x, z;                    // terrain-local metres of the min corner
    f32 size;                    // m
    u32 kind;                    // GS_LEAF_*
};

struct GsStats {                 // GPU counters, host-visible, zeroed by the CPU before the frame
    u32 tufts[GS_LODS];
    u32 splats;                  // tuft splats emitted
    u32 far_splats;
    u32 leaves;                  // task workgroups that produced work
    u32 occluded;                // leaves rejected by the depth pyramid
};

struct GsScene {                 // per frame (upload buffer)
    GPU_PTR(GsSplat) splats;
    GPU_PTR(GsVariant) variants;
    GPU_PTR(GsLeaf) leaves;
    GPU_PTR(GsStats) stats;
    u32 variant_count;
    u32 leaf_count;
    u32 hiz_tex;                 // bindless index of the depth pyramid (previous frame), 0 = none
    u32 hiz_mips;
    v4 hiz_size;                 // xy = mip 0 size (px), zw unused; projection: ViewConstants.prev_view_proj
};

struct VegScene {                   // static, written once at load
    GPU_PTR(TreeInstance) instances;
    GPU_PTR(TreeType) types;
    GPU_PTR(TreeMeshlet) meshlets;
    GPU_PTR(TreeVertex) vertices;
    GPU_PTR(u32) triangles;
};

// Camera-space convention: x east, y up, z north (left-handed), all positions relative to the render origin
// (docs/02). Projection: reversed-Z, infinite far plane.

// One per rendered view (main camera; later shadow cascades). Culling and projection use the view; LOD, fog and
// shading use the main camera in FrameConstants, so every view sees the same geometry.
#define MAX_VIEWS 8
struct ViewConstants {
    v4 view_proj[4];        // rows: clip = (dot(r0, p), dot(r1, p), dot(r2, p), dot(r3, p)), p = (rel, 1); jittered
    v4 prev_view_proj[4];   // previous frame, expressed relative to the current render origin
    v4 planes[6];           // inward: xyz unit normal, w = d; inside if dot(n, p) + d >= 0; unused = (0, 0, 0, 1)
    v4 jitter;              // xy = sub-pixel jitter (NDC) contained in view_proj; z = LOD bias (shadow views: 1)
};

struct FrameConstants {
    v4 cam_pos;             // xyz, w = near plane (m)
    v4 cam_right;           // xyz, w = proj_x = 1 / (tan(fov_y / 2) * aspect)
    v4 cam_up;              // xyz, w = proj_y = 1 / tan(fov_y / 2)
    v4 cam_fwd;             // xyz, w = time (s)
    v4 sun_dir;             // xyz towards the sun, w = fog density (1/m)
    v4 terrain;             // x, z of sample (0,0) relative to render origin; z = spacing (m); w = height_min - origin.y
    v4 terrain_size;        // x = width, y = height (samples), z = height_scale * 65535 (m per unorm unit), w = unused
    v4 morph[TERRAIN_MAX_LEVELS];   // per level: x = morph start (m), y = 1 / (end - start)
    v4 veg;                 // x = tree draw distance (m), y = ground-cover distance scale (all its ranges), z = pixels per unit of size/distance at 1 m,
                            // w = unused
    v4 tree_lod;            // projected tree height (px) above which LOD 0 / 1 / 2 is used; w = unused
    v4 wind;                // xz = wind direction (unit), y = strength, w = unused
    v4 cover;               // rgb = meadow ground-cover albedo (linear; mean of the living grass texels), w = greenness:
                            // how far bleached texels of the meadow grasses are recoloured to living green (season)
    v4 screen;              // xy = render size (px), zw = 1 / size
    v4 taa;                 // x = previous frame's time (s, for motion vectors of wind), y = weight of the current
                            // frame in the TAA blend (1 = no history), z, w = unused
    v4 shadow_split;        // view depth (m) where shadow cascade 0..3 ends; views[1 + c] are the cascades
    v4 shadow_texel;        // world size (m) of a shadow-map texel per cascade
    v4 gc_bake;             // ground-cover bake (load time only): xyz = habitat weights, w = tile size (0 = normal frame)
                            // w < 0: one instance of variant gc_bake_pass at the origin (view bakes, gallery)
    v4 viewport;            // xy = origin, zw = size (px) of the viewport being drawn (world: the whole screen)
    v4 gallery_blend;       // gallery: fraction of pixels kept per representation (x mesh, y stripe, z impostor);
                            // (1, 1, 1) except in the BLEND layout
    u32 height_tex;         // bindless index
    u32 debug_mode;         // DEBUG_*
    u32 mask_tex;           // bindless index
    u32 veg_flags;          // VEG_*
    u32 history_tex;        // bindless index of the TAA history read this frame
    i32 gc_cell_x[GC_LAYERS]; // per layer: terrain-local cell index of the dispatch grid's (0,0)
    i32 gc_cell_z[GC_LAYERS];
    u32 gc_cells[GC_LAYERS];  // per layer: grid side in cells (the dispatch covers the largest)
    u32 shadows;            // 1 = sun shadow map valid this frame
    u32 gc_bake_pass;       // ground-cover bake: pass index (each pass adds instances with other hashes); impostor bake
                            // (gc_bake.w < 0): the variant
    i32 gc_imp_cell_x;      // mid-field dispatch grid (0,0), terrain-local GC_IMP_CELL cell index
    i32 gc_imp_cell_z;
    u32 gc_imp_cells;       // mid-field grid side in cells (0 = mid field off)
    u32 gallery;            // 1: gallery cell (single element at the origin, forced representation)
    u32 gallery_rep;        // ground cover: 0-2 mesh LOD, 3 stripe, 4 impostor, 5 blend (mesh + stripe + impostor);
                            // trees: LOD 0-3
    u32 grass_splats;       // 1: grass as Gaussian splats (the meshes skip the meadow grasses, no impostors)
    u32 frame_index;        // increments every frame (stochastic patterns)
};

// Overlay (top right): FPS, FPS graph, key list. One quad; text and graph are evaluated in the fragment shader.
#define OVERLAY_GRAPH_COLS 160
#define OVERLAY_PANEL_COLS 28       // performance panel width in characters
#define OVERLAY_TEXT_CHARS 2048     // text capacity of one box (columns x lines, set per box)
#define OVERLAY_MAX_BOXES  80       // boxes per frame (performance panel, key bar, gallery labels)
#define OVERLAY_GLYPHS     96       // ASCII 32..127, 5 x 7 bits: bit (row * 5 + col), row 0 = top, col 0 = left

struct OverlayData {
    v4 screen;                      // xy = framebuffer size (px)
    v4 panel;                       // x, y, w, h (px)
    v4 graph;                       // x, y, w, h (px)
    v4 text;                        // xy = first character cell (px), z = cell width, w = cell height
    v4 params;                      // x = font texel size (px), y = graph full-scale FPS, zw = reference lines (FPS)
    v4 grid;                        // x = text columns, y = text lines (x * y <= OVERLAY_TEXT_CHARS)
    f32 fps[OVERLAY_GRAPH_COLS];    // oldest to newest; 0 = no data
    u32 chars[OVERLAY_TEXT_CHARS / 4];  // 1 byte per cell, row-major with grid.x columns, bit 7 = highlight
    u32 attrs[OVERLAY_TEXT_CHARS / 4];  // 1 byte per cell: 0 = none, n = background DEBUG_TINT[n - 1] (level legends)
    u32 font[OVERLAY_GLYPHS * 2];
};

struct PushConstants {
    GPU_PTR(FrameConstants) frame;
    GPU_PTR(TerrainNode) nodes;
    GPU_PTR(VegScene) veg;
    GPU_PTR(TreeChunk) chunks;
    GPU_PTR(OverlayData) overlay;
    GPU_PTR(ViewConstants) view;
    GPU_PTR(GcScene) gc;
    GPU_PTR(GsScene) gs;
};
