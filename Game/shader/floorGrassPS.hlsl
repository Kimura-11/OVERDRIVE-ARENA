// Floor pixel shader: football-style grass (mowing stripes, fine noise, halfway line, centre circle).
//
// Used only by the opaque floor pass (Arena::Draw) together with arenaLightingVS.hlsl. The glass pass keeps
// arenaLightingPS.hlsl. Everything is computed from the world position (the floor triangles are huge and have no UVs),
// and the lighting is the same as arenaLightingPS.hlsl (hemisphere ambient + directional light + ceiling point lights).
//
// Pixels whose vertex flag (TexCoord.x, ArenaVertex::grass) is 0 (the goal net floor) are shaded exactly as before:
// vertex colour * lighting. If this shader cannot be loaded, Arena falls back to arenaLightingPS.hlsl.
//
// Anti-flicker: there is no MSAA and no texture, so every pattern is filtered by its footprint on the screen (fwidth).
// The stripes are box filtered (they fade to the mean colour when a stripe is thinner than a pixel), each noise octave
// fades out when its cell gets smaller than a pixel, and the lines are integrated over the pixel footprint.
#include "common.hlsl"
#ifdef RECEIVE_SHADOW
#include "shadowReceive.hlsl"
#endif

cbuffer ArenaLightBuffer : register(b7)
{
	float4 SkyColor;
	float4 GroundColor;
	float4 PointColor;
	float4 LightParams;		// x: point light radius, y: distance below the ceiling, z: directional light scale, w: wrap amount
	float4 FieldSize;		// x: width(X), y: height(Y), z: depth(Z), w: goal light Z position (absolute value)
	float4 GlassParams;
	float4 GlassColor;
	float4 GlassParams2;	// x: surfaces whose normal.y is above this are the floor (opaque pass)
};

cbuffer FloorGrassBuffer : register(b8)
{
	float4 GrassLight;		// rgb: light stripe base colour, w: line thickness (m)
	float4 GrassDark;		// rgb: dark stripe base colour, w: centre circle radius (m)
	float4 LineColorData;	// rgb: line base colour, w: lines enabled (0 or 1)
	float4 GrassParams;		// x: stripe width (m), y: noise strength, z: noise frequency (1 / grain size in m)
};

struct ARENA_PS_IN
{
	float4 Position		: SV_POSITION;
	float3 WorldPos		: TEXCOORD1;
	float3 WorldNormal	: TEXCOORD2;
	float4 Diffuse		: COLOR0;
	float2 TexCoord		: TEXCOORD0;
};

float3 PointLight(float3 lightPos, float3 pos, float3 n)
{
	float3 toLight = lightPos - pos;
	float dist = length(toLight);
	float3 l = toLight / max(dist, 0.0001f);

	float ndl = dot(n, l);
	float wrap = saturate((ndl + LightParams.w) / (1.0f + LightParams.w));

	float x = saturate(1.0f - (dist * dist) / (LightParams.x * LightParams.x));
	float att = x * x;

	return PointColor.rgb * (PointColor.w * wrap * att);
}

// Integer hash -> [0, 1). No sin(): the result is the same on every GPU and does not break down far from the origin.
float Hash2(int2 c)
{
	uint h = asuint(c.x) * 374761393u + asuint(c.y) * 668265263u;
	h = (h ^ (h >> 13)) * 1274126177u;
	h = h ^ (h >> 16);
	return (h & 0xFFFFFFu) * (1.0f / 16777216.0f);
}

// Value noise in [0, 1].
float ValueNoise(float2 p)
{
	float2 i = floor(p);
	float2 f = p - i;
	float2 u = f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f);
	int2 ci = (int2)i;
	float a = Hash2(ci);
	float b = Hash2(ci + int2(1, 0));
	float c = Hash2(ci + int2(0, 1));
	float d = Hash2(ci + int2(1, 1));
	return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

// Integral of a square wave (1 for the first half of each period, 0 for the second half; period 1).
float SquareWaveIntegral(float a)
{
	return floor(a) * 0.5f + min(frac(a), 0.5f);
}

// Square wave of period 2*bandWidth, centred so that the band around coordinate 0 is "1", box filtered over the footprint.
float StripeMask(float coord, float bandWidth, float footprint)
{
	float a = coord / (bandWidth * 2.0f) + 0.25f;	// the band [-bandWidth/2, +bandWidth/2) is the first half of a period
	float fa = max(footprint / (bandWidth * 2.0f), 1e-5f);
	return (SquareWaveIntegral(a + fa * 0.5f) - SquareWaveIntegral(a - fa * 0.5f)) / fa;
}

