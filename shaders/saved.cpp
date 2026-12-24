// SPDX-License-Identifier: GPL-2.0-or-later
// What is kept is what shadPS4 keeps too (Info::Serialize, in vk_pipeline_serialization.cpp), and what ToGlsl and PositionOf found
#include "saved.h"
#include <cstring>
#include <type_traits>
#include "xbyak/xbyak.h"

namespace {
struct Writer {
    std::vector<uint8_t> data;
    template <typename T> void One(const T& value) {
        static_assert(std::is_trivially_copyable_v<T> && !std::is_pointer_v<T>);
        const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&value);
        data.insert(data.end(), bytes, bytes + sizeof value);
    }
    template <typename L> void List(const L& list) {
        One(uint32_t(list.size()));
        for (const auto& one : list) One(one);
    }
};
struct Reader {
    const uint8_t *at, *end;
    bool good = true;
    template <typename T> void One(T& value) {
        static_assert(std::is_trivially_copyable_v<T> && !std::is_pointer_v<T>);
        if (!good || size_t(end - at) < sizeof value) { good = false; return; }
        std::memcpy(static_cast<void*>(&value), at, sizeof value);
        at += sizeof value;
    }
    template <typename L> void List(L& list, size_t most) {
        uint32_t size = 0;
        One(size);
        if (size > most || size_t(end - at) < size * sizeof(typename L::value_type)) good = false;
        list.clear();
        for (uint32_t i = 0; good && i < size; ++i) { list.emplace_back(); One(list.back()); }
    }
};
/* The same things in the same order, to write and to read */
template <typename A, typename S> void Small(A& a, S& info) {
    a.One(info.ud_mask.mask);
    a.One(info.fetch_shader_sgpr_base);
    a.One(info.shared_memory_scratch_size);
    a.One(info.pgm_hash);
    a.One(info.tess_consts_dword_offset);
    a.One(info.tess_consts_ptr_base);
    a.One(info.hw_stage);
    a.One(info.sw_stage);
    a.One(info.mrt_mask);
    a.One(info.has_fetch_shader);
    a.One(info.has_bitwise_xor);
    a.One(info.uses_dma);
    a.One(info.srt_info.flattened_bufsize_dw);
}
/* The program that follows the pointers to the tables, without the holes of its instructions */
void SaveWalker(Writer& w, const Shader::PersistentSrtInfo& srt) {
    const auto* code = reinterpret_cast<const Xbyak::Insn*>(srt.walker_func.code);
    const uint32_t count = code ? uint32_t(srt.walker_func_size / sizeof *code) : 0;
    w.One(count);
    for (uint32_t i = 0; i < count; ++i) {
        w.One(code[i].op);
        for (const auto* o : {&code[i].dst, &code[i].src}) {
            w.One(o->kind);
            if (o->kind == Xbyak::K_NONE) continue;
            w.One(o->reg), w.One(o->base), w.One(o->index), w.One(o->bits);
            if (o->kind != Xbyak::K_REG) w.One(o->value);
        }
    }
}
void LoadWalker(Reader& r, Shader::PersistentSrtInfo& srt) {
    uint32_t count = 0;
    r.One(count);
    if (count > size_t(r.end - r.at)) r.good = false;
    if (!r.good || !count) return;
    std::vector<Xbyak::Insn> code(count); // zeroes
    for (auto& in : code) {
        r.One(in.op);
        for (auto* o : {&in.dst, &in.src}) {
            r.One(o->kind);
            if (o->kind == Xbyak::K_NONE) continue;
            r.One(o->reg), r.One(o->base), r.One(o->index), r.One(o->bits);
            if (o->kind != Xbyak::K_REG) r.One(o->value);
        }
    }
    if (!r.good || code.back().op != Xbyak::OP_RET) { r.good = false; return; } // it has to end
    srt.walker_func_size = count * sizeof(Xbyak::Insn);
    srt.walker_func = Shader::RegisterWalkerCode(reinterpret_cast<const u8*>(code.data()), srt.walker_func_size);
}
} // namespace

