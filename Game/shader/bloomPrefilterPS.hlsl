// bloomPrefilterPS.hlsl (bloom, 2026-11-25. post/BloomPass.cpp)
// First step of the bloom: reads the glow buffer (system/GlowTarget; same size and sample count as the scene) and writes a half-size image.
// Each output pixel is the average of the 2x2 source pixels it covers and of every MSAA sample of them (this replaces a separate resolve).
// Exactly one of t1 / t2 is bound: t1 = multisampled glow buffer, t2 = single-sample glow buffer.
Texture2DMS<float4> g_GlowMs : register(t1);
Texture2D<float4> g_Glow : register(t2);

cbuffer BloomPrefilter : register(b0)
{
	float4 g_src;	// x = source width, y = source height, z = sample count, w = 1 when multisampled
	float4 g_unused;
}

struct PSIn {
	float4 pos : SV_POSITION;
	float2 uv  : TEXCOORD0;
};

float4 main(PSIn i) : SV_Target
{
	int2 maxPixel = int2(g_src.xy) - 1;
	int2 base = int2(i.pos.xy) * 2;
	float3 sum = 0.0;
	int samples = max((int)(g_src.z + 0.5), 1);
	[unroll] for (int y = 0; y < 2; ++y)
	{
		[unroll] for (int x = 0; x < 2; ++x)
		{
			int2 p = min(base + int2(x, y), maxPixel);
			if (g_src.w > 0.5)
			{
				[loop] for (int s = 0; s < samples; ++s)
				{
					sum += g_GlowMs.Load(p, s).rgb;
				}
			}
			else
			{
				sum += g_Glow.Load(int3(p, 0)).rgb;
			}
		}
	}
	float count = (g_src.w > 0.5) ? 4.0 * samples : 4.0;
	return float4(sum / count, 1.0);
}
