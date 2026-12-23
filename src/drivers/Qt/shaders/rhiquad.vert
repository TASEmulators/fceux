#version 440

// xy: position in normalized device coordinates (y up), zw: texture coordinate
layout(location = 0) in vec4 vertex;

layout(location = 0) out vec2 v_texCoord;

layout(std140, binding = 0) uniform buf
{
	mat4 clipSpaceCorr;
};

void main()
{
	v_texCoord = vertex.zw;
	gl_Position = clipSpaceCorr * vec4(vertex.xy, 0.0, 1.0);
}
