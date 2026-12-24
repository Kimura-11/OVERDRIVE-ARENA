// crowdVS.hlsl
// Stadium crowd (gameplay/Crowd). One instance = one spectator, drawn as a flat board (4-vertex triangle strip from SV_VertexID).
// No vertex buffer: the per-person data comes from a StructuredBuffer (t0). All motion (sway, idle arm raise, jumping) is computed
// here from the crowd clock and the excitement levels, so the CPU never moves people one by one.
// The board turns about the vertical axis towards the camera, at most FacingClamp radians away from the stand's facing direction.
// Uses the View (b1) and Projection (b2) buffers that the scene already uploads each frame, plus CrowdBuffer (b11).
cbuffer ViewBuffer : register(b1)
{
	matrix View;
}
cbuffer ProjectionBuffer : register(b2)
{
	matrix Projection;
}
cbuffer CrowdBuffer : register(b11)
{
	float3 CamPos;     float Time;
	float4 Level;      // x = blue fans, y = orange fans, z = neutral
	float ViewportH;   float LodPixels;  float MinPixels; float Brightness;
	float SwayRad;     float JumpHeight; float JumpRate;  float IdleArmRate;
	float FacingClamp; float A2C;        float FarBlend;  float ColorOverride;
	float3 OverrideColor; float Pad0;
	float3 AvgColor;      float Pad1;
	float3 SunDir;        float Pad2;
};

struct Person
{
	float3 pos;
	float faceYaw;
	float3 color;
	float height;
	float seed;
	float team;
	float threshold;
	float phase;
};
StructuredBuffer<Person> People : register(t0);

struct CROWD_VS_OUT
{
	float4 Position : SV_POSITION;
	float2 Local    : TEXCOORD0;                  // board coordinates in units of the person's height (x centred, y = 0 at the feet)
	nointerpolation float4 Shirt : TEXCOORD1;     // rgb = shirt colour, a = arm raise 0..1
	nointerpolation float4 Skin  : TEXCOORD2;     // rgb = skin colour, a = shape simplification 0..1 (1 = one blob)
	nointerpolation float4 Misc  : TEXCOORD3;     // x = alpha scale (min pixel width), y = lighting, z = hair (1 = dark), w = unused
};

uint Hash(uint x)
{
	x ^= x >> 16; x *= 0x7feb352du;
	x ^= x >> 15; x *= 0x846ca68bu;
	x ^= x >> 16;
	return x;
}
float Hash01(uint x) { return (float)(Hash(x) & 0xffffffu) / 16777216.0; }

static const float PI = 3.14159265;
static const float TWO_PI = 6.2831853;
static const float BOARD_HALF_WIDTH = 0.42;   // in person heights
static const float BOARD_HEIGHT = 1.30;       // raised arms reach above the head
static const float BOARD_CENTRE_Y = 0.55;

