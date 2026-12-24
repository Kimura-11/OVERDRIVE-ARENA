// shadowDepthVS.hlsl
// Shadow map pass (system/ShadowMap, 2026-12-01): writes only the depth seen from the sun (the scene directional light).
// World (b0) is set by each caster; View (b1) and Projection (b2) hold the light's LookAtLH and orthographic matrices during the pass
// (the camera's matrices are set again by Camera::Draw right after the pass). No pixel shader is bound: depth only.
// The input layout is the usual 6-element layout (CShader / CachedShader); only the position is read.
#include "common.hlsl"

float4 main(in VS_IN In) : SV_POSITION
{
	matrix wvp;
	wvp = mul(World, View);
	wvp = mul(wvp, Projection);
	return mul(In.Position, wvp);
}
