// Arcanum Remaster - World upscale, 2.5D relief lighting & atmospheric post shader.
//
// Runs on the world layer only (the interface layer uses upscale.frag.hlsl so
// menus, HUD and text remain completely untouched).
//
// Pipeline:
//   1. Directional anisotropic edge-aware upscaling (AMD FSR 1 EASU-style 12-tap
//      elliptic Lanczos with strict anti-ringing) for smooth 2:1 isometric edges.
//   2. AMD FSR 1 RCAS contrast-adaptive sharpening (MIT license).
//   3. Real-time 2.5D surface relief shading from world_normal (multi-scale normals,
//      micro-AO cavity shading, isometric key relief + dynamic per-pixel point light
//      diffuse relief & Blinn-Phong micro-specular from light.c's active lights).
//   4. Linear-space dual-octave bloom composite (tight core + wide atmospheric halo)
//      with soft highlight shoulder so spells and fire keep rich color.
//   5. Subtle steampunk color grading: shadow-preserving S-curve micro-contrast,
//      smart vibrance, and delicate cool-shadow / warm-gaslight split toning.
//   6. Optional soft optical vignette on the world viewport.
//   7. Triangular-PDF interleaved gradient noise dithering to eliminate 8-bit banding.
//
// Compile: remaster/shaders/build-shaders.ps1 (dxc, DXIL for Direct3D 12).

#define MAX_WORLD_LIGHTS 32

cbuffer WorldPostContext : register(b0, space3) {
    float4 source_size;                 // xy = world size in texels, zw = 1 / world size
    float4 params;                      // x = sharpen, y = bloom, z = atmosphere, w = vignette
    float4 params2;                     // x = relief (0..1), y = light_count, z = aspect (w/h), w = time_sec
    float4 params3;                     // x = water_fx (0..1), y = fog_fx (0..1), z = zoom (>=1), w = unused
    float4 ambient;                     // rgb = outdoor ambient color (0..1), a = unused
    float4 light_pos[MAX_WORLD_LIGHTS]; // xy = center uv, zw = radius uv
    float4 light_col[MAX_WORLD_LIGHTS]; // rgb = light color (0..1), a = flicker flag (0 or 1)
};

Texture2D u_texture : register(t0, space2);
SamplerState u_sampler : register(s0, space2);

Texture2D u_bloom_tight : register(t1, space2);
SamplerState u_bloom_tight_sampler : register(s1, space2);

Texture2D u_bloom_wide : register(t2, space2);
SamplerState u_bloom_wide_sampler : register(s2, space2);

Texture2D u_normal : register(t3, space2);
SamplerState u_normal_sampler : register(s3, space2);

Texture2D u_water_mask : register(t4, space2);
SamplerState u_water_mask_sampler : register(s4, space2);

struct PSInput {
    float4 v_color : TEXCOORD0;
    float2 v_uv : TEXCOORD1;
    float4 v_pos : SV_Position;
};

struct PSOutput {
    float4 o_color : SV_Target;
};

static const float RCAS_LIMIT = 0.1875f;

float luma_srgb(float3 c)
{
    return dot(c, float3(0.299, 0.587, 0.114));
}

float3 load_texel(int2 coord, int2 size)
{
    return u_texture.Load(int3(clamp(coord, int2(0, 0), size - 1), 0)).rgb;
}

// Accumulate local edge direction & confidence from a 5-tap cross (FSR 1 EASU method).
void easu_dir_set(
    inout float2 dir,
    inout float len,
    float w,
    float l_a, float l_b, float l_c, float l_d, float l_e)
{
    // Horizontal gradient across b - c - d.
    float dc = l_d - l_c;
    float cb = l_c - l_b;
    float len_x = max(abs(dc), abs(cb));
    len_x = (len_x > 1e-5) ? (1.0 / len_x) : 0.0;
    float dir_x = l_d - l_b;
    dir.x += dir_x * w;
    len_x = saturate(abs(dir_x) * len_x);
    len_x *= len_x;

    // Vertical gradient across a - c - e.
    float ec = l_e - l_c;
    float ca = l_c - l_a;
    float len_y = max(abs(ec), abs(ca));
    len_y = (len_y > 1e-5) ? (1.0 / len_y) : 0.0;
    float dir_y = l_e - l_a;
    dir.y += dir_y * w;
    len_y = saturate(abs(dir_y) * len_y);
    len_y *= len_y;

    len += (len_x + len_y) * w;
}

