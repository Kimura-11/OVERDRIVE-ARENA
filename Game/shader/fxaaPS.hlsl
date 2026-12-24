// FXAA post-process pixel shader (post/FxaaPass.cpp). Own implementation.
//
// Source and licence: this file was written for this project. The idea (find edges from the luma contrast of the final image,
// walk along the edge to find where it ends, and move the sampling point towards the other side by an amount that depends on
// the position along the edge) is the published FXAA approach by Timothy Lottes (NVIDIA). The code of NVIDIA's reference
// implementation (Fxaa3_11.h, an NVIDIA-copyrighted file under its own licence) is NOT used or copied; the edge direction
// (Sobel), the search steps and the blend formulas below are our own. No third-party licence applies to this file.
//
// What it does: input is the already resolved scene colour (t0, 1 sample, gamma-space R8G8B8A8, i.e. the same values that are
// shown on the screen). Output is the same image where edges with enough contrast are smoothed. It only reads the image, so it
// also smooths lines drawn by shaders (glass grid, floor lines) that MSAA cannot touch. The HUD is drawn afterwards and is not affected.
//
// Steps per pixel:
//   1. Luma of the 3x3 neighbourhood. If the local contrast is small, return the pixel unchanged (most pixels end here).
//   2. Edge direction from Sobel gradients. The "across" axis is the one where the luma changes.
//   3. Pick the neighbour across the edge with the larger luma difference; the edge lies half a pixel towards it.
//   4. Walk along the edge in both directions (steps of 1..16 pixels) until the luma on the edge line moves away from the
//      edge average by a quarter of the edge contrast; that is the end of the edge.
//   5. If the nearer end is on the other side of the edge average than this pixel, shift the sampling point across the edge by
//      0.5 - distance/length (the pixel at the very end of a long edge gets the largest shift). Otherwise shift is 0.
//   6. Isolated bright/dark pixels and thin lines (strongly different from the average of their 8 neighbours) are additionally
//      blended with the neighbours by the "subpixel" amount.
//   7. The final colour is a bilinear sample at the shifted point.
// The sampler s0 is linear + clamp, so border pixels never read outside the image.

Texture2D g_src : register(t0);
SamplerState g_lin : register(s0);

cbuffer FxaaParams : register(b0)
{
	float2 g_rcpFrame;			// one pixel in UV units
	float g_subpixel;			// 0..1, blend strength for isolated pixels / thin lines
	float g_edgeThreshold;		// relative contrast needed to treat a pixel as an edge
	float g_edgeThresholdMin;	// absolute contrast below which dark areas are ignored
	float3 g_pad;
};

struct PSIn {
	float4 pos : SV_POSITION;
	float2 uv  : TEXCOORD0;
};

float Luma(float3 c)
{
	return dot(c, float3(0.299, 0.587, 0.114));
}

// Luma at (uv + offset in pixels). Always a LOD 0 bilinear read.
float LumaAt(float2 uv, float2 pixelOffset)
{
	return Luma(g_src.SampleLevel(g_lin, uv + pixelOffset * g_rcpFrame, 0).rgb);
}

