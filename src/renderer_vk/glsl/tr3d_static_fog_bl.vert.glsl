#version 450

// Fog pass of a merged world batch (RB_FogPass on a GPU-culled group):
// renderer1's RB_CalcFogTexCoords() per vertex from the fog volume's s/t
// vectors in the draw's entry, with its constant color (colorAdd, colorMul
// 0) and tr.fogImage as the texture.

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
layout(location = 1) in vec2 inUV;
layout(location = 2) in vec4 inColor;

layout(location = 0) out vec2 fragUV;
layout(location = 1) out vec4 fragColor;
layout(location = 2) out float fragFogDepth;
layout(location = 3) out vec3 fragEyePos;
layout(location = 4) flat out uint fragTexture;

float Dot3(vec3 a, vec3 b)
{
	precise float r = a.x * b.x + a.y * b.y + a.z * b.z;

	return r;
}

// every pass computes the position the same way (depthFunc equal stages)
invariant gl_Position;

void main()
{
	WorldDraw d = draws[gl_InstanceIndex];

	precise vec3 eyePos = vec3(dot(pc.modelView[0], vec4(inPos, 1.0)), dot(pc.modelView[1], vec4(inPos, 1.0)), dot(pc.modelView[2], vec4(inPos, 1.0)));
	gl_Position  = view.projection * vec4(eyePos, 1.0);
	precise float fogS = Dot3(inPos, d.fogS.xyz) + d.fogS.w;
	precise float fogT = Dot3(inPos, d.fogT.xyz) + d.fogT.w;

	fogT        += d.fogEye.x;
	fragUV       = vec2(fogS, fogT);
	fragColor    = inColor * d.colorMul + d.colorAdd;
	fragEyePos   = eyePos;
	fragFogDepth = -fragEyePos.z;
	fragTexture  = d.textures.x;
}
