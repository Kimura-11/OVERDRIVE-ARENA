// Sky pixel shader: procedural daytime sky + sun (disc and glow).
//
// - Colour: horizon colour -> zenith colour with the height of the view direction; below the horizon it
//   blends to a ground colour.
// - Sun: the direction (towards the sun) comes from the scene directional light (Renderer::GetLight, negated)
//   and is passed in every frame, so the sun always matches the light that shades the cars and the ball.
// All parameters come from the constant buffer b9 that ArenaBackdrop.cpp fills (tunable from ImGui).
cbuffer SkyBuffer : register(b9)
{
	float4 ZenithColor;		// rgb: sky colour straight up, w: gradient exponent (smaller = the zenith colour starts lower)
	float4 HorizonColor;	// rgb: sky colour at the horizon, w: width of the horizon -> ground blend (in sin(elevation))
	float4 GroundColor;		// rgb: colour below the horizon
	float4 SunDirection;	// xyz: unit vector towards the sun, w: cos(angular radius of the disc)
	float4 SunColor;		// rgb: disc colour (already multiplied by the intensity), w: glow intensity
	float4 SunParams;		// x: glow power (larger = tighter glow), y: sun enabled (0 / 1), z: edge softness (in cos), w: unused
}

struct SKY_PS_IN
{
	float4 Position	: SV_POSITION;
	float3 WorldDir	: TEXCOORD0;
};

float4 main(in SKY_PS_IN In) : SV_Target
{
	float3 dir = normalize(In.WorldDir);
	float h = dir.y;

	// Sky gradient above the horizon.
	float3 col = lerp(HorizonColor.rgb, ZenithColor.rgb, pow(saturate(h), max(ZenithColor.w, 0.01f)));

	// Blend to the ground colour below the horizon.
	float below = smoothstep(0.0f, -max(HorizonColor.w, 0.001f), h);
	col = lerp(col, GroundColor.rgb, below);

	if (SunParams.y > 0.5f)
	{
		float c = dot(dir, SunDirection.xyz);

		// Soft glow around the sun (additive, a warm tint of the disc colour).
		float glow = pow(saturate(c), max(SunParams.x, 1.0f)) * SunColor.w;
		col += SunColor.rgb * glow * 0.5f;

		// Disc with an anti-aliased edge (fwidth gives the size of one pixel in cos units).
		float edge = max(fwidth(c), 1e-5f) + SunParams.z;
		float disc = smoothstep(SunDirection.w - edge, SunDirection.w + edge, c);
		disc *= saturate((h + 0.02f) / 0.04f);	// hide the part below the horizon
		col = lerp(col, SunColor.rgb, disc);
	}

	return float4(saturate(col), 1.0f);
}
