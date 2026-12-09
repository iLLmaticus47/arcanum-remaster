// Arcanum Remaster - Real-time GPU surface normal, micro-AO & specular mask pass.
//
// Derives a clean, multi-scale tangent-space normal map, screen-space cavity/AO
// factor, and specular sheen mask directly from the rendered world buffer so the
// main world shader can apply true 2.5D relief lighting and micro-specular glints
// from the engine's real point lights (torches, furnaces, gas lamps, spells) and
// isometric directional sun/moonlight.
//
// Output channels (RGBA8 UNORM):
//   R, G : tangent-space normal xy encoded in [0..1] (0.5 = flat)
//   B    : micro-AO cavity factor (1.0 = open/raised, lower = recessed seam/crevice)
//   A    : specular sheen mask (0..1)
//
// Compile: remaster/shaders/build-shaders.ps1 (dxc, DXIL for Direct3D 12).

cbuffer WorldNormalContext : register(b0, space3) {
    float4 source_size; // xy = world size in texels, zw = 1 / world size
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

float sample_luma(int2 coord, int2 size)
{
    int2 c = clamp(coord, int2(0, 0), size - 1);
    float3 rgb = u_texture.Load(int3(c, 0)).rgb;
    return dot(rgb, float3(0.299, 0.587, 0.114));
}

// Perceptual height compresses bright spikes slightly while lifting dark masonry detail.
float to_height(float luma)
{
    return pow(max(luma, 0.0), 0.78);
}

PSOutput main(PSInput input)
{
    PSOutput output;

    int2 size = int2(source_size.xy);
    int2 p = clamp(int2(input.v_uv * source_size.xy), int2(0, 0), size - 1);

    // 3x3 fine luminance grid (radius 1 texel).
    float l_tl = sample_luma(p + int2(-1, -1), size);
    float l_t  = sample_luma(p + int2( 0, -1), size);
    float l_tr = sample_luma(p + int2( 1, -1), size);
    float l_l  = sample_luma(p + int2(-1,  0), size);
    float l_c  = sample_luma(p,                size);
    float l_r  = sample_luma(p + int2( 1,  0), size);
    float l_bl = sample_luma(p + int2(-1,  1), size);
    float l_b  = sample_luma(p + int2( 0,  1), size);
    float l_br = sample_luma(p + int2( 1,  1), size);

    // Guard against truly pitch-black fog-of-war / unexplored void boundaries
    // (rgb == 0) while preserving 2.5D relief on dark dungeon stone & wood.
    float min_luma = min(min(min(l_tl, l_t), min(l_tr, l_l)),
                     min(min(l_c,  l_r), min(min(l_bl, l_b), l_br)));
    float fog_guard = smoothstep(0.001, 0.008, min_luma);

    // Fine height field (1 px).
    float h_tl = to_height(l_tl);
    float h_t  = to_height(l_t);
    float h_tr = to_height(l_tr);
    float h_l  = to_height(l_l);
    float h_c  = to_height(l_c);
    float h_r  = to_height(l_r);
    float h_bl = to_height(l_bl);
    float h_b  = to_height(l_b);
    float h_br = to_height(l_br);

    // Scharr 3x3 gradient (more rotationally accurate than Sobel, ideal for 2:1 iso walls).
    float gx1 = (3.0 * h_tr + 10.0 * h_r + 3.0 * h_br) - (3.0 * h_tl + 10.0 * h_l + 3.0 * h_bl);
    float gy1 = (3.0 * h_bl + 10.0 * h_b + 3.0 * h_br) - (3.0 * h_tl + 10.0 * h_t + 3.0 * h_tr);
    gx1 /= 16.0;
    gy1 /= 16.0;

    // Medium-scale structure (radius 2 texels) for boulders, wall corners, barrels.
    float l2_t  = sample_luma(p + int2( 0, -2), size);
    float l2_b  = sample_luma(p + int2( 0,  2), size);
    float l2_l  = sample_luma(p + int2(-2,  0), size);
    float l2_r  = sample_luma(p + int2( 2,  0), size);
    float l2_tl = sample_luma(p + int2(-2, -2), size);
    float l2_tr = sample_luma(p + int2( 2, -2), size);
    float l2_bl = sample_luma(p + int2(-2,  2), size);
    float l2_br = sample_luma(p + int2( 2,  2), size);

    float min_luma2 = min(min(l2_t, l2_b), min(l2_l, l2_r));
    float fog_guard2 = fog_guard * smoothstep(0.005, 0.025, min_luma2);

    float h2_t  = to_height(l2_t);
    float h2_b  = to_height(l2_b);
    float h2_l  = to_height(l2_l);
    float h2_r  = to_height(l2_r);
    float h2_tl = to_height(l2_tl);
    float h2_tr = to_height(l2_tr);
    float h2_bl = to_height(l2_bl);
    float h2_br = to_height(l2_br);

    float gx2 = (3.0 * h2_tr + 10.0 * h2_r + 3.0 * h2_br) - (3.0 * h2_tl + 10.0 * h2_l + 3.0 * h2_bl);
    float gy2 = (3.0 * h2_bl + 10.0 * h2_b + 3.0 * h2_br) - (3.0 * h2_tl + 10.0 * h2_t + 3.0 * h2_tr);
    gx2 /= 16.0;
    gy2 /= 16.0;

    // Combine fine and medium gradients with soft noise floor to prevent 8-bit grain sparkle.
    float2 g = float2(gx1, gy1) * 0.58 + float2(gx2, gy2) * 0.42;
    float g_mag = length(g);
    float noise_gate = smoothstep(0.012, 0.055, g_mag);
    g *= noise_gate * fog_guard2;

    // Soft-clamp extreme silhouette jumps so sprite outlines don't over-brighten.
    float bump_scale = 2.6;
    float2 n_xy = -g * bump_scale;
    float xy_len = length(n_xy);
    if (xy_len > 0.85) {
        n_xy *= 0.85 / xy_len;
    }

    // Multi-ring Micro-AO / cavity darkening:
    // Recessed pixels (lower than their neighborhood average: mortar seams, rock
    // crevices, floor joints, under objects) get lower AO.
    float avg1 = (h_tl + h_t + h_tr + h_l + h_r + h_bl + h_b + h_br) * 0.125;
    float avg2 = (h2_t + h2_b + h2_l + h2_r + h2_tl + h2_tr + h2_bl + h2_br) * 0.125;
    float h_env = avg1 * 0.55 + avg2 * 0.45;
    float recess = max(0.0, h_env - h_c);
    float ao = 1.0 - saturate(recess * 4.2) * fog_guard2;

    // Specular sheen estimate: raised/curved micro-edges with mid-to-high luminance
    // (stone rims, brass, metal barrels, armor, wet cobbles) catch subtle glints.
    float raised = saturate((h_c - h_env) * 3.5 + 0.35);
    float edge_ridge = smoothstep(0.03, 0.22, g_mag);
    float spec = saturate(raised * (0.30 + 0.70 * edge_ridge) * smoothstep(0.05, 0.45, l_c)) * fog_guard2;

    output.o_color = float4(n_xy * 0.5 + 0.5, ao, spec);
    return output;
}
