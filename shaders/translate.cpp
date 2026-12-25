// SPDX-License-Identifier: GPL-2.0-or-later
// A shader of the PS4 into GLSL for UAM, the compiler of deko3d. shadPS4's recompiler reads the code and writes SPIR-V,
// and SPIRV-Cross turns that into GLSL. Adapted from switch/gpulib/shim/gow3_shader.cpp and gow3_render_dk.cpp
// (AdaptForUam) of OlympusPort, by KaueSantosOFC; the runtime info is shadPS4's PipelineCache::BuildRuntimeInfo.
#include "translate.h"
#include "bounds.h"
#include "constants.h"
#include "glsl.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include "shader_recompiler/backend/spirv/emit_spirv.h"
#include "shader_recompiler/ir/passes/ir_passes.h"
#include "shader_recompiler/profile.h"
#include "shader_recompiler/recompiler.h"
#include "spirv_glsl.hpp"

namespace {

using Shader::HwStage;
using Shader::SwStage;
using Output = Shader::Output;

/* shadPS4's MapOutputs (vk_pipeline_cache.cpp) */
u32 MapOutputs(std::span<Shader::OutputMap, 3> outputs, const AmdGpu::VsOutputControl& ctl) {
    u32 num_outputs = 0;
    if (ctl.vs_out_misc_enable) {
        auto& misc_vec = outputs[num_outputs++];
        misc_vec[0] = ctl.use_vtx_point_size ? Output::PointSize : Output::None;
        misc_vec[1] = ctl.use_vtx_edge_flag ? Output::EdgeFlag
                                            : (ctl.use_vtx_gs_cut_flag ? Output::GsCutFlag : Output::None);
        misc_vec[2] = ctl.use_vtx_kill_flag
                          ? Output::KillFlag
                          : (ctl.use_vtx_render_target_idx ? Output::RenderTargetIndex : Output::None);
        misc_vec[3] = ctl.use_vtx_viewport_idx ? Output::ViewportIndex : Output::None;
    }
    static constexpr Output clip[8] = {Output::ClipDist0, Output::ClipDist1, Output::ClipDist2, Output::ClipDist3,
                                       Output::ClipDist4, Output::ClipDist5, Output::ClipDist6, Output::ClipDist7};
    static constexpr Output cull[8] = {Output::CullDist0, Output::CullDist1, Output::CullDist2, Output::CullDist3,
                                       Output::CullDist4, Output::CullDist5, Output::CullDist6, Output::CullDist7};
    for (u32 half = 0; half < 2; half++) {
        if (!(half ? ctl.vs_out_ccdist1_enable : ctl.vs_out_ccdist0_enable)) continue;
        auto& vec = outputs[num_outputs++];
        for (u32 i = 0; i < 4; i++) {
            const u32 d = half * 4 + i;
            vec[i] = ctl.IsClipDistEnabled(d) ? clip[d] : (ctl.IsCullDistEnabled(d) ? cull[d] : Output::None);
        }
    }
    return num_outputs;
}

/* What deko3d on the Tegra X1 offers to the recompiler */
const Shader::Profile& TegraProfile() {
    static const Shader::Profile profile = [] {
        Shader::Profile p{};
        p.max_viewport_width = 16384;
        p.max_viewport_height = 16384;
        p.max_shared_memory_size = 48 * 1024;
        p.supported_spirv = 0x00010300;
        p.subgroup_size = 32;
        p.support_float64 = true;
        p.needs_clip_distance_emulation = false;
        /* Maxwell does not interpolate three equal values exactly: an integer passed as a float comes out as 0.99999994 */
        p.needs_integer_interpolation_fix = true;
        return p;
    }();
    return profile;
}

template <typename P>
void BuildCommon(Shader::RuntimeInfo& info, const P& program) {
    info.props.num_user_data = program.settings.num_user_regs;
    info.props.num_input_vgprs = program.settings.vgpr_comp_cnt;
    info.props.num_allocated_vgprs = program.NumVgprs();
    info.props.fp_denorm_mode32 = program.settings.fp_denorm_mode32;
    info.props.fp_denorm_mode16_64 = program.settings.fp_denorm_mode64;
    info.props.fp_round_mode32 = program.settings.fp_round_mode32;
    info.props.fp_round_mode16_64 = program.settings.fp_round_mode64;
}

void BuildRuntimeInfo(Shader::RuntimeInfo& info, const AmdGpu::Regs& regs, HwStage stage) {
    const SwStage sw = stage == HwStage::Vertex ? SwStage::Vertex
                       : stage == HwStage::Fragment ? SwStage::Fragment
                                                    : SwStage::Compute;
    info.Initialize(stage, sw);
    switch (stage) {
    case HwStage::Vertex:
        BuildCommon(info, regs.vs_program);
        info.hw.vs.user_clip_plane_mask = regs.clipper_control.user_clip_plane_enable;
        info.hw.vs.num_outputs = MapOutputs(info.hw.vs.outputs, regs.vs_output_control);
        info.hw.vs.emulate_depth_negative_one_to_one = regs.clipper_control.clip_space == AmdGpu::ClipSpace::MinusWToW;
        info.hw.vs.clip_disable = regs.IsClipDisabled();
        info.sw.vs.step_rate_0 = regs.vgt_instance_step_rate_0;
        info.sw.vs.step_rate_1 = regs.vgt_instance_step_rate_1;
        break;
    case HwStage::Fragment: {
        BuildCommon(info, regs.ps_program);
        info.hw.fs.en_flags = regs.ps_input_ena;
        info.hw.fs.addr_flags = regs.ps_input_addr;
        info.hw.fs.num_inputs = regs.num_interp;
        info.hw.fs.front_face_all_bits = regs.barycentric_control.front_face_all_bits;
        info.hw.fs.num_samples = 1;
        info.hw.fs.z_export_format = regs.z_export_format;
        const u8 stencil = regs.depth_shader_control.stencil_op_val_export_enable |
                           regs.depth_shader_control.stencil_test_val_export_enable;
        info.hw.fs.mrtz_mask = regs.depth_shader_control.z_export_enable | (stencil << 1) |
                               (regs.depth_shader_control.mask_export_enable << 2) |
                               (regs.depth_shader_control.coverage_to_mask_enable << 3);
        for (u32 i = 0; i < regs.num_interp; i++) {
            const auto& in = regs.ps_inputs[i];
            info.hw.fs.inputs[i] = {
                .param_index = u8(in.input_offset),
                .is_default = bool(in.use_default),
                .is_flat = bool(in.flat_shade),
                .default_value = u8(in.default_value),
            };
        }
        for (u32 cb = 0; cb < Shader::MaxColorBuffers; cb++) {
            const auto& col = regs.color_buffers[cb];
            if (!col || !regs.color_target_mask.GetMask(cb)) continue;
            auto& out = info.hw.fs.color_buffers[cb];
            out.data_format = col.GetDataFmt();
            out.num_format = col.GetNumberFmt();
            out.num_conversion = col.GetNumberConversion();
            out.export_format = regs.color_export_format.GetFormat(cb);
            out.swizzle = col.Swizzle();
        }
        break;
    }
    case HwStage::Compute: {
        const auto& cs = regs.cs_program;
        info.props.num_user_data = cs.settings.num_user_regs;
        info.props.num_allocated_vgprs = cs.settings.num_vgprs * 4;
        info.props.fp_denorm_mode32 = cs.settings.fp_denorm_mode32;
        info.props.fp_denorm_mode16_64 = cs.settings.fp_denorm_mode64;
        info.props.fp_round_mode32 = cs.settings.fp_round_mode32;
        info.props.fp_round_mode16_64 = cs.settings.fp_round_mode64;
        info.hw.cs.workgroup_size = {cs.num_thread_x.full, cs.num_thread_y.full, cs.num_thread_z.full};
        info.hw.cs.tgid_enable = {cs.IsTgidEnabled(0), cs.IsTgidEnabled(1), cs.IsTgidEnabled(2)};
        info.hw.cs.shared_memory_size = cs.SharedMemSize();
        break;
    }
    default:
        break;
    }
}

/* shadPS4 declares 8/16/64-bit integer types in every module, so SPIRV-Cross requires their GL
 * extensions even when no code uses them; drivers without them reject the shader. A requirement
 * block goes when the GLSL body never names a type of that size. */
std::string DropUnusedTypeExtensions(std::string src) {
    static const struct {
        const char* block;
        const char* types[3];
    } kinds[] = {
        {"#if defined(GL_EXT_shader_explicit_arithmetic_types_int8)", {"int8_t", "i8vec", "u8vec"}},
        {"#if defined(GL_EXT_shader_explicit_arithmetic_types_int16)", {"int16_t", "i16vec", "u16vec"}},
        {"#if defined(GL_ARB_gpu_shader_int64)", {"int64_t", "i64vec", "u64vec"}},
    };
    for (const auto& k : kinds) {
        const size_t start = src.find(k.block);
        if (start == std::string::npos) continue;
        const size_t end = src.find("#endif\n", start);
        if (end == std::string::npos) continue;
        const std::string body = src.substr(0, start) + src.substr(end + 7);
        bool used = false;
        for (const char* t : k.types) used |= body.find(t) != std::string::npos;
        if (!used) src = body;
    }
    return src;
}

/* Render targets are single-sampled here (no MSAA), and nouveau has no
 * ARB_texture_query_samples: textureSamples() is 1 */
std::string WithoutSampleQueries(std::string src) {
    const std::string ext = "#extension GL_ARB_texture_query_samples : require\n";
    if (const size_t at = src.find(ext); at != std::string::npos) src.erase(at, ext.size());
    for (size_t at; (at = src.find("textureSamples(")) != std::string::npos;) {
        size_t end = at + 15;
        for (int depth = 1; end < src.size() && depth; end++) depth += src[end] == '(' ? 1 : src[end] == ')' ? -1 : 0;
        src.replace(at, end - at, "1");
    }
    return src;
}

/* Each stage has its own bindings, from 0: a buffer is the storage buffer of its number, an image and a sampler are one
 * combined sampler, and what shadPS4 pushes is the uniform block 0. */
std::string ToGlsl(std::vector<u32>&& spirv, Shaders::Stage& stage) {
    const auto& info = *stage.info;
    const u32 buffers = u32(info.buffers.size()), images = u32(info.images.size());
    spirv_cross::CompilerGLSL glsl(std::move(spirv));
    spirv_cross::CompilerGLSL::Options options;
    options.version = 430;
    options.es = false;
    options.vulkan_semantics = false;
    options.enable_420pack_extension = true;
    options.emit_push_constant_as_uniform_buffer = true;
    options.separate_shader_objects = true;
    glsl.set_common_options(options);
    /* only what the code uses: shadPS4 declares 8 and 16 bit views of every buffer */
    glsl.set_enabled_interface_variables(glsl.get_active_interface_variables());
    glsl.build_dummy_sampler_for_combined_images();
    glsl.build_combined_image_samplers();
    for (const auto& c : glsl.get_combined_image_samplers()) {
        const u32 image = glsl.get_decoration(c.image_id, spv::DecorationBinding);
        const bool sampled = glsl.has_decoration(c.sampler_id, spv::DecorationBinding);
        const u32 sampler = sampled ? glsl.get_decoration(c.sampler_id, spv::DecorationBinding) : 0;
        const Shaders::Texture texture{int(stage.textures.size()), int(image - buffers), sampled ? int(sampler - buffers - images) : -1, Shaders::Kind::Flat};
        stage.textures.push_back(texture);
        glsl.set_name(c.combined_id, "tex" + std::to_string(texture.unit));
        glsl.set_decoration(c.combined_id, spv::DecorationBinding, texture.unit);
    }
    const auto resources = glsl.get_shader_resources();
    for (const auto& r : resources.storage_buffers) {
        stage.buffers.push_back(int(glsl.get_decoration(r.id, spv::DecorationBinding)));
        glsl.unset_decoration(r.id, spv::DecorationDescriptorSet);
        glsl.set_name(r.id, "buf" + std::to_string(r.id));
    }
    for (const auto& r : resources.storage_images) {
        const Shaders::Image image{int(stage.images.size()), int(glsl.get_decoration(r.id, spv::DecorationBinding) - buffers)};
        stage.images.push_back(image);
        glsl.unset_decoration(r.id, spv::DecorationDescriptorSet);
        glsl.set_decoration(r.id, spv::DecorationBinding, image.unit);
        glsl.set_name(r.id, "img" + std::to_string(image.unit));
    }
    for (const auto& r : resources.push_constant_buffers) glsl.set_decoration(r.id, spv::DecorationBinding, 0);
    for (const auto& r : resources.uniform_buffers) glsl.unset_decoration(r.id, spv::DecorationDescriptorSet);
    for (const auto& r : resources.stage_outputs)
        if (glsl.has_decoration(r.id, spv::DecorationLocation))
            stage.outputs.push_back(int(glsl.get_decoration(r.id, spv::DecorationLocation)));
    return WithoutSampleQueries(DropUnusedTypeExtensions(glsl.compile()));
}

void ReplaceAll(std::string& text, std::string_view from, std::string_view to) {
    for (size_t at = 0; (at = text.find(from, at)) != std::string::npos; at += to.size()) text.replace(at, from.size(), to);
}

/* UAM has the GLSL of Mesa 19, and deko3d no loose uniforms: the first instance of the draw goes to the uniform block 1. */
void AdaptForUam(Shaders::Stage& stage) {
    std::string& glsl = stage.glsl;
    for (const char* name : {"dFdx", "dFdy"})
        for (const char* kind : {"Fine(", "Coarse("}) ReplaceAll(glsl, std::string(name) + kind, std::string(name) + "(");
    ReplaceAll(glsl, "#extension GL_ARB_derivative_control : require\n", "");
    constexpr std::string_view loose = "uniform int SPIRV_Cross_BaseInstance;\n";
    if (const size_t at = glsl.find(loose); at != std::string::npos) {
        glsl.replace(at, loose.size(), "layout(binding = 1, std140) uniform DrawBlock { int SPIRV_Cross_BaseInstance; };\n");
        stage.uses_base_instance = true;
    }
}

/* The older product of the PS4 (V_MUL_LEGACY_F32), where zero wins, comes from shadPS4 as two comparisons, a choice and a
 * product. The Switch's video card does it with one instruction, and ZERO_WINS asks for it. */
void AskForZeroWins(Shader::IR::Program& program) {
    using namespace Shader::IR;
    const auto is_zero = [](const Value& value) { return value.IsImmediate() && value.Type() == Type::F32 && std::bit_cast<u32>(value.F32()) == 0; };
    const auto compared = [&](const Value& value, Value& with) { // with zero
        const Inst* const inst = value.TryInst();
        if (!inst || inst->GetOpcode() != Opcode::FPOrdEqual32 || !is_zero(inst->Arg(1))) return false;
        with = inst->Arg(0);
        return true;
    };
    bool any = false;
    for (Block* block : program.blocks)
        for (auto it = block->begin(); it != block->end(); ++it) {
            if (it->GetOpcode() != Opcode::SelectF32 || !is_zero(it->Arg(1))) continue;
            const Inst *const either = it->Arg(0).TryInst(), *const product = it->Arg(2).TryInst();
            Value a, b;
            if (!either || either->GetOpcode() != Opcode::LogicalOr || !compared(either->Arg(0), a) || !compared(either->Arg(1), b)) continue;
            if (!product || product->GetOpcode() != Opcode::FPMul32) continue;
            const Value x = product->Arg(0), y = product->Arg(1);
            if (!(a == x && b == y) && !(a == y && b == x)) continue;
            it->ReplaceUsesWithAndRemove(Value{&*block->PrependNewInst(it, Opcode::FPFma32, {x, y, Value{std::bit_cast<f32>(ZERO_WINS)}})});
            any = true;
        }
    if (any) Shader::Optimization::DeadCodeEliminationPass(program);
}

/* The number of the term for this value, made when there is none, or -1 */
struct Terms {
    std::vector<Shaders::Term>& all;
    std::unordered_map<const Shader::IR::Inst*, int> known;
    int Part(const Shader::IR::Value& value, u32 which) { // of a vector: the parts of an input are put in the order of its format
        using Shader::IR::Opcode;
        const auto* const inst = value.TryInst();
        if (!inst || which > 3) return -1;
        if (inst->GetOpcode() == Opcode::CompositeConstructF32x4) return Of(inst->Arg(which));
        if (inst->GetOpcode() != Opcode::CompositeShuffleF32x4 || !inst->Arg(2 + which).IsImmediate()) return -1;
        const u32 from = inst->Arg(2 + which).U32();
        return from > 7 ? -1 : Part(inst->Arg(from / 4), from % 4);
    }
    int Of(const Shader::IR::Value& value) {
        using Shader::IR::Opcode;
        using Shaders::Term;
        const auto add = [&](Term term) { all.push_back(term); return all.size() > Shaders::Position::Most ? -1 : int(all.size() - 1); };
        if (value.IsImmediate()) return value.Type() == Shader::IR::Type::F32 ? add({.kind = Term::Number, .number = value.F32()}) : -1;
        const auto* const inst = value.Inst();
        if (const auto it = known.find(inst); it != known.end()) return it->second;
        int a = -1, b = -1, c = -1, made = -1;
        const auto of = [&](size_t count) { return (a = Of(inst->Arg(0))) >= 0 && (count < 2 || (b = Of(inst->Arg(1))) >= 0) && (count < 3 || (c = Of(inst->Arg(2))) >= 0); };
        switch (inst->GetOpcode()) {
        case Opcode::GetAttribute:
            if (const auto from = inst->Arg(0).Attribute(); Shader::IR::IsParam(from) && inst->Arg(1).IsImmediate())
                made = add({.kind = Term::Input, .a = u32(from) - u32(Shader::IR::Attribute::Param0), .b = inst->Arg(1).U32()});
            break;
        case Opcode::BitCastF32U32:
            if (const auto* const read = inst->Arg(0).TryInst(); read && read->GetOpcode() == Opcode::ReadConstBuffer && read->Arg(0).IsImmediate() && read->Arg(1).IsImmediate())
                made = add({.kind = Term::Constant, .a = read->Arg(0).U32(), .b = read->Arg(1).U32()});
            break;
        case Opcode::CompositeExtractF32x4: if (inst->Arg(1).IsImmediate()) made = Part(inst->Arg(0), inst->Arg(1).U32()); break;
        case Opcode::FPAdd32: if (of(2)) made = add({.kind = Term::Add, .a = u32(a), .b = u32(b)}); break;
        case Opcode::FPMax32: if (of(2)) made = add({.kind = Term::Max, .a = u32(a), .b = u32(b)}); break;
        case Opcode::FPMul32: if (of(2)) made = add({.kind = Term::Multiply, .a = u32(a), .b = u32(b)}); break;
        case Opcode::FPFma32: if (of(3)) made = add({.kind = Term::MultiplyAdd, .a = u32(a), .b = u32(b), .c = u32(c)}); break;
        default: break;
        }
        known.emplace(inst, made);
        return made;
    }
};
/* Only when nothing else decides where the corner goes */
Shaders::Position PositionOf(const Shader::IR::Program& program) {
    using namespace Shader::IR;
    Shaders::Position position;
    const Shaders::Position none;
    Terms terms{position.terms, {}};
    u32 found = 0;
    for (const auto& node : program.syntax_list)
        if (node.type == AbstractSyntaxNode::Type::If || node.type == AbstractSyntaxNode::Type::Loop) return none;
    for (const Block* block : program.blocks)
        for (const Inst& inst : block->Instructions()) {
            const auto op = inst.GetOpcode();
            if (op == Opcode::SetAttribute) {
                const auto to = inst.Arg(0).Attribute();
                if (IsParam(to)) continue;
                if (to != Attribute::Position0 || !inst.Arg(2).IsImmediate() || inst.Arg(2).U32() > 3 || found >> inst.Arg(2).U32() & 1) return none;
                const int term = terms.Of(inst.Arg(1));
                if (term < 0) return none;
                position.parts[inst.Arg(2).U32()] = u32(term);
                found |= 1u << inst.Arg(2).U32();
            } else if (inst.MayHaveSideEffects() && op != Opcode::Prologue && op != Opcode::Epilogue && op != Opcode::ConditionRef) return none;
        }
    return found == 15 ? position : none;
}

} // namespace

