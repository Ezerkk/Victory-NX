#version 460
layout(location = 0) in vec4 color;
layout(location = 1) in vec4 normal;
layout(location = 2) in vec4 tangent;
layout(location = 3) in vec4 across;
layout(location = 4) in vec4 world;
layout(location = 5) flat in ivec4 kind;
layout(location = 0) out vec4 result;
layout(binding = 0) uniform sampler2D image;
layout(std140, binding = 0) uniform Numbers { vec4 at[64]; } numbers;
// The same inputs and the same tests in many parts, and points that are thrown away
void main() {
    vec4 sum = color * 0.5;
    bool low = world.x < across.y * 0.1, high = !(normal.x < tangent.y);
    if (low) sum += texture(image, across.xy) * normal.z; else sum.xy += across.xy * 0.05;
    if (high) sum.zw += across.zw * 0.02 + world.xy * 0.1; else sum.xw -= normal.xy * 0.1;
    if (low) sum.y += clamp(across.x * normal.y + world.z, 0.0, 1.0) * 0.3;
    if (low && high) sum *= numbers.at[(kind.x & 15) + 1]; else if (color.x > normal.w) sum += numbers.at[kind.z & 7] * 0.2;
    for (int i = 0; i < 3; ++i) if (world.y > float(i) * 0.4 - 0.5) sum.xyz += normal.xyz * 0.05 * color.y; else sum.z += across.x * 0.01;
    if (fract(across.x * 8.0) < 0.1 && color.y > 0.5) discard;
    if (!low) sum.x += min(max(world.x + normal.w, 0.0), 1.0) * 0.2;
    if (high) sum.y -= float(kind.w * -3 + kind.y * -5) * 0.01;
    result = clamp(vec4(abs(sum.xyz), 0.5 + sum.w * 0.25), 0.0, 1.0);
}
