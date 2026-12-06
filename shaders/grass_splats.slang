// Grass as Gaussian splats (src/grass_splats.cpp, docs/plans/grass-splats.md). Task shader: one ground-quadtree leaf.
// Tuft leaves place tufts by hash from the vegetation mask (nested slots: thinning with distance drops slots from the
// end, each fading out first), choose the level by projected size and the morph factor; far leaves cover GS_FAR_CELL
// cells. Mesh shader: one quad per splat, 64 per workgroup; the splat is morphed towards its parent (next level, or the
// far model for the coarsest level), projected with EWA and lit once per splat. Fragment: stochastic coverage
// (keep if alpha > threshold), opaque output; TAA averages (docs/09).
#include "common.slang"

struct GsPayload {
    float4 pos[GS_TASK_TUFTS];          // xyz = tuft base relative to the render origin, w = scale
    uint info[GS_TASK_TUFTS];           // variant 0-2 | lod 3-4 | yaw 8-15 | morph 16-23 | fade 24-31
    uint prefix[GS_TASK_TUFTS + 1];     // splats before tuft k
    uint count;                         // tufts
    uint leaf;
    uint kind;                          // GS_LEAF_*
    uint total;                         // splats
};
groupshared GsPayload s_gs;

static const float GS_DENSITY_MAX = float(GS_SLOTS) / (GS_BASE_CELL * GS_BASE_CELL);   // 88.9 tufts / m²
static const float3 GS_DENSITY = float3(88.0, 44.0, 6.0);  // tufts / m²: meadow, forest edge, forest floor (the meshes' grasses)
static const float3 GS_GEN_MEAN = float3(0.105, 0.165, 0.048);  // mean albedo of the generated tufts (grass_splats.cpp)
static const float GS_ALPHA_MIN = 0.08;                     // coverage below this is never kept (see fs_gs)
static const float GS_LEVEL_PX[3] = {160.0, 60.0, 30.0};   // projected tuft height (px) below which the next level is used

float gs_keep(float d, float ds)
{
    float reach = GC_MID_DISTANCE * ds;
    return d <= 0.4 * reach ? 1.0 : pow(0.4 * reach / d, 1.2);
}

// Continuous level from the projected tuft height: k + morph factor towards level k + 1 (morph over 1.4 T .. T).
float gs_level(float px)
{
    float lam = 0.0;
    for (uint k = 0; k < 3; k++)
        if (px < 1.4 * GS_LEVEL_PX[k]) lam = float(k) + saturate((1.4 * GS_LEVEL_PX[k] - px) / (0.4 * GS_LEVEL_PX[k]));
    return lam;
}

// Thinning in the hand-over band to the far model: between GS_FAR_START and GS_FAR_END the tufts thin out further,
// down to ~2 per far-model splat (a quarter cell), so few splats morph into each far splat. dens = tufts / m² there.
float gs_keep_band(float keep, float dcell, float dens, float ds)
{
    float tb = saturate((dcell - GS_FAR_START * ds) / ((GS_FAR_END - GS_FAR_START) * ds));
    float target = min(keep, 2.0 / max(dens * GS_FAR_CELL * GS_FAR_CELL * 0.25, 1e-3));
    return keep * pow(target / keep, tb);
}

uint reverse5(uint x) { return reversebits(x) >> 27; }

float2 cam_local(FrameConstants f) { return f.cam_pos.xz - f.terrain.xy; }

