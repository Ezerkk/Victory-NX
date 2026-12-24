#version 460
// As a character of a game: each corner follows four bones, that are constants found by a number of the corner
layout(location = 0) in vec4 place;  // x, y, and the number of the corner in z
layout(location = 1) in uvec4 bone;
layout(location = 2) in vec4 weight;
layout(location = 0) out vec4 color;
layout(location = 1) out vec4 normal;
layout(location = 2) out vec4 tangent;
layout(location = 3) out vec4 across;
layout(location = 4) out vec4 world;
layout(location = 5) flat out ivec4 kind;
layout(std140, binding = 0) uniform Bones { vec4 at[192]; } bones;
void main() {
    vec4 x = vec4(0.0), y = vec4(0.0), z = vec4(0.0);
    for (int i = 0; i < 4; ++i) {
        uint n = (bone[i] & 63u) * 3u;
        x += bones.at[n] * weight[i];
        y += bones.at[n + 1u] * weight[i];
        z += bones.at[n + 2u] * weight[i];
    }
    vec4 from = vec4(place.xy, 0.25 * sin(place.x * 5.0) * cos(place.y * 4.0), 1.0);
    vec3 to = vec3(dot(x, from), dot(y, from), dot(z, from));
    float layer = float(gl_InstanceID), w = 1.5 + 0.5 * to.z + 0.1 * layer;
    gl_Position = vec4(to.xy * w, 0.5 * w, w);
    vec3 up = normalize(vec3(-cos(place.x * 5.0), sin(place.y * 4.0), 2.0));
    normal = vec4(dot(x.xyz, up), dot(y.xyz, up), dot(z.xyz, up), clamp(place.x * 0.5 + 0.5, 0.0, 1.0));
    tangent = vec4(normalize(x.xyz + vec3(0.001)), place.y);
    across = vec4(place.xy * 2.0 + layer * 0.25, place.yx * 5.0);
    world = vec4(to, layer * 0.2);
    color = vec4(0.5) + 0.5 * vec4(sin(place.x * 9.0), cos(place.y * 7.0), sin(place.x * 3.0 + place.y), 0.4);
    kind = ivec4(int(place.x * 8.0 + 8.0), int(layer), int(place.y * 4.0 + 4.0), 3);
}
