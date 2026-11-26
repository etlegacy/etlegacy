#version 450

// Static 3D geometry fragment shader (single texture).
// Samples the bound texture and modulates it by the per-vertex color
// (rgbGen/alphaGen already baked in by ComputeColors()); optionally
// discards fragments to emulate the legacy GL_ALPHA_TEST modes, since
// Vulkan has no fixed-function alpha test.

layout(push_constant) uniform PushConstants
{
	vec4 modelView[3]; // model-view matrix rows 1-3 (row 4 is 0 0 0 1)
	vec4 alphaTest; // x: 0=off, 1=GT_0, 2=LT_80, 3=GE_80
} pc;

// per-view data (vkViewData_t, set VK_VIEW_SET in every 3D pipeline layout)
layout(set = 3, binding = 0) uniform ViewData
{
	mat4 projection; // Vulkan clip space (VK_SetProjectionMatrix)
	vec4 fogColor;   // rgb, w: density (exponential fog)
	vec4 fogParams;  // x: fog enabled, y: start, z: end, w: 1 = exponential (GL_EXP)
	vec4 clipPlane;  // portal/mirror eye-space clip plane, (0, 0, 0, 1) without one
} view;

layout(binding = 0) uniform sampler2D uTexture;

layout(location = 0) in vec2 fragUV;
layout(location = 1) in vec4 fragColor;
layout(location = 2) in float fragFogDepth;
layout(location = 3) in vec3 fragEyePos;

layout(location = 0) out vec4 outColor;

void main()
{
	vec4 color = texture(uTexture, fragUV) * fragColor;

	// Portal/mirror clip plane — replicates
	// GL_CLIP_PLANE0's semantics (discard fragments on the plane's
	// negative side) since Vulkan has no portable fixed-function
	// equivalent.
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
