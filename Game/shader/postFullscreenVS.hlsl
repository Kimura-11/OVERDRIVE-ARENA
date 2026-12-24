// Full-screen triangle vertex shader for the post-process passes (post/PostProcess.cpp).
// No vertex buffer and no input layout: the three vertices come from SV_VertexID. Draw(3) covers the whole screen.
// uv (0,0) is the top-left of the screen, uv (1,1) the bottom-right (Direct3D texture convention).

struct VSOut {
	float4 pos : SV_POSITION;
	float2 uv  : TEXCOORD0;
};

VSOut main(uint id : SV_VertexID)
{
	VSOut o;
	o.uv = float2((id << 1) & 2, id & 2);
	o.pos = float4(o.uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
	return o;
}
