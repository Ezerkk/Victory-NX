// SPDX-License-Identifier: GPL-2.0-or-later
// A translated shader as bytes, for the card: the next time it does not have to be translated
#pragma once
#include <cstdint>
#include <optional>
#include <vector>
#include "shader_recompiler/frontend/fetch_shader.h"
#include "translate.h"

namespace Shaders {
using Fetch = std::optional<Shader::Gcn::FetchShaderData>;
/* Everything but the GLSL, `runtime` and what only the translation itself uses of `info`. In `info` come back the resources
 * and how to find them: who loads it still has to say where the user data is, and to call RefreshFlatBuf. */
std::vector<uint8_t> Save(const Stage& stage, const Fetch& fetch);
bool Load(const uint8_t* data, size_t size, Stage& stage, Fetch& fetch); /* false: these bytes are of something else */
/* Another number when any source of the translator changed: what it saved before is no longer good */
uint64_t TranslatorVersion();
} // namespace Shaders
