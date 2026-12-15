#version 440

/* A triangle that covers the whole target; no vertex buffer. */

layout(location = 0) out vec2 v_uv;

layout(std140, binding = 0) uniform Frame {
    float time;
    float aspect;
    float ndc_y_up;
    float pattern;
};

void main()
{
    vec2 position = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    v_uv = position;
    vec2 ndc = position * 2.0 - 1.0;
    /* uv (0,0) is the top-left of the picture on every backend. */
    ndc.y = ndc_y_up > 0.5 ? -ndc.y : ndc.y;
    gl_Position = vec4(ndc, 0.0, 1.0);
}
