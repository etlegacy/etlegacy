#version 450

// tr3d_lm_static.vert for merged world batches (bindless textures,
// multi-draw indirect): the stage's colors and texture slots come from the
// draw's entry in the per-draw buffer instead of push constants.

layout(push_constant) uniform PushConstants
{
	vec4 modelView[3]; // model-view matrix rows 1-3 (row 4 is 0 0 0 1)
	vec4 alphaTest;
} pc;

// per-view data (vkViewData_t, set VK_VIEW_SET in every 3D pipeline layout)
layout(set = 3, binding = 0) uniform ViewData
{
	mat4 projection; // Vulkan clip space (VK_SetProjectionMatrix)
	vec4 fogColor;   // rgb, w: density (exponential fog)
	vec4 fogParams;  // x: fog enabled, y: start, z: end, w: 1 = exponential (GL_EXP)
	vec4 clipPlane;  // portal/mirror eye-space clip plane, (0, 0, 0, 1) without one
} view;

// per-draw data of a merged world batch (VK_FlushWorldBatch), indexed by
// the draw's firstInstance: bindless texture slots and the stage's
// color = vertex color * colorMul + colorAdd (VK_StaticStageColor)
struct WorldDraw
{
	uvec4 textures; // x: base, y: lightmap
	vec4  colorMul;
	vec4  colorAdd;
	vec4  fogS;     // fog pass texcoords (RB_CalcFogTexCoordParams):
	vec4  fogT;     // s = dot(pos, fogS) + fogS.w, t = dot(pos, fogT) + fogT.w + fogEye.x
	vec4  fogEye;
};

layout(std430, set = 1, binding = 0) readonly buffer WorldDraws
{
	WorldDraw draws[];
};

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec2 inUV0;
layout(location = 2) in vec2 inUV1;
layout(location = 3) in vec4 inColor;

layout(location = 0) out vec2 fragUV0;
layout(location = 1) out vec2 fragUV1;
layout(location = 2) out vec4 fragColor;
layout(location = 3) out float fragFogDepth;
layout(location = 4) out vec3 fragEyePos;
layout(location = 5) flat out uvec2 fragTextures;

// every pass computes the position the same way (depthFunc equal stages)
invariant gl_Position;

void main()
{
	WorldDraw d = draws[gl_InstanceIndex];

	precise vec3 eyePos = vec3(dot(pc.modelView[0], vec4(inPos, 1.0)), dot(pc.modelView[1], vec4(inPos, 1.0)), dot(pc.modelView[2], vec4(inPos, 1.0)));
	gl_Position  = view.projection * vec4(eyePos, 1.0);
	fragUV0      = inUV0;
	fragUV1      = inUV1;
	fragColor    = inColor * d.colorMul + d.colorAdd;
	fragEyePos   = eyePos;
	fragFogDepth = -fragEyePos.z;
	fragTextures = d.textures.xy;
}