// Leaf occlusion against the last frame's depth pyramid (TEX_HIZ, farthest depth per texel): the leaf's box (terrain
// height range + sward) projected with the previous view; occluded if its nearest point lies behind the farthest depth
// of every pyramid texel it covers, at the mip where it spans at most 2 x 2 texels. Unknown (off-screen last frame,
// behind the camera) counts as visible.
bool leaf_occluded(FrameConstants f, GsScene gs, GsLeaf leaf)
{
    if (gs.hiz_tex == 0u) return false;
    // Height range from 3 x 3 terrain samples, a margin for what they miss, and the sward on top (tufts up to ~1.6 m,
    // the far model's flat splats lower).
    float ymin = 1e30, ymax = -1e30;
    for (uint k = 0; k < 9; k++) {
        float2 p = float2(leaf.x, leaf.z) + float2(k % 3u, k / 3u) * 0.5 * leaf.size;
        float y = height_at(f, clamp(p / f.terrain.z, 0.0, f.terrain_size.xy - 1.0), 0);
        ymin = min(ymin, y); ymax = max(ymax, y);
    }
    float margin = leaf.size * 0.08 + 0.3;
    float3 lo = float3(f.terrain.x + leaf.x, ymin - margin, f.terrain.y + leaf.z);
    float3 hi = float3(lo.x + leaf.size, ymax + margin + (leaf.kind == GS_LEAF_FAR ? 0.8 : 1.6), lo.z + leaf.size);
    float2 mn = float2(1e30, 1e30), mx = float2(-1e30, -1e30);
    float znear = 0.0;
    for (uint k = 0; k < 8; k++) {
        float3 p = float3((k & 1u) != 0u ? hi.x : lo.x, (k & 2u) != 0u ? hi.y : lo.y, (k & 4u) != 0u ? hi.z : lo.z);
        float4 q = project_prev(p);
        if (q.w < 0.05) return false;
        float2 uv = q.xy / q.w * 0.5 + 0.5;
        mn = min(mn, uv); mx = max(mx, uv);
        znear = max(znear, q.z / q.w);                   // reversed Z: larger = nearer
    }
    if (any(mx < 0.0) || any(mn > 1.0)) return false;
    mn = saturate(mn); mx = saturate(mx);
    float2 span = (mx - mn) * gs.hiz_size.xy;
    uint mip = min(uint(ceil(log2(max(max(span.x, span.y), 1.0)))), gs.hiz_mips - 1u);
    int2 dim = max(int2(gs.hiz_size.xy) >> mip, int2(1, 1));
    int2 t0 = min(int2(mn * float2(dim)), dim - 1), t1 = min(int2(mx * float2(dim)), dim - 1);
    t1 = min(t1, t0 + 2);
    float farthest = 1e30;
    for (int y = t0.y; y <= t1.y; y++)
        for (int x = t0.x; x <= t1.x; x++) farthest = min(farthest, g_textures[TEX_HIZ + mip].Load(int3(x, y, 0)).x);
    return znear < farthest;
}

