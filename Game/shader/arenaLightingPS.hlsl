// Arena pixel shader: hemisphere ambient + the scene directional light + ceiling point lights.
//
// Why: the arena used a single directional light coming from above plus a very weak ambient term,
// so every surface facing downward (the ceiling and the wall-to-ceiling curve) received almost no
// light and was nearly black. Here
//   1. a hemisphere ambient (sky colour for up-facing normals, ground colour for down-facing ones)
//      keeps every surface readable,
//   2. a grid of point lights near the ceiling (like stadium floodlights) lights the ceiling curves,
//      the walls and the floor from above, plus one light in front of each goal net.
// All parameters come from the constant buffer b7 that Arena.cpp fills (tunable from ImGui).
#include "common.hlsl"
#ifdef RECEIVE_SHADOW
#include "shadowReceive.hlsl"
#endif

cbuffer ArenaLightBuffer : register(b7)
{
	float4 SkyColor;		// rgb: ambient colour for surfaces facing up
	float4 GroundColor;		// rgb: ambient colour for surfaces facing down
	float4 PointColor;		// rgb: point light colour, w: intensity per light
	float4 LightParams;		// x: point light radius, y: distance below the ceiling, z: directional light scale, w: wrap amount
	float4 FieldSize;		// x: width(X), y: height(Y), z: depth(Z), w: goal light Z position (absolute value)
	float4 GlassParams;		// x: pass (0 = opaque floor pass, 1 = translucent wall/ceiling pass), y: grid spacing (m),
							// z: line width (pixels), w: base alpha of the glass
	float4 GlassColor;		// rgb: glass tint / line colour, a: alpha of the grid lines
	float4 GlassParams2;	// x: surfaces whose normal.y is above this are the floor (opaque pass), the rest is glass
	// Arena decoration (gameplay/ArenaDecoParams, 2026-11-26). Only the glass pass reads these.
	float4 DecoMode;		// x: decoration enabled (0 = the old glass, exactly), y: pattern (0 = grid, 1 = hexagon, 2 = both), z: base band enabled
	float4 HexParams;		// x: hexagon size (m, flat to flat), y: line width (px), z: line alpha
	float4 HexColor;		// rgb: line colour, w: alpha factor at the far distance
	float4 HexFade;			// x: near distance (m), y: far distance (m), z: cell size (px) where the lines are gone, w: cell size (px) where they are full
	float4 BandColor;		// rgb: band colour, a: band alpha
	float4 BandParams;		// x: band top (m), y: floor ramp radius, z: ceiling ramp radius, w: goal half width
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

	// Wrapped diffuse: surfaces that are only slightly turned away from the light still receive
	// some light, which avoids harsh dark bands on the curved parts.
	float ndl = dot(n, l);
	float wrap = saturate((ndl + LightParams.w) / (1.0f + LightParams.w));

	// Smooth distance falloff that reaches exactly zero at the radius.
	float x = saturate(1.0f - (dist * dist) / (LightParams.x * LightParams.x));
	float att = x * x;

	return PointColor.rgb * (PointColor.w * wrap * att);
}

// Thin grid lines on a glass panel. The grid follows the world axes; the axis a panel is perpendicular to
// (its normal direction) is skipped, so a wall shows a horizontal/vertical grid and the ceiling an X/Z grid.
// Line width is measured in screen pixels (fwidth), so the lines stay thin at any distance.
float GridLine(float3 worldPos, float3 n)
{
	float3 p = worldPos / max(GlassParams.y, 0.01f);
	float3 fw = max(fwidth(p), 1e-5f);
	float3 distancePx = abs(frac(p - 0.5f) - 0.5f) / fw;	// 0 on a grid line, in pixels
	float3 axisWeight = 1.0f - saturate((abs(n) - 0.7f) / 0.25f);	// ~0 for the axis along the normal
	float3 lineAmount = (1.0f - saturate(distancePx / max(GlassParams.z, 0.1f))) * axisWeight;
	return max(lineAmount.x, max(lineAmount.y, lineAmount.z));
}

// ---- Arena decoration on the glass (2026-11-26): hexagon mesh and the dark band at the foot of the walls ----

// Camera position in world space from the view matrix (row-vector convention, same as particleVS.hlsl:
// the columns of the upper 3x3 are the camera axes, row 3 is the translation).
float3 CameraWorldPosition()
{
	return -mul((float3x3)View, View[3].xyz);
}

// 2D coordinates on the arena shell (metres along the surface), so the hexagons keep their size around the curves.
//   flat ceiling (and flat parts inside the goal nets): world x / z
//   walls and both ramps: u = distance along the wall (horizontal tangent of the face),
//                         v = distance along the surface from the top of the floor ramp (arc length on the ramps)
// The wall faces are flat-shaded per octagon edge, so the tangent is constant on a face; the pattern restarts at the
// vertical bevel edges and at the ceiling edge (both have a rim line on them).
float2 ShellCoordinate(float3 p, float3 n)
{
	const float H = FieldSize.y;
	const float Rf = BandParams.y;
	const float Rc = BandParams.z;
	const float hl = length(n.xz);
	const bool insideGoal = abs(p.z) > FieldSize.z * 0.5f + 0.01f;
	if (p.y > H - 0.001f || (insideGoal && hl < 0.5f))
	{
		return p.xz;
	}
	const float2 t = (hl > 1e-3f) ? float2(-n.z, n.x) / hl : float2(1.0f, 0.0f);
	const float u = dot(p.xz, t);
	float v;
	if (insideGoal)
	{
		v = p.y;
	}
	else if (p.y < Rf && n.y > 0.0f)
	{
		v = -Rf * atan2(n.y, hl);					// floor ramp: angle from the wall
	}
	else if (p.y > H - Rc && n.y < 0.0f)
	{
		v = (H - Rc - Rf) + Rc * atan2(-n.y, hl);	// ceiling ramp: angle from the wall
	}
	else
	{
		v = p.y - Rf;
	}
	return float2(u, v);
}

