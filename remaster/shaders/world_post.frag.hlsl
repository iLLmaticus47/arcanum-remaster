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

PSOutput main(PSInput input)
{
    PSOutput output;

    float2 du = float2(ddx(input.v_uv).x, 0.0);
    float2 dv = float2(0.0, ddy(input.v_uv).y);

    // Choose between RGSS downsampling (when WorldHD source > output resolution)
    // and FSR 1 EASU directional upscaling (when stretching 1x world or 2x -> 4K).
    float texels_per_pixel = abs(du.x) * source_size.x;
    float3 color;
    if (texels_per_pixel > 1.05) {
        color = sample_supersampled(input.v_uv, du, dv);
        if (params.x > 0.0) {
            float3 b = sample_supersampled(input.v_uv - dv, du, dv);
            float3 d = sample_supersampled(input.v_uv - du, du, dv);
            float3 f = sample_supersampled(input.v_uv + du, du, dv);
            float3 h = sample_supersampled(input.v_uv + dv, du, dv);
            color = saturate(rcas(b, d, color, f, h, params.x * 0.75));
        }
    } else {
        color = resample_easu(input.v_uv);
        if (params.x > 0.0) {
            float3 b = resample_easu(input.v_uv - dv);
            float3 d = resample_easu(input.v_uv - du);
            float3 f = resample_easu(input.v_uv + du);
            float3 h = resample_easu(input.v_uv + dv);
            color = saturate(rcas(b, d, color, f, h, params.x));
        }
    }

    // 3. Linear-space 2.5D relief lighting, bloom, grading & vignette.
    float3 lin = srgb_to_linear(color);
    float outdoor_luma = dot(srgb_to_linear(ambient.rgb), float3(0.2126, 0.7152, 0.0722));
    float darkness = saturate(1.0 - outdoor_luma * 0.9);

    if (params2.x > 0.0) {
        lin = apply_relief_lighting(lin, input.v_uv, params2.x, darkness);
    }

    if (params.z > 0.0) {
        lin = apply_steampunk_grade(lin, params.z, darkness);
    }

    if (params.y > 0.0) {
        float3 b_tight = u_bloom_tight.Sample(u_bloom_tight_sampler, input.v_uv).rgb;
        float3 b_wide  = u_bloom_wide.Sample(u_bloom_wide_sampler, input.v_uv).rgb;
        float3 bloom = (b_tight * 0.58 + b_wide * 0.42) * (0.65 * params.y);
        lin += bloom;
    }

    lin = soft_shoulder(lin);

    if (params.w > 0.0) {
        float2 centered = input.v_uv * 2.0 - 1.0;
        centered.x *= 0.85;
        float r2 = dot(centered, centered);
        float vig = 1.0 - smoothstep(0.45, 1.55, r2) * (0.28 * params.w);
        lin *= vig;
    }

    // 4. Linear -> sRGB + debanding dither.
    color = linear_to_srgb(lin);
    if (params.y > 0.0 || params.z > 0.0 || params2.x > 0.0) {
        color += triangular_dither(input.v_pos.xy);
    }

    output.o_color = float4(saturate(color), 1.0) * input.v_color;
    return output;
}
