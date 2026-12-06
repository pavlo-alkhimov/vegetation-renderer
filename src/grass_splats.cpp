// Grass as Gaussian splats (docs/plans/grass-splats.md): a second ground-cover mode next to the scanned meshes.
// - Dummy tuft model generated at load from the splat editor's construction rules (blades = chains of flat, elongated
//   splats along quadratic Béziers), GS_VARIANTS variants. Coarser levels are built by merging (moment matching, Ward
//   clustering), so every splat knows its parent in the next level and the shaders can morph it into the parent.
// - Placement every frame on the GPU from the vegetation mask (same densities as the meshes' meadow grasses); the CPU
//   only selects a ground quadtree around the camera: leaves front to back, sized so a task workgroup has ~100 tufts.
// - Far model (GS_FAR_END .. GS_FADE_END): 4 flat splats per GS_FAR_CELL ground cell, no blade detail; the tufts'
//   coarsest splats morph into it, and it flattens into the terrain's top view.
// Shaders: shaders/grass_splats.slang.

#define GS_SCENE_OFFSET  ((OVERLAY_OFFSET + OVERLAY_MAX_BOXES * sizeof(OverlayData) + 255) & ~(size_t)255)
#define GS_LEAVES_OFFSET (GS_SCENE_OFFSET + 256)
static_assert(sizeof(GsScene) <= 256, "GsScene");
static_assert(GS_LEAVES_OFFSET + GS_MAX_LEAVES * sizeof(GsLeaf) <= UPLOAD_BYTES, "upload buffer too small for grass leaves");
static_assert(sizeof(GsSplat) == 64 && sizeof(GsLeaf) == 16, "GPU struct size");

// Splats per level of the dummy tuft: blades x chain segments, then merged.
static const u32 GS_LEVEL_SPLATS[GS_LODS] = {60, 24, 6, 2};
#define GS_BLADES 10
#define GS_SEGMENTS 6

typedef struct {
    bool enabled;
    VkBuf splat_buf, variant_buf;
    VkBuf stats[FRAMES_IN_FLIGHT];      // host-visible GsStats per frame in flight
    VkPipeline pipeline;
    u32 variant_count, splat_count;
    u32 leaf_count;                     // this frame
    u32 leaf_far;                       // of which far-model leaves
    GsStats last;                       // counters of the last completed frame
    bool occlusion;                     // test leaves against the last frame's depth pyramid
    bool back_to_front;                 // A/B: leaves in reverse order (what the front-to-back order buys)
} GrassSplats;

// ---------------------------------------------------------------------------------------------------------------
// Small linear algebra: symmetric 3x3 as 6 floats (c00, c01, c02, c11, c12, c22).

typedef struct { f32 m[6]; } Sym3;

static f32 sym_at(const Sym3* s, int i, int j)
{
    static const int idx[3][3] = {{0, 1, 2}, {1, 3, 4}, {2, 4, 5}};
    return s->m[idx[i][j]];
}

// Jacobi eigen decomposition: values (any order) and vectors as columns of v (v[row][col]).
static void sym_eigen(const Sym3* s, f32 val[3], f32 v[3][3])
{
    f64 a[3][3], e[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) a[i][j] = sym_at(s, i, j);
    for (int sweep = 0; sweep < 32; sweep++) {
        f64 off = fabs(a[0][1]) + fabs(a[0][2]) + fabs(a[1][2]);
        if (off < 1e-18) break;
        for (int p = 0; p < 2; p++) for (int q = p + 1; q < 3; q++) {
            if (fabs(a[p][q]) < 1e-20) continue;
            f64 th = 0.5 * atan2(2 * a[p][q], a[q][q] - a[p][p]), c = cos(th), sn = sin(th);
            for (int k = 0; k < 3; k++) {               // a = J^T a J, J rotation in the (p, q) plane
                f64 akp = a[k][p], akq = a[k][q];
                a[k][p] = c * akp - sn * akq;
                a[k][q] = sn * akp + c * akq;
            }
            for (int k = 0; k < 3; k++) {
                f64 apk = a[p][k], aqk = a[q][k];
                a[p][k] = c * apk - sn * aqk;
                a[q][k] = sn * apk + c * aqk;
            }
            for (int k = 0; k < 3; k++) {
                f64 ekp = e[k][p], ekq = e[k][q];
                e[k][p] = c * ekp - sn * ekq;
                e[k][q] = sn * ekp + c * ekq;
            }
        }
    }
    for (int i = 0; i < 3; i++) { val[i] = (f32)a[i][i]; for (int k = 0; k < 3; k++) v[k][i] = (f32)e[k][i]; }
}

