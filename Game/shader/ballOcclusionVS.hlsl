// Ball centre occlusion test (system/BallOcclusion, 2026-12-02).
// The CPU already projects the small disc in front of the ball centre to clip space, so this shader only passes the position through.
// No pixel shader is bound: the draw only runs the depth test so that the occlusion queries can count the samples.
float4 main(float4 pos : POSITION) : SV_Position
{
	return pos;
}
