#version 450

// Static 3D geometry vertex shader (single texture).
// view.projection already has the GL->Vulkan clip-space correction baked
// in (Y-flip + reversed-Z depth), computed CPU-side in VK_SetProjectionMatrix.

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

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec2 inUV;
layout(location = 2) in vec4 inColor;

layout(location = 0) out vec2 fragUV;
layout(location = 1) out vec4 fragColor;
layout(location = 2) out float fragFogDepth;
layout(location = 3) out vec3 fragEyePos;

// every pass computes the position the same way (depthFunc equal stages)
invariant gl_Position;

void main()
{
	precise vec3 eyePos = vec3(dot(pc.modelView[0], vec4(inPos, 1.0)), dot(pc.modelView[1], vec4(inPos, 1.0)), dot(pc.modelView[2], vec4(inPos, 1.0)));
	gl_Position  = view.projection * vec4(eyePos, 1.0);
	fragUV       = inUV;
	fragColor    = inColor;
	fragEyePos   = eyePos;
	// after the GL->Vulkan flip-matrix baked into modelView, the viewer
	// looks down -Z, so -eyePos.z is the (positive) distance from camera.
	fragFogDepth = -fragEyePos.z;
}