namespace Shaders {

Stage Translate(const AmdGpu::Regs& regs, HwStage hw) {
    const Shader::ShaderParams params = hw == HwStage::Vertex     ? AmdGpu::GetParams(regs.vs_program)
                                        : hw == HwStage::Fragment ? AmdGpu::GetParams(regs.ps_program)
                                                                  : AmdGpu::GetParams(regs.cs_program);
    Stage stage;
    BuildRuntimeInfo(stage.runtime, regs, hw);
    stage.info = std::make_unique<Shader::Info>(hw, stage.runtime.sw_stage, params);
    Shader::Pools pools;
    Shader::Backend::Bindings bindings{};
    auto program = Shader::TranslateProgram(params.code, pools, *stage.info, stage.runtime, TegraProfile());
    AskForZeroWins(program);
    if (hw == HwStage::Vertex) stage.position = PositionOf(program);
    stage.glsl = ToGlsl(Shader::Backend::SPIRV::EmitSPIRV(TegraProfile(), stage.runtime, program, bindings), stage);
    AdaptForUam(stage);
    if (hw != HwStage::Compute) stage.glsl = WithConstants(std::move(stage.glsl), stage.buffers, stage.constants);
    stage.glsl = WithBounds(stage.glsl);
    /* shadPS4 asks for a product and a sum to be rounded each one by itself. Only a position has to come out the same in two
     * shaders; a color can be done by the instruction that does both. */
    if (hw == HwStage::Fragment) ReplaceAll(stage.glsl, "precise ", "");
    for (auto& t : stage.textures) {
        const std::string name = " tex" + std::to_string(t.unit) + ";";
        const auto has = [&](const char* type) { return stage.glsl.find(type + name) != std::string::npos; };
        t.kind = has("sampler2DShadow") ? Kind::Shadow : has("sampler2DArray") ? Kind::Array : has("sampler3D") ? Kind::Volume : has("samplerCube") ? Kind::Cube : Kind::Flat;
    }
    stage.only_colors = hw == HwStage::Fragment && Video::OnlyColors(stage.glsl);
    return stage;
}

} // namespace Shaders

