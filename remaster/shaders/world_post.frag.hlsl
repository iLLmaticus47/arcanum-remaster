// Arcanum Remaster - World upscale & atmospheric post-processing shader.
//
// Runs on the world layer only (the interface layer uses upscale.frag.hlsl so
// menus, HUD and text remain completely untouched).
//
// Pipeline:
//   1. Edge-aware Lanczos-2 (4x4) anti-ringing resampling with subtle diagonal
//      edge smoothing for cleaner 2D isometric silhouettes at high resolutions.
//   2. AMD FSR 1 RCAS contrast-adaptive sharpening (MIT license).
//   3. Linear-space dual-octave bloom composite (tight core + wide atmospheric halo)
//      with soft highlight shoulder so spells and fire keep rich color.
//   4. Subtle steampunk color grading: shadow-preserving S-curve micro-contrast,
//      smart vibrance, and delicate cool-shadow / warm-gaslight split toning.
//   5. Optional soft optical vignette on the world viewport.
//   6. Triangular-PDF interleaved gradient noise dithering to eliminate 8-bit
//      banding in dark dungeons, night skies and smooth light halos.
//
// Compile: remaster/shaders/build-shaders.ps1 (dxc, DXIL for Direct3D 12).

cbuffer WorldPostContext : register(b0, space3) {
    float4 source_size; // xy = world texture size in texels, zw = 1 / world size
    float4 params;      // x = sharpen (0..1), y = bloom (0..1), z = atmosphere (0..1), w = vignette (0..1)
    float4 ambient;     // rgb = outdoor ambient color (0..1), a = time_sec
};

Texture2D u_texture : register(t0, space2);
SamplerState u_sampler : register(s0, space2);

Texture2D u_bloom_tight : register(t1, space2);
SamplerState u_bloom_tight_sampler : register(s1, space2);

Texture2D u_bloom_wide : register(t2, space2);
SamplerState u_bloom_wide_sampler : register(s2, space2);

struct PSInput {
    float4 v_color : TEXCOORD0;
    float2 v_uv : TEXCOORD1;
    float4 v_pos : SV_Position;
};

struct PSOutput {
    float4 o_color : SV_Target;
};

static const float PI = 3.14159265f;
static const float RCAS_LIMIT = 0.1875f;

float lanczos2(float x)
{
    x = abs(x);
    if (x < 1e-5) {
        return 1.0;
    }
    if (x >= 2.0) {
        return 0.0;
    }
    float px = PI * x;
    return 2.0 * sin(px) * sin(px * 0.5) / (px * px);
}

float luma_srgb(float3 c)
{
    return dot(c, float3(0.299, 0.587, 0.114));
}

