#version 460
// SPDX-License-Identifier: GPL-2.0-or-later
// A spinning triangle in the lower right corner.
layout (location = 0) out vec3 color;
layout (std140, binding = 0) uniform Frame { float seconds; } frame;
void main()
{
    const vec3 colors[3] = vec3[](vec3(1.0, 0.45, 0.1), vec3(1.0, 0.85, 0.2), vec3(0.9, 0.15, 0.25));
    float angle = frame.seconds + float(gl_VertexID) * 2.0943951;
    gl_Position = vec4(0.68 + 0.2 * sin(angle), -0.45 + 0.3555556 * cos(angle), 0.0, 1.0);
    color = colors[gl_VertexID];
}