[shader("amplification")]
[numthreads(128, 1, 1)]
void as_gs(uint tid : SV_GroupThreadID, uint3 gid : SV_GroupID)
{
    FrameConstants f = *pc.frame;
    GsScene gs = *pc.gs;
    GsLeaf leaf = gs.leaves[gid.x];
    float ds = f.veg.y;
    if (tid == 0) { s_gs.count = 0; s_gs.leaf = gid.x; s_gs.kind = leaf.kind; s_gs.total = 0; }
    GroupMemoryBarrierWithGroupSync();
    if (leaf_occluded(f, gs, leaf)) {                                   // uniform across the workgroup
        if (tid == 0) InterlockedAdd(gs.stats->occluded, 1u);
        DispatchMesh(0, 1, 1, s_gs);
        return;
    }
    if (leaf.kind == GS_LEAF_FAR) {
        uint n = uint(round(leaf.size / GS_FAR_CELL));
        if (tid == 0) {
            s_gs.total = n * n * 4u;
            InterlockedAdd(gs.stats->leaves, 1u);
        }
        GroupMemoryBarrierWithGroupSync();
        DispatchMesh((s_gs.total + GS_GROUP_SPLATS - 1) / GS_GROUP_SPLATS, 1, 1, s_gs);
        return;
    }
    // Tufts: candidates = base cells x slots; slots beyond 32 x keep at the leaf's nearest point are never kept.
    uint nc = uint(round(leaf.size / GS_BASE_CELL));
    int cx0 = int(round(leaf.x / GS_BASE_CELL)), cz0 = int(round(leaf.z / GS_BASE_CELL));
    float2 cl = cam_local(f);
    float2 near = clamp(cl, float2(leaf.x, leaf.z), float2(leaf.x, leaf.z) + leaf.size);
    float dmin = distance(near, cl);
    uint smax = min(GS_SLOTS, uint(ceil(float(GS_SLOTS) * gs_keep(max(dmin, 0.01), ds))));
    uint candidates = nc * nc * smax;
    uint variants = gs.variant_count;
    // Cells from the camera's side of the leaf first (the payload keeps roughly this order): near tufts are drawn
    // first and hide the ones behind (early depth rejection).
    bool flip_x = cl.x > leaf.x + 0.5 * leaf.size, flip_z = cl.y > leaf.z + 0.5 * leaf.size;
    for (uint c = tid; c < candidates; c += 128) {
        uint cell = c / smax, slot = c % smax;
        uint ix = cell % nc, iz = cell / nc;
        if (flip_x) ix = nc - 1u - ix;
        if (flip_z) iz = nc - 1u - iz;
        int cx = cx0 + int(ix), cz = cz0 + int(iz);
        uint h = hash_u32(uint(cx) * 73856093u ^ uint(cz) * 19349663u ^ (slot + 1u) * 83492791u ^ 0x5bd1e995u);
        uint st = reverse5(slot);                                   // nested prefixes stay spread over the cell
        float2 local = (float2(st & 7u, st >> 3) + float2(hash_f(h), hash_f(h + 1u))) / float2(8.0, 4.0);
        float2 pm = (float2(cx, cz) + local) * GS_BASE_CELL;
        float2 g = pm / f.terrain.z;
        if (any(g < 0.0) || any(g > f.terrain_size.xy - 1.0)) continue;
        float3 hab = gc_habitat(mask_at(f, g, 0));
        if (hash_f(h + 2u) >= dot(GS_DENSITY, hab) / GS_DENSITY_MAX) continue;
        float2 fcell = (floor(pm / GS_FAR_CELL) + 0.5) * GS_FAR_CELL;
        float dcell = distance(fcell, cl);
        if (dcell >= GS_FAR_END * ds) continue;                      // the far model's cell
        float3 base = float3(f.terrain.x + pm.x, height_at(f, g, 0), f.terrain.y + pm.y);
        float d = distance(base, f.cam_pos.xyz);
        float keep = gs_keep(d, ds);
        float kb = gs_keep_band(keep, dcell, dot(GS_DENSITY, hab), ds);
        float fade = saturate(float(GS_SLOTS) * kb - float(slot));
        if (fade <= 0.0) continue;
        uint variant = min(uint(hash_f(h + 4u) * float(variants)), variants - 1u);
        GsVariant pv = gs.variants[variant];
        float scale = lerp(1.2, 2.2, hash_f(h + 5u)) * min(rsqrt(max(keep, 1e-3)), 1.5) * clamp(meadow_height(pm) / 0.45, 0.5, 1.4);
        float hgt = pv.info.x * scale;
        if (!sphere_visible(base + float3(0, hgt * 0.5, 0), hgt * 0.7 + 0.05)) continue;
        float px = hgt * f.veg.z / max(d, 0.05);
        float lam = max(gs_level(px), 3.0 * saturate((dcell - (GS_FAR_START - 10.0) * ds) / (10.0 * ds)));
        uint lod = min(uint(lam), 3u);
        float t = lod < 3u ? frac(lam) : saturate((dcell - GS_FAR_START * ds) / ((GS_FAR_END - GS_FAR_START) * ds));
        uint k;
        InterlockedAdd(s_gs.count, 1u, k);
        if (k < GS_TASK_TUFTS) {
            s_gs.pos[k] = float4(base, scale);
            s_gs.info[k] = variant | lod << 3 | (hash_u32(h + 6u) & 255u) << 8 | uint(t * 255.0 + 0.5) << 16 | uint(fade * 255.0 + 0.5) << 24;
        }
    }
    GroupMemoryBarrierWithGroupSync();
    if (tid == 0) {
        uint n = min(s_gs.count, uint(GS_TASK_TUFTS));
        s_gs.count = n;
        uint sum = 0, per_lod[GS_LODS] = {0, 0, 0, 0};
        for (uint i = 0; i < n; i++) {
            uint lod = (s_gs.info[i] >> 3) & 3u;
            s_gs.prefix[i] = sum;
            sum += gs.variants[s_gs.info[i] & 7u].count[lod];
            per_lod[lod]++;
        }
        s_gs.prefix[n] = sum;
        s_gs.total = sum;
        if (n > 0) {
            InterlockedAdd(gs.stats->leaves, 1u);
            for (uint l = 0; l < GS_LODS; l++) if (per_lod[l] > 0) InterlockedAdd(gs.stats->tufts[l], per_lod[l]);
            InterlockedAdd(gs.stats->splats, sum);
        }
    }
    GroupMemoryBarrierWithGroupSync();
    DispatchMesh((s_gs.total + GS_GROUP_SPLATS - 1) / GS_GROUP_SPLATS, 1, 1, s_gs);
}

