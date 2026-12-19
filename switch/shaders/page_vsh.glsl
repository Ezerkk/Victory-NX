#version 460
// SPDX-License-Identifier: GPL-2.0-or-later
// One triangle that covers the screen.
layout (location = 0) out vec2 position;
void main()
{
    position = vec2(gl_VertexID == 1 ? 2.0 : 0.0, gl_VertexID == 2 ? 2.0 : 0.0);
    gl_Position = vec4(position.x * 2.0 - 1.0, 1.0 - position.y * 2.0, 0.0, 1.0);
}