static constexpr HwStage stages[] = {HwStage::Vertex, HwStage::Fragment, HwStage::Compute};
extern "C" uint64_t shader_buffer(const uint32_t* registers, int stage, unsigned number) {
    try {
        const auto made = Shaders::Translate(*reinterpret_cast<const AmdGpu::Regs*>(registers), stages[stage]);
        made.info->RefreshFlatBuf(); // as for every draw
        if (number >= made.info->buffers.size() || made.info->buffers[number].IsSpecial()) return 0;
        const auto buffer = made.info->buffers[number].GetSharp(*made.info);
        return buffer.GetSize() ? uint64_t(buffer.base_address) : 0;
    } catch (...) {
        return 0;
    }
}
extern "C" int shader_position(const uint32_t* registers, const float* inputs, const float* constants, float to[4]) {
    float found[4];
    const auto made = Shaders::Translate(*reinterpret_cast<const AmdGpu::Regs*>(registers), HwStage::Vertex);
    const bool good = made.position.Find(found, [&](uint32_t location, uint32_t part, float& number) { number = inputs[4 * location + part]; return true; },
                                         [&](uint32_t, uint32_t index, float& number) { number = constants[index]; return true; });
    if (good) std::memcpy(to, found, sizeof found);
    return good;
}
extern "C" char* shader_translate(const uint32_t* registers, int stage, char* error, size_t size) {
    try {
        const std::string glsl = Shaders::Translate(*reinterpret_cast<const AmdGpu::Regs*>(registers), stages[stage]).glsl;
        char* copy = static_cast<char*>(std::malloc(glsl.size() + 1));
        if (copy) std::memcpy(copy, glsl.c_str(), glsl.size() + 1);
        return copy;
    } catch (const std::exception& e) {
        std::snprintf(error, size, "%s", e.what());
    } catch (...) {
        std::snprintf(error, size, "erro sem nome");
    }
    return nullptr;
}
