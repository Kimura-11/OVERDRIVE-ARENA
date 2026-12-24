// Ball vertex shader used only while the ball touches a goal line plane (gameplay/BallGoalLine). Visual only.
// The lighting is the same as vertexLightingVS.hlsl (copied, not changed); the only addition is the world position,
// which ballGoalLinePS.hlsl compares with the goal line plane.
#include "common.hlsl"

struct BALL_GOAL_PS_IN
{
	float4 Position		: SV_POSITION;
	float4 Diffuse		: COLOR0;
	float2 TexCoord		: TEXCOORD0;
	float3 WorldPos		: TEXCOORD1;
};

BALL_GOAL_PS_IN main(in VS_IN In)
{
	BALL_GOAL_PS_IN Out;

	matrix wvp;
	wvp = mul(World, View);
	wvp = mul(wvp, Projection);

	float3x3 normalMatrix = Inverse3x3(float3x3(World._11, World._12, World._13,
	                                            World._21, World._22, World._23,
	                                            World._31, World._32, World._33));
	normalMatrix = transpose(normalMatrix);

	float3 worldNormal, normal;
	normal = In.Normal.xyz;
	worldNormal = mul(normal, normalMatrix);
	worldNormal = normalize(worldNormal);

	float d = -dot(Light.Direction.xyz, worldNormal.xyz);
	d = saturate(d);

	Out.Diffuse.xyz = In.Diffuse.xyz * Material.Diffuse.xyz * d * Light.Diffuse.xyz;
	Out.Diffuse.xyz += In.Diffuse.xyz * Material.Ambient.xyz * Light.Ambient.xyz;
	Out.Diffuse.xyz += Material.Emission.xyz;
	Out.Diffuse.a = In.Diffuse.a * Material.Diffuse.a;

	Out.Position = mul(In.Position, wvp);
	Out.TexCoord = In.TexCoord;
	Out.WorldPos = mul(In.Position, World).xyz;

	return Out;
}
