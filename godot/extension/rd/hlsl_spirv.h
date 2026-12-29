/* hlsl_spirv.h -- HLSL to SPIR-V through a shaderc DLL, see below. Target, flipped Y and the pixel program's
 * bindings are those of the toolkit's rsx_shader_spirv.cpp; the descriptor sets, the vertex program's bindings and the
 * constants differ. Included by rd_backend.cpp only. */
#pragma once

static void logf(const char* f, ...)
{
    va_list a;
    va_start(a, f);
    fputs("[rd] ", stdout);
    vfprintf(stdout, f, a);
    va_end(a);
    fputc('\n', stdout);
    fflush(stdout);
}

/* Shared with the game node. Resolve relative paths before adding the long path prefix. */
std::wstring jsp_windows_path(std::wstring path)
{
    if (path.empty()) return {};
    for (auto& c : path)
        if (c == L'/') c = L'\\';
    if (path.compare(0, 4, L"\\\\?\\") == 0 || path.compare(0, 4, L"\\\\.\\") == 0) return path;
    const DWORD size = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    std::vector<wchar_t> buf(size);
    const DWORD n = size ? GetFullPathNameW(path.c_str(), size, buf.data(), nullptr) : 0;
    if (!n || n >= size) {
        logf("cannot resolve file path (Windows error %lu)", GetLastError());
        return {};
    }
    path.assign(buf.data(), n);
    if (n < 240) return path;
    if (path.compare(0, 2, L"\\\\") == 0) return L"\\\\?\\UNC\\" + path.substr(2);
    return L"\\\\?\\" + path;
}

namespace sc {
/* Keep the full Windows spelling even when the draw engine passes a narrow copy. */
static std::wstring file_path(const char* name)
{
    if (!name || !*name) return {};
#ifdef RSX_RD_LIVE
    struct Option {
        const char* key;
        const wchar_t* wide;
    };

    static const Option paths[] = { { "GODOT_RD_SHADERC", L"GODOT_RD_SHADERC" },
                                    { "RSX_RD_LIST", L"RSX_RD_LIST" },
                                    { "RSX_RD_CACHE", L"RSX_RD_CACHE" } };
    for (const Option& opt : paths) {
        const char* base = getenv(opt.key);
        if (!base || !*base) continue;
        const size_t len = strlen(base);
        if (strncmp(name, base, len) || (name[len] && name[len] != '/')) continue;
        if (const wchar_t* full = _wgetenv(opt.wide)) {
            std::wstring path(full);
            /* Only the two ASCII program file names are appended to the cache folder. */
            for (const char* p = name + len; *p; p++) path += (wchar_t)*p;
            return jsp_windows_path(path);
        }
    }
#endif
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name, -1, nullptr, 0);
    std::vector<wchar_t> buf(n);
    if (!n || !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name, -1, buf.data(), n)) {
        logf("invalid UTF-8 path: %s", name);
        return {};
    }
    return jsp_windows_path(buf.data());
}

static void* (*compiler_init)();
static void* (*opt_init)();
static void (*opt_release)(void*);
static void (*set_lang)(void*, int);
static void (*set_opt)(void*, int);
static void (*set_env)(void*, int, uint32_t);
static void (*set_spv)(void*, int);
static void (*set_autobind)(void*, bool);
static void (*set_autoloc)(void*, bool);
static void (*set_base)(void*, int, uint32_t);
static void (*set_invert_y)(void*, bool);
static void (*add_macro)(void*, const char*, size_t, const char*, size_t);
static void* (*compile)(void*, const char*, size_t, int, const char*, const char*, void*);
static size_t (*res_len)(void*);
static const char* (*res_bytes)(void*);
static int (*res_status)(void*);
static const char* (*res_err)(void*);
static void (*res_release)(void*);
static void* compiler;

static bool load(const char* dll)
{
    if (compiler) return true;
    const std::wstring path = file_path(dll);
    if (path.empty()) return false;
    HMODULE h = LoadLibraryExW(path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!h) {
        logf("shaderc: cannot load %s (%lu)", dll, GetLastError());
        return false;
    }
#define G(v, n)                                           \
    *(void**)&v = (void*)GetProcAddress(h, "shaderc_" n); \
    if (!v) {                                             \
        logf("shaderc: no %s", n);                        \
        return false;                                     \
    }
    G(compiler_init, "compiler_initialize")
    G(opt_init, "compile_options_initialize")
    G(opt_release, "compile_options_release")
    G(set_lang, "compile_options_set_source_language")
    G(set_opt, "compile_options_set_optimization_level")
    G(set_env, "compile_options_set_target_env")
    G(set_spv, "compile_options_set_target_spirv")
    G(set_autobind, "compile_options_set_auto_bind_uniforms")
    G(set_autoloc, "compile_options_set_auto_map_locations")
    G(set_base, "compile_options_set_binding_base")
    G(set_invert_y, "compile_options_set_invert_y")
    G(add_macro, "compile_options_add_macro_definition")
    G(compile, "compile_into_spv")
    G(res_len, "result_get_length")
    G(res_bytes, "result_get_bytes")
    G(res_status, "result_get_compilation_status")
    G(res_err, "result_get_error_message")
    G(res_release, "result_release")
#undef G
    compiler = compiler_init();
    return compiler != nullptr;
}

