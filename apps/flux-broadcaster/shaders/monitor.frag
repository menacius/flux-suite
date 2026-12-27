#version 440

/* Draws an engine output texture (program or preview). */

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 frag_color;

layout(binding = 1) uniform sampler2D picture;

void main()
{
    frag_color = vec4(texture(picture, v_uv).rgb, 1.0);
}
