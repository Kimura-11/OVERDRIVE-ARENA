// bloomUpPS.hlsl (bloom, 2026-11-25. post/BloomPass.cpp)
// One step of the up chain: enlarges the smaller level t0 with a 3x3 tent filter and mixes it with the same-size level t1 of the down chain:
//   out = lerp(t1, tent(t0), radius). Radius 0 keeps only the sharp (small) glow, 1 keeps only the widest one. The mix keeps the total brightness.
Texture2D g_Lower : register(t0);
Texture2D g_Current : register(t1);
SamplerState g_Linear : register(s0);

cbuffer BloomUp : register(b0)
{
	float4 g_texel;	// xy = 1 / size of the smaller level (t0), z = radius (0..1)
	float4 g_unused;
}

struct PSIn {
	float4 pos : SV_POSITION;
	float2 uv  : TEXCOORD0;
};

float3 Tent(Texture2D t, float2 uv, float2 d)
{
	float3 c = t.SampleLevel(g_Linear, uv, 0).rgb * 4.0;
	c += (t.SampleLevel(g_Linear, uv + float2(-d.x, 0), 0).rgb + t.SampleLevel(g_Linear, uv + float2(d.x, 0), 0).rgb
		+ t.SampleLevel(g_Linear, uv + float2(0, -d.y), 0).rgb + t.SampleLevel(g_Linear, uv + float2(0, d.y), 0).rgb) * 2.0;
	c += t.SampleLevel(g_Linear, uv + float2(-d.x, -d.y), 0).rgb + t.SampleLevel(g_Linear, uv + float2(d.x, -d.y), 0).rgb
		+ t.SampleLevel(g_Linear, uv + float2(-d.x, d.y), 0).rgb + t.SampleLevel(g_Linear, uv + float2(d.x, d.y), 0).rgb;
	return c * (1.0 / 16.0);
}

float4 main(PSIn i) : SV_Target
{
	float3 lower = Tent(g_Lower, i.uv, g_texel.xy);
	float3 current = g_Current.SampleLevel(g_Linear, i.uv, 0).rgb;
	return float4(lerp(current, lower, g_texel.z), 1.0);
}