// ---------------------------------------------------------------------------------------------------------------

struct GsVsOut {
    float4 pos : SV_Position;
    float4 prev : PREV;                       // previous frame's clip position (motion)
    float2 uv : UV;                           // position in the splat's 2D Gaussian, in sigma
    nointerpolation float4 col : COL;         // rgb = shaded colour (tonemapped), a = opacity
    nointerpolation float2 rnd : RND;         // x = per-splat offset of the stochastic threshold, y = 1 / copies (see fs_gs)
};

// A splat in world space (relative to the render origin) before projection.
struct GsWorld {
    float3 mu, mu_prev;
    float c[6];                               // covariance (m²): xx, xy, xz, yy, yz, zz
    float3 albedo;                            // linear
    float alpha;
    float copies;                             // morphing into a parent with n children: 1 .. n (see fs_gs)
    float3 n;
    float ao;
    uint id;                                  // for the stochastic threshold
    uint tint;                                // debug colour index
};

float3 srgb_to_linear(float3 c) { return pow(c, 2.2); }
float3 unpack_rgb(uint c) { return float3(c & 255u, (c >> 8) & 255u, (c >> 16) & 255u) / 255.0; }

// Far model: flat splat k (0..3, one per quadrant) of ground cell `cell` (GS_FAR_CELL, terrain-local). Habitat mix,
// meadow height and colour from the same functions as the terrain and the tufts. dens = tufts / m² there.
bool far_splat(FrameConstants f, int2 cell, uint k, out GsWorld s, out float dens)
{
    s = (GsWorld)0;
    dens = 0.0;
    float cs = GS_FAR_CELL;
    uint h = hash_u32(uint(cell.x) * 2246822519u ^ uint(cell.y) * 3266489917u ^ (k + 1u) * 668265263u ^ 0x9e3779b9u);
    float2 q = float2(k & 1u, k >> 1);
    float2 pm = (float2(cell) + (q + 0.5) * 0.5 + (float2(hash_f(h), hash_f(h + 1u)) - 0.5) * 0.15) * cs;
    float2 g = pm / f.terrain.z;
    if (any(g < 0.0) || any(g > f.terrain_size.xy - 1.0)) return false;
    float3 hab = gc_habitat(mask_at(f, g, 0));
    dens = dot(GS_DENSITY, hab);
    float cover = saturate(dens / 50.0);
    if (cover < 0.02) return false;
    float hs = max(hab.x + hab.y + hab.z, 1e-3);
    float mh = (meadow_height(pm) * hab.x + 0.3 * hab.y + 0.15 * hab.z) / hs;
    float ground = height_at(f, g, 0);
    s.mu = float3(f.terrain.x + pm.x, ground + 0.45 * mh, f.terrain.y + pm.y);
    s.mu_prev = s.mu;
    float az = hash_f(h + 2u) * 6.2831853, tilt = 0.4 * hash_f(h + 3u);
    float3 n = float3(sin(tilt) * cos(az), cos(tilt), sin(tilt) * sin(az));
    float3 t1 = normalize(cross(float3(0, 0, 1), n)), t2 = cross(n, t1);
    float sh = cs * 0.3, sv = 0.22 * mh + 0.02;
    float a = sh * sh, b = sv * sv;
    s.c[0] = a * (t1.x * t1.x + t2.x * t2.x) + b * n.x * n.x;
    s.c[1] = a * (t1.x * t1.y + t2.x * t2.y) + b * n.x * n.y;
    s.c[2] = a * (t1.x * t1.z + t2.x * t2.z) + b * n.x * n.z;
    s.c[3] = a * (t1.y * t1.y + t2.y * t2.y) + b * n.y * n.y;
    s.c[4] = a * (t1.y * t1.z + t2.y * t2.z) + b * n.y * n.z;
    s.c[5] = a * (t1.z * t1.z + t2.z * t2.z) + b * n.z * n.z;
    s.albedo = lerp(cover_tint(f, pm), FOREST_FLOOR_ALBEDO, hab.z / hs) * 0.85;
    s.alpha = 0.9 * cover;
    s.copies = 1.0;
    s.n = n;
    s.ao = 0.85;
    s.id = h;
    s.tint = 4u;
    return true;
}

