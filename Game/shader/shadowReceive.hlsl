// shadowReceive.hlsl
// Shadow lookup for the shadow-receiving variants of the floor shaders (floorGrassShadowPS.hlsl, arenaLightingShadowPS.hlsl).
// Included only when RECEIVE_SHADOW is defined, so the normal floor shaders compile to the same bytecode as before.
// Bound only while the floor pass draws with shadows on (system/ShadowMap::BindReceiver): b12, t3, s1 (no other shader uses them).
//
// The shadow map holds only depth (R32_TYPELESS, read as R32_FLOAT). It is read with a comparison sampler (SampleCmpLevelZero):
// the sampler compares the receiver's depth with the stored caster depth (LESS_EQUAL: lit when the receiver is not behind the caster)
// and, with linear filtering, the hardware blends the 4 nearest comparison results (2x2 PCF). Outside the map the border colour 1.0
// makes the comparison pass (lit).

cbuffer ShadowBuffer : register(b12)
{
	matrix ShadowViewProj;		// light view * orthographic projection (transposed on the CPU like the Renderer's matrices)
	float4 ShadowParams;		// x: 1 / map size, y: strength (0..1, how much of the directional light is removed), z: taps (0 = 1, 1 = 3x3), w: normal offset (m)
	float4 ShadowParams2;		// x: unused (0), y: debug colour on (0 / 1)
	float4 ShadowDebugColor;	// rgb: colour of the shadowed part when the debug colour is on (tests count these pixels)
};

Texture2D<float> ShadowMapTex : register(t3);
SamplerComparisonState ShadowCmpSampler : register(s1);

// 1 = fully lit, 0 = fully in shadow.
float ShadowVisibility(float3 worldPos, float3 n)
{
	float3 p = worldPos + n * ShadowParams.w;
	float4 lp = mul(float4(p, 1.0f), ShadowViewProj);
	float3 ndc = lp.xyz / lp.w;
	float2 uv = float2(ndc.x * 0.5f + 0.5f, -ndc.y * 0.5f + 0.5f);	// Y is flipped (texture v grows downwards)
	float z = ndc.z;
	if (z >= 1.0f)
	{
		return 1.0f;
	}
	if (ShadowParams.z > 0.5f)
	{
		float sum = 0.0f;
		[unroll]
		for (int y = -1; y <= 1; y++)
		{
			[unroll]
			for (int x = -1; x <= 1; x++)
			{
				sum += ShadowMapTex.SampleCmpLevelZero(ShadowCmpSampler, uv + float2(x, y) * ShadowParams.x, z);
			}
		}
		return sum * (1.0f / 9.0f);
	}
	return ShadowMapTex.SampleCmpLevelZero(ShadowCmpSampler, uv, z);
}
