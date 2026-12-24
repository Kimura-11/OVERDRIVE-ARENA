// bloomDownPS.hlsl (bloom, 2026-11-25. post/BloomPass.cpp)
// Halves the image (one step of the down chain). Dual-filter style: the centre (weight 4) and the four diagonal corners
// away (one source texel = half an output texel; weight 1 each, each bilinear tap already averages 2x2 texels), divided by 8. t0 = the previous (larger) level, s0 = linear clamp.
Texture2D g_Src : register(t0);
SamplerState g_Linear : register(s0);

cbuffer BloomDown : register(b0)
{
	float4 g_texel;	// xy = 1 / source size
	float4 g_unused;
}

struct PSIn {
	float4 pos : SV_POSITION;
	float2 uv  : TEXCOORD0;
};

float4 main(PSIn i) : SV_Target
{
	float2 h = g_texel.xy;
	float3 c = g_Src.SampleLevel(g_Linear, i.uv, 0).rgb * 4.0;
	c += g_Src.SampleLevel(g_Linear, i.uv + float2(-h.x, -h.y), 0).rgb;
	c += g_Src.SampleLevel(g_Linear, i.uv + float2( h.x, -h.y), 0).rgb;
	c += g_Src.SampleLevel(g_Linear, i.uv + float2(-h.x,  h.y), 0).rgb;
	c += g_Src.SampleLevel(g_Linear, i.uv + float2( h.x,  h.y), 0).rgb;
	return float4(c * 0.125, 1.0);
}
