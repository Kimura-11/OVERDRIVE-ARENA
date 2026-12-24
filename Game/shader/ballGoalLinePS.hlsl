// Ball pixel shader used only while the ball touches a goal line plane (gameplay/BallGoalLine). Visual only.
//
// The base colour is the same as vertexLightingPS.hlsl (texture * vertex colour). Then:
//   - the part of the ball beyond the goal line plane (inside the goal) is turned grey:
//       grey = GreyLevel + (luminance - 0.5) * GreyContrast, mixed in by GreyAmount
//     (the ball is white and black, so only removing the saturation would change nothing; the white is darkened and the
//      black is lifted toward a middle grey, and the pattern stays visible)
//   - a thin line is drawn where the ball surface crosses the plane.
// Anti-aliasing: the grey edge and the line are integrated over the pixel footprint (fwidth of the distance to the plane).
// The line never gets thinner than LineParams.w pixels; when it would, it keeps that width and gets fainter instead
// (the same idea as the ball marker, ballMarkerPS.hlsl). No bloom.
#include "common.hlsl"

Texture2D g_Texture : register(t0);
SamplerState g_SamplerState : register(s0);

cbuffer BallGoalLineBuffer : register(b13)
{
	float4 PlaneParams;	// x: plane z (signed), y: grey side (+1 = z greater than the plane is grey, -1 = smaller), zw: unused
	float4 Grey;		// x: amount, y: level, z: contrast, w: test colour on (1) / off (0)
	float4 LineParams;		// x: half width (m), y: opacity, z: unused, w: minimum width (px)
	float4 LineColor;	// rgb: line colour
	float4 TestColor;	// rgb: solid colour for the grey part (only when Grey.w is 1; used by the capture test)
};

struct BALL_GOAL_PS_IN
{
	float4 Position		: SV_POSITION;
	float4 Diffuse		: COLOR0;
	float2 TexCoord		: TEXCOORD0;
	float3 WorldPos		: TEXCOORD1;
};

float4 main(in BALL_GOAL_PS_IN In) : SV_Target
{
	float4 outDiffuse;
	if (Material.TextureEnable)
	{
		outDiffuse = g_Texture.Sample(g_SamplerState, In.TexCoord);
		outDiffuse *= In.Diffuse;
	}
	else
	{
		outDiffuse = In.Diffuse;
	}

	// Signed distance to the plane: positive on the grey side (inside the goal).
	float d = (In.WorldPos.z - PlaneParams.x) * PlaneParams.y;
	float aa = max(fwidth(d), 1e-5f);

	float lum = dot(outDiffuse.rgb, float3(0.299f, 0.587f, 0.114f));
	float grey = saturate(Grey.y + (lum - 0.5f) * Grey.z);
	float3 greyRgb = lerp(outDiffuse.rgb, grey.xxx, saturate(Grey.x));
	if (Grey.w > 0.5f) {
		greyRgb = TestColor.rgb;
	}
	float inside = saturate(d / aa + 0.5f);
	float3 rgb = lerp(outDiffuse.rgb, greyRgb, inside);

	float halfWidth = LineParams.x;
	if (halfWidth > 0.0f && LineParams.y > 0.0f) {
		float effHalf = max(halfWidth, 0.5f * LineParams.w * aa);
		float fade = halfWidth / effHalf;
		float cov = saturate((effHalf - abs(d)) / aa + 0.5f) * fade * saturate(LineParams.y);
		rgb = lerp(rgb, LineColor.rgb, cov);
	}

	return float4(rgb, outDiffuse.a);
}
