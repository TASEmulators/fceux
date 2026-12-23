#version 440

layout(location = 0) in vec2 v_texCoord;

layout(location = 0) out vec4 fragColor;

layout(binding = 1) uniform sampler2D tex;

void main()
{
	// Pixels are uploaded as ARGB32 words (BGRA bytes) into an RGBA8 texture
	fragColor = texture(tex, v_texCoord).bgra;
}
