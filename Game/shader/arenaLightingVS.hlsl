// Arena vertex shader (per-pixel lighting version).
// Passes world position / world normal to the pixel shader (arenaLightingPS.hlsl)
// so that point lights and hemisphere ambient can be evaluated per pixel
// (the arena faces are large triangles, so per-vertex lighting would look flat).
#include "common.hlsl"

struct ARENA_PS_IN
{
	float4 Position		: SV_POSITION;
	float3 WorldPos		: TEXCOORD1;
	float3 WorldNormal	: TEXCOORD2;
	float4 Diffuse		: COLOR0;
	float2 TexCoord		: TEXCOORD0;
};

ARENA_PS_IN main(in VS_IN In)
{
	ARENA_PS_IN Out;

	float4 worldPos = mul(In.Position, World);
	float4 viewPos = mul(worldPos, View);
	Out.Position = mul(viewPos, Projection);
	Out.WorldPos = worldPos.xyz;

	// The arena is drawn with an identity world matrix, so the upper 3x3 is enough for normals.
	Out.WorldNormal = normalize(mul(In.Normal.xyz, (float3x3)World));

	Out.Diffuse = In.Diffuse;
	Out.TexCoord = In.TexCoord;

	return Out;
}