// Covariance R diag(s^2) R^T, R columns = axes.
static Sym3 sym_from_axes(v3 a0, v3 a1, v3 a2, f32 s0, f32 s1, f32 s2)
{
    v3 ax[3] = {a0, a1, a2};
    f32 s[3] = {s0 * s0, s1 * s1, s2 * s2};
    f32 c[3][3] = {};
    for (int k = 0; k < 3; k++) {
        f32 u[3] = {ax[k].x, ax[k].y, ax[k].z};
        for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) c[i][j] += s[k] * u[i] * u[j];
    }
    Sym3 r = {{c[0][0], c[0][1], c[0][2], c[1][1], c[1][2], c[2][2]}};
    return r;
}

// Mean projected area proxy of a Gaussian: sqrt of the sum of the principal 2x2 minors (= sqrt(l1 l2 + l2 l3 + l1 l3)).
static f32 sym_area(const Sym3* s)
{
    const f32* m = s->m;
    f32 minors = (m[0] * m[3] - m[1] * m[1]) + (m[3] * m[5] - m[4] * m[4]) + (m[0] * m[5] - m[2] * m[2]);
    return sqrtf(MAX(minors, 1e-14f));
}

static f32 srgb_encode(f32 c) { c = CLAMP(c, 0.0f, 1.0f); return c <= 0.0031308f ? c * 12.92f : 1.055f * powf(c, 1.0f / 2.4f) - 0.055f; }

static u32 pack_color(v3 lin, f32 alpha)
{
    u32 r = (u32)lrintf(srgb_encode(lin.x) * 255.0f), g = (u32)lrintf(srgb_encode(lin.y) * 255.0f), b = (u32)lrintf(srgb_encode(lin.z) * 255.0f);
    u32 a = (u32)lrintf(CLAMP(alpha, 0.0f, 1.0f) * 255.0f);
    return r | g << 8 | b << 16 | a << 24;
}

// ---------------------------------------------------------------------------------------------------------------
// Dummy tuft generator (CPU-side working form, then packed into GsSplat).

typedef struct {
    v3 mu;
    Sym3 cov;
    v3 color;           // linear albedo
    f32 alpha;
    f32 wind;           // 0 at the root .. 1 at the tip
    v3 normal;
    u32 blade;
    u32 parent;         // index in the next level (local), set by the merge
    u32 children;       // as a parent
} GsWork;

static f32 gs_rand(u32* s) { *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5; return (f32)(*s >> 8) * (1.0f / 16777216.0f); }

// Mean linear albedo the generator aims at (the shaders scale tufts by the season / dryness tint relative to it, so
// tufts and far model share one colour source: FrameConstants.cover).
static const v3 GS_BASE_DARK = {0.045f, 0.085f, 0.022f}, GS_TIP_LIGHT = {0.16f, 0.24f, 0.07f}, GS_STRAW = {0.30f, 0.26f, 0.13f};