// Fast negative-lobe Lanczos-2 approximation (from FSR 1 EASU).
float easu_weight(float2 p, float2 dir, float2 len_scale, float lob, float clp)
{
    // Rotate sample offset into edge-aligned frame and stretch along the edge.
    float2 v = float2(p.x * dir.x + p.y * dir.y, -p.x * dir.y + p.y * dir.x);
    v *= len_scale;
    float d2 = min(dot(v, v), clp);
    // (25/16 * (2/5 * d2 - 1)^2 - 9/16) * (lob * d2 - 1)^2
    float wB = 0.4 * d2 - 1.0;
    float wA = lob * d2 - 1.0;
    wB *= wB;
    wA *= wA;
    wB = 1.5625 * wB - 0.5625;
    return wB * wA;
}

// 12-tap directional anisotropic upscaler (FSR 1 EASU-style) with strict anti-ringing.
// Smooths 2:1 isometric diagonal lines, doorways, and sprite silhouettes while
// preserving fine surface texture detail.
float3 resample_easu(float2 uv)
{
    int2 size = int2(source_size.xy);
    float2 pos = uv * source_size.xy - 0.5;
    float2 base = floor(pos);
    float2 f = pos - base;
    int2 b0 = int2(base);

    // 12-tap cross layout:
    //       b  c
    //    e  f  g  h
    //    i  j  k  l
    //       n  o
    float3 b = load_texel(b0 + int2( 0, -1), size);
    float3 c = load_texel(b0 + int2( 1, -1), size);
    float3 e = load_texel(b0 + int2(-1,  0), size);
    float3 f0 = load_texel(b0 + int2( 0,  0), size);
    float3 g = load_texel(b0 + int2( 1,  0), size);
    float3 h = load_texel(b0 + int2( 2,  0), size);
    float3 i = load_texel(b0 + int2(-1,  1), size);
    float3 j = load_texel(b0 + int2( 0,  1), size);
    float3 k = load_texel(b0 + int2( 1,  1), size);
    float3 l = load_texel(b0 + int2( 2,  1), size);
    float3 n = load_texel(b0 + int2( 0,  2), size);
    float3 o = load_texel(b0 + int2( 1,  2), size);

    float lb = luma_srgb(b);
    float lc = luma_srgb(c);
    float le = luma_srgb(e);
    float lf = luma_srgb(f0);
    float lg = luma_srgb(g);
    float lh = luma_srgb(h);
    float li = luma_srgb(i);
    float lj = luma_srgb(j);
    float lk = luma_srgb(k);
    float ll = luma_srgb(l);
    float ln = luma_srgb(n);
    float lo_l = luma_srgb(o);

    // Bilinear weights for the 4 interior texels.
    float2 dir = float2(0.0, 0.0);
    float len = 0.0;
    easu_dir_set(dir, len, (1.0 - f.x) * (1.0 - f.y), lb, le, lf, lg, lj);
    easu_dir_set(dir, len,        f.x  * (1.0 - f.y), lc, lf, lg, lh, lk);
    easu_dir_set(dir, len, (1.0 - f.x) *        f.y , lf, li, lj, lk, ln);
    easu_dir_set(dir, len,        f.x  *        f.y , lg, lj, lk, ll, lo_l);

    float dir_len2 = dot(dir, dir);
    if (dir_len2 < 1e-6) {
        dir = float2(1.0, 0.0);
    } else {
        dir *= rsqrt(dir_len2);
    }

    len = len * 0.5;
    len *= len;

    // Stretch kernel along edge (up to 2x) while tightening slightly across it.
    float stretch = (dir.x * dir.x + dir.y * dir.y) / max(abs(dir.x), abs(dir.y));
    float2 len_scale = float2(
        1.0 + (stretch - 1.0) * len,
        1.0 - 0.5 * len);
    // Keep inverse scale for distance metric: smaller scale along edge = wider filter along edge.
    float2 inv_scale = float2(1.0 / len_scale.x, 1.0 / len_scale.y);
    float lob = 0.5 + ((1.0 / 4.0 - 0.04) - 0.5) * len;
    float clp = 1.0 / lob;

    // Anti-ringing clamp from the 4 nearest texels.
    float3 min4 = min(min(f0, g), min(j, k));
    float3 max4 = max(max(f0, g), max(j, k));

    float3 sum = float3(0.0, 0.0, 0.0);
    float wsum = 0.0;

    float w;
    w = easu_weight(float2( 0.0, -1.0) - f, dir, inv_scale, lob, clp); sum += b  * w; wsum += w;
    w = easu_weight(float2( 1.0, -1.0) - f, dir, inv_scale, lob, clp); sum += c  * w; wsum += w;
    w = easu_weight(float2(-1.0,  0.0) - f, dir, inv_scale, lob, clp); sum += e  * w; wsum += w;
    w = easu_weight(float2( 0.0,  0.0) - f, dir, inv_scale, lob, clp); sum += f0 * w; wsum += w;
    w = easu_weight(float2( 1.0,  0.0) - f, dir, inv_scale, lob, clp); sum += g  * w; wsum += w;
    w = easu_weight(float2( 2.0,  0.0) - f, dir, inv_scale, lob, clp); sum += h  * w; wsum += w;
    w = easu_weight(float2(-1.0,  1.0) - f, dir, inv_scale, lob, clp); sum += i  * w; wsum += w;
    w = easu_weight(float2( 0.0,  1.0) - f, dir, inv_scale, lob, clp); sum += j  * w; wsum += w;
    w = easu_weight(float2( 1.0,  1.0) - f, dir, inv_scale, lob, clp); sum += k  * w; wsum += w;
    w = easu_weight(float2( 2.0,  1.0) - f, dir, inv_scale, lob, clp); sum += l  * w; wsum += w;
    w = easu_weight(float2( 0.0,  2.0) - f, dir, inv_scale, lob, clp); sum += n  * w; wsum += w;
    w = easu_weight(float2( 1.0,  2.0) - f, dir, inv_scale, lob, clp); sum += o  * w; wsum += w;

    return clamp(sum / max(wsum, 1e-5), min4, max4);
}