// Distance from q to the nearest hexagon edge, in cell units (flat-to-flat = 1, edges perpendicular to x).
float HexEdgeDistance(float2 q)
{
	const float2 r = float2(1.0f, 1.7320508f);
	const float2 h = r * 0.5f;
	float2 a = q - r * floor(q / r) - h;
	float2 b = (q - h) - r * floor((q - h) / r) - h;
	float2 g = (dot(a, a) < dot(b, b)) ? a : b;
	g = abs(g);
	return 0.5f - max(dot(g, float2(0.5f, 0.8660254f)), g.x);
}

// Hexagon line amount (0..1) already multiplied by the alpha and the fades.
float HexLineAlpha(float3 p, float3 n)
{
	const float size = max(HexParams.x, 0.01f);
	const float2 q = ShellCoordinate(p, n) / size;
	const float fw = max(max(length(ddx(q)), length(ddy(q))), 1e-6f);	// cells per pixel
	const float cellPx = 1.0f / fw;
	const float d = HexEdgeDistance(q);
	const float lineAmount = 1.0f - saturate((d / fw) / max(HexParams.y, 0.1f));
	const float pixelFade = saturate((cellPx - HexFade.z) / max(HexFade.w - HexFade.z, 0.01f));
	const float dist = length(p - CameraWorldPosition());
	const float distanceFade = lerp(1.0f, HexColor.w, saturate((dist - HexFade.x) / max(HexFade.y - HexFade.x, 0.01f)));
	return lineAmount * HexParams.z * pixelFade * distanceFade;
}

// "layer over base" with straight (non premultiplied) alpha.
void Over(inout float3 c, inout float a, float3 layerColor, float layerAlpha)
{
	const float outA = layerAlpha + a * (1.0f - layerAlpha);
	c = (layerColor * layerAlpha + c * a * (1.0f - layerAlpha)) / max(outA, 1e-5f);
	a = outA;
}

float4 DecoratedGlass(float3 p, float3 n)
{
	float3 c = GlassColor.rgb;
	float a = GlassParams.w;
	bool layered = false;
	const float fwY = max(fwidth(p.y), 1e-5f);	// outside the per-pixel branch below (gradients must not sit in divergent flow)

	// Dark band at the foot of the walls (from where the glass starts, above the floor pass, up to the band top).
	// Not inside the goal nets. The top edge is anti-aliased over one pixel.
	if (DecoMode.z > 0.5f && abs(p.z) <= FieldSize.z * 0.5f + 0.01f && p.y < BandParams.x + 0.5f)
	{
		const float cover = saturate((BandParams.x - p.y) / fwY + 0.5f);
		if (cover > 0.0f)
		{
			Over(c, a, BandColor.rgb, BandColor.a * cover);
			layered = true;
		}
	}

	// Old square grid (same values as the old glass). Without the band the colour stays GlassColor exactly.
	if (DecoMode.y < 0.5f || DecoMode.y > 1.5f)
	{
		const float lineA = GridLine(p, n) * GlassColor.a;
		if (layered)
		{
			Over(c, a, GlassColor.rgb, lineA);
		}
		else
		{
			a = saturate(a + lineA);
		}
	}

	// Hexagon mesh.
	if (DecoMode.y > 0.5f)
	{
		Over(c, a, HexColor.rgb, HexLineAlpha(p, n));
	}
	return float4(c, a);
}

float4 main(in ARENA_PS_IN In) : SV_Target
{
	float3 n = normalize(In.WorldNormal);

	// Two passes over the same mesh: the floor (up-facing) is opaque and drawn first; walls, ceiling and
	// the curved ramps are drawn as translucent glass with thin grid lines after the cars and the ball,
	// so that the arena shell is still visible (from both sides) without hiding what is inside.
	const bool isFloor = n.y > GlassParams2.x;
	if (GlassParams.x < 0.5f)
	{
		clip(isFloor ? 1.0f : -1.0f);
	}
	else
	{
		clip(isFloor ? -1.0f : 1.0f);
		if (DecoMode.x > 0.5f)
		{
			return DecoratedGlass(In.WorldPos, n);
		}
		float gridLine = GridLine(In.WorldPos, n);
		float4 glass;
		glass.rgb = GlassColor.rgb;
		glass.a = saturate(GlassParams.w + gridLine * GlassColor.a);
		return glass;
	}

	// 1. hemisphere ambient
	float3 lit = lerp(GroundColor.rgb, SkyColor.rgb, n.y * 0.5f + 0.5f);

	// 2. the scene directional light (same one every other object uses)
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

	// 4. one light in front of each goal net so the goal insides are not black
	lit += PointLight(float3(0.0f, FieldSize.y * 0.3f, FieldSize.w), In.WorldPos, n);
	lit += PointLight(float3(0.0f, FieldSize.y * 0.3f, -FieldSize.w), In.WorldPos, n);

	float3 baseColor = In.Diffuse.rgb * Material.Diffuse.rgb;

	float4 outColor;
	outColor.rgb = baseColor * lit + Material.Emission.rgb;
	outColor.a = In.Diffuse.a * Material.Diffuse.a;
#ifdef RECEIVE_SHADOW
	outColor.rgb = lerp(outColor.rgb, ShadowDebugColor.rgb, shadowRaw * ShadowParams2.y);	// debug colour (tests count these pixels)
#endif
	return outColor;
}
