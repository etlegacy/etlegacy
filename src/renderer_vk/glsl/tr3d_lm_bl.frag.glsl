#version 450
#extension GL_EXT_nonuniform_qualifier : require

// Lightmapped (base * lightmap) static 3D geometry fragment
// shader. uBase is bound in descriptor set 0, uLightmap in descriptor set
// 1 - both reuse the same per-image single-combined-sampler descriptor
// set layout/pool as the base texture path (vk.uiDescriptorSetLayout).

// bindless textures and the shared samplers; a texture index holds the slot
// in its low 12 bits and the sampler above them (VK_BindlessIndex())
layout(set = 0, binding = 0) uniform texture2D uTextures[4096]; // VK_BINDLESS_MAX_IMAGES
layout(set = 0, binding = 1) uniform sampler uSamplers[4];      // VK_BINDLESS_NUM_SAMPLERS

vec4 BindlessTexture(uint index, vec2 uv)
{
	return texture(nonuniformEXT(sampler2D(uTextures[nonuniformEXT(index & 4095u)], uSamplers[nonuniformEXT(index >> 12)])), uv);
}

layout(push_constant) uniform PushConstants
{
	vec4 modelView[3]; // model-view matrix rows 1-3 (row 4 is 0 0 0 1)
	vec4 alphaTest; // x: 0=off, 1=GT_0, 2=LT_80, 3=GE_80; y: texenv 0=modulate, 1=add, 2=replace, 3=decal
} pc;

// per-view data (vkViewData_t, set VK_VIEW_SET in every 3D pipeline layout)
layout(set = 3, binding = 0) uniform ViewData
{
	mat4 projection; // Vulkan clip space (VK_SetProjectionMatrix)
	vec4 fogColor;   // rgb, w: density (exponential fog)
	vec4 fogParams;  // x: fog enabled, y: start, z: end, w: 1 = exponential (GL_EXP)
	vec4 clipPlane;  // portal/mirror eye-space clip plane, (0, 0, 0, 1) without one
} view;

layout(location = 0) in vec2 fragUV0;
layout(location = 1) in vec2 fragUV1;
layout(location = 2) in vec4 fragColor;
layout(location = 3) in float fragFogDepth;
layout(location = 4) in vec3 fragEyePos;
layout(location = 5) flat in uvec2 fragTextures;

layout(location = 0) out vec4 outColor;

void main()
{
	// renderer1's DrawMultitextured(): unit 0 is base * vertex color
	// (GL_MODULATE), unit 1 combines with it per shader->multitextureEnv.
	vec4 prev  = BindlessTexture(fragTextures.x, fragUV0) * fragColor;
	vec4 tex1  = BindlessTexture(fragTextures.y, fragUV1);
	vec4 color;

	if (pc.alphaTest.y < 0.5)
	{
		color = prev * tex1;
	}
	else if (pc.alphaTest.y < 1.5)
	{
		color = vec4(prev.rgb + tex1.rgb, prev.a * tex1.a);
	}
	else if (pc.alphaTest.y < 2.5)
	{
		color = tex1;
	}
	else
	{
		color = vec4(mix(prev.rgb, tex1.rgb, tex1.a), prev.a);
	}

	// Portal/mirror clip plane (see tr3d.frag.glsl for details).
	if (dot(fragEyePos, view.clipPlane.xyz) + view.clipPlane.w < 0.0)
	{
		discard;
	}

	if (pc.alphaTest.x > 0.5)
	{
		if (pc.alphaTest.x < 1.5 && color.a <= 0.0)
		{
			discard;
		}
		else if (pc.alphaTest.x >= 1.5 && pc.alphaTest.x < 2.5 && color.a >= 0.5)
		{
			discard;
		}
		else if (pc.alphaTest.x >= 2.5 && color.a < 0.5)
		{
			discard;
		}
	}

	if (view.fogParams.x > 0.5)
	{
		float fogFactor;

		if (view.fogParams.w > 0.5)
		{
			// GL_EXP: f = e^(-density * z)
			fogFactor = clamp(exp(-view.fogColor.w * fragFogDepth), 0.0, 1.0);
		}
		else
		{
			// GL_LINEAR: f = (end - z) / (end - start)
			fogFactor = clamp((view.fogParams.z - fragFogDepth) / max(view.fogParams.z - view.fogParams.y, 0.001), 0.0, 1.0);
		}

		color.rgb = mix(view.fogColor.rgb, color.rgb, fogFactor);
	}

	outColor = color;
}