CROWD_VS_OUT main(uint vid : SV_VertexID, uint iid : SV_InstanceID)
{
	CROWD_VS_OUT Out;
	Person p = People[iid];
	float H = p.height;

	// Excitement of this person's group, and how much this person joins in (people with a lower threshold start earlier
	// and keep going longer, so the crowd calms down gradually as the level decays).
	float e = (p.team < 0.5) ? Level.x : ((p.team < 1.5) ? Level.y : Level.z);
	float joined = saturate((e - p.threshold) / 0.25);

	// Idle arm raise: in each cycle of 5-9 s a pseudo-random IdleArmRate share of people lift their arms for a moment.
	uint pid = Hash(iid * 747796405u + 2891336453u);
	float period = 5.0 + 4.0 * p.seed;
	float tp = Time / period + p.phase;
	float cyc = floor(tp);
	float u = tp - cyc;
	float idleOn = (Hash01(pid ^ ((uint)cyc * 0x9E3779B9u)) < IdleArmRate) ? 1.0 : 0.0;
	float idleArm = idleOn * smoothstep(0.10, 0.20, u) * (1.0 - smoothstep(0.50, 0.60, u));
	float arm = max(idleArm, saturate(joined * 1.3));

	// Jumping (|sin| bounce, rate +-20 % per person, random phase) and swaying (always, a bit more when excited).
	float rate = JumpRate * (0.8 + 0.4 * frac(p.seed * 7.31));
	float hop = abs(sin(PI * (Time * rate + p.phase)));
	float lift = JumpHeight * joined * hop;
	float swayF = 0.3 + 0.3 * frac(p.seed * 3.17);
	float sway = SwayRad * (1.0 + e) * sin(TWO_PI * (Time * swayF + p.phase));

	// Facing: turn towards the camera about the vertical axis, clamped to +-FacingClamp from the stand's facing direction.
	float2 toCam = CamPos.xz - p.pos.xz;
	float camYaw = atan2(toCam.x, toCam.y);
	float d = camYaw - p.faceYaw;
	d = d - TWO_PI * floor((d + PI) / TWO_PI);
	d = clamp(d, -FacingClamp, FacingClamp);
	float yaw = p.faceYaw + d;
	float3 n = float3(sin(yaw), 0.0, cos(yaw));
	float3 right = float3(n.z, 0.0, -n.x);

	// Size on screen: simplify the shape when small, keep a minimum board width (and fade by coverage instead).
	float viewZ = max(mul(float4(p.pos + float3(0.0, H * 0.5, 0.0), 1.0), View).z, 0.05);
	float pxPerM = Projection[1][1] * ViewportH * 0.5 / viewZ;
	float personPx = H * pxPerM;
	float widthPx = 2.0 * BOARD_HALF_WIDTH * H * pxPerM;
	float grow = max(1.0, MinPixels / max(widthPx, 1e-3));
	float simplify = saturate((LodPixels - personPx) / max(LodPixels * 0.5, 1e-3));
	float farT = saturate((2.0 * LodPixels - personPx) / max(2.0 * LodPixels, 1e-3)) * FarBlend;

	// Quad corners (strip order): (-1,0) (1,0) (-1,1) (1,1).
	float2 corner = float2((vid & 1) ? 1.0 : -1.0, (vid & 2) ? 1.0 : 0.0);
	float2 local = float2(corner.x * BOARD_HALF_WIDTH, corner.y * BOARD_HEIGHT);
	local = float2(local.x, local.y - BOARD_CENTRE_Y) * grow + float2(0.0, BOARD_CENTRE_Y);

	float3 world = p.pos + right * ((local.x + local.y * sway) * H) + float3(0.0, local.y * H + lift, 0.0);
	Out.Position = mul(mul(float4(world, 1.0), View), Projection);
	Out.Local = local;

	// Colours: shirt (pulled towards the crowd's average colour when far away), skin and hair from the seed.
	float3 shirt = lerp(p.color, AvgColor, farT);
	uint hs = Hash(pid + 17u);
	float skinPick = Hash01(hs);
	float3 skin = (skinPick < 0.3) ? float3(0.93, 0.76, 0.62) : (skinPick < 0.6) ? float3(0.80, 0.60, 0.45)
		: (skinPick < 0.85) ? float3(0.60, 0.42, 0.30) : float3(0.38, 0.26, 0.18);
	skin = lerp(skin, AvgColor, farT);
	float hair = (Hash01(hs + 3u) < 0.75) ? 1.0 : 0.0;

	// Soft lighting so the crowd sits in the same light as the stadium (half-Lambert on the board normal, kept dim).
	float3 sunH = SunDir;
	sunH.y = 0.0;
	float sunLen = length(sunH);
	float ndl = (sunLen > 1e-4) ? dot(n, sunH / sunLen) : 0.0;
	float lighting = Brightness * (0.55 + 0.45 * (ndl * 0.5 + 0.5));

	Out.Shirt = float4(shirt, arm);
	Out.Skin = float4(skin, simplify);
	Out.Misc = float4(1.0 / grow, lighting, hair, 0.0);
	return Out;
}