static u32 gs_make_tuft(u32 seed, GsWork* out, f32* height_out, f32* radius_out)
{
    u32 s = seed * 2654435761u + 12345u;
    u32 n = 0;
    f32 height = 0, radius = 0;
    for (u32 b = 0; b < GS_BLADES; b++) {
        f32 az = gs_rand(&s) * 6.2831853f;
        f32 outer = (f32)b / (GS_BLADES - 1);                       // later blades lean more
        f32 tilt = (5.0f + 35.0f * outer * (0.6f + 0.4f * gs_rand(&s))) * 3.14159265f / 180.0f;
        f32 len = 0.24f + 0.18f * gs_rand(&s);
        f32 bend = 0.15f + 0.55f * gs_rand(&s) * (0.4f + 0.6f * outer);
        f32 width = 0.0042f + 0.0018f * gs_rand(&s);
        bool straw = gs_rand(&s) < 0.12f;
        f32 rr = 0.035f * sqrtf(gs_rand(&s)), ra = gs_rand(&s) * 6.2831853f;
        v3 p0 = v3_make(rr * cosf(ra), 0, rr * sinf(ra));
        v3 dir = v3_make(sinf(tilt) * cosf(az), cosf(tilt), sinf(tilt) * sinf(az));
        v3 hor = v3_norm(v3_make(cosf(az), 0, sinf(az)));
        v3 p1 = v3_add(p0, v3_scale(dir, len * 0.55f));
        v3 p2 = v3_add(v3_add(p0, v3_scale(dir, len * (1.0f - 0.3f * bend))), v3_add(v3_scale(hor, bend * len * 0.45f), v3_make(0, -bend * len * 0.5f, 0)));
        v3 side = v3_make(-sinf(az), 0, cosf(az));
        for (u32 k = 0; k < GS_SEGMENTS; k++) {
            f32 t = (k + 0.5f) / GS_SEGMENTS, it = 1.0f - t;
            v3 pos = v3_add(v3_add(v3_scale(p0, it * it), v3_scale(p1, 2 * t * it)), v3_scale(p2, t * t));
            v3 tg = v3_norm(v3_add(v3_scale(v3_sub(p1, p0), 2 * it), v3_scale(v3_sub(p2, p1), 2 * t)));
            v3 nrm = v3_norm(v3_cross(tg, side));
            v3 sd = v3_cross(nrm, tg);
            f32 seg = len / GS_SEGMENTS;
            GsWork* w = &out[n++];
            w->mu = pos;
            w->cov = sym_from_axes(tg, sd, nrm, seg * 0.6f, width * (1.0f - 0.7f * t) + 0.0008f, 0.0007f);
            v3 c0 = straw ? GS_STRAW : GS_BASE_DARK, c1 = straw ? v3_scale(GS_STRAW, 1.15f) : GS_TIP_LIGHT;
            w->color = v3_add(v3_scale(c0, 1.0f - t), v3_scale(c1, t));
            w->alpha = 0.95f;
            w->wind = powf(CLAMP(pos.y / 0.4f, 0.0f, 1.0f), 1.5f);
            w->normal = nrm;
            w->blade = b;
            w->parent = GS_NO_PARENT;
            w->children = 0;
            height = MAX(height, pos.y + 0.01f);
            radius = MAX(radius, sqrtf(pos.x * pos.x + pos.z * pos.z));
        }
    }
    *height_out = height;
    *radius_out = radius;
    return n;
}

