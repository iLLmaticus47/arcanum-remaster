// Arcanum Remaster - "smooth" upscaling filter (fragment shader for the SDL GPU renderer).
//
// Lanczos-2 (4x4 taps) resampling with anti-ringing: the result is clamped to the
// range of the four nearest source texels, so edges get sharper than with
// bilinear filtering without halos. It only resamples the original pixels; it
// does not invent detail.
//
// Works on premultiplied colors (the interface layer is transparent black where
// empty), so it can be used for both layers.
//
// Compile: remaster/shaders/build-shaders.ps1 (dxc, DXIL for Direct3D 12).

cbuffer Context : register(b0, space3) {
    float4 source_size; // xy = texture size in texels
    float4 params;      // x = 1 to force opaque output (world layer)
};

Texture2D u_texture : register(t0, space2);
SamplerState u_sampler : register(s0, space2);

// SDL's GPU renderer builds its vertex shaders with SDL_shadercross, which
// names every varying TEXCOORDn by location: color is TEXCOORD0, uv TEXCOORD1.
struct PSInput {
    float4 v_color : TEXCOORD0;
    float2 v_uv : TEXCOORD1;
};

struct PSOutput {
    float4 o_color : SV_Target;
};

static const float PI = 3.14159265f;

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

PSOutput main(PSInput input)
{
    PSOutput output;

    int2 size = int2(source_size.xy);
    float2 pos = input.v_uv * source_size.xy - 0.5;
    float2 base = floor(pos);
    float2 f = pos - base;

    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    float wsum = 0.0;
    float4 lo = float4(1.0, 1.0, 1.0, 1.0);
    float4 hi = float4(0.0, 0.0, 0.0, 0.0);

    [unroll]
    for (int j = -1; j <= 2; j++) {
        float wy = lanczos2((float)j - f.y);

        [unroll]
        for (int i = -1; i <= 2; i++) {
            int2 c = clamp(int2(base) + int2(i, j), int2(0, 0), size - 1);
            float4 t = u_texture.Load(int3(c, 0));
            float w = lanczos2((float)i - f.x) * wy;

            sum += t * w;
            wsum += w;

            if (i >= 0 && i <= 1 && j >= 0 && j <= 1) {
                lo = min(lo, t);
                hi = max(hi, t);
            }
        }
    }

    float4 color = clamp(sum / wsum, lo, hi);

    if (params.x > 0.5) {
        color.a = 1.0;
    }

    output.o_color = color * input.v_color;
    return output;
}