// Coverage of a line of the given thickness around the signed distance s = 0, over the pixel footprint fw (box filter).
float LineCoverage(float s, float thickness, float fw)
{
	fw = max(fw, 1e-5f);
	float halfW = thickness * 0.5f;
	float overlap = min(s + fw * 0.5f, halfW) - max(s - fw * 0.5f, -halfW);
	return saturate(overlap / fw);
}

float4 main(in ARENA_PS_IN In) : SV_Target
{
	float3 n = normalize(In.WorldNormal);

	// Same floor test as the opaque pass of arenaLightingPS.hlsl.
	clip((n.y > GlassParams2.x) ? 1.0f : -1.0f);

	// Everything that needs derivatives is evaluated before any branch.
	const float2 xz = In.WorldPos.xz;
	const float stripeWidth = max(GrassParams.x, 0.05f);
	const float footprintZ = fwidth(xz.y);
	const float stripe = StripeMask(xz.y, stripeWidth, footprintZ);

	const float2 np = xz * GrassParams.z;
	const float noiseFootprint = max(length(ddx(np)), length(ddy(np)));
	const float amp1 = 1.0f - smoothstep(0.25f, 1.0f, noiseFootprint);
	const float amp2 = 1.0f - smoothstep(0.25f, 1.0f, noiseFootprint * 2.7f);
	const float noise = (ValueNoise(np) - 0.5f) * amp1 * 0.65f
		+ (ValueNoise(np * 2.7f + float2(37.1f, 11.3f)) - 0.5f) * amp2 * 0.35f;

	const float centreDist = length(xz);
	const float thickness = GrassLight.w;
	const float halfwayLine = LineCoverage(xz.y, thickness, footprintZ);
	const float centreCircle = LineCoverage(centreDist - GrassDark.w, thickness, fwidth(centreDist));
	const float lineAmount = max(halfwayLine, centreCircle) * LineColorData.w;

	// 1. hemisphere ambient (same as arenaLightingPS.hlsl)
	float3 lit = lerp(GroundColor.rgb, SkyColor.rgb, n.y * 0.5f + 0.5f);

	// 2. the scene directional light
	float dl = saturate(-dot(Light.Direction.xyz, n));
#ifdef RECEIVE_SHADOW
	// Only the directional (sun) term is removed by the shadow; the hemisphere ambient and the 14 point lights are not.
	const float shadowRaw = 1.0f - ShadowVisibility(In.WorldPos, n);
	const float shadowAmount = shadowRaw * saturate(ShadowParams.y);
	dl *= 1.0f - shadowAmount;
#endif
	lit += Light.Diffuse.rgb * (dl * LightParams.z);

	// 3. ceiling floodlights: 3 x 4 grid under the ceiling
	float lightY = FieldSize.y - LightParams.y;
	[unroll]
	for (int i = 0; i < 3; i++)
	{
		[unroll]
		for (int j = 0; j < 4; j++)
		{
			float3 lp = float3((i - 1.0f) * FieldSize.x * 0.28f, lightY, (j - 1.5f) * FieldSize.z * 0.24f);
			lit += PointLight(lp, In.WorldPos, n);
		}
	}

	// 4. one light in front of each goal net
	lit += PointLight(float3(0.0f, FieldSize.y * 0.3f, FieldSize.w), In.WorldPos, n);
	lit += PointLight(float3(0.0f, FieldSize.y * 0.3f, -FieldSize.w), In.WorldPos, n);

	// Base colour: grass for flagged pixels, the vertex colour for everything else (the goal net floor).
	float3 vertexColor = In.Diffuse.rgb;
	float3 grass = lerp(GrassDark.rgb, GrassLight.rgb, stripe) * (1.0f + noise * 2.0f * GrassParams.y);
	grass = lerp(grass, LineColorData.rgb, lineAmount);
	float3 albedo = (In.TexCoord.x > 0.5f) ? grass : vertexColor;

	float3 baseColor = albedo * Material.Diffuse.rgb;

	float4 outColor;
	outColor.rgb = baseColor * lit + Material.Emission.rgb;
	outColor.a = In.Diffuse.a * Material.Diffuse.a;
#ifdef RECEIVE_SHADOW
	outColor.rgb = lerp(outColor.rgb, ShadowDebugColor.rgb, shadowRaw * ShadowParams2.y);	// debug colour (tests count these pixels)
#endif
	return outColor;
}
