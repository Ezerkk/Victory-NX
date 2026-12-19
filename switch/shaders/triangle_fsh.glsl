#version 460
// SPDX-License-Identifier: GPL-2.0-or-later
layout (location = 0) in vec3 color;
layout (location = 0) out vec4 result;
void main() { result = vec4(color, 1.0); }
