// Sky vertex shader: one full-screen triangle generated from SV_VertexID (no vertex buffer).
//
// The depth is pinned to the far plane (z = w), so the sky can never come in front of the arena, the cars
// or the ball. The per-pixel world-space view direction is rebuilt from the existing View / Projection
// constant buffers (b1 / b2), so no camera code has to know about the sky.
cbuffer ViewBuffer : register(b1)
{
	matrix View;
}
cbuffer ProjectionBuffer : register(b2)
{
	matrix Projection;
}

struct SKY_VS_OUT
{
	float4 Position	: SV_POSITION;
	float3 WorldDir	: TEXCOORD0;
};

SKY_VS_OUT main(uint id : SV_VertexID)
{
	SKY_VS_OUT Out;

	// (0,0) (2,0) (0,2) -> NDC (-1,-1) (3,-1) (-1,3): one triangle that covers the whole screen.
	float2 ndc = float2((id << 1) & 2, id & 2) * 2.0f - 1.0f;
	Out.Position = float4(ndc, 1.0f, 1.0f);

	// View-space direction of this pixel (left-handed, +Z forward), then to world space.
	// The view matrix is a rotation + translation in the row-vector convention (v_view = v_world * R),
	// so the inverse rotation is the transpose.
	float3 viewDir = float3(ndc.x / Projection[0][0], ndc.y / Projection[1][1], 1.0f);
	Out.WorldDir = mul(viewDir, transpose((float3x3)View));

	return Out;
}