float4 main(PSIn i) : SV_Target
{
	const float2 uv = i.uv;
	const float4 centre = g_src.SampleLevel(g_lin, uv, 0);

	// 1. luma of the 3x3 neighbourhood
	const float lM  = Luma(centre.rgb);
	const float lN  = LumaAt(uv, float2( 0, -1));
	const float lS  = LumaAt(uv, float2( 0,  1));
	const float lW  = LumaAt(uv, float2(-1,  0));
	const float lE  = LumaAt(uv, float2( 1,  0));
	const float lMax = max(max(max(lN, lS), max(lW, lE)), lM);
	const float lMin = min(min(min(lN, lS), min(lW, lE)), lM);
	const float range = lMax - lMin;
	if (range < max(g_edgeThresholdMin, lMax * g_edgeThreshold)) {
		return centre;
	}
	const float lNW = LumaAt(uv, float2(-1, -1));
	const float lNE = LumaAt(uv, float2( 1, -1));
	const float lSW = LumaAt(uv, float2(-1,  1));
	const float lSE = LumaAt(uv, float2( 1,  1));

	// 2. edge direction (Sobel). gy large = the luma changes along y = the edge runs along x (a horizontal edge).
	const float gx = (lNE + 2.0 * lE + lSE) - (lNW + 2.0 * lW + lSW);
	const float gy = (lSW + 2.0 * lS + lSE) - (lNW + 2.0 * lN + lNE);
	const bool horizontal = abs(gy) >= abs(gx);
	const float2 along = horizontal ? float2(1, 0) : float2(0, 1);		// direction of the edge, in pixels
	const float2 across = horizontal ? float2(0, 1) : float2(1, 0);		// direction across the edge, in pixels

	// 3. the neighbour across the edge with the larger difference; the edge lies half a pixel towards it
	const float lA = horizontal ? lN : lW;		// neighbour on the negative side
	const float lB = horizontal ? lS : lE;		// neighbour on the positive side
	const bool towardsNegative = abs(lA - lM) >= abs(lB - lM);
	const float lNeighbour = towardsNegative ? lA : lB;
	const float side = towardsNegative ? -1.0 : 1.0;
	const float edgeLuma = 0.5 * (lM + lNeighbour);
	const float edgeContrast = abs(lNeighbour - lM);
	const float2 edgeCentre = uv + across * side * 0.5 * g_rcpFrame;

	// 4. walk along the edge in both directions
	static const float kStep[10] = { 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 8.0, 10.0, 12.0, 16.0 };
	const float endLimit = 0.25 * edgeContrast;
	float distNeg = kStep[9];
	float distPos = kStep[9];
	float endNegLuma = edgeLuma;
	float endPosLuma = edgeLuma;
	bool doneNeg = false;
	bool donePos = false;
	[unroll]
	for (int k = 0; k < 10; ++k) {
		if (!doneNeg) {
			const float l = Luma(g_src.SampleLevel(g_lin, edgeCentre - along * kStep[k] * g_rcpFrame, 0).rgb) - edgeLuma;
			if (abs(l) >= endLimit) { doneNeg = true; distNeg = kStep[k]; endNegLuma = l; }
		}
		if (!donePos) {
			const float l = Luma(g_src.SampleLevel(g_lin, edgeCentre + along * kStep[k] * g_rcpFrame, 0).rgb) - edgeLuma;
			if (abs(l) >= endLimit) { donePos = true; distPos = kStep[k]; endPosLuma = l; }
		}
	}

	// 5. shift across the edge, by how far this pixel is from the nearer end of the edge
	const bool nearNeg = distNeg < distPos;
	const float distNear = nearNeg ? distNeg : distPos;
	const float endLuma = nearNeg ? endNegLuma : endPosLuma;
	const float span = distNeg + distPos;
	const bool pixelBelowAverage = (lM - edgeLuma) < 0.0;
	const bool endBelowAverage = endLuma < 0.0;
	float shift = (endBelowAverage != pixelBelowAverage) ? (0.5 - distNear / span) : 0.0;

	// 6. isolated pixels / thin lines: how far this pixel is from the weighted average of its 8 neighbours
	const float lAvg = (2.0 * (lN + lS + lW + lE) + (lNW + lNE + lSW + lSE)) * (1.0 / 12.0);
	float sub = smoothstep(0.25, 1.0, abs(lAvg - lM) / range);
	sub = sub * sub * g_subpixel;
	shift = max(shift, sub);

	// 7. final sample
	const float2 uvOut = uv + across * side * shift * g_rcpFrame;
	return float4(g_src.SampleLevel(g_lin, uvOut, 0).rgb, centre.a);
}
