#version 450

// Single-texture 3D vertex shader for rgbGen lightingDiffuse stages
// (models): computes renderer1's RB_CalcDiffuseColor() per vertex from the
// model-space normal instead of the CPU. The CPU table (entityLightInt,
// R_SetupEntityLighting) holds ambient + j / 63 * directed, clamped to 255,
// for j = 0..63, and each vertex picks entry (int)(64 * dot(normal,
// lightDir)) clamped to 0..63. Alpha still comes from the vertex color
// (alphaGen runs on the CPU).

layout(push_constant) uniform PushConstants
{
	vec4 modelView[3]; // model-view matrix rows 1-3 (row 4 is 0 0 0 1)
	vec4 alphaTest;
	vec4 lightDir;  // entity lightDir (model space), w unused
	vec4 ambient;   // entity ambientLight (0..255), w unused
	vec4 directed;  // entity directedLight (0..255), w unused
} pc;

// per-view data (vkViewData_t, set VK_VIEW_SET in every 3D pipeline layout)
layout(set = 3, binding = 0) uniform ViewData
{
	mat4 projection; // Vulkan clip space (VK_SetProjectionMatrix)
	vec4 fogColor;   // rgb, w: density (exponential fog)
	vec4 fogParams;  // x: fog enabled, y: start, z: end, w: 1 = exponential (GL_EXP)
	vec4 clipPlane;  // portal/mirror eye-space clip plane, (0, 0, 0, 1) without one
} view;

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec2 inUV;
layout(location = 2) in vec4 inColor;
layout(location = 3) in vec3 inNormal;

layout(location = 0) out vec2 fragUV;
layout(location = 1) out vec4 fragColor;
layout(location = 2) out float fragFogDepth;
layout(location = 3) out vec3 fragEyePos;

// every pass computes the position the same way (depthFunc equal stages)
invariant gl_Position;

void main()
{
	int  dp    = clamp(int(64.0 * dot(inNormal, pc.lightDir.xyz)), 0, 63);
	vec3 light = min(floor(pc.ambient.rgb + (float(dp) / 63.0) * pc.directed.rgb), vec3(255.0));

	precise vec3 eyePos = vec3(dot(pc.modelView[0], vec4(inPos, 1.0)), dot(pc.modelView[1], vec4(inPos, 1.0)), dot(pc.modelView[2], vec4(inPos, 1.0)));
	gl_Position  = view.projection * vec4(eyePos, 1.0);
	fragUV       = inUV;
	fragColor    = vec4(light / 255.0, inColor.a);
	fragEyePos   = eyePos;
	fragFogDepth = -fragEyePos.z;
}