// Rotation about y by yaw (c, s) of a covariance, scaled by scale².
void cov_yaw(float m[6], float c, float sn, float scale2, out float o[6])
{
    // R = [[c, 0, -s], [0, 1, 0], [s, 0, c]] (x' = x c - z s, z' = x s + z c, as the meshes)
    float xx = m[0], xy = m[1], xz = m[2], yy = m[3], yz = m[4], zz = m[5];
    o[0] = scale2 * (c * c * xx - 2.0 * c * sn * xz + sn * sn * zz);
    o[1] = scale2 * (c * xy - sn * yz);
    o[2] = scale2 * (c * sn * xx + (c * c - sn * sn) * xz - c * sn * zz);
    o[3] = scale2 * yy;
    o[4] = scale2 * (sn * xy + c * yz);
    o[5] = scale2 * (sn * sn * xx + 2.0 * c * sn * xz + c * c * zz);
}

// Splat j of the tuft (base.xyz, scale base.w, packed info).
bool tuft_splat(FrameConstants f, GsScene gs, float4 tuft, uint info, uint j, out GsWorld s)
{
    s = (GsWorld)0;
    GsVariant pv = gs.variants[info & 7u];
    uint lod = (info >> 3) & 3u;
    uint idx = pv.first[lod] + j;
    GsSplat c = gs.splats[idx];
    float t = float((info >> 16) & 255u) / 255.0, fade = float(info >> 24) / 255.0;
    float3 base = tuft.xyz;
    float scale = tuft.w;
    float yaw = float((info >> 8) & 255u) / 256.0 * 6.2831853;
    float cy = cos(yaw), sy = sin(yaw);
    float hgt = pv.info.x * scale;
    float3 mu = float3(c.x, c.y, c.z);
    float cm[6] = {c.c00, c.c01, c.c02, c.c11, c.c12, c.c22};
    float3 col = srgb_to_linear(unpack_rgb(c.color));
    float alpha = float(c.color >> 24) / 255.0;
    float3 n = unpack_normal(c.normal);
    float wind = float((c.attr >> 8) & 255u) / 255.0;
    float copies = 1.0;
    if (lod < 3u && t > 0.0) {                                           // morph into the parent (next level)
        GsSplat q = gs.splats[c.parent];
        mu = lerp(mu, float3(q.x, q.y, q.z), t);
        float qm[6] = {q.c00, q.c01, q.c02, q.c11, q.c12, q.c22};
        for (uint j = 0; j < 6; j++) cm[j] = lerp(cm[j], qm[j], t);
        col = lerp(col, srgb_to_linear(unpack_rgb(q.color)), t);
        float qa = float(q.color >> 24) / 255.0, kids = max(float(q.attr & 255u), 1.0);
        alpha = lerp(alpha, qa, t);
        copies = lerp(1.0, kids, t);
        float3 qn = unpack_normal(q.normal);
        n = normalize(lerp(n, dot(n, qn) < 0.0 ? -qn : qn, t) + 1e-5);
        wind = lerp(wind, float((q.attr >> 8) & 255u) / 255.0, t);
    }
    // To world: yaw, scale, tuft base; colour relative to the generator's mean, so the season / dryness tint applies.
    float3 rp = float3(mu.x * cy - mu.z * sy, mu.y, mu.x * sy + mu.z * cy) * scale;
    s.mu = base + rp;
    cov_yaw(cm, cy, sy, scale * scale, s.c);
    float2 pm = base.xz - f.terrain.xy;
    uint th = hash_u32(info * 2654435761u + uint(base.x * 97.0) * 31u);
    col *= cover_tint(f, pm) / GS_GEN_MEAN * lerp(0.9, 1.1, hash_f(th));
    n = float3(n.x * cy - n.z * sy, n.y, n.x * sy + n.z * cy);
    float ao = lerp(0.45, 1.0, saturate(rp.y / max(hgt, 1e-3) * 2.5));
    s.tint = lod;
    if (lod == 3u && t > 0.0) {                                          // morph into the far model's splat of this quadrant
        float2 pcl = (s.mu.xz - f.terrain.xy) / GS_FAR_CELL;
        int2 cell = int2(floor(pcl));
        uint q = uint(frac(pcl.x) >= 0.5) | uint(frac(pcl.y) >= 0.5) << 1;
        GsWorld fs;
        float dens;
        if (far_splat(f, cell, q, fs, dens)) {
            float2 cl = cam_local(f), cc = (float2(cell) + 0.5) * GS_FAR_CELL;
            float dc = distance(cc, cl);
            float kb = gs_keep_band(gs_keep(dc, f.veg.y), dc, dens, f.veg.y);
            float kids = max(dens * kb * (GS_FAR_CELL * 0.5) * (GS_FAR_CELL * 0.5) * 2.0, 1.0);   // LOD 3: 2 splats per tuft
            s.mu = lerp(s.mu, fs.mu, t);
            for (uint j = 0; j < 6; j++) s.c[j] = lerp(s.c[j], fs.c[j], t);
            col = lerp(col, fs.albedo, t);
            alpha = lerp(alpha, fs.alpha, t);
            copies = lerp(1.0, kids, t);
            n = normalize(lerp(n, dot(n, fs.n) < 0.0 ? -fs.n : fs.n, t) + 1e-5);
            ao = lerp(ao, fs.ao, t);
            wind *= 1.0 - t;
        }
    }
    // Wind: the tuft bends along the wind, weighted towards the tips (as the meshes).
    float phase = float((info >> 8) & 255u) / 255.0;
    float2 bend_dir = f.wind.xz * f.wind.y * 0.9 * 0.35 * hgt;
    float2 off = bend_dir * wind_gust(f, f.cam_fwd.w, pm, phase) * wind, off_prev = bend_dir * wind_gust(f, f.taa.x, pm, phase) * wind;
    s.mu_prev = s.mu + float3(off_prev.x, 0, off_prev.y);
    s.mu += float3(off.x, 0, off.y);
    s.albedo = col;
    s.alpha = alpha;
    s.copies = copies / max(fade, 1e-3);                                 // a fading tuft: fewer effective copies
    s.n = n;
    s.ao = ao;
    s.id = th ^ idx * 0x27d4eb2du;
    return true;
}

