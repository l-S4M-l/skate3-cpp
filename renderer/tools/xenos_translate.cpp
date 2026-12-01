// skate3_xenos_translate: offline translation of ORIGINAL Skate 3 shader programs
// (Xenos microcode from the user's own shaders_final.big) to SPIR-V with the
// vendored ReXGlue/Xenia translator (renderer/third_party/rexglue_shader, BSD-3).
//
//   skate3_xenos_translate <data dir> <program name> [--out DIR] [--disasm]
//   skate3_xenos_translate <data dir> --all [--ps|--vs] [--out DIR]
//
// <program name> is the untruncated name from the object's debug path, e.g.
// baseenvironment_defaultPS. Prints sizes, bindings and the constant register map;
// --disasm prints the microcode disassembly to stdout. The SPIR-V goes ONLY to --out
// (default: %TEMP%\claude\translator-scratch\spv), never inside the repository:
// it is derived from game data and must not be committed.
#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/xenos_shader.hpp"

#include <rex/graphics/pipeline/shader/shader.h>
#include <rex/graphics/pipeline/shader/spirv.h>
#include <rex/graphics/pipeline/shader/spirv_translator.h>
#include <rex/logging.h>
#include <rex/string/buffer.h>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <string_view>
#include <vector>

using namespace skate3::assets;
namespace rg = rex::graphics;
namespace fs = std::filesystem;