// FSR 1 RCAS: sharpens `e` against its 4 neighbours without clipping.
float3 rcas(float3 b, float3 d, float3 e, float3 f, float3 h, float strength)
{
    float3 mn4 = min(min(b, d), min(f, h));
    float3 mx4 = max(max(b, d), max(f, h));

    float3 hit_min = min(mn4, e) / (4.0 * mx4 + 1e-5);
    float3 hit_max = (1.0 - max(mx4, e)) / (4.0 * mn4 - 4.0 - 1e-5);
    float3 lobe3 = max(-hit_min, hit_max);
    float lobe = max(-RCAS_LIMIT, min(max(lobe3.r, max(lobe3.g, lobe3.b)), 0.0)) * strength;

    return (lobe * (b + d + f + h) + e) / (4.0 * lobe + 1.0);
}

float3 srgb_to_linear(float3 c)
{
    return pow(max(c, 0.0), 2.2);
}

float3 linear_to_srgb(float3 c)
{
    return pow(max(c, 0.0), 1.0 / 2.2);
}

// Real-time 2.5D relief shading: micro-AO cavity depth + isometric directional
// relief + dynamic per-pixel point light diffuse bump & Blinn-Phong specular.
float3 apply_relief_lighting(float3 lin, float2 uv, float relief, float darkness)
{
    float luma = dot(lin, float3(0.2126, 0.7152, 0.0722));
    float visible = smoothstep(0.003, 0.025, max(lin.r, max(lin.g, lin.b)));
    if (visible <= 0.001) {
        return lin;
    }

    float4 ntex = u_normal.Sample(u_normal_sampler, uv);
    float2 n_xy = (ntex.rg * 2.0 - 1.0);
    float nz = sqrt(max(0.08, 1.0 - dot(n_xy, n_xy)));
    float3 N = normalize(float3(n_xy, nz));
    float ao = ntex.b;
    float spec_mask = ntex.a;

    // 1. Micro-AO cavity darkening: gives brick mortar, rock cracks, floor seams
    //    and object undersides crisp tactile 3D separation.
    float ao_factor = lerp(1.0, 0.68 + 0.32 * ao, relief * visible);
    lin *= ao_factor;

    // 2. Isometric directional key relief (top-left light matching Arcanum's
    //    prerendered 3D art direction). Computed relative to flat normal (0,0,1)
    //    so overall scene exposure stays balanced while 3D bevels pop cleanly.
    float3 L_key = normalize(float3(-0.55, -0.65, 0.85));
    float key_delta = dot(N, L_key) - L_key.z;
    float key_strength = lerp(0.55, 0.35, darkness) * relief * visible;
    lin *= max(0.55, 1.0 + key_delta * key_strength);

    // Subtle directional rim sheen on sunlit/ambient stone and metallic edges.
    float3 H_key = normalize(L_key + float3(0.0, 0.0, 1.0));
    float key_spec = pow(max(dot(N, H_key), 0.0), 22.0) * spec_mask;
    float3 amb_lin = srgb_to_linear(ambient.rgb);
    lin += amb_lin * key_spec * (0.09 * lerp(1.0, 0.35, darkness) * relief * visible);

    // 3. Dynamic 2.5D per-pixel lighting & micro-specular from light.c's active
    //    point lights (furnaces, torches, gas lamps, spells, follower lanterns).
    int count = (int)(params2.y + 0.5);
    float aspect = max(params2.z, 0.5);
    float t = params2.w;
    float3 point_diffuse = float3(0.0, 0.0, 0.0);
    float3 point_spec = float3(0.0, 0.0, 0.0);

    [loop]
    for (int i = 0; i < count; i++) {
        float2 center = light_pos[i].xy;
        float2 radius = max(light_pos[i].zw, float2(0.02, 0.02));
        float2 rel_norm = (uv - center) / radius;
        float dist2 = dot(rel_norm, rel_norm);

        if (dist2 < 1.65) {
            float atten = saturate(1.0 - dist2 * 0.606);
            atten = atten * atten;

            // Aspect-corrected 3D vector from surface pixel to elevated point light.
            float2 d_screen = (center - uv);
            d_screen.x *= aspect;
            float light_z = 0.085;
            float3 L = normalize(float3(d_screen.x, d_screen.y, light_z));

            float flick = 1.0;
            if (light_col[i].a > 0.5) {
                float phase = (float)i * 2.17 + center.x * 13.7;
                flick = 0.92 + 0.08 * sin(t * 7.8 + phase) * cos(t * 3.3 - phase * 0.5);
            }

            float3 lc = srgb_to_linear(light_col[i].rgb) * flick;

            // Directional bump modulation: stone/brick faces turned toward the
            // furnace/lamp catch warm light; back-facing bevels deepen subtly.
            float ndotl = max(dot(N, L), 0.0);
            float flat_ndotl = max(L.z, 0.0);
            float bump_boost = (ndotl - flat_ndotl * 0.65);
            point_diffuse += lc * max(bump_boost, -0.25) * atten;

            // Blinn-Phong micro-specular glint on stone edges, metal barrels, armor.
            float3 H = normalize(L + float3(0.0, 0.0, 1.0));
            float sp = pow(max(dot(N, H), 0.0), 26.0) * spec_mask * atten;
            point_spec += lc * sp;
        }
    }

    float pt_scale = lerp(0.45, 0.95, darkness) * relief * visible;
    // Apply directional bump to existing albedo (clamped so shadows don't invert).
    lin += lin * clamp(point_diffuse * (0.95 * pt_scale), -0.22, 1.35);
    // Add crisp colored micro-specular glints.
    lin += point_spec * (0.28 * pt_scale);

    return max(lin, 0.0);
}