float3 resample(float2 uv)
{
    int2 size = int2(source_size.xy);
    float2 pos = uv * source_size.xy - 0.5;
    float2 base = floor(pos);
    float2 f = pos - base;

    float3 sum = float3(0.0, 0.0, 0.0);
    float wsum = 0.0;
    float3 lo = float3(1.0, 1.0, 1.0);
    float3 hi = float3(0.0, 0.0, 0.0);

    // Also capture the 2x2 neighbourhood for subtle diagonal edge smoothing.
    float3 t00 = float3(0.0, 0.0, 0.0);
    float3 t10 = float3(0.0, 0.0, 0.0);
    float3 t01 = float3(0.0, 0.0, 0.0);
    float3 t11 = float3(0.0, 0.0, 0.0);

    [unroll]
    for (int j = -1; j <= 2; j++) {
        float wy = lanczos2((float)j - f.y);

        [unroll]
        for (int i = -1; i <= 2; i++) {
            int2 c = clamp(int2(base) + int2(i, j), int2(0, 0), size - 1);
            float3 t = u_texture.Load(int3(c, 0)).rgb;
            float w = lanczos2((float)i - f.x) * wy;

            sum += t * w;
            wsum += w;

            if (i >= 0 && i <= 1 && j >= 0 && j <= 1) {
                lo = min(lo, t);
                hi = max(hi, t);
                if (i == 0 && j == 0) t00 = t;
                else if (i == 1 && j == 0) t10 = t;
                else if (i == 0 && j == 1) t01 = t;
                else t11 = t;
            }
        }
    }

    float3 lanc = clamp(sum / wsum, lo, hi);

    // Subtle directional diagonal smoothing (reduces 2D isometric jaggies without
    // blurring fine textures): only engages when one diagonal clearly dominates.
    float d_main = abs(luma_srgb(t00) - luma_srgb(t11));
    float d_anti = abs(luma_srgb(t10) - luma_srgb(t01));
    float diag_diff = abs(d_main - d_anti);
    float diag_weight = saturate((diag_diff - 0.14) * 2.5) * 0.28;

    if (diag_weight > 0.001) {
        float3 diag_color;
        if (d_main < d_anti) {
            // Smooth along t00-t11 diagonal.
            float s = saturate(0.5 * (f.x + f.y));
            diag_color = lerp(t00, t11, s);
        } else {
            // Smooth along t10-t01 diagonal.
            float s = saturate(0.5 * ((1.0 - f.x) + f.y));
            diag_color = lerp(t10, t01, s);
        }
        lanc = lerp(lanc, clamp(diag_color, lo, hi), diag_weight);
    }

    return lanc;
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

// Subtle filmic S-curve that deepens flat mid-shadows while protecting very dark
// dungeon detail and keeping bright highlights roll-off smooth.
float3 apply_steampunk_grade(float3 lin, float strength, float darkness)
{
    // 1. Shadow-protecting contrast curve in linear space.
    float luma = dot(lin, float3(0.2126, 0.7152, 0.0722));
    // Gentle toe deepening (only above deep blacks so dark caves stay readable).
    float shadow_protect = smoothstep(0.008, 0.09, luma);
    float3 contrasted = pow(max(lin, 1e-5), lerp(1.0, 1.075, strength * shadow_protect));
    // Slight midtone/highlight lift to compensate so overall exposure feels brighter and richer.
    contrasted *= lerp(1.0, 1.07, strength);

    // 2. Smart vibrance: lift muted stone/wood/brass/foliage without oversaturating bright spells.
    float c_luma = dot(contrasted, float3(0.2126, 0.7152, 0.0722));
    float max_c = max(contrasted.r, max(contrasted.g, contrasted.b));
    float min_c = min(contrasted.r, min(contrasted.g, contrasted.b));
    float sat = (max_c - min_c) / (max_c + 1e-4);
    float vib = (1.0 - sat) * 0.22 * strength;
    contrasted = lerp(float3(c_luma, c_luma, c_luma), contrasted, 1.0 + vib);

    // 3. Delicate Victorian steampunk split-tone:
    //    barely-perceptible cool slate in deep shadows + warm gaslight amber in highlights.
    float shadow_w = (1.0 - smoothstep(0.02, 0.35, c_luma)) * lerp(0.55, 1.0, darkness);
    float high_w = smoothstep(0.25, 0.90, c_luma);
    float3 cool_shadow = float3(0.95, 0.98, 1.05);
    float3 warm_high = float3(1.035, 1.01, 0.965);
    float3 tint = lerp(float3(1.0, 1.0, 1.0), cool_shadow, shadow_w * 0.45 * strength);
    tint *= lerp(float3(1.0, 1.0, 1.0), warm_high, high_w * 0.55 * strength);
    contrasted *= tint;

    return max(contrasted, 0.0);
}

// Soft shoulder tonemap that leaves normal SDR range untouched and smoothly
// compresses bright bloomed highlights (> 0.85) without desaturating them.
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

// Interleaved gradient noise (Jimenez 2014) -> triangular PDF dither for debanding.
float triangular_dither(float2 screen_pos)
{
    float n1 = frac(52.9829189 * frac(dot(screen_pos, float2(0.06711056, 0.00583715))));
    float n2 = frac(52.9829189 * frac(dot(screen_pos + float2(5.588238, 13.72941), float2(0.06711056, 0.00583715))));
    return (n1 + n2 - 1.0) / 255.0;
}

PSOutput main(PSInput input)
{
    PSOutput output;

    float2 du = float2(ddx(input.v_uv).x, 0.0);
    float2 dv = float2(0.0, ddy(input.v_uv).y);

    // 1. Edge-aware Lanczos-2 upscaling.
    float3 color = resample(input.v_uv);

    // 2. RCAS contrast-adaptive sharpening.
    if (params.x > 0.0) {
        float3 b = resample(input.v_uv - dv);
        float3 d = resample(input.v_uv - du);
        float3 f = resample(input.v_uv + du);
        float3 h = resample(input.v_uv + dv);
        color = saturate(rcas(b, d, color, f, h, params.x));
    }

    // 3. Linear-space post-processing (bloom + atmosphere + vignette).
    float3 lin = srgb_to_linear(color);
    float outdoor_luma = dot(srgb_to_linear(ambient.rgb), float3(0.2126, 0.7152, 0.0722));
    float darkness = saturate(1.0 - outdoor_luma * 0.9);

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

    // 4. Gentle optical vignette (only on the world viewport; UI sits on top).
    if (params.w > 0.0) {
        float2 centered = input.v_uv * 2.0 - 1.0;
        // Slightly wider horizontally for 16:9 feel.
        centered.x *= 0.85;
        float r2 = dot(centered, centered);
        float vig = 1.0 - smoothstep(0.45, 1.55, r2) * (0.28 * params.w);
        lin *= vig;
    }

    // 5. Linear -> sRGB + debanding dither.
    color = linear_to_srgb(lin);
    if (params.y > 0.0 || params.z > 0.0) {
        color += triangular_dither(input.v_pos.xy);
    }

    output.o_color = float4(saturate(color), 1.0) * input.v_color;
    return output;
}