// Far leaf: splat i = cell i / 4, quadrant i % 4. Cells nearer than GS_FAR_END belong to the tufts. Flattens onto the
// terrain between GS_FADE_START and GS_FADE_END.
bool far_leaf_splat(FrameConstants f, GsLeaf leaf, uint i, out GsWorld s)
{
    s = (GsWorld)0;
    uint n = uint(round(leaf.size / GS_FAR_CELL));
    uint c = i / 4u;
    int2 cell = int2(int(round(leaf.x / GS_FAR_CELL)) + int(c % n), int(round(leaf.z / GS_FAR_CELL)) + int(c / n));
    float ds = f.veg.y;
    float2 cc = (float2(cell) + 0.5) * GS_FAR_CELL;
    if (distance(cc, cam_local(f)) < GS_FAR_END * ds) return false;
    float dens;
    if (!far_splat(f, cell, i % 4u, s, dens)) return false;
    float d = distance(s.mu, f.cam_pos.xyz);
    float t2 = smoothstep(GS_FADE_START * ds, GS_FADE_END * ds, d);
    if (t2 >= 1.0) return false;
    // Flatten: the vertical extent and the height above the ground go towards zero, the opacity with them.
    float sv = 1.0 - t2;
    s.c[3] *= sv * sv; s.c[1] *= sv; s.c[4] *= sv;
    s.alpha *= sv;
    s.mu.y -= t2 * (s.mu.y - height_at(f, (s.mu.xz - f.terrain.xy) / f.terrain.z, 0) - 0.02);
    s.mu_prev = s.mu;
    return true;
}

