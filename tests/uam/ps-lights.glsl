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
// Lights on a surface with relief, each one with its test, as in the scene of a game
void main() {
    vec4 paint = texture(image, across.xy);
    vec3 relief = texture(image, across.zw).xyz * 2.0 - 1.0;
    vec3 n = normalize(normal.xyz), t = normalize(tangent.xyz - n * dot(n, tangent.xyz)), b = cross(n, t);
    n = normalize(t * relief.x + b * relief.y + n * (abs(relief.z) + 0.5));
    vec3 light = numbers.at[0].xyz * 0.2, shine = vec3(0.0);
    vec3 eye = normalize(vec3(0.0, 0.0, 3.0) - world.xyz);
    for (int i = 0; i < 4; ++i) {
        vec3 to = numbers.at[1 + i * 2].xyz * 2.0 - 1.0 - world.xyz;
        float far = dot(to, to);
        if (far < 6.0) {
            vec3 l = to * inversesqrt(far + 0.01);
            float amount = max(dot(n, l), 0.0) / (1.0 + far);
            light += numbers.at[2 + i * 2].xyz * amount;
            shine += numbers.at[2 + i * 2].xyz * pow(max(dot(n, normalize(l + eye)), 0.0), 24.0) * amount;
        }
    }
    float near = texture(image, world.xy * 0.5 + 0.5).x;
    if (near < world.z + 0.6) light *= 0.6 + 0.4 * normal.w;
    float edge = 1.0 - max(dot(n, eye), 0.0);
    vec3 all = paint.xyz * color.xyz * light + shine + edge * edge * 0.25 * color.zyx;
    float fog = clamp(world.z * 0.3 + tangent.w * 0.2 + 0.1, 0.0, 1.0);
    result = vec4(clamp(mix(all, numbers.at[12].xyz, fog), 0.0, 1.0), 0.6 + 0.2 * color.w);
}