// Merges `in` (n splats) into `m` splats by Ward clustering on the ink weight (alpha x area). Writes in[i].parent =
// local index of its cluster in `out`, out[j].children = number of members. Moment matching: mean and covariance of the
// members' mixture; opacity so the total ink is kept (capped), colour and wind ink-weighted.
static void gs_merge(GsWork* in, u32 n, GsWork* out, u32 m)
{
    typedef struct { f32 w; v3 mu; Sym3 cov; v3 col; f32 ink, wind; u32 count; bool alive; } Cl;
    Cl* cl = (Cl*)calloc(n, sizeof(Cl));
    u32* owner = (u32*)malloc(n * sizeof(u32));
    for (u32 i = 0; i < n; i++) {
        f32 ink = in[i].alpha * sym_area(&in[i].cov);
        cl[i] = {ink, in[i].mu, in[i].cov, v3_scale(in[i].color, ink), ink, in[i].wind * ink, 1, true};
        owner[i] = i;
    }
    u32 alive = n;
    while (alive > m) {
        f32 best = 1e30f;
        u32 ba = 0, bb = 0;
        for (u32 a = 0; a < n; a++) {
            if (!cl[a].alive) continue;
            for (u32 b = a + 1; b < n; b++) {
                if (!cl[b].alive) continue;
                v3 d = v3_sub(cl[a].mu, cl[b].mu);
                f32 cost = cl[a].w * cl[b].w / (cl[a].w + cl[b].w) * v3_dot(d, d);
                if (cost < best) { best = cost; ba = a; bb = b; }
            }
        }
        Cl* A = &cl[ba];
        Cl* B = &cl[bb];
        f32 w = A->w + B->w;
        v3 mu = v3_scale(v3_add(v3_scale(A->mu, A->w), v3_scale(B->mu, B->w)), 1.0f / w);
        Sym3 cov;
        v3 da = v3_sub(A->mu, mu), db = v3_sub(B->mu, mu);
        f32 ua[3] = {da.x, da.y, da.z}, ub[3] = {db.x, db.y, db.z};
        static const int ij[6][2] = {{0, 0}, {0, 1}, {0, 2}, {1, 1}, {1, 2}, {2, 2}};
        for (int k = 0; k < 6; k++) {
            int i = ij[k][0], j = ij[k][1];
            cov.m[k] = (A->w * (A->cov.m[k] + ua[i] * ua[j]) + B->w * (B->cov.m[k] + ub[i] * ub[j])) / w;
        }
        A->w = w;
        A->mu = mu;
        A->cov = cov;
        A->col = v3_add(A->col, B->col);
        A->ink += B->ink;
        A->wind += B->wind;
        A->count += B->count;
        B->alive = false;
        for (u32 i = 0; i < n; i++) if (owner[i] == bb) owner[i] = ba;
        alive--;
    }
    u32 slot = 0;
    u32* map = (u32*)malloc(n * sizeof(u32));
    for (u32 a = 0; a < n; a++) {
        if (!cl[a].alive) continue;
        map[a] = slot;
        GsWork* o = &out[slot++];
        o->mu = cl[a].mu;
        o->cov = cl[a].cov;
        o->color = v3_scale(cl[a].col, 1.0f / cl[a].ink);
        o->alpha = MIN(0.97f, cl[a].ink / sym_area(&cl[a].cov));
        o->wind = cl[a].wind / cl[a].ink;
        f32 val[3], vec[3][3];
        sym_eigen(&o->cov, val, vec);
        int k = val[0] <= val[1] ? (val[0] <= val[2] ? 0 : 2) : (val[1] <= val[2] ? 1 : 2);
        o->normal = v3_norm(v3_make(vec[0][k], vec[1][k], vec[2][k]));
        if (o->normal.y < 0) o->normal = v3_scale(o->normal, -1.0f);
        o->blade = 0;
        o->parent = GS_NO_PARENT;
        o->children = cl[a].count;      // corrected below to direct children
    }
    for (u32 j = 0; j < m; j++) out[j].children = 0;
    for (u32 i = 0; i < n; i++) { in[i].parent = map[owner[i]]; out[in[i].parent].children++; }
    free(map);
    free(owner);
    free(cl);
}

static GsSplat gs_pack(const GsWork* w, u32 parent_global)
{
    GsSplat s = {};
    s.x = w->mu.x; s.y = w->mu.y; s.z = w->mu.z;
    s.color = pack_color(w->color, w->alpha);
    for (int k = 0; k < 6; k++) (&s.c00)[k] = w->cov.m[k];
    s.parent = parent_global;
    s.attr = MIN(w->children, 255u) | (u32)lrintf(CLAMP(w->wind, 0.0f, 1.0f) * 255.0f) << 8 | (w->blade & 255u) << 16;
    s.normal = pack_snorm10(w->normal);
    return s;
}

