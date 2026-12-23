// SPDX-License-Identifier: GPL-2.0-or-later
// What can be known of a translated shader from its text. When there is a doubt, the answer is the one that changes nothing.
#pragma once
#include <string>

namespace Video {
/* All that this pixel shader does is to give colors: where none is written, the draw is the same without it */
inline bool OnlyColors(const std::string& glsl) {
    for (const char* word : {"discard", "demote", "gl_FragDepth", "gl_SampleMask", "gl_FragStencilRef", "image", "atomic"})
        if (glsl.find(word) != std::string::npos) return false;
    static const std::string buffer = " buffer ", readonly = "readonly";
    for (size_t at = 0; (at = glsl.find(buffer, at)) != std::string::npos; ++at)
        if (at < readonly.size() || glsl.compare(at - readonly.size(), readonly.size(), readonly)) return false;
    return true;
}
/* It reads the texture of this unit by pixels, or asks for its size: another size would give something else */
inline bool InPixels(const std::string& glsl, int unit) {
    for (const char* function : {"texelFetch(tex", "texelFetchOffset(tex", "textureSize(tex"})
        if (glsl.find(function + std::to_string(unit) + ",") != std::string::npos) return true;
    return false;
}
} // namespace Video
