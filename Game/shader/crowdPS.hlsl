// crowdPS.hlsl
// Stadium crowd (gameplay/Crowd): draws one spectator's silhouette on its board with signed distance functions
// (head circle, torso, legs, two arms whose angle comes from the vertex shader). No texture.
// Edges are anti-aliased from the screen-space derivative of the distance: with MSAA the alpha goes to alpha-to-coverage
// (depth is written, no sorting); without MSAA the pixel is kept when alpha >= 0.5. Far away the shape becomes one blob.
cbuffer CrowdBuffer : register(b11)
{
	float3 CamPos;     float Time;
	float4 Level;
	float ViewportH;   float LodPixels;  float MinPixels; float Brightness;
	float SwayRad;     float JumpHeight; float JumpRate;  float IdleArmRate;
	float FacingClamp; float A2C;        float FarBlend;  float ColorOverride;
	float3 OverrideColor; float Pad0;
	float3 AvgColor;      float Pad1;
	float3 SunDir;        float Pad2;
};

struct CROWD_PS_IN
{
	float4 Position : SV_POSITION;
	float2 Local    : TEXCOORD0;
	nointerpolation float4 Shirt : TEXCOORD1;
	nointerpolation float4 Skin  : TEXCOORD2;
	nointerpolation float4 Misc  : TEXCOORD3;
};

float SdCapsule(float2 p, float2 a, float2 b, float r)
{
	float2 pa = p - a;
	float2 ba = b - a;
	float h = saturate(dot(pa, ba) / max(dot(ba, ba), 1e-6));
	return length(pa - ba * h) - r;
}

float4 main(CROWD_PS_IN In) : SV_Target
{
	float2 p = In.Local;
	float2 q = float2(abs(p.x), p.y);   // the silhouette is symmetric
	float arm = In.Shirt.a;

	// Head.
	float dHead = length(p - float2(0.0, 0.885)) - 0.075;
	// Torso: a trapezoid, wider at the shoulders.
	float t = saturate((p.y - 0.47) / 0.33);
	float hw = lerp(0.095, 0.125, t);
	float dTorso = max(q.x - hw, max(0.47 - p.y, p.y - 0.80));
	// Legs.
	float dLegs = SdCapsule(q, float2(0.055, 0.46), float2(0.060, 0.04), 0.045);
	// Arms: from the shoulder down along the body (arm = 0) to raised in a V above the head (arm = 1).
	float2 handDown = float2(0.165, 0.50);
	float2 handUp = float2(0.235, 1.17);
	float2 hand = lerp(handDown, handUp, arm);
	hand.x += 0.06 * sin(3.14159265 * arm);
	float dArms = SdCapsule(q, float2(0.115, 0.77), hand, 0.035);

	float dBody = min(dTorso, dArms);
	float d = min(min(dHead, dBody), dLegs);

	// Far away: one rounded blob (head and body merged).
	float simplify = In.Skin.a;
	float dBlob = (length((p - float2(0.0, 0.58)) / float2(0.17, 0.56)) - 1.0) * 0.17;
	float dd = lerp(d, dBlob, simplify);

	float w = max(fwidth(dd), 1e-4);
	float alpha = saturate(0.5 - dd / w) * In.Misc.x;
	if (alpha <= 0.002)
	{
		discard;
	}

	float3 col;
	if (ColorOverride > 0.5)
	{
		col = OverrideColor;   // capture tests count these pixels (no lighting)
	}
	else
	{
		float3 shirt = In.Shirt.rgb;
		float3 pants = shirt * 0.30 + float3(0.05, 0.055, 0.07);
		float3 hairCol = (In.Misc.z > 0.5) ? float3(0.09, 0.07, 0.05) : float3(0.36, 0.24, 0.12);
		float3 head = (p.y > 0.905) ? hairCol : In.Skin.rgb;
		float3 detailed = (dHead <= dBody && dHead <= dLegs) ? head : ((dLegs < dBody) ? pants : shirt);
		col = lerp(detailed, shirt, simplify);
		col *= In.Misc.y * lerp(0.70, 1.0, saturate(p.y));   // dimmer towards the feet
	}

	if (A2C > 0.5)
	{
		return float4(col, alpha);
	}
	clip(alpha - 0.5);
	return float4(col, 1.0);
}
