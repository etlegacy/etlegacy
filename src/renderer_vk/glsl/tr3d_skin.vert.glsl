#version 450

// GPU-skinned MDM vertex shader (single texture): skins the skin buffer's
// vertex with the surface's bones, as renderer1's RB_MDM_SurfaceAnim() does
// on the CPU (position: sum of weight * bone * offset; normal: rotated by
// the first weight's bone), then colors it like tr3d_diffuse.vert. Constant
// rgbGen stages come in with lightDir 0, so the table lookup yields
// floor(ambient) = that color; lightDir.w is the stage's constant alpha.
// Fog pass (alphaTest.y 2): fog texcoords from the parameters in the env
// slots, color from the constant color path.
// tcGen environment (alphaTest.y 1): RB_CalcEnvironmentTexCoords() with the
// batch's parameters from set 2.

layout(push_constant) uniform PushConstants
{
	vec4 modelView[3]; // model-view matrix rows 1-3 (row 4 is 0 0 0 1)
	vec4 alphaTest; // y: 1 tcGen environment, 2 fog pass
	vec4 lightDir;  // entity lightDir (model space), w = stage alpha
	vec4 ambient;   // entity ambientLight or constant color (0..255)
	vec4 directed;  // entity directedLight (0..255)
} pc;

// per-view data (vkViewData_t, set VK_VIEW_SET in every 3D pipeline layout)
layout(set = 3, binding = 0) uniform ViewData
{
	mat4 projection; // Vulkan clip space (VK_SetProjectionMatrix)
	vec4 fogColor;   // rgb, w: density (exponential fog)
	vec4 fogParams;  // x: fog enabled, y: start, z: end, w: 1 = exponential (GL_EXP)
	vec4 clipPlane;  // portal/mirror eye-space clip plane, (0, 0, 0, 1) without one
} view;

// one surface's bones, indexed by the surface-local bone of each weight:
// rows[3 * b + r] = (matrix[r][0..2], translation[r])
layout(set = 1, binding = 0) uniform Bones
{
	vec4 rows[3 * 256];
} bones;

// view origin (model space) + sAdjust, axis row 1 * 0.5 + tAdjust, axis row 2 * 0.5
layout(set = 2, binding = 0) uniform EnvParams
{
	vec4 p[3];
} env;

layout(location = 0) in vec2 inUV;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in uvec4 inBones;
layout(location = 3) in vec4 inWeights;
layout(location = 4) in vec3 inOffset0;
layout(location = 5) in vec3 inOffset1;
layout(location = 6) in vec3 inOffset2;
layout(location = 7) in vec3 inOffset3;
layout(location = 8) in uvec4 inBones2;   // second weight set (vertices with 5-8 weights)
layout(location = 9) in vec4 inWeights2;
layout(location = 10) in vec3 inOffset4;
layout(location = 11) in vec3 inOffset5;
layout(location = 12) in vec3 inOffset6;
layout(location = 13) in vec3 inOffset7;

layout(location = 0) out vec2 fragUV;
layout(location = 1) out vec4 fragColor;
layout(location = 2) out float fragFogDepth;
layout(location = 3) out vec3 fragEyePos;

float QRsqrt(float f)
{
	precise float x2 = f * 0.5;
	precise float y  = intBitsToFloat(0x5f3759df - (floatBitsToInt(f) >> 1));

	return y * (1.5 - (x2 * y * y));
}

float Dot3(vec3 a, vec3 b)
{
	precise float d = a.x * b.x + a.y * b.y + a.z * b.z;

	return d;
}

vec3 BonePoint(uint b, vec3 offset)
{
	vec4 p = vec4(offset, 1.0);

	return vec3(dot(bones.rows[3u * b], p), dot(bones.rows[3u * b + 1u], p), dot(bones.rows[3u * b + 2u], p));
}

// every pass computes the position the same way (depthFunc equal stages)
invariant gl_Position;

void main()
{
	vec3 pos = inWeights.x * BonePoint(inBones.x, inOffset0) +
	           inWeights.y * BonePoint(inBones.y, inOffset1) +
	           inWeights.z * BonePoint(inBones.z, inOffset2) +
	           inWeights.w * BonePoint(inBones.w, inOffset3);
	// weights 5-8, added in the same order as on the CPU
	if (inWeights2.x != 0.0)
	{
		pos = pos + inWeights2.x * BonePoint(inBones2.x, inOffset4) +
		      inWeights2.y * BonePoint(inBones2.y, inOffset5) +
		      inWeights2.z * BonePoint(inBones2.z, inOffset6) +
		      inWeights2.w * BonePoint(inBones2.w, inOffset7);
	}
	uint b      = 3u * inBones.x;
	vec3 normal = vec3(dot(bones.rows[b].xyz, inNormal), dot(bones.rows[b + 1u].xyz, inNormal), dot(bones.rows[b + 2u].xyz, inNormal));

	int  dp    = clamp(int(64.0 * dot(normal, pc.lightDir.xyz)), 0, 63);
	vec3 light = min(floor(pc.ambient.rgb + (float(dp) / 63.0) * pc.directed.rgb), vec3(255.0));

	if (pc.alphaTest.y > 1.5)
	{
		// fog pass (RB_FogPass): RB_CalcFogTexCoords() from the fog volume's
		// s/t vectors and eye term (RB_CalcFogTexCoordParams) in the env slots
		precise float fogS = Dot3(pos, env.p[0].xyz) + env.p[0].w;
		precise float fogT = Dot3(pos, env.p[1].xyz) + env.p[1].w;

		fogT  += env.p[2].x;
		fragUV = vec2(fogS, fogT);
	}
	else if (pc.alphaTest.y > 0.5)
	{
		precise vec3  viewer = env.p[0].xyz - pos;
		precise float d2;
		precise vec3  reflected;

		viewer   *= QRsqrt(Dot3(viewer, viewer));
		d2        = 2.0 * Dot3(normal, viewer);
		reflected = normal * d2 - viewer;
		fragUV    = vec2(env.p[0].w + Dot3(reflected, env.p[1].xyz), env.p[1].w - Dot3(reflected, env.p[2].xyz));
	}
	else
	{
		fragUV = inUV;
	}

	precise vec3 eyePos = vec3(dot(pc.modelView[0], vec4(pos, 1.0)), dot(pc.modelView[1], vec4(pos, 1.0)), dot(pc.modelView[2], vec4(pos, 1.0)));
	gl_Position  = view.projection * vec4(eyePos, 1.0);
	fragColor    = vec4(light / 255.0, pc.lightDir.w);
	fragEyePos   = eyePos;
	fragFogDepth = -fragEyePos.z;
}