// Subtle filmic S-curve that deepens flat mid-shadows while protecting very dark
// dungeon detail and keeping bright highlights smooth.
float3 apply_steampunk_grade(float3 lin, float strength, float darkness)
{
    float luma = dot(lin, float3(0.2126, 0.7152, 0.0722));
    float shadow_protect = smoothstep(0.008, 0.09, luma);
    float3 contrasted = pow(max(lin, 1e-5), lerp(1.0, 1.07, strength * shadow_protect));
    contrasted *= lerp(1.0, 1.06, strength);

    float c_luma = dot(contrasted, float3(0.2126, 0.7152, 0.0722));
    float max_c = max(contrasted.r, max(contrasted.g, contrasted.b));
    float min_c = min(contrasted.r, min(contrasted.g, contrasted.b));
    float sat = (max_c - min_c) / (max_c + 1e-4);
    float vib = (1.0 - sat) * 0.20 * strength;
    contrasted = lerp(float3(c_luma, c_luma, c_luma), contrasted, 1.0 + vib);

    float shadow_w = (1.0 - smoothstep(0.02, 0.35, c_luma)) * lerp(0.55, 1.0, darkness);
    float high_w = smoothstep(0.25, 0.90, c_luma);
    float3 cool_shadow = float3(0.95, 0.98, 1.05);
    float3 warm_high = float3(1.035, 1.01, 0.965);
    float3 tint = lerp(float3(1.0, 1.0, 1.0), cool_shadow, shadow_w * 0.45 * strength);
    tint *= lerp(float3(1.0, 1.0, 1.0), warm_high, high_w * 0.55 * strength);
    contrasted *= tint;

    return max(contrasted, 0.0);
}