// Text export for the browser splat editor (tools/splat_editor, .splats): every variant in a row along z, its levels
// side by side along x.
static void gs_export(const char* path, const GsSplat* splats, const GsVariant* vars, u32 variant_count)
{
    FILE* f = fopen(path, "w");
    if (!f) { fprintf(stderr, "cannot write %s\n", path); return; }
    fprintf(f, "# grass_dummy - generated grass tufts (vr --export-grass), levels 0-3 along x, variants along z\n");
    fprintf(f, "# x y z  sx sy sz (sigma, m)  qw qx qy qz  colour  opacity  hardness  mode\n");
    for (u32 v = 0; v < variant_count; v++)
        for (u32 l = 0; l < GS_LODS; l++)
            for (u32 i = 0; i < vars[v].count[l]; i++) {
                const GsSplat* s = &splats[vars[v].first[l] + i];
                Sym3 c;
                for (int k = 0; k < 6; k++) c.m[k] = (&s->c00)[k];
                f32 val[3], r[3][3];
                sym_eigen(&c, val, r);
                // right-handed rotation matrix -> quaternion (w, x, y, z)
                v3 a0 = v3_make(r[0][0], r[1][0], r[2][0]), a1 = v3_make(r[0][1], r[1][1], r[2][1]);
                v3 a2 = v3_cross(a0, a1);
                f32 m00 = a0.x, m11 = a1.y, m22 = a2.z, tr = m00 + m11 + m22, qw, qx, qy, qz;
                if (tr > 0) { f32 q = sqrtf(tr + 1) * 2; qw = 0.25f * q; qx = (a1.z - a2.y) / q; qy = (a2.x - a0.z) / q; qz = (a0.y - a1.x) / q; }
                else if (m00 > m11 && m00 > m22) { f32 q = sqrtf(1 + m00 - m11 - m22) * 2; qw = (a1.z - a2.y) / q; qx = 0.25f * q; qy = (a1.x + a0.y) / q; qz = (a2.x + a0.z) / q; }
                else if (m11 > m22) { f32 q = sqrtf(1 + m11 - m00 - m22) * 2; qw = (a2.x - a0.z) / q; qx = (a1.x + a0.y) / q; qy = 0.25f * q; qz = (a2.y + a1.z) / q; }
                else { f32 q = sqrtf(1 + m22 - m00 - m11) * 2; qw = (a0.y - a1.x) / q; qx = (a2.x + a0.z) / q; qy = (a2.y + a1.z) / q; qz = 0.25f * q; }
                fprintf(f, "%.5f %.5f %.5f  %.6f %.6f %.6f  %.5f %.5f %.5f %.5f  #%02x%02x%02x  %.3f  0  0\n",
                        s->x + 0.6f * l, s->y, s->z + 0.6f * v, sqrtf(MAX(val[0], 1e-12f)), sqrtf(MAX(val[1], 1e-12f)), sqrtf(MAX(val[2], 1e-12f)),
                        qw, qx, qy, qz, s->color & 255u, (s->color >> 8) & 255u, (s->color >> 16) & 255u, (s->color >> 24) / 255.0f);
            }
    fclose(f);
    printf("wrote %s\n", path);
}

