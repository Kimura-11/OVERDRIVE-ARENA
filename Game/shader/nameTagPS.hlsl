// nameTagPS.hlsl
// Name tags above the cars (hud/elements/NameTagHud, part 7-B). The tags are drawn by Hud2D (ImGui draw lists) after the scene, the MSAA resolve and
// the post process (FXAA), so the text stays as sharp as the rest of the HUD. For each tag, Hud2D::BeginDepthOcclusion swaps ImGui's pixel shader
// for this one: the same input / output and the same "vertex colour x font atlas" as ImGui's own shader (imgui_impl_dx11.cpp), plus a per-pixel
// comparison with the scene depth. A tag is a camera-facing plate, so its depth is one value for the whole plate (g_tagDepth = the hardware depth of the
// tag's point pulled towards the camera by kNameTagDepthBias, see hud/NameTagText). Where the scene is nearer (a ball, a car, a goal post, the floor),
// the tag is cut away; the glass walls / ceiling, the sky and the particles do not write depth, so they never hide a tag.
// With MSAA every sample is compared and the share of samples where the tag is in front multiplies the alpha (a smooth edge where it is cut).
Texture2D texture0 : register(t0);
// Scene depth published by SceneTarget for the soft particles (system/ParticleRenderer). Exactly one of the two is bound:
//   t1 = multisampled depth (MSAA scene target), t2 = single-sample depth.
Texture2DMS<float> g_DepthMs : register(t1);
Texture2D<float> g_Depth : register(t2);
SamplerState sampler0 : register(s0);

cbuffer NameTagParams : register(b0)
{
	float g_tagDepth;		// hardware depth (0 = near plane, 1 = far plane) of the tag; the scene must be farther than this to show the tag
	float g_samples;		// MSAA sample count of the scene depth (1 = single sample, read from t2)
	float2 g_padding;
}

struct PS_INPUT
{
	float4 pos : SV_POSITION;
	float4 col : COLOR0;
	float2 uv  : TEXCOORD0;
};

float4 main(PS_INPUT input) : SV_Target
{
	float4 outCol = input.col * texture0.Sample(sampler0, input.uv);
	int2 pixel = int2(input.pos.xy);
	float visible = 0.0f;
	if (g_samples > 1.5f) {
		int n = (int)(g_samples + 0.5f);
		[loop] for (int i = 0; i < n; ++i) {
			visible += (g_DepthMs.Load(pixel, i) >= g_tagDepth) ? 1.0f : 0.0f;
		}
		visible /= (float)n;
	} else {
		visible = (g_Depth.Load(int3(pixel, 0)) >= g_tagDepth) ? 1.0f : 0.0f;
	}
	outCol.a *= visible;
	return outCol;
}
