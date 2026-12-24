// Ball height marker on the floor (gameplay/BallMarker). Visual only.
//
// Drawn on one flat quad under the ball, used together with unlitTextureVS.hlsl. The quad's texture coordinate is the local
// position in [-1, 1] (x, z); multiplied by Radii.w it becomes the distance from the ball's vertical axis in metres.
// Everything is procedural (no texture):
//   outer ring  - thin line, fixed size
//   inner ring  - thicker line, its radius comes from the ball height (computed on the CPU, BallMarker::ComputeShape)
//   disk        - faint translucent disk, fixed size (slightly inside the outer ring)
//   glow        - soft falloff around both rings (no bloom)
// Anti-aliasing: the lines are integrated over the pixel footprint (fwidth of the distance). A line never gets thinner than
// Widths.w pixels on screen; when it would, it keeps that width and gets fainter instead (the same idea as the supersonic wind lines).
#include "common.hlsl"

cbuffer BallMarkerBuffer : register(b10)
{
	float4 Radii;		// x: outer ring radius, y: inner ring radius, z: disk radius, w: half size of the quad (m)
	float4 Widths;		// x: outer half width, y: inner half width, z: glow width (m), w: minimum line width (px)
	float4 Opacity;		// x: outer ring, y: inner ring, z: disk, w: glow
	float4 MarkerColor;	// rgb: colour, w: overall alpha
	float4 Dash;		// x: dashed far side (0/1), y: dashes per turn, zw: horizontal direction from the ball to the camera (x, z)
};

static const float kPi = 3.14159265f;

float RingCoverage(float r, float radius, float halfWidth, float aa, float minPx)
{
	if (halfWidth <= 0.0f) {
		return 0.0f;
	}
	float effHalf = max(halfWidth, 0.5f * minPx * aa);
	float fade = halfWidth / effHalf;
	float cov = saturate((effHalf - abs(r - radius)) / aa + 0.5f);
	return cov * fade;
}

float Glow(float r, float radius, float halfWidth, float glowWidth)
{
	if (glowWidth <= 0.0f) {
		return 0.0f;
	}
	float d = max(abs(r - radius) - halfWidth, 0.0f) / glowWidth;
	return exp(-d * d);
}

float4 main(in PS_IN In) : SV_Target
{
	float2 uv = In.TexCoord;
	float r = length(uv) * Radii.w;
	float aa = max(fwidth(r), 1e-5f);
	float minPx = Widths.w;

	float outer = RingCoverage(r, Radii.x, Widths.x, aa, minPx) * Opacity.x;
	float inner = RingCoverage(r, Radii.y, Widths.y, aa, minPx) * Opacity.y;

	float dashMask = 1.0f;
	// Dashed far side (outer ring only): the half of the ring away from the camera is cut into dashes.
	if (Dash.x > 0.5f) {
		float len = max(length(uv), 1e-5f);
		float2 dir = uv / len;
		float farSide = saturate(-dot(dir, Dash.zw) / 0.1f + 0.5f);
		float phase = (atan2(uv.y, uv.x) / (2.0f * kPi)) * Dash.y;
		float dp = max(min(fwidth(phase), fwidth(frac(phase + 0.5f))), 1e-4f);
		float tri = abs(frac(phase) - 0.5f) * 2.0f;		// 1 at the dash centre, 0 at the gap centre
		float on = saturate((tri - 0.5f) / (2.0f * dp) + 0.5f);
		dashMask = lerp(1.0f, on, farSide);
		outer *= dashMask;
	}

	float softEdge = max(aa, 0.04f);
	float disk = saturate((Radii.z - r) / softEdge + 0.5f) * Opacity.z;

	float glowOuter = Glow(r, Radii.x, Widths.x, Widths.z) * Opacity.w * dashMask;
	float glowInner = Glow(r, Radii.y, Widths.y, Widths.z) * Opacity.w;

	float a = 1.0f - (1.0f - disk) * (1.0f - outer) * (1.0f - inner) * (1.0f - glowOuter) * (1.0f - glowInner);
	a *= MarkerColor.w;
	clip(a - 0.001f);
	return float4(MarkerColor.rgb, a);
}