[shader("mesh")]
[outputtopology("triangle")]
[numthreads(64, 1, 1)]
void ms_gs(uint tid : SV_GroupThreadID, uint gid : SV_GroupID, in payload GsPayload p,
           out indices uint3 tris[GS_GROUP_SPLATS * 2], out vertices GsVsOut verts[GS_GROUP_SPLATS * 4])
{
    FrameConstants f = *pc.frame;
    GsScene gs = *pc.gs;
    uint first = gid * GS_GROUP_SPLATS;
    uint n = min(uint(GS_GROUP_SPLATS), p.total - first);
    SetMeshOutputCounts(n * 4, n * 2);
    if (tid >= n) return;
    uint i = first + tid;
    GsWorld s;
    bool ok;
    if (p.kind == GS_LEAF_FAR) ok = far_leaf_splat(f, gs.leaves[p.leaf], i, s);
    else {
        uint k = 0;                                              // tuft owning splat i: largest k with prefix[k] <= i
        for (uint step = 128; step > 0; step >>= 1)
            if (k + step <= p.count && p.prefix[k + step] <= i) k += step;
        ok = tuft_splat(f, gs, p.pos[k], p.info[k], i - p.prefix[k], s);
    }
    tris[tid * 2] = uint3(tid * 4, tid * 4 + 1, tid * 4 + 2);
    tris[tid * 2 + 1] = uint3(tid * 4 + 2, tid * 4 + 1, tid * 4 + 3);
    if (p.kind == GS_LEAF_FAR && ok && tid == 0) InterlockedAdd(gs.stats->far_splats, n);

    // EWA projection: 2D covariance (pixels², x right, y up) = J W Sigma W^T J^T with the Jacobian at the centre; the
    // direction used for J clamped to 1.3 x the frustum (no screen-filling splats beside the camera); + 0.3 px².
    float3 vrel = s.mu - f.cam_pos.xyz;
    float vx = dot(vrel, f.cam_right.xyz), vy = dot(vrel, f.cam_up.xyz), vz = dot(vrel, f.cam_fwd.xyz);
    float F = f.veg.z;
    ok = ok && vz > f.cam_pos.w && s.alpha > 1.0 / 255.0;
    float2 lim = 1.3 * 0.5 * f.screen.xy / F;
    float2 txy = clamp(float2(vx, vy) / max(vz, 1e-3), -lim, lim);
    float3 a = (f.cam_right.xyz - f.cam_fwd.xyz * txy.x) * (F / max(vz, 1e-3));
    float3 b = (f.cam_up.xyz - f.cam_fwd.xyz * txy.y) * (F / max(vz, 1e-3));
    float3x3 S = float3x3(s.c[0], s.c[1], s.c[2], s.c[1], s.c[3], s.c[4], s.c[2], s.c[4], s.c[5]);
    float3 Sa = mul(S, a), Sb = mul(S, b);
    float cxx = dot(a, Sa) + 0.3, cxy = dot(a, Sb), cyy = dot(b, Sb) + 0.3;
    float mid = 0.5 * (cxx + cyy), r = sqrt(max(0.25 * (cxx - cyy) * (cxx - cyy) + cxy * cxy, 1e-12));
    float l1 = mid + r, l2 = max(mid - r, 0.05);
    float2 e1 = abs(cxy) > 1e-9 ? normalize(float2(cxy, l1 - cxx)) : (cxx >= cyy ? float2(1, 0) : float2(0, 1));
    float2 e2 = float2(-e1.y, e1.x);
    float cut = sqrt(2.0 * log(max(s.alpha / GS_ALPHA_MIN, 1.0001)));      // where alpha = GS_ALPHA_MIN
    ok = ok && s.alpha > GS_ALPHA_MIN;

    // Shading once per splat: material foliage lighting, two-sided (normal towards the camera), sun shadow at the centre.
    float3 to_cam = normalize(f.cam_pos.xyz - s.mu);
    float3 nn = dot(s.n, to_cam) < 0.0 ? -s.n : s.n;
    float3 col;
    if (f.debug_mode == DEBUG_LOD) col = DEBUG_TINT[s.tint] * 0.5;
    else if (f.debug_mode == DEBUG_UNLIT) col = s.albedo;
    else {
        float sh = sun_shadow(f, s.mu, nn, float2(float(s.id & 1023u), float(s.id >> 22)));
        col = tonemap(apply_fog(f, shade_foliage(f, s.albedo, nn, to_cam, s.ao, 0.7, sh), s.mu));
    }
    float4 clip = project(s.mu), prev = project_prev(s.mu_prev);
    float rnd = hash_f(s.id);
    [unroll]
    for (uint k = 0; k < 4; k++) {
        float2 corner = float2((k & 1u) != 0 ? 1.0 : -1.0, (k & 2u) != 0 ? 1.0 : -1.0);
        float2 off = (corner.x * sqrt(l1) * e1 + corner.y * sqrt(l2) * e2) * cut;     // pixels, y up
        float2 ndc = float2(off.x * 2.0 * f.screen.z, -off.y * 2.0 * f.screen.w);
        GsVsOut o;
        o.pos = ok ? float4(clip.xy + ndc * clip.w, clip.zw) : float4(0, 0, 2, 1);
        o.prev = float4(prev.xy + ndc * prev.w, prev.zw);
        o.uv = corner * cut;
        o.col = float4(col, s.alpha);
        o.rnd = float2(rnd, 1.0 / max(s.copies, 1.0));
        verts[tid * 4 + k] = o;
    }
}

