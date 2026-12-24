#version 460
// What the optimizations look for: the same input in several parts, the same test again, limits to 0..1, not (a < b)
layout(location = 0) in vec4 a;
layout(location = 1) in vec4 b;
layout(location = 2) flat in ivec4 k;
layout(location = 0) out vec4 color;
layout(location = 1) out vec4 other;
layout(binding = 0) uniform sampler2D image;
layout(std140, binding = 0) uniform Numbers { vec4 at[64]; } numbers;
void main() {
    vec4 sum = vec4(0.0);
    bool low = a.x < b.x, big = !(a.y < b.y);
    if (low) sum += texture(image, a.xy) * b.z;
    if (big) sum.xy += a.xy * b.zw; else sum.zw -= a.xy + b.zw;
    if (low) sum.y += clamp(a.x * b.y + a.z, 0.0, 1.0);
    if (!low) sum.x -= min(max(b.x + a.w, 0.0), 1.0);
    for (int i = 0; i < 4; ++i) if (a.z > float(i) * 0.5) sum += numbers.at[(k.x & 15) + i] * a.w; else sum.z += a.z;
    if (low && !(b.w > a.w)) sum.w = clamp(a.w, 0.0, 1.0);
    if (sum.w < -1.0e6) discard;
    color = sum;
    other = vec4(float(k.y * -3), float(k.z * -5), float(k.w * -2), big ? 1.0 : 0.0) + a;
}
