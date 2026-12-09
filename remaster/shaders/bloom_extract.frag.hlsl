// Arcanum Remaster - World bloom extraction & light-aware glow pass.
//
// Downsamples the world texture to half resolution using a Karis-weighted
// 4-tap box filter (prevents 1-pixel firefly shimmering on pixel art), extracts
// emissive/bright highlights in linear space, and uses the engine's active
// point light list to enhance real light sources (gas lamps, torches, fires,
// spells, follower lanterns) without washing out sunlit stone or bright walls.
//
// Compile: remaster/shaders/build-shaders.ps1 (dxc, DXIL for Direct3D 12).

#define MAX_WORLD_LIGHTS 32

cbuffer BloomExtractContext : register(b0, space3) {
    float4 texel_size;                  // xy = 1 / world_size, z = light_count, w = time_sec
    float4 ambient;                     // rgb = outdoor ambient (0..1), a = bloom strength (0..1)
    float4 light_pos[MAX_WORLD_LIGHTS]; // xy = center uv, zw = radius uv
    float4 light_col[MAX_WORLD_LIGHTS]; // rgb = light color (0..1), a = flicker flag (0 or 1)
};

Texture2D u_texture : register(t0, space2);
SamplerState u_sampler : register(s0, space2);

struct PSInput {
    float4 v_color : TEXCOORD0;
    float2 v_uv : TEXCOORD1;
};

struct PSOutput {
    float4 o_color : SV_Target;
};

float3 srgb_to_linear(float3 c)
{
    return pow(max(c, 0.0), 2.2);
}

float luminance(float3 c)
{
    return dot(c, float3(0.2126, 0.7152, 0.0722));
}

// Karis-weighted 4-tap downsample in linear space to suppress single-pixel shimmer.
float3 downsample_karis(float2 uv)
{
    float2 d = texel_size.xy * 0.5;
    float3 c0 = srgb_to_linear(u_texture.Sample(u_sampler, uv + float2(-d.x, -d.y)).rgb);
    float3 c1 = srgb_to_linear(u_texture.Sample(u_sampler, uv + float2( d.x, -d.y)).rgb);
    float3 c2 = srgb_to_linear(u_texture.Sample(u_sampler, uv + float2(-d.x,  d.y)).rgb);
    float3 c3 = srgb_to_linear(u_texture.Sample(u_sampler, uv + float2( d.x,  d.y)).rgb);

    float w0 = 1.0 / (1.0 + luminance(c0));
    float w1 = 1.0 / (1.0 + luminance(c1));
    float w2 = 1.0 / (1.0 + luminance(c2));
    float w3 = 1.0 / (1.0 + luminance(c3));

    return (c0 * w0 + c1 * w1 + c2 * w2 + c3 * w3) / (w0 + w1 + w2 + w3);
}

// Soft-knee bright-pass curve.
float soft_threshold(float x, float threshold, float knee)
{
    float soft = clamp(x - threshold + knee, 0.0, 2.0 * knee);
    soft = (soft * soft) / (4.0 * knee + 1e-5);
    return max(soft, x - threshold);
}

PSOutput main(PSInput input)
{
    PSOutput output;

    float3 lin = downsample_karis(input.v_uv);
    float luma = luminance(lin);
    float max_c = max(lin.r, max(lin.g, lin.b));
    float min_c = min(lin.r, min(lin.g, lin.b));
    float sat = (max_c - min_c) / (max_c + 1e-4);

    // Outdoor brightness (0 at night/deep dungeon, ~1 at bright noon).
    float outdoor_luma = luminance(srgb_to_linear(ambient.rgb));
    float darkness = saturate(1.0 - outdoor_luma * 0.9);

    // 1. Evaluate active point lights from the engine (lamps, torches, spells).
    float3 light_influence = float3(0.0, 0.0, 0.0);
    float light_mask = 0.0;
    int count = (int)(texel_size.z + 0.5);
    float t = texel_size.w;

    [loop]
    for (int i = 0; i < count; i++) {
        float2 center = light_pos[i].xy;
        float2 radius = max(light_pos[i].zw, float2(0.015, 0.015));
        float2 delta = (input.v_uv - center) / radius;
        float dist2 = dot(delta, delta);

        if (dist2 < 1.25) {
            // Smooth quadratic falloff: warm core near center, soft tail outward.
            float falloff = saturate(1.0 - dist2 * 0.8);
            falloff = falloff * falloff;
            float core = exp(-dist2 * 4.5);

            float flick = 1.0;
            if (light_col[i].a > 0.5) {
                float phase = (float)i * 2.17 + center.x * 13.7;
                flick = 0.94 + 0.06 * sin(t * 7.5 + phase) * cos(t * 3.1 - phase * 0.6);
            }

            float3 lc = srgb_to_linear(light_col[i].rgb);
            light_influence += lc * (core * 0.55 + falloff * 0.25) * flick;
            light_mask += falloff;
        }
    }
    light_mask = saturate(light_mask);

    // 2. Image-based bright-pass:
    //    - Lower threshold for saturated emissive colors (fire, spells, lamps)
    //      and inside active point light areas.
    //    - Keep threshold higher on neutral bright pixels during daytime so
    //      daylight stone/parchment/walls stay clean and crisp.
    float base_thresh = lerp(0.56, 0.42, darkness);
    float emissive_bias = sat * 0.20 + light_mask * 0.24;
    float threshold = max(0.18, base_thresh - emissive_bias);

    // Use a blend of max channel and luminance so vivid colored spells bloom richly.
    float energy = lerp(luma, max_c, 0.45);
    float contrib = soft_threshold(energy, threshold, 0.22);
    float3 img_bloom = lin * (contrib / (energy + 1e-4));

    // Slightly enrich saturated/emissive bloom tint without exaggerating grays.
    img_bloom *= (1.0 + sat * 0.35);

    // 3. Subtle atmospheric scatter around active point lights, strongest at night/indoors.
    //    Mask by scene visibility (`luma > 0`) so pitch-black fog-of-war / unexplored
    //    void areas never receive artificial light bleed.
    float visible = smoothstep(0.003, 0.028, max_c);
    float scatter_scale = lerp(0.14, 0.38, darkness);
    float3 light_glow = light_influence * scatter_scale * visible * (0.20 + 0.80 * saturate(luma * 2.8));

    // Boost vibrant warm/arcane light cores (fire, lamps, spells) slightly for tighter glow.
    float3 result = (img_bloom * 1.15 + light_glow) * ambient.a;
    // Clamp extreme spikes so a single white pixel never explodes the blur pyramid.
    result = min(result, float3(2.5, 2.5, 2.5));

    output.o_color = float4(result, 1.0);
    return output;
}