float3 soft_shoulder(float3 x)
{
    float luma = dot(x, float3(0.2126, 0.7152, 0.0722));
    if (luma <= 0.82) {
        return x;
    }
    float over = luma - 0.82;
    float compressed = 0.82 + (over / (1.0 + over * 2.8)) * 0.24;
    return x * (compressed / (luma + 1e-5));
}

float triangular_dither(float2 screen_pos)
{
    float n1 = frac(52.9829189 * frac(dot(screen_pos, float2(0.06711056, 0.00583715))));
    float n2 = frac(52.9829189 * frac(dot(screen_pos + float2(5.588238, 13.72941), float2(0.06711056, 0.00583715))));
    return (n1 + n2 - 1.0) / 255.0;
}

// 4-tap Rotated-Grid Supersampling (RGSS) for crisp, shimmer-free downsampling
// when rendering a 2x HD world buffer (e.g. 2560x1440) onto 1080p/900p screens.
float3 sample_supersampled(float2 uv, float2 du, float2 dv)
{
    float2 o1 =  0.375 * du + 0.125 * dv;
    float2 o2 = -0.125 * du + 0.375 * dv;
    float3 c0 = u_texture.Sample(u_sampler, uv + o1).rgb;
    float3 c1 = u_texture.Sample(u_sampler, uv - o1).rgb;
    float3 c2 = u_texture.Sample(u_sampler, uv + o2).rgb;
    float3 c3 = u_texture.Sample(u_sampler, uv - o2).rgb;
    return (c0 + c1 + c2 + c3) * 0.25;
}

