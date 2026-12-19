#version 460
// SPDX-License-Identifier: GPL-2.0-or-later
// The page of text over a slow gradient.
layout (location = 0) in vec2 position;
layout (location = 0) out vec4 color;
layout (binding = 0) uniform sampler2D page;
layout (std140, binding = 0) uniform Frame { float seconds; } frame;
void main()
{
    float wave = 0.5 + 0.5 * sin(frame.seconds * 0.6 + position.x * 3.0 + position.y * 2.0);
    vec3 background = mix(vec3(0.03, 0.05, 0.12), vec3(0.10, 0.08, 0.22), wave);
    vec4 text = texture(page, position);
    color = vec4(mix(background, text.rgb, text.a), 1.0);
}
