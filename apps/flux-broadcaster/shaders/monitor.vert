#version 440

/* A triangle covering the monitor; uv (0,0) is the picture's top-left on
 * every backend. */

layout(location = 0) out vec2 v_uv;

layout(std140, binding = 0) uniform Frame {
    float ndc_y_up;
};

void main()
{
    vec2 position = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    v_uv = position;
    vec2 ndc = position * 2.0 - 1.0;
    ndc.y = ndc_y_up > 0.5 ? -ndc.y : ndc.y;
    gl_Position = vec4(ndc, 0.0, 1.0);
}