/* binding = base + register. Vertex texture units are t16.. and s0.., so they get bases of their own. */
enum { TEX_PS = 16, SAMP_PS = 48, TEX_VS = 64, SAMP_VS = 100 };

/* Puts the textures into register space 1 and the samplers into space 2; a space becomes a descriptor set. Set 0 holds
 * the constants. Sets are kept and used again by later draws. The samplers have a set of their own because Godot's
 * D3D12 driver has room for only 2048 sampler descriptors in all, so draws must share them. */
static std::string with_spaces(const char* h)
{
    std::string s = h;
    for (size_t at = 0; (at = s.find(": register(", at)) != std::string::npos; at += 11) {
        const char k = s[at + 11];
        const size_t e = s.find(')', at);
        if (e != std::string::npos && (k == 't' || k == 's')) s.insert(e, k == 't' ? ", space1" : ", space2");
    }
    return s;
}

/* which sets are left after optimising (OpDecorate ... DescriptorSet n), a bit for each */
static u32 used_sets(const PackedByteArray& a)
{
    const u32* w = (const u32*)a.ptr();
    const size_t n = (size_t)a.size() / 4;
    u32 m = 0;
    for (size_t i = 5; i < n && (w[i] >> 16); i += w[i] >> 16)
        if ((w[i] & 0xFFFF) == 71 && (w[i] >> 16) == 4 && w[i + 2] == 34 && w[i + 3] < 32) m |= 1u << w[i + 3];
    return m;
}

/* Godot has no way to bind a part of a uniform buffer, and a buffer and a set of its own for each draw would take most
 * of the CPU time and use up the D3D12 driver's descriptors. So the cbuffer of float4 rows becomes a part of ONE
 * storage buffer that holds all constants of a batch (rd_live.h). Push constants say where this draw's rows start
 * (rd_vs, rd_ps) and carry 1 / scale of the target (rd_pad.x) and the viewport (rd_vp: scale, offset). */
static std::string constants_to_buffer(const char* src, bool vertex)
{
    std::string s = src;
    /* the window position in the game's pixels on a scaled target (push constant rd_pad.x = 1 / scale) */
    static const char wp[] = "_rsx_wpos(input.position)";
    static const char wq[] = "_rsx_wpos(float4(input.position.xy * asfloat(rd_pad.x), input.position.zw))";
    for (size_t p = 0; (p = s.find(wp, p)) != std::string::npos; p += sizeof wq - 1) s.replace(p, sizeof wp - 1, wq);
    const size_t at = s.find("cbuffer ");
    if (at == std::string::npos) return s;
    const size_t open = s.find('{', at), close = s.find("};", at);
    if (open == std::string::npos || close == std::string::npos) return s;

    struct Field {
        std::string name;
        bool array;
        u32 slot;
    };

    std::vector<Field> fl;
    u32 slot = 0;
    for (size_t p = open; (p = s.find("float4 ", p)) != std::string::npos && p < close;) {
        p += 7;
        size_t e = p;
        while (isalnum((unsigned char)s[e]) || s[e] == '_') e++;
        Field f{ s.substr(p, e - p), s[e] == '[', slot };
        slot += f.array ? (u32)atoi(s.c_str() + e + 1) : 1;
        fl.push_back(f);
        p = e;
    }
    const char* base = vertex ? "rd_vs" : "rd_ps";
    char b[200];
    std::string head =
        "[[vk::binding(0, 0)]] StructuredBuffer<float4> rd_c;\n"
        "[[vk::push_constant]] cbuffer RdPush { uint rd_vs; uint rd_ps; uint2 rd_pad; float4 rd_vp; };\n";
    for (const Field& f : fl)
        if (!f.array) {
            const char* post = f.name == "vp_posscale"    ? " * float4(rd_vp.xy, 1, 1)"
                               : f.name == "vp_posoffset" ? " * float4(rd_vp.xy, 1, 1) + float4(rd_vp.zw, 0, 0)"
                                                          : "";
            snprintf(b, sizeof b, "#define %s (rd_c[%s + %uu]%s)\n", f.name.c_str(), base, f.slot, post);
            head += b;
        }
    std::string body = s.substr(close + 2);
    for (const Field& f : fl)
        if (f.array)
            for (size_t p = 0; (p = body.find(f.name + "[", p)) != std::string::npos;) {
                if (p && (isalnum((unsigned char)body[p - 1]) || body[p - 1] == '_' || body[p - 1] == '.')) {
                    p++;
                    continue;
                }
                size_t e = p + f.name.size() + 1;
                for (int d = 1; e < body.size(); e++) {
                    if (body[e] == '[')
                        d++;
                    else if (body[e] == ']' && !--d)
                        break;
                }
                body.insert(e, ")");
                snprintf(b, sizeof b, "rd_c[%s + %uu + (", base, f.slot);
                body.replace(p, f.name.size() + 1, b);
                p += strlen(b);
            }
    return s.substr(0, at) + head + body;
}