namespace {

std::vector<std::string> g_gpu_errors; // collected from REXGPU_ERROR via the logging shim

void collect_gpu_error(const std::string& message) { g_gpu_errors.push_back(message); }

fs::path default_out_dir() { return fs::temp_directory_path() / "skate3-cpp" / "shader-translation"; }

bool is_inside(const fs::path& child, const fs::path& parent) {
    const fs::path c = fs::weakly_canonical(child), p = fs::weakly_canonical(parent);
    auto ci = c.begin();
    for (auto pi = p.begin(); pi != p.end(); ++pi, ++ci) {
        if (ci == c.end()) return false;
        std::wstring a = pi->wstring(), b = ci->wstring();
        std::transform(a.begin(), a.end(), a.begin(), ::towlower);
        std::transform(b.begin(), b.end(), b.begin(), ::towlower);
        if (a != b) return false;
    }
    return true;
}

constexpr std::uint32_t swap32(std::uint32_t v) {
    return (v >> 24) | ((v >> 8) & 0xFF00u) | ((v << 8) & 0xFF0000u) | (v << 24);
}

std::uint64_t fnv1a64(const std::vector<std::uint32_t>& words) {
    std::uint64_t h = 0xcbf29ce484222325ull;
    for (std::uint32_t w : words)
        for (int i = 0; i < 4; ++i) {
            h ^= (w >> (i * 8)) & 0xFF;
            h *= 0x100000001b3ull;
        }
    return h;
}

const char* dimension_name(rex::graphics::xenos::FetchOpDimension d) {
    switch (d) {
    case rg::xenos::FetchOpDimension::k1D: return "1D";
    case rg::xenos::FetchOpDimension::k2D: return "2D";
    case rg::xenos::FetchOpDimension::k3DOrStacked: return "3D/stacked";
    case rg::xenos::FetchOpDimension::kCube: return "cube";
    }
    return "?";
}

// CTAB / literal name for a float register as the translator numbers them (0..255 from
// the stage's base). Literal blocks store PS registers as 256 + n (SHADER_RECOVERY 1.2).
std::string float_register_name(const XenosShader& s, std::uint32_t reg) {
    for (const auto& c : s.constants)
        if (c.set == XenosRegisterSet::float4 && reg >= c.index && reg < c.index + std::max<std::uint32_t>(1, c.count))
            return c.count > 1 ? c.name + "[" + std::to_string(reg - c.index) + "]" : c.name;
    for (const auto& l : s.literals) {
        const std::uint32_t first = l.first_register >= 256 ? l.first_register - 256 : l.first_register;
        if (reg >= first && reg < first + l.values.size() / 4) return "literal";
    }
    return "?";
}

std::string sampler_name(const XenosShader& s, std::uint32_t fetch_constant) {
    for (const auto& c : s.constants)
        if (c.set == XenosRegisterSet::sampler && fetch_constant >= c.index &&
            fetch_constant < c.index + std::max<std::uint32_t>(1, c.count))
            return c.name;
    return "?";
}

struct Result {
    bool ok{};
    std::size_t spirv_bytes{};
    std::string reason;
};

// Machine-readable bindings make decompiled equations traceable back to CTAB
// names and actual guest register numbers. Files remain game-derived/private.
void json_string(std::ostream& out,std::string_view value){
    constexpr char hex[]="0123456789abcdef";out<<'"';
    for(unsigned char c:value){if(c=='"'||c=='\\')out<<'\\'<<char(c);else if(c<32)out<<"\\u00"<<hex[c>>4]<<hex[c&15];else out<<char(c);}out<<'"';
}
std::string hex64(std::uint64_t value){char buffer[17];std::snprintf(buffer,sizeof(buffer),"%016llx",static_cast<unsigned long long>(value));return buffer;}
std::string hex32(std::uint32_t value){char buffer[9];std::snprintf(buffer,sizeof(buffer),"%08x",value);return buffer;}
void write_metadata(const XenosShader& s,const rg::SpirvShader& shader,const fs::path& path,std::uint64_t hash,std::uint64_t modification){
    std::ofstream out(path);if(!out)throw std::runtime_error("cannot write shader metadata");
    const auto& map=shader.constant_register_map();out<<"{\n  \"schema\": 1,\n  \"program\": ";json_string(out,s.name);
    out<<",\n  \"stage\": ";json_string(out,s.stage==XenosShaderStage::pixel?"pixel":"vertex");
    out<<",\n  \"debug_path\": ";json_string(out,s.debug_path);
    out<<",\n  \"ucode_fnv1a64\": ";json_string(out,hex64(hash));out<<",\n  \"modification\": ";json_string(out,hex64(modification));
    out<<",\n  \"ucode_dwords\": "<<s.microcode.size()<<",\n  \"vertex_fetch_placeholders\": "<<(s.has_placeholder_vertex_fetches()?"true":"false")
       <<",\n  \"float_dynamic_addressing\": "<<(map.float_dynamic_addressing?"true":"false")<<",\n  \"float_constants\": [";
    bool comma=false;for(std::uint32_t r=0;r<256;++r){if(!(map.float_bitmap[r/64]&(std::uint64_t(1)<<(r%64))))continue;
        if(comma)out<<',';comma=true;out<<"\n    {\"guest\": "<<r<<", \"packed\": "<<map.GetPackedFloatConstantIndex(r)<<", \"name\": ";json_string(out,float_register_name(s,r));
        for(const auto& literal:s.literals){const auto first=literal.first_register>=256?literal.first_register-256:literal.first_register;if(r<first)continue;const auto offset=std::size_t(r-first)*4;
            if(offset+4>literal.values.size())continue;out<<", \"literal_words\": [";for(unsigned k=0;k<4;++k){if(k)out<<',';json_string(out,hex32(std::bit_cast<std::uint32_t>(literal.values[offset+k])));}out<<']';break;}
        out<<'}';}
    out<<"\n  ],\n  \"constants\": [";comma=false;for(const auto& c:s.constants){if(comma)out<<',';comma=true;out<<"\n    {\"name\": ";json_string(out,c.name);out<<", \"set\": "<<unsigned(c.set)<<", \"index\": "<<c.index<<", \"count\": "<<c.count<<'}';}
    out<<"\n  ],\n  \"textures\": [";comma=false;const auto& textures=shader.GetTextureBindingsAfterTranslation();for(std::size_t i=0;i<textures.size();++i){const auto& t=textures[i];if(comma)out<<',';comma=true;
        out<<"\n    {\"binding\": "<<i<<", \"fetch\": "<<unsigned(t.fetch_constant)<<", \"name\": ";json_string(out,sampler_name(s,t.fetch_constant));out<<", \"dimension\": ";json_string(out,dimension_name(t.dimension));out<<", \"signed\": "<<(t.is_signed?"true":"false")<<'}';}
    out<<"\n  ]\n}\n";if(!out)throw std::runtime_error("shader metadata write failed");
}

Result translate_one(const XenosShader& s, const fs::path& out_dir, bool disasm, bool verbose) {
    Result result;
    const bool pixel = s.stage == XenosShaderStage::pixel;
    const auto type = pixel ? rg::xenos::ShaderType::kPixel : rg::xenos::ShaderType::kVertex;

    // The console (and Xenia) see microcode in guest memory, i.e. big-endian dwords.
    // XenosShader::microcode holds host-order values, so rebuild the big-endian image
    // and let Shader byte-swap it back (std::endian::big), exactly as the emulator does.
    std::vector<std::uint32_t> big_endian(s.microcode.size());
    for (std::size_t i = 0; i < s.microcode.size(); ++i)
        big_endian[i] = std::endian::native == std::endian::little ? swap32(s.microcode[i]) : s.microcode[i];
    const std::uint64_t hash = fnv1a64(big_endian);

    rg::SpirvShader shader(type, hash, big_endian.data(), big_endian.size(), std::endian::big);
    if (shader.ucode_data() != s.microcode) {
        result.reason = "byte order mismatch after Shader construction";
        return result;
    }

    g_gpu_errors.clear();
    rex::string::StringBuffer disasm_buffer;
    shader.AnalyzeUcode(disasm_buffer);
    if (disasm) std::fwrite(shader.ucode_disassembly().data(), 1, shader.ucode_disassembly().size(), stdout);

    // Descriptor word 2 is SQ_PROGRAM_CNTL (SHADER_RECOVERY 1.2, PARTIAL but consistent).
    rg::reg::SQ_PROGRAM_CNTL program_cntl;
    program_cntl.value = s.descriptor_words.size() > 2 ? s.descriptor_words[2] : 0;

    rg::SpirvShaderTranslator::Features features(true);
    features.fragment_shader_sample_interlock = false; // host render targets, no FSI
    rg::SpirvShaderTranslator translator(features, false, false, false);

    std::uint64_t modification;
    std::uint32_t interpolator_mask = 0;
    if (pixel) {
        rg::SpirvShaderTranslator::Modification m(translator.GetDefaultPixelShaderModification(
            shader.GetDynamicAddressableRegisterCount(program_cntl.ps_num_reg)));
        // Offline there is no paired VS: enable every interpolator the PS can read, as
        // VulkanPipelineCache does with (VS writes & PS input mask). No param_gen.
        rg::reg::SQ_CONTEXT_MISC context_misc;
        context_misc.value = 0;
        std::uint32_t param_gen_pos = UINT32_MAX;
        interpolator_mask = shader.GetInterpolatorInputMask(program_cntl, context_misc, param_gen_pos);
        m.pixel.interpolator_mask = interpolator_mask;
        modification = m.value;
    } else {
        rg::SpirvShaderTranslator::Modification m(translator.GetDefaultVertexShaderModification(
            shader.GetDynamicAddressableRegisterCount(program_cntl.vs_num_reg)));
        // Pass every interpolator the VS writes.
        interpolator_mask = shader.writes_interpolators();
        m.vertex.interpolator_mask = interpolator_mask;
        modification = m.value;
    }

    rg::Shader::Translation& translation = *shader.GetOrCreateTranslation(modification);
    const bool translated = translator.TranslateAnalyzedShader(translation);
    const auto& binary = translation.translated_binary();

    if (verbose) {
        std::printf("%s (%s): ucode %zu dwords, hash %016llx, SQ_PROGRAM_CNTL 0x%08x, modification 0x%016llx\n",
                    s.name.c_str(), pixel ? "PS" : "VS", s.microcode.size(), static_cast<unsigned long long>(hash),
                    program_cntl.value, static_cast<unsigned long long>(modification));
        std::printf("  analysis: interpolators written 0x%x, interpolator mask 0x%x, color targets 0x%x, kills %d, "
                    "writes depth %d, dynamic register addressing %d, memexport 0x%x\n",
                    shader.writes_interpolators(), interpolator_mask, shader.writes_color_targets(),
                    int(shader.kills_pixels()), int(shader.writes_depth()),
                    int(shader.uses_register_dynamic_addressing()), unsigned(shader.memexport_eM_written()));
        std::printf("  vertex bindings: %zu\n", shader.vertex_bindings().size());
        for (const auto& vb : shader.vertex_bindings()) {
            std::printf("    binding %d: fetch constant %u (vf%u.%u), stride %u dwords, %zu attributes\n", vb.binding_index,
                        vb.fetch_constant, vb.fetch_constant / 3, vb.fetch_constant % 3, vb.stride_words,
                        vb.attributes.size());
            for (const auto& a : vb.attributes) {
                const auto& f = a.fetch_instr;
                std::printf("      %s -> r%u mask 0x%x: format %u, offset %d dwords, stride %u dwords, signed %d, "
                            "integer %d, exp_adjust %d\n",
                            f.opcode_name ? f.opcode_name : "vfetch", f.result.storage_index,
                            f.result.original_write_mask, unsigned(f.attributes.data_format), f.attributes.offset,
                            f.attributes.stride, int(f.attributes.is_signed), int(f.attributes.is_integer),
                            f.attributes.exp_adjust);
            }
        }
        std::printf("  texture bindings: %zu\n", shader.texture_bindings().size());
        for (const auto& tb : shader.texture_bindings())
            std::printf("    binding %zu: tf%u (%s) %s %s\n", tb.binding_index, tb.fetch_constant,
                        sampler_name(s, tb.fetch_constant).c_str(),
                        tb.fetch_instr.opcode_name ? tb.fetch_instr.opcode_name : "tfetch",
                        dimension_name(tb.fetch_instr.dimension));
        const auto& map = shader.constant_register_map();
        std::printf("  constant register map: %u float4 registers%s, bool bitmap", map.float_count,
                    map.float_dynamic_addressing ? " (DYNAMIC addressing: all 256 needed)" : "");
        for (std::uint32_t w : map.bool_bitmap) std::printf(" %08x", w);
        std::printf(", loop bitmap %08x, vertex fetch bitmap %08x %08x %08x\n", map.loop_bitmap,
                    map.vertex_fetch_bitmap[0], map.vertex_fetch_bitmap[1], map.vertex_fetch_bitmap[2]);
        for (std::uint32_t r = 0; r < 256; ++r) {
            if (!(map.float_bitmap[r / 64] & (std::uint64_t(1) << (r % 64)))) continue;
            std::printf("    c%-3u -> packed [%u]  %s\n", r, map.GetPackedFloatConstantIndex(r),
                        float_register_name(s, r).c_str());
        }
    }

    for (const auto& e : translation.errors())
        result.reason += (result.reason.empty() ? "" : "; ") + std::string(e.is_fatal ? "fatal: " : "") + e.message;
    for (const auto& e : g_gpu_errors) result.reason += (result.reason.empty() ? "" : "; ") + e;

    if (!translated || !translation.is_valid() || binary.empty()) {
        if (result.reason.empty()) result.reason = "translation failed without a message";
        return result;
    }

    if (verbose) {
        const auto& textures = shader.GetTextureBindingsAfterTranslation();
        const auto& samplers = shader.GetSamplerBindingsAfterTranslation();
        std::printf("  SPIR-V: %zu bytes (%zu words); %zu texture bindings, %zu sampler bindings\n", binary.size(),
                    binary.size() / 4, textures.size(), samplers.size());
        for (std::size_t i = 0; i < textures.size(); ++i)
            std::printf("    texture binding %zu: tf%u %s %s\n", i, unsigned(textures[i].fetch_constant),
                        dimension_name(textures[i].dimension), textures[i].is_signed ? "signed" : "unsigned");
        for (std::size_t i = 0; i < samplers.size(); ++i)
            std::printf("    sampler binding %zu: tf%u mag %u min %u mip %u aniso %u\n", textures.size() + i,
                        unsigned(samplers[i].fetch_constant), unsigned(samplers[i].mag_filter),
                        unsigned(samplers[i].min_filter), unsigned(samplers[i].mip_filter),
                        unsigned(samplers[i].aniso_filter));
    }

    fs::create_directories(out_dir);
    const fs::path out = out_dir / (s.name + ".spv");
    std::ofstream file(out, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(binary.data()), static_cast<std::streamsize>(binary.size()));
    if (!file) {
        result.reason = "cannot write " + out.string();
        return result;
    }
    std::ofstream listing(out_dir/(s.name+".xenos.txt"),std::ios::binary);
    listing<<shader.ucode_disassembly();if(!listing)throw std::runtime_error("shader disassembly write failed");
    write_metadata(s,shader,out_dir/(s.name+".bindings.json"),hash,modification);
    if (verbose) std::printf("  wrote %s\n", out.string().c_str());
    result.ok = true;
    result.spirv_bytes = binary.size();
    return result;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::puts("Usage: skate3_xenos_translate <data dir> <program name> [--out DIR] [--disasm]\n"
                  "       skate3_xenos_translate <data dir> --all [--ps|--vs] [--out DIR]");
        return 2;
    }
    try {
        const fs::path data = argv[1];
        const std::string program = argv[2];
        fs::path out_dir = default_out_dir();
        bool disasm = false, only_ps = false, only_vs = false;
        for (int i = 3; i < argc; ++i) {
            const std::string_view a = argv[i];
            if (a == "--out" && i + 1 < argc) out_dir = argv[++i];
            else if (a == "--disasm") disasm = true;
            else if (a == "--ps") only_ps = true;
            else if (a == "--vs") only_vs = true;
            else {
                std::fprintf(stderr, "unknown argument %s\n", argv[i]);
                return 2;
            }
        }
#ifdef SKATE3_REPO_ROOT
        // Inside the repository only within a CMake build folder (git-ignored): the build makes the native shaders
        // itself (tools/setup/generate_native_shaders.py, research/DEV_SETUP.md).
        const auto in_build_tree = [](const fs::path& dir) {
            for (fs::path p = fs::weakly_canonical(dir); !p.empty() && p != p.parent_path(); p = p.parent_path())
                if (fs::exists(p / "CMakeCache.txt")) return true;
            return false;
        };
        if (is_inside(out_dir, SKATE3_REPO_ROOT) && !in_build_tree(out_dir)) {
            std::fprintf(stderr, "refusing to write game-derived SPIR-V inside the repository (%s)\n",
                         out_dir.string().c_str());
            return 2;
        }
#endif
        rex::shim::gpu_error_sink = &collect_gpu_error;

        const BigArchive big(data / "big" / "shaders_final.big");
        std::map<std::string, XenosShader> programs; // keyed by untruncated name
        for (const BigEntry& e : big.entries()) {
            XenosShader s = parse_xenos_shader(big.read(e));
            std::string name = s.name;
            programs.emplace(std::move(name), std::move(s));
        }

        if (program != "--all") {
            const auto it = programs.find(program);
            if (it == programs.end()) {
                std::fprintf(stderr, "no program named %s in shaders_final.big\n", program.c_str());
                return 1;
            }
            const Result r = translate_one(it->second, out_dir, disasm, true);
            if (!r.ok) {
                std::printf("FAILED: %s\n", r.reason.c_str());
                return 1;
            }
            if (!r.reason.empty()) std::printf("  messages: %s\n", r.reason.c_str());
            return 0;
        }

        std::size_t ok = 0, failed = 0, bytes = 0;
        std::map<std::string, std::size_t> reasons;
        for (const auto& [name, s] : programs) {
            const bool pixel = s.stage == XenosShaderStage::pixel;
            if ((only_ps && !pixel) || (only_vs && pixel)) continue;
            const Result r = translate_one(s, out_dir, false, false);
            std::printf("%-4s %s %s %zu%s%s\n", r.ok ? "OK" : "FAIL", pixel ? "PS" : "VS", name.c_str(), r.spirv_bytes,
                        r.reason.empty() ? "" : "  ", r.reason.c_str());
            if (r.ok) {
                ++ok;
                bytes += r.spirv_bytes;
            } else {
                ++failed;
            }
            if (!r.reason.empty()) ++reasons[r.reason.substr(0, 160)];
        }
        std::printf("\ntranslated %zu, failed %zu, total SPIR-V %zu bytes, output %s\n", ok, failed, bytes,
                    out_dir.string().c_str());
        for (const auto& [reason, count] : reasons) std::printf("  %4zu x %s\n", count, reason.c_str());
        return failed ? 1 : 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "ERROR: %s\n", e.what());
        return 1;
    }
}
