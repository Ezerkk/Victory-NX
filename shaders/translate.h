// SPDX-License-Identifier: GPL-2.0-or-later
// A shader of the PS4 into GLSL for UAM. Adapted from switch/gpulib/shim/gow3_shader_internal.h of OlympusPort, by KaueSantosOFC.
#pragma once
#include <memory>
#include <string>
#include <vector>
#include "shader_recompiler/info.h"
#include "shader_recompiler/runtime_info.h"
#include "video_core/amdgpu/regs.h"
#include "position.h"
#include "shaders.h"

namespace Shaders {
using Shader::HwStage;

enum class Kind : uint8_t { Flat, Array, Volume, Cube, Shadow };
struct Texture {
    int unit;    /* the combined sampler in the GLSL */
    int image;   /* in Info::images */
    int sampler; /* in Info::samplers; -1: read without one */
    Kind kind;   /* the type of the sampler */
};
struct Image { /* written by the shader */
    int unit;
    int image; /* in Info::images */
};
struct Stage {
    std::unique_ptr<Shader::Info> info; /* where each resource is, in the user data and in memory */
    Shader::RuntimeInfo runtime{};
    std::string glsl;
    std::vector<int> buffers; /* the storage buffers in use: their numbers in Info::buffers */
    std::vector<int> constants; /* the ones that are uniform blocks, with their number + FirstConstants */
    std::vector<Texture> textures;
    std::vector<Image> images;
    std::vector<int> outputs; /* the locations it writes */
    bool uses_base_instance = false;
    bool only_colors = false; /* Video::OnlyColors, of a pixel shader */
    Position position; /* of a vertex shader */
};
/* The stage that the registers choose. Throws what it cannot translate. */
Stage Translate(const AmdGpu::Regs& regs, HwStage stage);
} // namespace Shaders