// Smooth 2D value noise & 3-octave fBM for organic Victorian mist, dust & water ripples.
float hash21(float2 p)
{
    p = frac(p * float2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return frac(p.x * p.y);
}

float vnoise(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    float2 u = f * f * (3.0 - 2.0 * f);
    float a = hash21(i + float2(0.0, 0.0));
    float b = hash21(i + float2(1.0, 0.0));
    float c = hash21(i + float2(0.0, 1.0));
    float d = hash21(i + float2(1.0, 1.0));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float fbm3(float2 p)
{
    float v = 0.0;
    float a = 0.5;
    [unroll]
    for (int i = 0; i < 3; i++) {
        v += a * vnoise(p);
        p = float2(p.x * 1.72 - p.y * 1.18, p.x * 1.18 + p.y * 1.72) + float2(17.1, 31.7);
        a *= 0.5;
    }
    return v;
}

// Evaluate smoothed water mask (feathered away from edges so shoreline walls & wading
// characters never distort).
float sample_water_mask(float2 uv, out float core_mask)
{
    float2 step_uv = source_size.zw * 2.5;
    float m0 = u_water_mask.Sample(u_water_mask_sampler, uv).a;
    float m1 = u_water_mask.Sample(u_water_mask_sampler, uv + float2( step_uv.x, 0.0)).a;
    float m2 = u_water_mask.Sample(u_water_mask_sampler, uv + float2(-step_uv.x, 0.0)).a;
    float m3 = u_water_mask.Sample(u_water_mask_sampler, uv + float2(0.0,  step_uv.y)).a;
    float m4 = u_water_mask.Sample(u_water_mask_sampler, uv + float2(0.0, -step_uv.y)).a;
    float soft = (m0 * 2.0 + m1 + m2 + m3 + m4) / 6.0;
    float eroded = min(m0, min(min(m1, m2), min(m3, m4)));
    core_mask = saturate(eroded * soft);
    return saturate(m0 * smoothstep(0.15, 0.85, soft));
}

// Compute subtle animated water ripples (UV offset + surface caustic/specular shimmer).
void eval_water_waves(float2 uv, float aspect, float t, out float2 ripple_uv, out float caustic, out float2 wave_grad)
{
    float2 wp = uv * float2(aspect, 1.0);
    // Isometric water scale: gentle crisscrossing capillary ripples.
    float2 p1 = wp * 28.0 + float2( t * 0.55,  t * 0.28);
    float2 p2 = wp * 44.0 + float2(-t * 0.38,  t * 0.48);
    float n1 = vnoise(p1);
    float n2 = vnoise(p2);
    float w1 = sin(wp.x * 52.0 + wp.y * 34.0 + t * 2.1 + n1 * 3.2);
    float w2 = cos(wp.x * 38.0 - wp.y * 58.0 - t * 1.7 + n2 * 3.0);
    wave_grad = float2(w1 + (n1 - 0.5) * 1.4, w2 + (n2 - 0.5) * 1.4) * 0.5;
    ripple_uv = wave_grad * (source_size.zw * 2.2);

    // Subtle intersecting caustic highlight web.
    float c1 = abs(sin(wp.x * 36.0 + wp.y * 22.0 + t * 1.6 + n1 * 2.6));
    float c2 = abs(sin(wp.x * 26.0 - wp.y * 42.0 - t * 1.3 + n2 * 2.4));
    float web = pow(saturate(1.0 - min(c1, c2)), 4.5);
    caustic = web * (0.55 + 0.45 * n1);
}

// Subtle Victorian mist & drifting dungeon dust motes (strictly masked off fog-of-war).
float3 apply_victorian_fog(float3 lin, float2 uv, float strength, float darkness, float aspect, float t)
{
    float vis = smoothstep(0.004, 0.032, max(lin.r, max(lin.g, lin.b)));
    if (vis <= 0.001) {
        return lin;
    }

    float2 wp = uv * float2(aspect, 1.0);
    float f1 = fbm3(wp * 3.6 + float2(t * 0.016, t * 0.005));
    float f2 = fbm3(wp * 7.2 + float2(-t * 0.010, t * 0.012) + float2(4.3, 9.1));
    float mist = saturate((f1 * 0.65 + f2 * 0.35 - 0.30) * 1.75);

    // Subtle cool-silver Victorian mist outdoors; warm dusty cavern haze indoors.
    float3 amb_lin = srgb_to_linear(ambient.rgb);
    float3 fog_col = lerp(
        lerp(float3(0.28, 0.32, 0.38), amb_lin * 0.55 + float3(0.06, 0.07, 0.09), 0.5),
        float3(0.16, 0.14, 0.12),
        darkness);

    // Gently lower fog intensity in bright midday sun; richer in dusk/night/dungeons.
    float base_amt = mist * lerp(0.045, 0.085, darkness) * strength * vis;
    lin = lerp(lin, fog_col, saturate(base_amt));

    // Volumetric gaslight/torch haze & sparse floating dust motes near active point lights.
    int count = (int)(params2.y + 0.5);
    float3 light_haze = float3(0.0, 0.0, 0.0);
    [loop]
    for (int i = 0; i < count; i++) {
        float2 center = light_pos[i].xy;
        float2 radius = max(light_pos[i].zw, float2(0.03, 0.03));
        float2 rel = (uv - center) / (radius * 1.35);
        float d2 = dot(rel, rel);
        if (d2 < 1.0) {
            float att = (1.0 - d2);
            att = att * att;
            float3 lc = srgb_to_linear(light_col[i].rgb);
            light_haze += lc * att;
        }
    }

    float haze_luma = dot(light_haze, float3(0.2126, 0.7152, 0.0722));
    if (haze_luma > 0.002) {
        // Warm swirling mist illuminated by street lamps / braziers.
        lin += light_haze * (0.045 + 0.095 * mist) * strength * vis;

        // Delicate drifting dust motes catching lamp/fire light.
        float2 dp = wp * 42.0 + float2(t * 0.22, -t * 0.14);
        float2 cell = floor(dp);
        float2 f = frac(dp);
        float rnd = hash21(cell);
        if (rnd > 0.86) {
            float2 mpos = float2(
                0.25 + 0.5 * sin(t * 0.9 + rnd * 41.0) * 0.5 + 0.25,
                0.25 + 0.5 * cos(t * 0.7 + rnd * 29.0) * 0.5 + 0.25);
            float dist = length(f - mpos);
            float sparkle = smoothstep(0.14, 0.02, dist) * (0.55 + 0.45 * sin(t * 2.5 + rnd * 53.0));
            lin += light_haze * (sparkle * 0.22 * strength * vis);
        }
    }

    return lin;
}

PSOutput main(PSInput input)
{
    PSOutput output;

    float2 du = float2(ddx(input.v_uv).x, 0.0);
    float2 dv = float2(0.0, ddy(input.v_uv).y);
    float aspect = max(params2.z, 0.5);
    float t = params2.w;

    // Animated water mask & ripple UV offset (water tiles only; masked off bridges/characters).
    float water_fx = params3.x;
    float water_mask = 0.0;
    float water_core = 0.0;
    float water_caustic = 0.0;
    float2 water_grad = float2(0.0, 0.0);
    float2 sample_uv = input.v_uv;
    if (water_fx > 0.001) {
        water_mask = sample_water_mask(input.v_uv, water_core);
        if (water_mask > 0.005) {
            float2 ripple_uv;
            eval_water_waves(input.v_uv, aspect, t, ripple_uv, water_caustic, water_grad);
            sample_uv = clamp(input.v_uv + ripple_uv * (water_core * water_fx), float2(0.0, 0.0), float2(1.0, 1.0));
        }
    }

    // Choose between RGSS downsampling (when WorldHD source > output resolution)
    // and FSR 1 EASU directional upscaling (when stretching 1x world or 2x -> 4K).
    float texels_per_pixel = abs(du.x) * source_size.x;
    float3 color;
    if (texels_per_pixel > 1.05) {
        color = sample_supersampled(sample_uv, du, dv);
        if (params.x > 0.0) {
            float3 b = sample_supersampled(sample_uv - dv, du, dv);
            float3 d = sample_supersampled(sample_uv - du, du, dv);
            float3 f = sample_supersampled(sample_uv + du, du, dv);
            float3 h = sample_supersampled(sample_uv + dv, du, dv);
            color = saturate(rcas(b, d, color, f, h, params.x * 0.75));
        }
    } else {
        color = resample_easu(sample_uv);
        if (params.x > 0.0) {
            float3 b = resample_easu(sample_uv - dv);
            float3 d = resample_easu(sample_uv - du);
            float3 f = resample_easu(sample_uv + du);
            float3 h = resample_easu(sample_uv + dv);
            color = saturate(rcas(b, d, color, f, h, params.x));
        }
    }

    // 3. Linear-space 2.5D relief lighting, animated water shimmer, grading, fog & bloom.
    float3 lin = srgb_to_linear(color);
    float outdoor_luma = dot(srgb_to_linear(ambient.rgb), float3(0.2126, 0.7152, 0.0722));
    float darkness = saturate(1.0 - outdoor_luma * 0.9);

    if (params2.x > 0.0) {
        // Attenuate stone relief on flat water so water stays glossy and fluid.
        float relief_w = params2.x * (1.0 - water_mask * 0.75);
        if (relief_w > 0.001) {
            lin = apply_relief_lighting(lin, sample_uv, relief_w, darkness);
        }
    }

    if (water_mask > 0.005 && water_fx > 0.001) {
        float vis_w = smoothstep(0.004, 0.03, max(lin.r, max(lin.g, lin.b)));
        // On shoreline/canal edge tiles, keep water shimmer focused on actual water hues
        // (lower red relative to green/blue) so dry dirt/cobble transition borders stay crisp.
        float water_chroma = smoothstep(-0.02, 0.04, max(lin.g, lin.b) - lin.r * 0.88);
        float w_amt = water_mask * water_fx * vis_w * lerp(water_chroma, 1.0, water_core);
        float3 amb_lin = srgb_to_linear(ambient.rgb);

        // Zero-mean wave shading + crisp animated caustic web (never creates a flat tile box).
        float3 Nw = normalize(float3(water_grad * 0.55, 1.0));
        float3 L_sky = normalize(float3(-0.4, -0.5, 0.85));
        float sky_glint = pow(max(dot(Nw, normalize(L_sky + float3(0.0, 0.0, 1.0))), 0.0), 32.0);
        float wave_shade = clamp(water_grad.x * 0.07 + water_grad.y * 0.09, -0.10, 0.12);
        lin *= (1.0 + wave_shade * w_amt);

        float crisp_caustic = smoothstep(0.18, 0.85, water_caustic);
        float3 shimmer = (amb_lin * 0.55 + float3(0.05, 0.10, 0.12)) * (crisp_caustic * 0.16 + sky_glint * 0.14);

        // Reflect nearby warm torches / street lamps across the ripples.
        int count = (int)(params2.y + 0.5);
        [loop]
        for (int i = 0; i < count; i++) {
            float2 center = light_pos[i].xy;
            float2 radius = max(light_pos[i].zw, float2(0.02, 0.02));
            float2 rel = (input.v_uv - center) / (radius * 1.4);
            float d2 = dot(rel, rel);
            if (d2 < 1.0) {
                float att = (1.0 - d2);
                att = att * att;
                float2 ds = (center - input.v_uv);
                ds.x *= aspect;
                float3 Lw = normalize(float3(ds, 0.12));
                float sp = pow(max(dot(Nw, normalize(Lw + float3(0.0, 0.0, 1.0))), 0.0), 28.0);
                shimmer += srgb_to_linear(light_col[i].rgb) * (sp * 0.42 + crisp_caustic * 0.22) * att;
            }
        }
        lin += shimmer * w_amt;
    }

    if (params.z > 0.0) {
        lin = apply_steampunk_grade(lin, params.z, darkness);
    }

    if (params3.y > 0.001) {
        lin = apply_victorian_fog(lin, input.v_uv, params3.y, darkness, aspect, t);
    }

    if (params.y > 0.0) {
        float3 b_tight = u_bloom_tight.Sample(u_bloom_tight_sampler, sample_uv).rgb;
        float3 b_wide  = u_bloom_wide.Sample(u_bloom_wide_sampler, sample_uv).rgb;
        float3 bloom = (b_tight * 0.58 + b_wide * 0.42) * (0.65 * params.y);
        lin += bloom;
    }

    lin = soft_shoulder(lin);

    if (params.w > 0.0) {
        float zoom = max(params3.z, 1.0);
        float2 screen_uv = (input.v_uv - 0.5) * zoom + 0.5;
        float2 centered = screen_uv * 2.0 - 1.0;
        centered.x *= 0.85;
        float r2 = dot(centered, centered);
        float vig = 1.0 - smoothstep(0.45, 1.55, r2) * (0.28 * params.w);
        lin *= vig;
    }

    // 4. Linear -> sRGB + debanding dither.
    color = linear_to_srgb(lin);
    if (params.y > 0.0 || params.z > 0.0 || params2.x > 0.0 || params3.x > 0.0 || params3.y > 0.0) {
        color += triangular_dither(input.v_pos.xy);
    }

    output.o_color = float4(saturate(color), 1.0) * input.v_color;
    return output;
}
