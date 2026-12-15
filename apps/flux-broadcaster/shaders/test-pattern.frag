#version 440

/* Placeholder picture until the engine composes real scenes: pattern 0 is
 * colour bars (program), pattern 1 a framing grid (preview). Both move, so a
 * stalled render loop is visible at once. */

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 frag_color;

layout(std140, binding = 0) uniform Frame {
    float time;
    float aspect;
    float ndc_y_up;
    float pattern;
};

vec3 bars(vec2 uv)
{
    const vec3 top[7] = vec3[7](
        vec3(0.75, 0.75, 0.75), vec3(0.75, 0.75, 0.0), vec3(0.0, 0.75, 0.75), vec3(0.0, 0.75, 0.0),
        vec3(0.75, 0.0, 0.75), vec3(0.75, 0.0, 0.0), vec3(0.0, 0.0, 0.75));
    int index = clamp(int(uv.x * 7.0), 0, 6);
    if (uv.y < 0.67)
        return top[index];
    if (uv.y < 0.75)
        return top[6 - index] * (index % 2 == 0 ? 1.0 : 0.15);
    /* Bottom strip: a luma ramp. */
    return vec3(uv.x);
}

vec3 grid(vec2 uv)
{
    vec2 p = vec2(uv.x * aspect, uv.y) * 12.0;
    vec2 cell = abs(fract(p) - 0.5);
    float line = 1.0 - smoothstep(0.47, 0.49, max(cell.x, cell.y));
    vec3 base = mix(vec3(0.07, 0.08, 0.11), vec3(0.10, 0.16, 0.26), uv.y);
    /* Title-safe (90%) and action-safe (93%) frames. */
    vec2 edge = abs(uv - 0.5) * 2.0;
    float safe = step(0.895, max(edge.x, edge.y)) * (1.0 - step(0.905, max(edge.x, edge.y)));
    return base + (1.0 - line) * 0.06 + safe * vec3(0.17, 0.49, 0.91) * 0.8;
}

void main()
{
    vec3 color = pattern < 0.5 ? bars(v_uv) : grid(v_uv);

    /* A sweep line and a circle orbiting the centre. */
    float sweep = fract(time * 0.25);
    color += vec3(0.6) * (1.0 - smoothstep(0.0, 0.004, abs(v_uv.x - sweep)));
    vec2 centre = vec2(0.5 + 0.3 * cos(time), 0.5 + 0.3 * sin(time) * aspect) ;
    vec2 d = (v_uv - centre) * vec2(aspect, 1.0);
    float ring = 1.0 - smoothstep(0.004, 0.008, abs(length(d) - 0.06));
    color = mix(color, vec3(1.0), ring);

    frag_color = vec4(color, 1.0);
}