/* whether an OpVariable in storage class PushConstant is left */
static bool uses_push(const PackedByteArray& a)
{
    const u32* w = (const u32*)a.ptr();
    const size_t n = (size_t)a.size() / 4;
    for (size_t i = 5; i < n && (w[i] >> 16); i += w[i] >> 16)
        if ((w[i] & 0xFFFF) == 59 && w[i + 3] == 9) return true;
    return false;
}

static bool to_spirv(const char* text, bool vertex, PackedByteArray& out)
{
    const std::string spaced = with_spaces(constants_to_buffer(text, vertex).c_str());
    const char* hlsl = spaced.c_str();
    /* RSX_RD_CACHE=<folder>: compiled programs are kept there, named by a hash of the stage and the text. The settings
     * below are not in the hash: whoever changes them must also change the "v1" in the name. */
    static const std::wstring dir = [] {
        std::wstring d = file_path(getenv("RSX_RD_CACHE"));
        if (!d.empty() && !CreateDirectoryW(d.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
            logf("cannot create shader cache (Windows error %lu)", GetLastError());
            d.clear();
        }
        return d;
    }();
    std::wstring file;
    if (!dir.empty()) {
        uint64_t a = 14695981039346656037ull ^ (uint64_t)(vertex ? 0x51 : 0x15), b = 0x9E3779B97F4A7C15ull;
        for (const char* c = hlsl; *c; c++) {
            a = (a ^ (uint8_t)*c) * 1099511628211ull;
            b = (b + (uint8_t)*c) * 0xD6E8FEB86659FD93ull;
            b ^= b >> 29;
        }
        file = dir + L"\\v1_";
        for (uint64_t h : { a, b })
            for (int shift = 60; shift >= 0; shift -= 4) file += L"0123456789abcdef"[(h >> shift) & 15];
        file += L".spv";
        if (file.size() >= 240) file = jsp_windows_path(file);
        if (FILE* f = file.empty() ? nullptr : _wfopen(file.c_str(), L"rb")) {
            fseek(f, 0, SEEK_END);
            const long n = ftell(f);
            fseek(f, 0, SEEK_SET);
            bool good = n > 20 && !(n & 3);
            if (good) {
                out.resize(n);
                good = fread(out.ptrw(), 1, (size_t)n, f) == (size_t)n && *(const uint32_t*)out.ptr() == 0x07230203u;
            }
            fclose(f);
            if (good) return true;
        }
    }
    void* o = opt_init();
    /* the numbers are shaderc.h's: HLSL, optimise for speed, Vulkan 1.0, SPIR-V 1.0; set_base: 1 = samplers, 2 =
     * textures */
    set_lang(o, 1);
    set_opt(o, 2);
    set_env(o, 0, 1u << 22);
    set_spv(o, 0x010000);
    set_autobind(o, true);
    set_autoloc(o, true);
    set_invert_y(o, vertex);
    set_base(o, 1, vertex ? SAMP_VS : SAMP_PS);
    set_base(o, 2, vertex ? TEX_VS : TEX_PS);
    add_macro(o, "RSX_FRAGCOORD_W_IS_RCP", 22, "1", 1);
    void* r = compile(compiler, hlsl, strlen(hlsl), vertex ? 0 : 1, vertex ? "vs" : "ps", "main", o);
    const bool ok = r && res_status(r) == 0;
    if (ok) {
        out.resize((int64_t)res_len(r));
        memcpy(out.ptrw(), res_bytes(r), res_len(r));
        if (!file.empty()) {
            std::wstring t = file + L"." + std::to_wstring(GetCurrentProcessId()) + L"." +
                             std::to_wstring(GetCurrentThreadId()) + L".tmp";
            if (t.size() >= 240) t = jsp_windows_path(t);
            if (FILE* f = t.empty() ? nullptr : _wfopen(t.c_str(), L"wb")) {
                const bool w = fwrite(out.ptr(), 1, (size_t)out.size(), f) == (size_t)out.size();
                if (fclose(f) || !w || !MoveFileExW(t.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING)) {
                    logf("cannot finish the shader cache file");
                    DeleteFileW(t.c_str());
                }
            } else
                logf("cannot open the shader cache file for writing");
        }
    } else
        logf("HLSL %s: %.600s", vertex ? "vertex" : "pixel", r ? res_err(r) : "no result");
    if (r) res_release(r);
    opt_release(o);
    return ok;
}
} // namespace sc
