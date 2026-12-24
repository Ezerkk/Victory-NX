// SPDX-License-Identifier: GPL-2.0-or-later
// UAM, the compiler of deko3d by fincs, inside the program: GLSL in, DKSH out. Adapted from switch/uam/gow3_uam.cpp of
// OlympusPort, by KaueSantosOFC: UAM only writes files, so its private results are taken from it and put in the order of
// DekoCompiler::OutputDksh.
#include "compiler_iface.h"
#undef fprintf
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>
#include "../shaders.h"

extern int gow3_uam_ldg; // of OlympusPort's UAM: LDG and not LD
extern "C" int gow3_uam_safe_sched; // the same: 1, each instruction waits for all
bool uam_plain; // of ounce2nx.patch

namespace {

// An explicit instantiation may name private members
template <typename Tag, typename Tag::type Member>
struct Expose {
    friend typename Tag::type MemberOf(Tag) { return Member; }
};
#define MEMBER(Name, Type, Field)         \
    struct Name {                         \
        typedef Type DekoCompiler::*type; \
        friend type MemberOf(Name);       \
    };                                    \
    template struct Expose<Name, &DekoCompiler::Field>;
MEMBER(CodePtr, void*, m_code)
MEMBER(CodeSize, uint32_t, m_codeSize)
MEMBER(DataPtr, void*, m_data)
MEMBER(DataSize, uint32_t, m_dataSize)
MEMBER(ShaderHeader, NvShaderHeader, m_nvsh)
MEMBER(ProgramHeader, DkshProgramHeader, m_dkph)

uint32_t Align256(uint32_t x) { return (x + 0xff) & ~0xffu; }
void Put(std::vector<uint8_t>& out, const void* data, size_t size) {
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    out.insert(out.end(), bytes, bytes + size);
}
void Pad256(std::vector<uint8_t>& out) { out.resize(Align256(uint32_t(out.size())), 0); }

std::mutex one; // UAM has globals
std::string said;

std::vector<uint8_t> Module(DekoCompiler& compiler, bool compute) {
    const uint32_t code_size = compiler.*MemberOf(CodeSize{}), data_size = compiler.*MemberOf(DataSize{});
    std::vector<uint8_t> out;
    DkshHeader header = {};
    header.magic = DKSH_MAGIC;
    header.header_sz = sizeof header;
    header.control_sz = Align256(sizeof header + sizeof(DkshProgramHeader));
    header.code_sz = Align256((compute ? 0 : 0x80) + code_size) + Align256(data_size);
    header.programs_off = sizeof header;
    header.num_programs = 1;
    Put(out, &header, sizeof header);
    Put(out, &(compiler.*MemberOf(ProgramHeader{})), sizeof(DkshProgramHeader));
    Pad256(out);
    if (!compute) {
        out.resize(out.size() + 0x80 - sizeof(NvShaderHeader), 0); // the code starts at 0x80, with this right before it
        Put(out, &(compiler.*MemberOf(ShaderHeader{})), sizeof(NvShaderHeader));
    }
    Put(out, compiler.*MemberOf(CodePtr{}), code_size);
    Pad256(out);
    if (data_size) Put(out, compiler.*MemberOf(DataPtr{}), data_size);
    Pad256(out);
    return out;
}

} // namespace

extern "C" int uam_say(FILE* file, const char* format, ...) {
    char text[1024];
    va_list arguments;
    va_start(arguments, format);
    const int size = file == stderr ? vsnprintf(text, sizeof text, format, arguments) : vfprintf(file, format, arguments);
    va_end(arguments);
    if (file == stderr) said += text;
    return size;
}

extern "C" void* shader_compile(const char* glsl, int stage, size_t* size, char* messages, size_t messages_size) {
    static constexpr pipeline_stage stages[] = {pipeline_stage_vertex, pipeline_stage_fragment, pipeline_stage_compute, pipeline_stage_geometry};
    std::lock_guard<std::mutex> lock(one);
    said.clear();
    gow3_uam_ldg = std::strstr(glsl, SHADER_NEAR) != nullptr;
    gow3_uam_safe_sched = std::strstr(glsl, SHADER_SLOW) != nullptr;
    uam_plain = std::strstr(glsl, SHADER_PLAIN) != nullptr;
    std::vector<uint8_t> module;
    {
        DekoCompiler compiler{stages[stage]};
        if (compiler.CompileGlsl(glsl)) module = Module(compiler, stage == SHADER_COMPUTE);
    }
    if (messages && messages_size) snprintf(messages, messages_size, "%s", said.c_str());
    void* result = module.empty() ? nullptr : std::malloc(module.size());
    *size = result ? module.size() : 0;
    if (result) std::memcpy(result, module.data(), module.size());
    return result;
}
