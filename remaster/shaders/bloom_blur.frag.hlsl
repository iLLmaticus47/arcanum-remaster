// Arcanum Remaster - Separable 9-tap Gaussian bloom blur (5 bilinear taps).
//
// Used for both horizontal and vertical passes at quarter and eighth world
// resolution to build a smooth, banding-free dual-octave bloom pyramid.
//
// Compile: remaster/shaders/build-shaders.ps1 (dxc, DXIL for Direct3D 12).

cbuffer BloomBlurContext : register(b0, space3) {
    float4 direction; // xy = step in UV space per tap, zw = unused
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

PSOutput main(PSInput input)
{
    PSOutput output;

    float2 step1 = direction.xy * 1.38461538;
    float2 step2 = direction.xy * 3.23076923;

    float3 sum = u_texture.Sample(u_sampler, input.v_uv).rgb * 0.22702703;
    sum += u_texture.Sample(u_sampler, input.v_uv + step1).rgb * 0.31621622;
    sum += u_texture.Sample(u_sampler, input.v_uv - step1).rgb * 0.31621622;
    sum += u_texture.Sample(u_sampler, input.v_uv + step2).rgb * 0.07027027;
    sum += u_texture.Sample(u_sampler, input.v_uv - step2).rgb * 0.07027027;

    output.o_color = float4(sum, 1.0);
    return output;
}