static void gs_init(GrassSplats* g, Vk* vk, const char* shader_dir, const char* export_path)
{
    if (!vk->mesh_shaders) { printf("grass splats: no mesh shaders, mode unavailable\n"); return; }
    u32 per_variant = 0;
    for (u32 l = 0; l < GS_LODS; l++) per_variant += GS_LEVEL_SPLATS[l];
    g->variant_count = GS_MAX_VARIANTS;
    g->splat_count = per_variant * g->variant_count;
    GsSplat* splats = (GsSplat*)calloc(g->splat_count, sizeof(GsSplat));
    GsVariant vars[GS_MAX_VARIANTS] = {};
    GsWork level[GS_LODS][64];
    u32 at = 0;
    for (u32 v = 0; v < g->variant_count; v++) {
        f32 height, radius;
        u32 n = gs_make_tuft(v + 1, level[0], &height, &radius);
        ASSERT(n == GS_LEVEL_SPLATS[0]);
        for (u32 l = 1; l < GS_LODS; l++) gs_merge(level[l - 1], GS_LEVEL_SPLATS[l - 1], level[l], GS_LEVEL_SPLATS[l]);
        u32 first[GS_LODS];
        for (u32 l = 0, o = at; l < GS_LODS; l++) { first[l] = o; o += GS_LEVEL_SPLATS[l]; }
        for (u32 l = 0; l < GS_LODS; l++) {
            vars[v].first[l] = first[l];
            vars[v].count[l] = GS_LEVEL_SPLATS[l];
            for (u32 i = 0; i < GS_LEVEL_SPLATS[l]; i++) {
                const GsWork* w = &level[l][i];
                u32 parent = l + 1 < GS_LODS ? first[l + 1] + w->parent : GS_NO_PARENT;
                splats[first[l] + i] = gs_pack(w, parent);
            }
        }
        vars[v].info = {height, radius, 0, 0};
        at += per_variant;
    }
    if (export_path) gs_export(export_path, splats, vars, g->variant_count);
    g->splat_buf = vk_buffer_static(vk, (VkDeviceSize)g->splat_count * sizeof(GsSplat), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, splats);
    g->variant_buf = vk_buffer_static(vk, sizeof(vars), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, vars);
    for (u32 i = 0; i < FRAMES_IN_FLIGHT; i++) {
        g->stats[i] = vk_buffer(vk, sizeof(GsStats), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
        memset(g->stats[i].mapped, 0, sizeof(GsStats));
    }
    free(splats);

    char path[1024];
    snprintf(path, sizeof(path), "%sveg_gs_task.spv", shader_dir);
    VkShaderModule task = vk_load_shader(vk, path);
    snprintf(path, sizeof(path), "%sveg_gs.spv", shader_dir);
    VkShaderModule mesh = vk_load_shader(vk, path);
    PipelineDesc d = {mesh, NULL, "fs_gs", VK_COMPARE_OP_GREATER, true, VK_CULL_MODE_NONE, VK_POLYGON_MODE_FILL, "as_gs", "ms_gs", task};
    g->pipeline = vk_create_pipeline(vk, &d);
    vkDestroyShaderModule(vk->device, task, NULL);
    vkDestroyShaderModule(vk->device, mesh, NULL);
    g->enabled = true;
    g->occlusion = true;
    printf("grass splats: %u tuft variants, %u/%u/%u/%u splats per level, %.1f KB\n", g->variant_count, GS_LEVEL_SPLATS[0], GS_LEVEL_SPLATS[1],
           GS_LEVEL_SPLATS[2], GS_LEVEL_SPLATS[3], g->splat_count * sizeof(GsSplat) / 1024.0f);
}

// ---------------------------------------------------------------------------------------------------------------
// Ground quadtree, selected on the CPU each frame (like the terrain: interim until the GPU-driven path).

typedef struct {
    const Terrain* terrain;
    f64 cam[3];                 // terrain-local metres
    f64 origin[3];              // render origin (local)
    const ViewConstants* view;
    f32 ds;                     // ground-cover distance factor
    GsLeaf* out;
    f32* dist;                  // per leaf, for the sort
    u32 count, far;
} GsSelect;

// Thinning of the tufts with distance (as the meshes' mid range): full density to 40 % of the grass reach, then fewer,
// larger tufts.
static f32 gs_keep(f32 d, f32 ds)
{
    f32 reach = (f32)GC_MID_DISTANCE * ds;
    return d <= 0.4f * reach ? 1.0f : powf(0.4f * reach / d, 1.2f);
}

static bool gs_box_visible(const ViewConstants* v, v3 lo, v3 hi)
{
    for (u32 i = 0; i < 5; i++) {
        v4 p = v->planes[i];
        v3 q = v3_make(p.x >= 0 ? hi.x : lo.x, p.y >= 0 ? hi.y : lo.y, p.z >= 0 ? hi.z : lo.z);
        if (p.x * q.x + p.y * q.y + p.z * q.z + p.w < 0) return false;
    }
    return true;
}

static void gs_node(GsSelect* s, f64 x0, f64 z0, f64 size)
{
    f32 R = (f32)GS_FADE_END * s->ds, far = (f32)GS_FAR_END * s->ds;
    // Horizontal distance range of the node from the camera.
    f64 dx = MAX(MAX(x0 - s->cam[0], s->cam[0] - (x0 + size)), 0.0), dz = MAX(MAX(z0 - s->cam[2], s->cam[2] - (z0 + size)), 0.0);
    f64 dmin_h = sqrt(dx * dx + dz * dz);
    if (dmin_h > R) return;
    f64 fx = MAX(fabs(x0 - s->cam[0]), fabs(x0 + size - s->cam[0])), fz = MAX(fabs(z0 - s->cam[2]), fabs(z0 + size - s->cam[2]));
    f64 dmax_h = sqrt(fx * fx + fz * fz);
    const Terrain* t = s->terrain;
    f64 W = (t->hdr.width - 1) * (f64)t->hdr.spacing, H = (t->hdr.height - 1) * (f64)t->hdr.spacing;
    if (x0 + size < 0 || z0 + size < 0 || x0 > W || z0 > H) return;
    // Height range from 9 samples, with a margin for what they miss and for the sward.
    f32 ymin = 1e30f, ymax = -1e30f;
    for (int i = 0; i <= 2; i++) for (int j = 0; j <= 2; j++) {
        f32 y = terrain_height(t, CLAMP(x0 + size * 0.5 * i, 0.0, W), CLAMP(z0 + size * 0.5 * j, 0.0, H));
        ymin = MIN(ymin, y); ymax = MAX(ymax, y);
    }
    f32 margin = (f32)size * 0.15f + 0.5f;
    v3 lo = v3_make((f32)(x0 - s->origin[0]), ymin - margin - (f32)s->origin[1], (f32)(z0 - s->origin[2]));
    v3 hi = v3_make((f32)(x0 + size - s->origin[0]), ymax + margin + 2.0f - (f32)s->origin[1], (f32)(z0 + size - s->origin[2]));
    if (!gs_box_visible(s->view, lo, hi)) return;
    f64 cy = s->cam[1] - s->origin[1];
    f64 dy = MAX(MAX(lo.y - cy, cy - hi.y), 0.0);
    f32 dmin = (f32)sqrt(dmin_h * dmin_h + dy * dy);
    // Desired leaf size at this distance: ~100 tufts per leaf near, one far-model block (4 x 4 cells) far.
    f64 desired;
    if (dmin >= far) desired = 4.0 * GS_FAR_CELL;
    else {
        desired = 1.2 / sqrt(gs_keep(MAX(dmin, 0.01f), s->ds));
        if (dmin > 15.0f * s->ds) desired = MAX(desired, GS_FAR_CELL);
    }
    bool straddles = dmin_h < far && dmax_h >= far;       // the tuft / far-model boundary runs through it
    bool leaf = (size <= desired * 1.0001 && !straddles) || size <= 1.2001 || (straddles && size <= GS_FAR_CELL * 1.0001);
    if (!leaf) {
        f64 h = size * 0.5;
        gs_node(s, x0, z0, h);
        gs_node(s, x0 + h, z0, h);
        gs_node(s, x0, z0 + h, h);
        gs_node(s, x0 + h, z0 + h, h);
        return;
    }
    if (s->count >= GS_MAX_LEAVES) return;
    f64 cx = x0 + size * 0.5 - s->cam[0], cz = z0 + size * 0.5 - s->cam[2];
    f32 dc = (f32)sqrt(cx * cx + cz * cz);
    GsLeaf* l = &s->out[s->count];
    l->x = (f32)x0;
    l->z = (f32)z0;
    l->size = (f32)size;
    l->kind = dc >= far ? GS_LEAF_FAR : GS_LEAF_TUFTS;
    s->far += l->kind == GS_LEAF_FAR;
    s->dist[s->count++] = dmin;
}

static f32* g_gs_sort_key;
static int gs_leaf_cmp(const void* a, const void* b)
{
    f32 da = g_gs_sort_key[*(const u32*)a], db = g_gs_sort_key[*(const u32*)b];
    return da < db ? -1 : da > db ? 1 : 0;
}

// Selects the leaves for this frame into the upload buffer (front to back) and writes the GsScene there.
static void gs_frame(GrassSplats* g, Vk* vk, VkFrame* f, const Terrain* t, const f64 cam_local[3], const f64 origin[3],
                     const ViewConstants* view, f32 ds, bool hiz)
{
    // Counters of the frame that used this upload slot before (its fence has been waited for).
    GsStats* st = (GsStats*)g->stats[vk->frame_index % FRAMES_IN_FLIGHT].mapped;
    g->last = *st;
    memset(st, 0, sizeof(*st));

    static GsLeaf tmp[GS_MAX_LEAVES];
    static f32 dist[GS_MAX_LEAVES];
    static u32 order[GS_MAX_LEAVES];
    GsSelect s = {};
    s.terrain = t;
    memcpy(s.cam, cam_local, sizeof(s.cam));
    memcpy(s.origin, origin, sizeof(s.origin));
    s.view = view;
    s.ds = ds;
    s.out = tmp;
    s.dist = dist;
    const f64 root = GS_BASE_CELL * 256.0;          // 153.6 m, a multiple of every leaf size and of the far cells
    f64 R = GS_FADE_END * ds;
    i32 x0 = (i32)floor((cam_local[0] - R) / root), x1 = (i32)floor((cam_local[0] + R) / root);
    i32 z0 = (i32)floor((cam_local[2] - R) / root), z1 = (i32)floor((cam_local[2] + R) / root);
    for (i32 j = z0; j <= z1; j++)
        for (i32 i = x0; i <= x1; i++) gs_node(&s, i * root, j * root, root);
    for (u32 i = 0; i < s.count; i++) order[i] = i;
    g_gs_sort_key = dist;
    qsort(order, s.count, sizeof(u32), gs_leaf_cmp);
    GsLeaf* out = (GsLeaf*)((u8*)f->upload.mapped + GS_LEAVES_OFFSET);
    for (u32 i = 0; i < s.count; i++) out[i] = tmp[order[g->back_to_front ? s.count - 1 - i : i]];
    g->leaf_count = s.count;
    g->leaf_far = s.far;

    GsScene* sc = (GsScene*)((u8*)f->upload.mapped + GS_SCENE_OFFSET);
    memset(sc, 0, sizeof(*sc));
    sc->splats = g->splat_buf.address;
    sc->variants = g->variant_buf.address;
    sc->leaves = f->upload.address + GS_LEAVES_OFFSET;
    sc->stats = g->stats[vk->frame_index % FRAMES_IN_FLIGHT].address;
    sc->variant_count = g->variant_count;
    sc->leaf_count = s.count;
    if (hiz && g->occlusion) {
        sc->hiz_tex = TEX_HIZ;
        sc->hiz_mips = vk->hiz_mips;
        sc->hiz_size = {(f32)vk->hiz_extent.width, (f32)vk->hiz_extent.height, 0, 0};
    }
}
