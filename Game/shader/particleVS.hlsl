// particleVS.hlsl
// Instanced billboard / streak quads for the boost effect (BoostEffect / ParticleRenderer).
// One instance = one particle. The quad corners come from SV_VertexID (triangle strip, 4 vertices).
// Three shapes: camera-facing billboard (AxisLength.w <= 0), streak (AxisLength.w > 0), and a quad lying on a surface
// (Rot.yzw = the surface normal, used when its length is non-zero; the instance is then drawn flat on that surface).
// Uses only the View (b1) and Projection (b2) buffers that the scene already uploads each frame.
// Output colour is premultiplied by alpha in the pixel shader (see particlePS.hlsl).
#include "common.hlsl"

struct PVS_IN
{
	float4 CenterSize : POSITION0;	// xyz = world centre, w = half width
	float4 AxisLength : TEXCOORD0;	// xyz = world axis (unit), w = half length. w <= 0 means camera-facing billboard
	float4 Color      : COLOR0;		// rgba (not premultiplied)
	float4 Rot        : TEXCOORD1;	// x = rotation of the billboard in its plane [rad]; yzw = surface normal (0 = not a surface quad)
	uint   VertexId   : SV_VertexID;
};

struct PVS_OUT
{
	float4 Position : SV_POSITION;
	float4 Color    : COLOR0;
	float2 TexCoord : TEXCOORD0;
	// Projection terms for linearising the depth buffer in the pixel shader (soft particles): view z = Proj.y / (depth - Proj.x).
	// Read from the Projection buffer (b2) the scene actually uses, so no near/far value is hard-coded.
	nointerpolation float2 Proj : TEXCOORD1;
	// View-space z of this vertex (perspective-correct interpolation gives the fragment's view z). Used instead of SV_POSITION.w so the pixel shader
	// does not depend on how SV_POSITION.w is defined.
	float ViewZ : TEXCOORD2;
};

PVS_OUT main(in PVS_IN In)
{
	PVS_OUT Out;

	// Corner in [-1,1]^2: ids 0..3 -> (-1,-1) (1,-1) (-1,1) (1,1) = triangle strip order.
	float2 corner = float2((In.VertexId & 1) ? 1.0 : -1.0, (In.VertexId & 2) ? 1.0 : -1.0);

	// Camera basis in world space (View is the row-vector view matrix, so its columns are the camera axes).
	float3 camRight = float3(View[0][0], View[1][0], View[2][0]);
	float3 camUp    = float3(View[0][1], View[1][1], View[2][1]);
	float3 camFwd   = float3(View[0][2], View[1][2], View[2][2]);

	float3 worldPos;
	float3 surfaceNormal = In.Rot.yzw;
	if (dot(surfaceNormal, surfaceNormal) > 0.25)
	{
		// Quad lying on a surface. Long axis = AxisLength.xyz projected onto the surface (half length AxisLength.w, or the half width when it is <= 0),
		// short axis = normal x long axis (half width CenterSize.w). Texture v runs along the long axis.
		float3 n = normalize(surfaceNormal);
		float3 a = In.AxisLength.xyz - n * dot(In.AxisLength.xyz, n);
		float aLen = length(a);
		if (aLen < 1e-4)
		{
			a = (abs(n.y) < 0.9) ? cross(n, float3(0.0, 1.0, 0.0)) : cross(n, float3(1.0, 0.0, 0.0));
			aLen = length(a);
		}
		a /= aLen;
		float3 side = cross(n, a);
		float halfLong = (In.AxisLength.w > 0.0) ? In.AxisLength.w : In.CenterSize.w;
		worldPos = In.CenterSize.xyz + a * (corner.y * halfLong) + side * (corner.x * In.CenterSize.w);
	}
	else if (In.AxisLength.w > 0.0)
	{
		// Streak: long side along the axis, short side faces the camera.
		float3 side = cross(In.AxisLength.xyz, camFwd);
		float sideLen = length(side);
		side = (sideLen > 1e-4) ? side / sideLen : camRight;
		worldPos = In.CenterSize.xyz + In.AxisLength.xyz * (corner.y * In.AxisLength.w) + side * (corner.x * In.CenterSize.w);
	}
	else
	{
		float s, c;
		sincos(In.Rot.x, s, c);
		float2 r = float2(corner.x * c - corner.y * s, corner.x * s + corner.y * c);
		worldPos = In.CenterSize.xyz + (camRight * r.x + camUp * r.y) * In.CenterSize.w;
	}

	float4 viewPos = mul(float4(worldPos, 1.0), View);
	Out.Position = mul(viewPos, Projection);

	// Fade out when the particle gets close to the camera so it never pops through the near plane.
	float nearFade = saturate((viewPos.z - 0.4) / 0.8);
	Out.Color = float4(In.Color.rgb, In.Color.a * nearFade);
	Out.Proj = float2(Projection[2][2], Projection[3][2]);
	Out.ViewZ = viewPos.z;

	// Texture v runs downwards in the image, corner.y runs upwards.
	Out.TexCoord = float2(corner.x * 0.5 + 0.5, 0.5 - corner.y * 0.5);
	return Out;
}
