// particlePS.hlsl
// Samples the sprite and outputs a premultiplied colour, so one shader serves both blend modes:
//   additive      : SrcBlend = ONE, DestBlend = ONE
//   alpha (smoke) : SrcBlend = ONE, DestBlend = INV_SRC_ALPHA
//
// Per-batch constants (b7), set by Fx::ParticleRenderer::DrawBatch:
//   g_rgbMix     : how much of the texture's RGB (light/dark shading) is used. 1 = the texture RGB as is,
//                  0 = ignored (only the texture alpha = the shape is used; colour comes from the instance colour).
//   g_alphaScale : multiplier on the final alpha (the result is clamped to 1).
// The sparks (and anything else that wants the original look) are drawn with rgbMix = 1 and alphaScale = 1;
// both branches below then evaluate exactly the original expressions, so their output does not change.
Texture2D g_Texture : register(t0);
// Scene depth for soft particles. Exactly one of the two is bound when soft particles are active (the other stays null):
//   t1 = multisampled depth (MSAA scene target), t2 = single-sample depth.
Texture2DMS<float> g_DepthMs : register(t1);
Texture2D<float> g_Depth : register(t2);
SamplerState g_Sampler : register(s0);

cbuffer ParticleParams : register(b7)
{
	float g_rgbMix;
	float g_alphaScale;
	float g_glowScale;	// > 0 only for the second draw into the glow buffer (bloom): colour multiplier. 0 for the scene draw (output unchanged)
	float g_padding;
	// x = soft width [m] (0 = off), y = MSAA sample count, z = 1 when the depth is multisampled, w = 1 to read sample 0 only.
	float4 g_soft;
}

struct PPS_IN
{
	float4 Position : SV_POSITION;
	float4 Color    : COLOR0;
	float2 TexCoord : TEXCOORD0;
	nointerpolation float2 Proj : TEXCOORD1;	// projection terms from the vertex shader: view z = Proj.y / (depth - Proj.x)
	float ViewZ : TEXCOORD2;	// view-space z of the fragment, from the vertex shader
};

float4 main(in PPS_IN In) : SV_Target
{
	float4 t = g_Texture.Sample(g_Sampler, In.TexCoord);

	float3 texRgb = t.rgb;
	if (g_rgbMix < 1.0)
	{
		texRgb = lerp(float3(1.0, 1.0, 1.0), t.rgb, g_rgbMix);
	}

	float a = t.a * In.Color.a;
	if (g_alphaScale != 1.0)
	{
		a = saturate(a * g_alphaScale);
	}

	if (g_soft.x > 0.0)
	{
		// Soft particle: fade out as the particle gets close to the opaque geometry behind it. Depth is linearised per sample BEFORE averaging
		// (the stored depth is non-linear, so averaging it directly would bias the result).
		int2 pixel = int2(In.Position.xy);
		float fragmentZ = In.ViewZ;
		float sceneZ;
		if (g_soft.z > 0.5)
		{
			int count = (g_soft.w > 0.5) ? 1 : (int)(g_soft.y + 0.5);
			float sum = 0.0;
			[loop] for (int i = 0; i < count; ++i)
			{
				sum += In.Proj.y / (g_DepthMs.Load(pixel, i) - In.Proj.x);
			}
			sceneZ = sum / (float)count;
		}
		else
		{
			sceneZ = In.Proj.y / (g_Depth.Load(int3(pixel, 0)) - In.Proj.x);
		}
		a *= saturate((sceneZ - fragmentZ) / g_soft.x);
	}
	float3 rgb = texRgb * In.Color.rgb * a;
	if (g_glowScale > 0.0)
	{
		rgb *= g_glowScale;
	}
	return float4(rgb, a);
}
