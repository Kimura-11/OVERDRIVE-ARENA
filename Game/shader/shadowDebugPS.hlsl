// shadowDebugPS.hlsl
// Debug view of the shadow map (Debug build only, system/ShadowMap::DrawDebugOverlay). Swapped in for ImGui's pixel shader around one
// ImGui image, the same way the name tags swap theirs (Hud2D). t0 is the shadow map (R32_FLOAT, depth seen from the sun, 0 = nearest to
// the sun). The depth is remapped with a contrast window and shown as grey (near = white, far / empty = black).
Texture2D<float> texture0 : register(t0);
SamplerState sampler0 : register(s0);

cbuffer ShadowDebugParams : register(b0)
{
	float g_low;		// depth shown as white
	float g_high;		// depth shown as black
	float2 g_padding;
}

struct PS_INPUT
{
	float4 pos : SV_POSITION;
	float4 col : COLOR0;
	float2 uv  : TEXCOORD0;
};

float4 main(PS_INPUT input) : SV_Target
{
	float d = texture0.Sample(sampler0, input.uv);
	float g = 1.0f - saturate((d - g_low) / max(g_high - g_low, 1e-5f));
	if (d >= 0.99999f)
	{
		g = 0.0f;
	}
	return float4(g, g, g, 1.0f) * input.col;
}
