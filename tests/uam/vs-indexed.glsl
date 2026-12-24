#version 460
// Constants found by a number of the vertex, as in the characters
layout(location = 0) in vec4 place;
layout(location = 1) in uvec4 bone;
layout(location = 0) out vec4 color;
layout(std140, binding = 0) uniform Numbers { vec4 at[256]; } numbers;
void main() {
    vec4 result = vec4(0.0);
    for (int i = 0; i < 4; ++i) {
        uint n = (bone[i] & 63u) * 3u;
        result.xyz += vec3(dot(numbers.at[n], place), dot(numbers.at[n + 1u], place), dot(numbers.at[n + 2u], place));
    }
    gl_Position = vec4(result.xyz, 1.0);
    color = clamp(result, 0.0, 1.0) + numbers.at[uint(place.x > 0.0)];
}
