// per-view data (vkViewData_t), included by every 3D shader
layout(set = 3, binding = 0) uniform ViewData
{
	mat4 projection; // Vulkan clip space (VK_SetProjectionMatrix)
	vec4 fogColor;   // rgb, w: density (exponential fog)
	vec4 fogParams;  // x: fog enabled, y: start, z: end, w: 1 = exponential (GL_EXP)
	vec4 clipPlane;  // portal/mirror eye-space clip plane, (0, 0, 0, 1) without one
} view;