// Stochastic coverage: keep the fragment if the splat's alpha exceeds a threshold from interleaved gradient noise
// (per pixel, shifted every frame) offset per splat, so overlapping splats are decorrelated. Opaque output.
// The faint rim is dropped: coverage = (alpha - GS_ALPHA_MIN) / (1 - GS_ALPHA_MIN), so the quads end where alpha =
// GS_ALPHA_MIN (~2.2 sigma instead of 3) and far fewer fragments are rasterised. Every fragment of a stochastic layer
// that is not kept lets the splats behind it through (no early depth rejection there), so fragments are the cost.
[shader("fragment")]
SceneOut fs_gs(GsVsOut i)
{
    FrameConstants f = *pc.frame;
    // Morphing: n coinciding copies of the parent's shape and opacity, each with coverage 1 - (1 - c)^(1/n), cover
    // exactly like the parent with independent thresholds; rnd.y = 1 / copies.
    float a = saturate((i.col.a * exp(-0.5 * dot(i.uv, i.uv)) - GS_ALPHA_MIN) * (1.0 / (1.0 - GS_ALPHA_MIN)));
    if (i.rnd.y < 1.0) a = 1.0 - pow(1.0 - a, i.rnd.y);
    float2 px = i.pos.xy + float(f.frame_index & 63u) * 5.588238;
    float ign = frac(52.9829189 * frac(dot(px, float2(0.06711056, 0.00583715))));
    if (a <= frac(ign + i.rnd.x)) discard;
    return scene_out(f, i.col.rgb, i.pos, i.prev);
}
