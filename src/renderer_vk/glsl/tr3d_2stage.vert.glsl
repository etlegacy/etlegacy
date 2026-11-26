#version 450

// Two-stage 3D vertex shader (VK_Draw3DTwoStage): passes both stages'
// texture coords and colors (computed on the CPU by ComputeColors() /
// ComputeTexCoords(), as for a single stage) to tr3d_2stage.frag, which
// blends stage 1 over stage 0 in one draw.

layout(push_constant) uniform PushConstants
{
	vec4 modelView[3]; // model-view matrix rows 1-3 (row 4 is 0 0 0 1)
	vec4 alphaTest;
	vec4 blend1;    // stage 1 blendFunc: x = GLS_SRCBLEND_*, y = GLS_DSTBLEND_* >> 4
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
layout(location = 1) in vec2 inUV0;
layout(location = 2) in vec2 inUV1;
layout(location = 3) in vec4 inColor0;
layout(location = 4) in vec4 inColor1;

layout(location = 0) out vec2 fragUV0;
layout(location = 1) out vec2 fragUV1;
layout(location = 2) out vec4 fragColor0;
layout(location = 3) out vec4 fragColor1;
layout(location = 4) out float fragFogDepth;
layout(location = 5) out vec3 fragEyePos;

// every pass computes the position the same way (depthFunc equal stages)
invariant gl_Position;

void main()
{
	precise vec3 eyePos = vec3(dot(pc.modelView[0], vec4(inPos, 1.0)), dot(pc.modelView[1], vec4(inPos, 1.0)), dot(pc.modelView[2], vec4(inPos, 1.0)));
	gl_Position  = view.projection * vec4(eyePos, 1.0);
	fragUV0      = inUV0;
	fragUV1      = inUV1;
	fragColor0   = inColor0;
	fragColor1   = inColor1;
	fragEyePos   = eyePos;
	fragFogDepth = -fragEyePos.z;
}
