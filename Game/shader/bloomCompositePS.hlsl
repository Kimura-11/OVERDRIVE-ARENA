// bloomCompositePS.hlsl (bloom, 2026-11-25. post/BloomPass.cpp)
// Last step: scene colour (t0) + blurred glow (t1, half size, enlarged with 4 bilinear taps) x intensity, clamped to 1 (the scene is
// R8G8B8A8_UNORM, gamma space; the add is done in the same space as the rest of the scene's additive blending). Alpha = the scene's alpha.
// Mode (Debug view, ShowGlowBuffer / SET_RENDER bloom_view=1): 1 = show only the glow buffer (t2 = half-size average of it), to see what glows.
Texture2D g_Scene : register(t0);
Texture2D g_Bloom : register(t1);
Texture2D g_GlowHalf : register(t2);
SamplerState g_Linear : register(s0);

cbuffer BloomComposite : register(b0)
{
	float4 g_params;	// x = intensity, y = mode (0 = normal, 1 = glow buffer only), zw = 1 / bloom size
	float4 g_unused;
}

struct PSIn {
	float4 pos : SV_POSITION;
	float2 uv  : TEXCOORD0;
};

float4 main(PSIn i) : SV_Target
{
	float4 scene = g_Scene.SampleLevel(g_Linear, i.uv, 0);
	if (g_params.y > 0.5)
	{
		return float4(saturate(g_GlowHalf.SampleLevel(g_Linear, i.uv, 0).rgb), scene.a);
	}
	// Enlarge the half-size bloom with 4 bilinear taps half a bloom texel away diagonally (each tap averages 2x2 texels, so together they
	// approximate the 3x3 tent [1 2 1] x [1 2 1] / 16 with 4 reads instead of 9. 2026-11-25, option 1 of the cost reduction).
	float2 d = g_params.zw * 0.5;
	float3 b = g_Bloom.SampleLevel(g_Linear, i.uv + float2(-d.x, -d.y), 0).rgb + g_Bloom.SampleLevel(g_Linear, i.uv + float2(d.x, -d.y), 0).rgb
		+ g_Bloom.SampleLevel(g_Linear, i.uv + float2(-d.x, d.y), 0).rgb + g_Bloom.SampleLevel(g_Linear, i.uv + float2(d.x, d.y), 0).rgb;
	b *= 0.25;
	return float4(saturate(scene.rgb + b * g_params.x), scene.a);
}