namespace Shaders {
std::vector<uint8_t> Save(const Stage& stage, const Fetch& fetch) {
    Writer w;
    const auto& info = *stage.info;
    w.List(info.buffers), w.List(info.images), w.List(info.samplers), w.List(info.fmasks);
    Small(w, info);
    w.List(stage.buffers), w.List(stage.constants), w.List(stage.textures), w.List(stage.images), w.List(stage.outputs);
    w.One(stage.uses_base_instance), w.One(stage.only_colors);
    w.List(stage.position.terms), w.One(stage.position.parts);
    w.One(fetch.has_value());
    if (fetch) w.One(fetch->size), w.List(fetch->attributes), w.One(fetch->vertex_offset_sgpr), w.One(fetch->instance_offset_sgpr);
    SaveWalker(w, info.srt_info);
    return std::move(w.data);
}
bool Load(const uint8_t* data, size_t size, Stage& stage, Fetch& fetch) {
    Reader r{data, data + size};
    stage = {};
    stage.info = std::make_unique<Shader::Info>();
    auto& info = *stage.info;
    r.List(info.buffers, info.buffers.capacity()), r.List(info.images, info.images.capacity());
    r.List(info.samplers, info.samplers.capacity()), r.List(info.fmasks, info.fmasks.capacity());
    Small(r, info);
    r.List(stage.buffers, 1024), r.List(stage.constants, 1024), r.List(stage.textures, 1024), r.List(stage.images, 1024), r.List(stage.outputs, 1024);
    r.One(stage.uses_base_instance), r.One(stage.only_colors);
    r.List(stage.position.terms, Position::Most), r.One(stage.position.parts);
    bool fetches = false;
    r.One(fetches);
    fetch.reset();
    if (fetches) {
        Shader::Gcn::FetchShaderData found;
        r.One(found.size), r.List(found.attributes, 256), r.One(found.vertex_offset_sgpr), r.One(found.instance_offset_sgpr);
        fetch = std::move(found);
    }
    LoadWalker(r, info.srt_info);
    if (r.good && r.at == r.end) return true;
    stage.info.reset();
    return false;
}
uint64_t TranslatorVersion() { return SHADERS_MADE; }
} // namespace Shaders

extern "C" size_t shader_saved(const uint32_t* registers, int which) {
    static constexpr Shader::HwStage stages[] = {Shader::HwStage::Vertex, Shader::HwStage::Fragment, Shader::HwStage::Compute};
    try {
        const auto stage = Shaders::Translate(*reinterpret_cast<const AmdGpu::Regs*>(registers), stages[which]);
        Shaders::Fetch fetch, fetched;
        if (stages[which] == Shader::HwStage::Vertex) fetch = Shader::Gcn::ParseFetchShader(*stage.info);
        const auto saved = Shaders::Save(stage, fetch);
        Shaders::Stage loaded;
        for (size_t size = 0; size < saved.size(); ++size) // one that was cut is refused
            if (Shaders::Load(saved.data(), size, loaded, fetched)) return 0;
        if (!Shaders::Load(saved.data(), saved.size(), loaded, fetched) || Shaders::Save(loaded, fetched) != saved || fetched != fetch) return 0;
        auto &a = *stage.info, &b = *loaded.info;
        b.user_data = a.user_data, b.pgm_base = a.pgm_base;
        a.RefreshFlatBuf(), b.RefreshFlatBuf();
        const auto same = [&](const auto& x, const auto& y) { // where each resource is found
            if (x.size() != y.size()) return false;
            for (size_t i = 0; i < x.size(); ++i) {
                const auto p = x[i].GetSharp(a), q = y[i].GetSharp(b);
                if (std::memcmp(&p, &q, sizeof p)) return false;
            }
            return true;
        };
        const bool good = a.flattened_ud_buf == b.flattened_ud_buf && same(a.buffers, b.buffers) && same(a.images, b.images) && same(a.samplers, b.samplers) && same(a.fmasks, b.fmasks) &&
                          (!fetch || same(fetch->attributes, fetched->attributes)) && stage.textures.size() == loaded.textures.size() && stage.position.terms.size() == loaded.position.terms.size();
        return good ? saved.size() : 0;
    } catch (...) {
        return 0;
    }
}
