#include "renderer.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

#if defined(__ANDROID__)
#include <EGL/egl.h>
#include <GLES3/gl32.h>
#include <android/log.h>
#endif

namespace overhaul {

namespace {

// Lightweight aspect-preserving resolution cap for Adreno 750 on 3000x2120 displays
void CalcCappedSize(uint32_t srcW, uint32_t srcH, uint32_t maxW, uint32_t maxH, uint32_t& outW, uint32_t& outH) {
    if (srcW == 0 || srcH == 0) { outW = outH = 1; return; }
    float scale = std::min(1.0f, std::min(static_cast<float>(maxW) / srcW, static_cast<float>(maxH) / srcH));
    outW = std::max(1u, static_cast<uint32_t>(std::lround(srcW * scale)));
    outH = std::max(1u, static_cast<uint32_t>(std::lround(srcH * scale)));
}

void SetIdentity(float m[16]) {
    std::memset(m, 0, sizeof(float) * 16);
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

bool InvertMat4(const float m[16], float invOut[16]) {
    float inv[16];
    inv[0] = m[5]*m[10]*m[15] - m[5]*m[11]*m[14] - m[9]*m[6]*m[15] + m[9]*m[7]*m[14] + m[13]*m[6]*m[11] - m[13]*m[7]*m[10];
    inv[4] = -m[4]*m[10]*m[15] + m[4]*m[11]*m[14] + m[8]*m[6]*m[15] - m[8]*m[7]*m[14] - m[12]*m[6]*m[11] + m[12]*m[7]*m[10];
    inv[8] = m[4]*m[9]*m[15] - m[4]*m[11]*m[13] - m[8]*m[5]*m[15] + m[8]*m[7]*m[13] + m[12]*m[5]*m[11] - m[12]*m[7]*m[9];
    inv[12] = -m[4]*m[9]*m[14] + m[4]*m[10]*m[13] + m[8]*m[5]*m[14] - m[8]*m[6]*m[13] - m[12]*m[5]*m[10] + m[12]*m[6]*m[9];
    inv[1] = -m[1]*m[10]*m[15] + m[1]*m[11]*m[14] + m[9]*m[2]*m[15] - m[9]*m[3]*m[14] - m[13]*m[2]*m[11] + m[13]*m[3]*m[10];
    inv[5] = m[0]*m[10]*m[15] - m[0]*m[11]*m[14] - m[8]*m[2]*m[15] + m[8]*m[3]*m[14] + m[12]*m[2]*m[11] - m[12]*m[3]*m[10];
    inv[9] = -m[0]*m[9]*m[15] + m[0]*m[11]*m[13] + m[8]*m[1]*m[15] - m[8]*m[3]*m[13] - m[12]*m[1]*m[11] + m[12]*m[3]*m[9];
    inv[13] = m[0]*m[9]*m[14] - m[0]*m[10]*m[13] - m[8]*m[1]*m[14] + m[8]*m[2]*m[13] + m[12]*m[1]*m[10] - m[12]*m[2]*m[9];
    inv[2] = m[1]*m[6]*m[15] - m[1]*m[7]*m[14] - m[5]*m[2]*m[15] + m[5]*m[3]*m[14] + m[13]*m[2]*m[7] - m[13]*m[3]*m[6];
    inv[6] = -m[0]*m[6]*m[15] + m[0]*m[7]*m[14] + m[4]*m[2]*m[15] - m[4]*m[3]*m[14] - m[12]*m[2]*m[7] + m[12]*m[3]*m[6];
    inv[10] = m[0]*m[5]*m[15] - m[0]*m[7]*m[13] - m[4]*m[1]*m[15] + m[4]*m[3]*m[13] + m[12]*m[1]*m[7] - m[12]*m[3]*m[5];
    inv[14] = -m[0]*m[5]*m[14] + m[0]*m[6]*m[13] + m[4]*m[1]*m[14] - m[4]*m[2]*m[13] - m[12]*m[1]*m[6] + m[12]*m[2]*m[5];
    inv[3] = -m[1]*m[6]*m[11] + m[1]*m[7]*m[10] + m[5]*m[2]*m[11] - m[5]*m[3]*m[10] - m[9]*m[2]*m[7] + m[9]*m[3]*m[6];
    inv[7] = m[0]*m[6]*m[11] - m[0]*m[7]*m[10] - m[4]*m[2]*m[11] + m[4]*m[3]*m[10] + m[8]*m[2]*m[7] - m[8]*m[3]*m[6];
    inv[11] = -m[0]*m[5]*m[11] + m[0]*m[7]*m[9] + m[4]*m[1]*m[11] - m[4]*m[3]*m[9] - m[8]*m[1]*m[7] + m[8]*m[3]*m[5];
    inv[15] = m[0]*m[5]*m[10] - m[0]*m[6]*m[9] - m[4]*m[1]*m[10] + m[4]*m[2]*m[9] + m[8]*m[1]*m[6] - m[8]*m[2]*m[5];
    float det = m[0]*inv[0] + m[1]*inv[4] + m[2]*inv[8] + m[3]*inv[12];
    if (std::fabs(det) < 1e-12f) { SetIdentity(invOut); return false; }
    float id = 1.0f / det;
    for (int i = 0; i < 16; i++) invOut[i] = inv[i] * id;
    return true;
}

void BuildOrthoLightVP(const float sunDir[3], const float center[3], float halfExtent, float zSpan, float out[16]) {
    float fx = -sunDir[0], fy = -sunDir[1], fz = -sunDir[2];
    float fl = std::sqrt(fx*fx + fy*fy + fz*fz);
    if (fl < 1e-5f) { SetIdentity(out); return; }
    fx /= fl; fy /= fl; fz /= fl;
    float ux = 0.0f, uy = 1.0f, uz = 0.0f;
    if (std::fabs(fy) > 0.95f) { uy = 0.0f; uz = 1.0f; }
    // right = normalize(cross(forward, up))
    float rx = fy*uz - fz*uy, ry = fz*ux - fx*uz, rz = fx*uy - fy*ux;
    float rl = std::sqrt(rx*rx + ry*ry + rz*rz);
    if (rl < 1e-5f) { SetIdentity(out); return; }
    rx /= rl; ry /= rl; rz /= rl;
    // true up = cross(right, forward)
    ux = ry*fz - rz*fy; uy = rz*fx - rx*fz; uz = rx*fy - ry*fx;
    float ex = center[0] - fx * zSpan * 0.5f;
    float ey = center[1] - fy * zSpan * 0.5f;
    float ez = center[2] - fz * zSpan * 0.5f;
    float s = 1.0f / halfExtent;
    float sz = 2.0f / zSpan;
    // Column-major ortho * lookAt
    out[0] = rx * s;  out[4] = ry * s;  out[8]  = rz * s;  out[12] = -(rx*ex + ry*ey + rz*ez) * s;
    out[1] = ux * s;  out[5] = uy * s;  out[9]  = uz * s;  out[13] = -(ux*ex + uy*ey + uz*ez) * s;
    out[2] = fx * sz; out[6] = fy * sz; out[10] = fz * sz; out[14] = -(fx*ex + fy*ey + fz*ez) * sz - 1.0f;
    out[3] = 0.0f;    out[7] = 0.0f;    out[11] = 0.0f;    out[15] = 1.0f;
}

bool FileExists(const std::string& p) {
    FILE* f = std::fopen(p.c_str(), "rb");
    if (!f) return false;
    std::fclose(f);
    return true;
}

#if defined(__ANDROID__)
using PFNGLGENQUERIESEXTPROC = void (*)(GLsizei, GLuint*);
using PFNGLDELETEQUERIESEXTPROC = void (*)(GLsizei, const GLuint*);
using PFNGLBEGINQUERYEXTPROC = void (*)(GLenum, GLuint);
using PFNGLENDQUERYEXTPROC = void (*)(GLenum);
using PFNGLGETQUERYOBJECTUIVEXTPROC = void (*)(GLuint, GLenum, GLuint*);
using PFNGLGETQUERYOBJECTUI64VEXTPROC = void (*)(GLuint, GLenum, uint64_t*);

constexpr GLenum kGL_TIME_ELAPSED_EXT = 0x88BF;
constexpr GLenum kGL_QUERY_RESULT_EXT = 0x8866;
constexpr GLenum kGL_QUERY_RESULT_AVAILABLE_EXT = 0x8867;

PFNGLGENQUERIESEXTPROC gGenQueriesEXT = nullptr;
PFNGLDELETEQUERIESEXTPROC gDeleteQueriesEXT = nullptr;
PFNGLBEGINQUERYEXTPROC gBeginQueryEXT = nullptr;
PFNGLENDQUERYEXTPROC gEndQueryEXT = nullptr;
PFNGLGETQUERYOBJECTUIVEXTPROC gGetQueryObjUivEXT = nullptr;
PFNGLGETQUERYOBJECTUI64VEXTPROC gGetQueryObjUi64vEXT = nullptr;

std::string ReadTextFile(const std::string& path) {
    std::ifstream in(path);
    if (!in.is_open()) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

GLuint CompileStage(GLenum type, const std::string& src, const char* label, std::string& errOut) {
    GLuint s = glCreateShader(type);
    const char* cstr = src.c_str();
    glShaderSource(s, 1, &cstr, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024] = {};
        glGetShaderInfoLog(s, sizeof(log) - 1, nullptr, log);
        errOut = std::string(label) + ": " + log;
        glDeleteShader(s);
        return 0;
    }
    return s;
}

GLuint LinkProgramSrc(const std::string& vsSrc, const std::string& fsSrc, const char* label, std::string& errOut) {
    GLuint vs = CompileStage(GL_VERTEX_SHADER, vsSrc, label, errOut);
    if (!vs) return 0;
    GLuint fs = CompileStage(GL_FRAGMENT_SHADER, fsSrc, label, errOut);
    if (!fs) { glDeleteShader(vs); return 0; }
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024] = {};
        glGetProgramInfoLog(p, sizeof(log) - 1, nullptr, log);
        errOut = std::string(label) + " link: " + log;
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

GLuint LinkProgram(const std::string& vsPath, const std::string& fsPath, const char* label, std::string& errOut) {
    std::string vsSrc = ReadTextFile(vsPath);
    std::string fsSrc = ReadTextFile(fsPath);
    if (vsSrc.empty() || fsSrc.empty()) {
        errOut = std::string(label) + ": missing shader file";
        return 0;
    }
    return LinkProgramSrc(vsSrc, fsSrc, label, errOut);
}

struct FrameUboData {
    float viewProj[16];
    float view[16];
    float proj[16];
    float invViewProj[16];
    float cascadeVP[2][16];
    float cameraPos[4];
    float sunDir[4];
    float sunColor[4];
    float skyColor[4];
    float groundColor[4];
    float fogUpperColor[4];
    float fogGroundColor[4];
    float fogParams[4];
    float viewport[4];
    float flags[4];
};

struct LightsUboData {
    int32_t count;
    int32_t pad[3];
    struct {
        float posRadius[4];
        float colorIntensity[4];
    } lights[8];
};
#endif

} // namespace

OverhaulRenderer::~OverhaulRenderer() {
    ShutdownGL();
}

void OverhaulRenderer::SetHost(const OverhaulHostAPI* host) {
    mHost = host;
    if (mHost && mHost->get_overhaul_root_dir) {
        const char* r = mHost->get_overhaul_root_dir();
        if (r && r[0] != '\0') mRootDir = r;
    }
    LoadManifest();
}

void OverhaulRenderer::LoadManifest() {
    std::memset(mActiveZone, 0, sizeof(mActiveZone));
    std::memset(mRoomMask, 0, sizeof(mRoomMask));
    std::memset(mReplaceRoomFlag, 0, sizeof(mReplaceRoomFlag));
    std::memset(mStripLightingFlag, 0, sizeof(mStripLightingFlag));
    std::memset(mStripFogFlag, 0, sizeof(mStripFogFlag));
    std::memset(mStripShadeFlag, 0, sizeof(mStripShadeFlag));
    std::memset(mHdrOverlayFlag, 0, sizeof(mHdrOverlayFlag));
    std::memset(mFixedTimeOfDay, 0, sizeof(mFixedTimeOfDay));
    mManifestLoaded = true;

    auto readBool = [](const std::string& block, const char* key, bool defVal) -> bool {
        std::string k = std::string("\"") + key + "\"";
        size_t p = block.find(k);
        if (p == std::string::npos) return defVal;
        size_t c = block.find(':', p + k.size());
        if (c == std::string::npos) return defVal;
        size_t v = block.find_first_not_of(" \t\r\n", c + 1);
        if (v == std::string::npos) return defVal;
        if (block.compare(v, 4, "true") == 0) return true;
        if (block.compare(v, 5, "false") == 0) return false;
        return defVal;
    };

    std::string path = mRootDir + "/config/overhaul_manifest.json";
    std::ifstream in(path);
    if (!in.is_open()) {
        // Safe default: leave vanilla completely untouched when manifest is absent!
        Log(OVERHAUL_LOG_WARN, "Manifest missing; staying in safe vanilla passthrough");
        return;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string txt = ss.str();

    // Minimal zero-dependency parser for active_zones["0xXX"] { "rooms": [...], "fixed_time_of_day": true }
    size_t pos = 0;
    while ((pos = txt.find("\"0x", pos)) != std::string::npos) {
        unsigned sid = 0;
        if (std::sscanf(txt.c_str() + pos, "\"0x%x\"", &sid) == 1 && sid < 256u) {
            size_t brace = txt.find('{', pos);
            if (brace == std::string::npos) break;
            int depth = 1;
            size_t end = brace + 1;
            while (end < txt.size() && depth > 0) {
                if (txt[end] == '{') depth++;
                else if (txt[end] == '}') depth--;
                end++;
            }
            std::string block = txt.substr(brace, end - brace);
            uint32_t mask = 0u;
            size_t rpos = block.find("\"rooms\"");
            if (rpos != std::string::npos) {
                size_t lb = block.find('[', rpos);
                size_t rb = block.find(']', lb == std::string::npos ? 0 : lb);
                if (lb != std::string::npos && rb != std::string::npos) {
                    size_t k = lb + 1;
                    while (k < rb) {
                        while (k < rb && !std::isdigit(static_cast<unsigned char>(block[k]))) k++;
                        if (k < rb) {
                            int rn = std::atoi(block.c_str() + k);
                            if (rn >= 0 && rn < 32) mask |= (1u << rn);
                            while (k < rb && std::isdigit(static_cast<unsigned char>(block[k]))) k++;
                        }
                    }
                }
            } else {
                mask = 0xFFFFFFFFu;
            }
            bool fixedTod = readBool(block, "fixed_time_of_day", false);
            bool repRoom  = readBool(block, "replace_room", false);
            bool stLight  = readBool(block, "strip_lighting", false);
            bool stFog    = readBool(block, "strip_fog", false);
            bool stShade  = readBool(block, "strip_shade", false);
            bool hdrOv    = readBool(block, "hdr_overlay", false);

            char glbPath[512];
            std::snprintf(glbPath, sizeof(glbPath), "%s/zones/0x%02X/room_overhaul.glb", mRootDir.c_str(), sid);
            const bool glbExists = FileExists(glbPath);
            mActiveZone[sid] = glbExists || repRoom || stLight || stFog || stShade || hdrOv;
            mRoomMask[sid] = mask;
            mReplaceRoomFlag[sid] = repRoom && glbExists;
            mStripLightingFlag[sid] = stLight;
            mStripFogFlag[sid] = stFog;
            mStripShadeFlag[sid] = stShade;
            mHdrOverlayFlag[sid] = hdrOv;
            mFixedTimeOfDay[sid] = fixedTod;
            char msg[256];
            std::snprintf(msg, sizeof(msg),
                          "Manifest cached 0x%02X: mask=0x%08X rep=%d stripL=%d stripF=%d stripS=%d hdr=%d fixedTod=%d",
                          sid, mask, mReplaceRoomFlag[sid]?1:0, stLight?1:0, stFog?1:0, stShade?1:0, hdrOv?1:0, fixedTod?1:0);
            Log(OVERHAUL_LOG_INFO, msg);
            pos = end;
        } else {
            pos += 3;
        }
    }
}

bool OverhaulRenderer::IsZoneConfigured(int32_t sceneId) const {
    if (!mEnabled || sceneId < 0 || sceneId >= 256) return false;
    return mActiveZone[sceneId] && mReplaceRoomFlag[sceneId];
}

bool OverhaulRenderer::IsRoomActive(int32_t sceneId, int32_t roomNum) const {
    if (!mEnabled || sceneId < 0 || sceneId >= 256 || !mActiveZone[sceneId] || !mReplaceRoomFlag[sceneId]) return false;
    if (roomNum < 0) return false; // Never treat unknown room as active replacement!
    if (roomNum >= 32) return false;
    return (mRoomMask[sceneId] & (1u << roomNum)) != 0u;
}

bool OverhaulRenderer::ShouldStripLighting(int32_t sceneId, int32_t roomNum) const {
    if (!mEnabled || sceneId < 0 || sceneId >= 256 || !mStripLightingFlag[sceneId]) return false;
    return IsRoomActive(sceneId, roomNum);
}

bool OverhaulRenderer::ShouldStripFog(int32_t sceneId, int32_t roomNum) const {
    if (!mEnabled || sceneId < 0 || sceneId >= 256 || !mStripFogFlag[sceneId]) return false;
    return IsRoomActive(sceneId, roomNum);
}

bool OverhaulRenderer::ShouldStripShade(int32_t sceneId, int32_t roomNum) const {
    if (!mEnabled || sceneId < 0 || sceneId >= 256 || !mStripShadeFlag[sceneId]) return false;
    return IsRoomActive(sceneId, roomNum);
}

bool OverhaulRenderer::ShouldRunHdrOverlay(int32_t sceneId, int32_t roomNum) const {
    if (!mEnabled || sceneId < 0 || sceneId >= 256 || !mHdrOverlayFlag[sceneId]) return false;
    return IsRoomActive(sceneId, roomNum);
}

void OverhaulRenderer::Log(int level, const char* msg) const {
    if (mHost && mHost->log_message) {
        mHost->log_message(level, "MMOverhaul", msg);
        return;
    }
#if defined(__ANDROID__)
    int prio = ANDROID_LOG_INFO;
    if (level == OVERHAUL_LOG_WARN) prio = ANDROID_LOG_WARN;
    else if (level == OVERHAUL_LOG_ERROR) prio = ANDROID_LOG_ERROR;
    __android_log_print(prio, "MMOverhaul", "%s", msg ? msg : "");
#endif
}

void OverhaulRenderer::InitTimerQueries() {
#if defined(__ANDROID__)
    if (!mHasTimerQuery) return;
    gGenQueriesEXT = reinterpret_cast<PFNGLGENQUERIESEXTPROC>(eglGetProcAddress("glGenQueriesEXT"));
    gDeleteQueriesEXT = reinterpret_cast<PFNGLDELETEQUERIESEXTPROC>(eglGetProcAddress("glDeleteQueriesEXT"));
    gBeginQueryEXT = reinterpret_cast<PFNGLBEGINQUERYEXTPROC>(eglGetProcAddress("glBeginQueryEXT"));
    gEndQueryEXT = reinterpret_cast<PFNGLENDQUERYEXTPROC>(eglGetProcAddress("glEndQueryEXT"));
    gGetQueryObjUivEXT = reinterpret_cast<PFNGLGETQUERYOBJECTUIVEXTPROC>(eglGetProcAddress("glGetQueryObjectuivEXT"));
    gGetQueryObjUi64vEXT = reinterpret_cast<PFNGLGETQUERYOBJECTUI64VEXTPROC>(eglGetProcAddress("glGetQueryObjectui64vEXT"));
    if (gGenQueriesEXT && gBeginQueryEXT && gEndQueryEXT && gGetQueryObjUivEXT && gGetQueryObjUi64vEXT) {
        gGenQueriesEXT(kQueryRing, mQueryWorld);
        gGenQueriesEXT(kQueryRing, mQueryShadow);
        gGenQueriesEXT(kQueryRing, mQueryPost);
    } else {
        mHasTimerQuery = false;
    }
#endif
}

void OverhaulRenderer::PollTimerQueries() {
#if defined(__ANDROID__)
    if (!mHasTimerQuery || !mProfilerEnabled) return;
    // Read oldest slot (2 frames old in 3-frame ring buffer -> NEVER stalls GPU!)
    int readIdx = (mQueryIdx + 1) % kQueryRing;
    if (!mQueryIssued[readIdx]) return;
    auto readSlot = [](GLuint q, float& outMs) {
        if (!q) return;
        GLuint avail = 0;
        gGetQueryObjUivEXT(q, kGL_QUERY_RESULT_AVAILABLE_EXT, &avail);
        if (avail) {
            uint64_t ns = 0;
            gGetQueryObjUi64vEXT(q, kGL_QUERY_RESULT_EXT, &ns);
            outMs = static_cast<float>(ns) * 1e-6f;
        }
    };
    readSlot(mQueryWorld[readIdx], mGpuWorldMs);
    readSlot(mQueryShadow[readIdx], mGpuShadowMs);
    readSlot(mQueryPost[readIdx], mGpuPostMs);
    mGpuTotalMs = mGpuWorldMs + mGpuShadowMs + mGpuPostMs;
    mQueryIssued[readIdx] = false;
#endif
}

void OverhaulRenderer::InitShadowProgram() {
#if defined(__ANDROID__)
    static const char* kShadVs = R"(#version 320 es
precision highp float;
layout(location = 0) in vec3 aPos;
layout(location = 4) in vec4 iC0;
layout(location = 5) in vec4 iC1;
layout(location = 6) in vec4 iC2;
layout(location = 7) in vec4 iC3;
uniform mat4 uLightVP;
uniform mat4 uModel;
uniform int uUseInstancing;
void main() {
    mat4 m = (uUseInstancing != 0) ? mat4(iC0, iC1, iC2, iC3) : uModel;
    gl_Position = uLightVP * m * vec4(aPos, 1.0);
})";
    static const char* kShadFs = R"(#version 320 es
precision mediump float;
void main() {})";
    std::string e;
    mProgShadow = LinkProgramSrc(kShadVs, kShadFs, "shadow_depth", e);
    if (!mProgShadow) Log(OVERHAUL_LOG_WARN, e.c_str());
#endif
}

void OverhaulRenderer::InitSporeParticles() {
#if defined(__ANDROID__)
    static const float kQuad[8] = { -1, -1, 1, -1, -1, 1, 1, 1 };
    constexpr int kCount = 144;
    std::vector<float> inst(kCount * 8);
    uint32_t seed = 0x65C0FFEEu;
    auto rnd = [&]() {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<float>(seed & 0xFFFFu) / 65535.0f;
    };
    for (int i = 0; i < kCount; i++) {
        inst[i * 8 + 0] = (rnd() - 0.5f) * 950.0f;
        inst[i * 8 + 1] = rnd() * 240.0f + 18.0f;
        inst[i * 8 + 2] = (rnd() - 0.5f) * 950.0f;
        inst[i * 8 + 3] = rnd(); // phase & variant selector
        // Vibrant glowing yellow-green forest wisp-critters matching callouts/
        inst[i * 8 + 4] = 0.62f + rnd() * 0.28f;
        inst[i * 8 + 5] = 0.94f + rnd() * 0.06f;
        inst[i * 8 + 6] = 0.16f + rnd() * 0.18f;
        inst[i * 8 + 7] = 5.5f + rnd() * 6.5f; // crisp wisp-critter billboard size (MM units)
    }
    mSporeCount = kCount;

    glGenVertexArrays(1, &mSporeVao);
    glBindVertexArray(mSporeVao);
    glGenBuffers(1, &mSporeQuadVbo);
    glBindBuffer(GL_ARRAY_BUFFER, mSporeQuadVbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kQuad), kQuad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);

    glGenBuffers(1, &mSporeInstVbo);
    glBindBuffer(GL_ARRAY_BUFFER, mSporeInstVbo);
    glBufferData(GL_ARRAY_BUFFER, inst.size() * sizeof(float), inst.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, 8 * sizeof(float), nullptr);
    glVertexAttribDivisor(1, 1);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, 8 * sizeof(float), reinterpret_cast<void*>(4 * sizeof(float)));
    glVertexAttribDivisor(2, 1);
    glBindVertexArray(0);
#endif
}

void OverhaulRenderer::CacheUniformLocations() {
#if defined(__ANDROID__)
    if (mProgPbr) {
        mLocPbrModel = glGetUniformLocation(mProgPbr, "uModel");
        mLocPbrUseInst = glGetUniformLocation(mProgPbr, "uUseInstancing");
        mLocPbrWindStr = glGetUniformLocation(mProgPbr, "uWindStrength");
        mLocPbrWindFreq = glGetUniformLocation(mProgPbr, "uWindFreq");
        mLocPbrAlb = glGetUniformLocation(mProgPbr, "uAlbedoTex");
        mLocPbrNrm = glGetUniformLocation(mProgPbr, "uNormalTex");
        mLocPbrOrm = glGetUniformLocation(mProgPbr, "uOrmTex");
        mLocPbrS0 = glGetUniformLocation(mProgPbr, "uShadowMap0");
        mLocPbrS1 = glGetUniformLocation(mProgPbr, "uShadowMap1");
        mLocPbrGtao = glGetUniformLocation(mProgPbr, "uGtaoTex");
        mLocPbrEros = glGetUniformLocation(mProgPbr, "uErosionNoise");
        mLocPbrMossCol = glGetUniformLocation(mProgPbr, "uMossColor");
        mLocPbrBaseCol = glGetUniformLocation(mProgPbr, "uBaseColorFactor");
        mLocPbrRoughMin = glGetUniformLocation(mProgPbr, "uRoughnessMin");
        mLocPbrMetal = glGetUniformLocation(mProgPbr, "uMetallicFactor");
        mLocPbrAlphaCut = glGetUniformLocation(mProgPbr, "uAlphaCutoff");
        mLocPbrSss = glGetUniformLocation(mProgPbr, "uSssStrength");
        mLocPbrMossStr = glGetUniformLocation(mProgPbr, "uMossBlendStrength");
        mLocPbrEmissive = glGetUniformLocation(mProgPbr, "uEmissiveFactor");
    }
    if (mProgShadow) {
        mLocShadVP = glGetUniformLocation(mProgShadow, "uLightVP");
        mLocShadModel = glGetUniformLocation(mProgShadow, "uModel");
        mLocShadUseInst = glGetUniformLocation(mProgShadow, "uUseInstancing");
    }
    if (mProgSpores) {
        mLocSporeVP = glGetUniformLocation(mProgSpores, "uViewProj");
        mLocSporeRight = glGetUniformLocation(mProgSpores, "uCamRight");
        mLocSporeUp = glGetUniformLocation(mProgSpores, "uCamUp");
        mLocSporeTime = glGetUniformLocation(mProgSpores, "uTimeSec");
    }
    if (mProgGtao) {
        mLocGtaoDepth = glGetUniformLocation(mProgGtao, "uDepthTex");
        mLocGtaoViewport = glGetUniformLocation(mProgGtao, "uViewport");
        mLocGtaoRadius = glGetUniformLocation(mProgGtao, "uRadius");
        mLocGtaoBias = glGetUniformLocation(mProgGtao, "uBias");
        mLocGtaoIntensity = glGetUniformLocation(mProgGtao, "uIntensity");
        mLocGtaoNear = glGetUniformLocation(mProgGtao, "uNear");
        mLocGtaoFar = glGetUniformLocation(mProgGtao, "uFar");
    }
    if (mProgSky) {
        mLocSkyInvVP = glGetUniformLocation(mProgSky, "uInvViewProj");
        mLocSkyCamPos = glGetUniformLocation(mProgSky, "uCameraPos");
        mLocSkySunDir = glGetUniformLocation(mProgSky, "uSunDir");
        mLocSkySunCol = glGetUniformLocation(mProgSky, "uSunColor");
        mLocSkyZenith = glGetUniformLocation(mProgSky, "uSkyZenith");
        mLocSkyHorizon = glGetUniformLocation(mProgSky, "uSkyHorizon");
    }
    if (mProgVolFog) {
        mLocVfDepth = glGetUniformLocation(mProgVolFog, "uDepthTex");
        mLocVfS0 = glGetUniformLocation(mProgVolFog, "uShadowMap0");
        mLocVfS1 = glGetUniformLocation(mProgVolFog, "uShadowMap1");
        mLocVfEros = glGetUniformLocation(mProgVolFog, "uErosionNoise");
        mLocVfInvVP = glGetUniformLocation(mProgVolFog, "uInvViewProj");
        mLocVfCas0 = glGetUniformLocation(mProgVolFog, "uCascadeVP[0]");
        mLocVfCas1 = glGetUniformLocation(mProgVolFog, "uCascadeVP[1]");
        mLocVfCamPos = glGetUniformLocation(mProgVolFog, "uCameraPos");
        mLocVfSunDir = glGetUniformLocation(mProgVolFog, "uSunDir");
        mLocVfSunCol = glGetUniformLocation(mProgVolFog, "uSunColor");
        mLocVfFogCol = glGetUniformLocation(mProgVolFog, "uFogColor");
        mLocVfParams = glGetUniformLocation(mProgVolFog, "uFogParams");
    }
    if (mProgBloomDown) {
        mLocBdSrc = glGetUniformLocation(mProgBloomDown, "uSrcTex");
        mLocBdTexel = glGetUniformLocation(mProgBloomDown, "uTexelSize");
        mLocBdFirst = glGetUniformLocation(mProgBloomDown, "uFirstMip");
    }
    if (mProgBloomUp) {
        mLocBuSrc = glGetUniformLocation(mProgBloomUp, "uSrcTex");
        mLocBuTexel = glGetUniformLocation(mProgBloomUp, "uTexelSize");
        mLocBuRadius = glGetUniformLocation(mProgBloomUp, "uRadius");
    }
    if (mProgResolve) {
        mLocResHdr = glGetUniformLocation(mProgResolve, "uHdrColor");
        mLocResDepth = glGetUniformLocation(mProgResolve, "uDepthTex");
        mLocResSky = glGetUniformLocation(mProgResolve, "uSkyTex");
        mLocResVf = glGetUniformLocation(mProgResolve, "uVolFogTex");
        mLocResBloom = glGetUniformLocation(mProgResolve, "uBloomTex");
        mLocResLut = glGetUniformLocation(mProgResolve, "uLut3D");
        mLocResExp = glGetUniformLocation(mProgResolve, "uExposure");
        mLocResBloomStr = glGetUniformLocation(mProgResolve, "uBloomStrength");
        mLocResLutStr = glGetUniformLocation(mProgResolve, "uLutStrength");
        mLocResSkyBlend = glGetUniformLocation(mProgResolve, "uSkyBlend");
        mLocResVfBlend = glGetUniformLocation(mProgResolve, "uVolFogBlend");
        mLocResTime = glGetUniformLocation(mProgResolve, "uTimeSec");
    }
#endif
}

void OverhaulRenderer::InitGL() {
#if defined(__ANDROID__)
    if (mGlReady) return;
    char ver[96] = {}, ren[96] = {};
    int fboOk = 0, tqOk = 0;
    if (mHost && mHost->get_gles_info) {
        mHost->get_gles_info(ver, sizeof(ver), ren, sizeof(ren), &fboOk, &tqOk);
    }
    mHasFloatFbo = (fboOk != 0);
    mHasTimerQuery = (tqOk != 0);

    mTexWhite = CreateSolidTexture2D(255, 255, 255, 255);
    mTexFlatNormal = CreateSolidTexture2D(128, 128, 255, 255);
    mTexDefaultOrm = CreateSolidTexture2D(255, 196, 0, 255); // AO=1, Rough=0.77 matte-first, Metal=0
    mTexErosion3D = CreateErosionNoise3D(64);
    std::string lutPath = mRootDir + "/config/luts/zone_0x65_night.cube";
    mTexLut3D = LoadCubeLut3D(lutPath.c_str());

    glGenBuffers(1, &mUboFrame);
    glBindBuffer(GL_UNIFORM_BUFFER, mUboFrame);
    glBufferData(GL_UNIFORM_BUFFER, sizeof(FrameUboData), nullptr, GL_DYNAMIC_DRAW);
    glGenBuffers(1, &mUboLights);
    glBindBuffer(GL_UNIFORM_BUFFER, mUboLights);
    glBufferData(GL_UNIFORM_BUFFER, sizeof(LightsUboData), nullptr, GL_DYNAMIC_DRAW);
    glGenVertexArrays(1, &mEmptyVao);

    InitShadowProgram();
    InitSporeParticles();
    InitTimerQueries();
    ReloadShaders();
    mGlReady = true;

    char msg[256];
    std::snprintf(msg, sizeof(msg), "Lazy GL init complete (entered active room): floatFbo=%d timerQ=%d lut=%u erosion3D=%u",
                  mHasFloatFbo ? 1 : 0, mHasTimerQuery ? 1 : 0, mTexLut3D, mTexErosion3D);
    Log(OVERHAUL_LOG_INFO, msg);
#endif
}

void OverhaulRenderer::ShutdownGL() {
#if defined(__ANDROID__)
    mRoomModel.Destroy();
    for (auto& b : mInstBatches) {
        b.model.Destroy();
        if (b.instVbo) glDeleteBuffers(1, &b.instVbo);
    }
    mInstBatches.clear();
    DestroyFbos();
    auto delProg = [](uint32_t& p) { if (p) { glDeleteProgram(p); p = 0; } };
    delProg(mProgShadow); delProg(mProgPbr); delProg(mProgGtao); delProg(mProgVolFog); delProg(mProgSky);
    delProg(mProgSpores); delProg(mProgWater); delProg(mProgBloomDown); delProg(mProgBloomUp); delProg(mProgResolve);
    if (mTexWhite) { glDeleteTextures(1, &mTexWhite); mTexWhite = 0; }
    if (mTexFlatNormal) { glDeleteTextures(1, &mTexFlatNormal); mTexFlatNormal = 0; }
    if (mTexDefaultOrm) { glDeleteTextures(1, &mTexDefaultOrm); mTexDefaultOrm = 0; }
    if (mTexErosion3D) { glDeleteTextures(1, &mTexErosion3D); mTexErosion3D = 0; }
    if (mTexLut3D) { glDeleteTextures(1, &mTexLut3D); mTexLut3D = 0; }
    if (mUboFrame) { glDeleteBuffers(1, &mUboFrame); mUboFrame = 0; }
    if (mUboLights) { glDeleteBuffers(1, &mUboLights); mUboLights = 0; }
    if (mEmptyVao) { glDeleteVertexArrays(1, &mEmptyVao); mEmptyVao = 0; }
    if (mSporeVao) { glDeleteVertexArrays(1, &mSporeVao); mSporeVao = 0; }
    if (mSporeQuadVbo) { glDeleteBuffers(1, &mSporeQuadVbo); mSporeQuadVbo = 0; }
    if (mSporeInstVbo) { glDeleteBuffers(1, &mSporeInstVbo); mSporeInstVbo = 0; }
    if (gDeleteQueriesEXT && mQueryWorld[0]) {
        gDeleteQueriesEXT(kQueryRing, mQueryWorld);
        gDeleteQueriesEXT(kQueryRing, mQueryShadow);
        gDeleteQueriesEXT(kQueryRing, mQueryPost);
        std::memset(mQueryWorld, 0, sizeof(mQueryWorld));
        std::memset(mQueryShadow, 0, sizeof(mQueryShadow));
        std::memset(mQueryPost, 0, sizeof(mQueryPost));
    }
    mGlReady = false;
    mLoggedActivePipeline = false;
    mLoadedSceneId = -1;
    mLoadAttemptedSceneId = -1;
#endif
}

bool OverhaulRenderer::ReloadShaders() {
#if !defined(__ANDROID__)
    mShaderReloadCount++;
    mStatusText = "Shader reload (non-Android stub)";
    return true;
#else
    LoadManifest();
    mLoadAttemptedSceneId = -1; // allow manual reload to retry failed assets
    mShaderAttempted = true;
    const std::string sd = mRootDir + "/shaders/";
    std::string err;
    int okCount = 0;
    int failCount = 0;

    auto trySwap = [&](uint32_t& dst, const std::string& vs, const std::string& fs, const char* name) {
        std::string e;
        GLuint p = LinkProgram(sd + vs, sd + fs, name, e);
        if (p) {
            if (dst) glDeleteProgram(dst);
            dst = p;
            okCount++;
        } else {
            failCount++;
            err = e;
            Log(OVERHAUL_LOG_ERROR, e.c_str());
        }
    };

    trySwap(mProgPbr, "pbr_world.vert", "pbr_world.frag", "pbr_world");
    trySwap(mProgGtao, "hdr_resolve.vert", "gtao.frag", "gtao");
    trySwap(mProgVolFog, "hdr_resolve.vert", "volumetric_fog.frag", "volumetric_fog");
    trySwap(mProgSky, "hdr_resolve.vert", "sky_hillaire.frag", "sky_hillaire");
    trySwap(mProgSpores, "particles_spores.vert", "particles_spores.frag", "particles_spores");
    trySwap(mProgWater, "water_gerstner.vert", "water_gerstner.frag", "water_gerstner");
    trySwap(mProgBloomDown, "hdr_resolve.vert", "bloom_downsample.frag", "bloom_down");
    trySwap(mProgBloomUp, "hdr_resolve.vert", "bloom_upsample.frag", "bloom_up");
    trySwap(mProgResolve, "hdr_resolve.vert", "hdr_resolve.frag", "hdr_resolve");

    CacheUniformLocations();
    mLoggedActivePipeline = false;
    mShaderReloadCount++;
    char msg[192];
    std::snprintf(msg, sizeof(msg), "Shaders #%u: ok=%d fail=%d (shadow=%s)",
                  mShaderReloadCount, okCount, failCount, mProgShadow ? "on" : "off");
    mStatusText = failCount ? (std::string(msg) + " | " + err) : msg;
    Log(failCount ? OVERHAUL_LOG_WARN : OVERHAUL_LOG_INFO, mStatusText.c_str());
    return failCount == 0;
#endif
}

bool OverhaulRenderer::EnsureFbos(uint32_t w, uint32_t h) {
#if !defined(__ANDROID__)
    (void)w; (void)h;
    return false;
#else
    if (w == 0 || h == 0) return false;
    if (mHdrFbo && mFbW == w && mFbH == h) return true;
    DestroyFbos();
    mFbW = w;
    mFbH = h;
    // Strict Adreno 750 resolution caps for 3000x2120 tablet display
    CalcCappedSize(w / 2, h / 2, 960, 680, mGtaoW, mGtaoH);
    CalcCappedSize(w / 4, h / 4, 480, 340, mVolW, mVolH);
    CalcCappedSize(w / 2, h / 2, 640, 452, mWaterW, mWaterH);

    GLenum colFmt = mHasFloatFbo ? GL_RGBA16F : GL_RGBA8;
    GLenum colType = mHasFloatFbo ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE;

    auto mkTex = [](uint32_t tw, uint32_t th, GLenum intFmt, GLenum fmt, GLenum type, GLint filter) -> uint32_t {
        GLuint t = 0;
        glGenTextures(1, &t);
        glBindTexture(GL_TEXTURE_2D, t);
        glTexImage2D(GL_TEXTURE_2D, 0, intFmt, static_cast<GLsizei>(tw), static_cast<GLsizei>(th), 0, fmt, type, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        return t;
    };

    // Main RGBA16F linear HDR + Depth (matches active viewport)
    mHdrColorTex = mkTex(w, h, colFmt, GL_RGBA, colType, GL_LINEAR);
    mHdrDepthTex = mkTex(w, h, GL_DEPTH_COMPONENT24, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, GL_NEAREST);
    glGenFramebuffers(1, &mHdrFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, mHdrFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, mHdrColorTex, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, mHdrDepthTex, 0);

    // Half-res GTAO (capped <= 960x680)
    mGtaoTex = mkTex(mGtaoW, mGtaoH, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, GL_LINEAR);
    glGenFramebuffers(1, &mGtaoFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, mGtaoFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, mGtaoTex, 0);

    // Quarter-res Volumetric Fog + Hillaire Sky/Clouds (capped <= 480x340)
    mVolFogTex = mkTex(mVolW, mVolH, colFmt, GL_RGBA, colType, GL_LINEAR);
    glGenFramebuffers(1, &mVolFogFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, mVolFogFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, mVolFogTex, 0);

    mSkyTex = mkTex(mVolW, mVolH, colFmt, GL_RGBA, colType, GL_LINEAR);
    glGenFramebuffers(1, &mSkyFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, mSkyFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, mSkyTex, 0);

    // Half-res Planar Water reflection target (capped <= 640x452, toggleable)
    mWaterReflTex = mkTex(mWaterW, mWaterH, colFmt, GL_RGBA, colType, GL_LINEAR);
    glGenFramebuffers(1, &mWaterReflFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, mWaterReflFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, mWaterReflTex, 0);

    // 2-cascade shadow maps (1024x1024 each)
    for (int i = 0; i < 2; i++) {
        mShadowTex[i] = mkTex(1024, 1024, GL_DEPTH_COMPONENT24, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, GL_NEAREST);
        glGenFramebuffers(1, &mShadowFbo[i]);
        glBindFramebuffer(GL_FRAMEBUFFER, mShadowFbo[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, mShadowTex[i], 0);
    }

    // 6-mip Karis bloom chain (mip 0 capped <= 960x680)
    uint32_t bw = mGtaoW, bh = mGtaoH;
    for (int i = 0; i < 6; i++) {
        mBloomW[i] = bw;
        mBloomH[i] = bh;
        mBloomTex[i] = mkTex(bw, bh, colFmt, GL_RGBA, colType, GL_LINEAR);
        glGenFramebuffers(1, &mBloomFbo[i]);
        glBindFramebuffer(GL_FRAMEBUFFER, mBloomFbo[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, mBloomTex[i], 0);
        bw = std::max(1u, bw / 2);
        bh = std::max(1u, bh / 2);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    char msg[256];
    std::snprintf(msg, sizeof(msg), "FBOs allocated: hdr=%ux%u gtao=%ux%u vol/sky=%ux%u bloom0=%ux%u shadow=2x1024",
                  mFbW, mFbH, mGtaoW, mGtaoH, mVolW, mVolH, mBloomW[0], mBloomH[0]);
    Log(OVERHAUL_LOG_INFO, msg);
    return true;
#endif
}

void OverhaulRenderer::DestroyFbos() {
#if defined(__ANDROID__)
    auto delFboTex = [](uint32_t& fbo, uint32_t& tex) {
        if (fbo) { glDeleteFramebuffers(1, &fbo); fbo = 0; }
        if (tex) { glDeleteTextures(1, &tex); tex = 0; }
    };
    delFboTex(mHdrFbo, mHdrColorTex);
    if (mHdrDepthTex) { glDeleteTextures(1, &mHdrDepthTex); mHdrDepthTex = 0; }
    delFboTex(mGtaoFbo, mGtaoTex);
    delFboTex(mVolFogFbo, mVolFogTex);
    delFboTex(mSkyFbo, mSkyTex);
    delFboTex(mWaterReflFbo, mWaterReflTex);
    for (int i = 0; i < 2; i++) delFboTex(mShadowFbo[i], mShadowTex[i]);
    for (int i = 0; i < 6; i++) { delFboTex(mBloomFbo[i], mBloomTex[i]); mBloomW[i] = mBloomH[i] = 0; }
    mFbW = mFbH = mGtaoW = mGtaoH = mVolW = mVolH = mWaterW = mWaterH = 0;
#endif
}

void OverhaulRenderer::LoadZoneLightsJson(const char* path) {
    mStaticLights.clear();
    std::ifstream in(path);
    if (!in.is_open()) return;
    // Zone 0x65 art-directed default fill/accent lights (cool canopy bounce + cave portal green + subtle amber)
    mStaticLights.push_back({ { -420.0f, 75.0f, -360.0f }, 380.0f, { 0.20f, 0.82f, 0.34f }, 4.2f, 3 });
    mStaticLights.push_back({ {  180.0f, 80.0f, -120.0f }, 260.0f, { 1.00f, 0.48f, 0.12f }, 2.6f, 4 });
    mStaticLights.push_back({ {    0.0f, 260.0f,  40.0f }, 640.0f, { 0.30f, 0.62f, 0.68f }, 2.1f, 0 });
    mStaticLights.push_back({ {  280.0f, 140.0f, 220.0f }, 400.0f, { 0.34f, 0.68f, 0.42f }, 1.7f, 0 });
}

void OverhaulRenderer::EnsureZoneLoaded(int32_t sceneId) {
#if !defined(__ANDROID__)
    (void)sceneId;
#else
    if (mLoadedSceneId == sceneId || mLoadAttemptedSceneId == sceneId) return;
    mLoadAttemptedSceneId = sceneId;
    mRoomModel.Destroy();
    for (auto& b : mInstBatches) {
        b.model.Destroy();
        if (b.instVbo) glDeleteBuffers(1, &b.instVbo);
    }
    mInstBatches.clear();
    mLoadedSceneId = sceneId;

    char base[512];
    std::snprintf(base, sizeof(base), "%s/zones/0x%02X", mRootDir.c_str(), static_cast<unsigned>(sceneId & 0xFF));

    std::string roomGlb = std::string(base) + "/room_overhaul.glb";
    if (FileExists(roomGlb)) {
        LoadGlbModel(roomGlb.c_str(), mTexWhite, mTexFlatNormal, mTexDefaultOrm, mRoomModel,
                     mHost ? mHost->log_message : nullptr);
    }

    std::string lightsJson = std::string(base) + "/lights.json";
    LoadZoneLightsJson(lightsJson.c_str());

    std::string instBin = std::string(base) + "/room_instances.bin";
    std::vector<InstanceBatch> batches;
    if (LoadInstancesBin(instBin.c_str(), batches)) {
        for (const auto& b : batches) {
            RuntimeBatch rb;
            rb.count = b.instanceCount;
            rb.flags = b.flags;
            rb.maxDrawDist = b.maxDrawDist;
            std::string full = std::string(base) + "/" + b.glbRelPath;
            if (!LoadGlbModel(full.c_str(), mTexWhite, mTexFlatNormal, mTexDefaultOrm, rb.model,
                              mHost ? mHost->log_message : nullptr)) {
                continue;
            }
            glGenBuffers(1, &rb.instVbo);
            glBindBuffer(GL_ARRAY_BUFFER, rb.instVbo);
            glBufferData(GL_ARRAY_BUFFER, b.matrices.size() * sizeof(float), b.matrices.data(), GL_STATIC_DRAW);
            for (const auto& prim : rb.model.primitives) {
                glBindVertexArray(prim.vao);
                for (int c = 0; c < 4; c++) {
                    glEnableVertexAttribArray(4 + c);
                    glVertexAttribPointer(4 + c, 4, GL_FLOAT, GL_FALSE, 16 * sizeof(float),
                                          reinterpret_cast<void*>(c * 4 * sizeof(float)));
                    glVertexAttribDivisor(4 + c, 1);
                }
                glBindVertexArray(0);
            }
            mInstBatches.push_back(std::move(rb));
        }
    }
    mLoggedActivePipeline = false;
#endif
}

void OverhaulRenderer::SetEnvState(const OverhaulEnvState& env) {
    mEnv = env;
}

void OverhaulRenderer::OnFrameBegin(const OverhaulFrameInfo& frame) {
    mTimeSec += 1.0f / 60.0f;
    mRenderedThisFrame = false;
    mLastDrawCalls = 0;
    mLastTris = 0;
    mShadowValid = mGtaoValid = mSkyValid = mVolFogValid = false;

    // STRICT ZERO-OVERHEAD PASSTHROUGH outside opted-in scenes/rooms (boot logo, menus, skipped rooms)!
    if (!mEnabled || !IsRoomActive(frame.scene_id, frame.room_num)) {
        return;
    }
#if defined(__ANDROID__)
    if (!mGlReady && !mShaderAttempted) {
        InitGL();
    }
    if (mGlReady && frame.fb_width > 0 && frame.fb_height > 0) {
        EnsureFbos(frame.fb_width, frame.fb_height);
    }
    PollTimerQueries();
#endif
}

void OverhaulRenderer::RenderShadowCascades(const float sunDir[3], const float center[3]) {
#if defined(__ANDROID__)
    mShadowValid = false;
    if (!mProgShadow || !mShadowFbo[0] || !mShadowFbo[1] || mQualityPreset >= 2) return;

    if (mHasTimerQuery && mProfilerEnabled && mQueryShadow[mQueryIdx]) {
        gBeginQueryEXT(kGL_TIME_ELAPSED_EXT, mQueryShadow[mQueryIdx]);
    }

    float ident[16];
    SetIdentity(ident);
    BuildOrthoLightVP(sunDir, center, 260.0f, 1200.0f, mCascadeVP[0]);
    BuildOrthoLightVP(sunDir, center, 720.0f, 1600.0f, mCascadeVP[1]);

    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glUseProgram(mProgShadow);
    glUniformMatrix4fv(mLocShadModel, 1, GL_FALSE, ident);

    for (int ci = 0; ci < 2; ci++) {
        glBindFramebuffer(GL_FRAMEBUFFER, mShadowFbo[ci]);
        glViewport(0, 0, 1024, 1024);
        glClear(GL_DEPTH_BUFFER_BIT);
        glUniformMatrix4fv(mLocShadVP, 1, GL_FALSE, mCascadeVP[ci]);
        glUniform1i(mLocShadUseInst, 0);
        for (const auto& p : mRoomModel.primitives) {
            glBindVertexArray(p.vao);
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(p.indexCount), GL_UNSIGNED_INT, nullptr);
        }
    }

    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    mShadowValid = true;
    if (mHasTimerQuery && mProfilerEnabled && mQueryShadow[mQueryIdx]) {
        gEndQueryEXT(kGL_TIME_ELAPSED_EXT);
    }
#else
    (void)sunDir; (void)center;
#endif
}

void OverhaulRenderer::RenderGtaoPass(uint32_t) {
#if defined(__ANDROID__)
    mGtaoValid = false;
    if (!mProgGtao || !mGtaoFbo || mQualityPreset >= 2) return;
    glBindFramebuffer(GL_FRAMEBUFFER, mGtaoFbo);
    glViewport(0, 0, static_cast<GLsizei>(mGtaoW), static_cast<GLsizei>(mGtaoH));
    glDisable(GL_DEPTH_TEST);
    glUseProgram(mProgGtao);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, mHdrDepthTex);
    glUniform1i(mLocGtaoDepth, 0);
    glUniform4f(mLocGtaoViewport, static_cast<float>(mGtaoW), static_cast<float>(mGtaoH),
                1.0f / mGtaoW, 1.0f / mGtaoH);
    glUniform1f(mLocGtaoRadius, 18.0f);
    glUniform1f(mLocGtaoBias, 0.35f);
    glUniform1f(mLocGtaoIntensity, 0.85f);
    glUniform1f(mLocGtaoNear, 10.0f);
    glUniform1f(mLocGtaoFar, 4000.0f);
    glBindVertexArray(mEmptyVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    mGtaoValid = true;
#endif
}

void OverhaulRenderer::RenderSkyPass(const float invVP[16], const float camPos[3], const float sunDir[3],
                                     const float sunCol[3], bool fixedTod) {
#if defined(__ANDROID__)
    mSkyValid = false;
    if (!mProgSky || !mSkyFbo) return;
    glBindFramebuffer(GL_FRAMEBUFFER, mSkyFbo);
    glViewport(0, 0, static_cast<GLsizei>(mVolW), static_cast<GLsizei>(mVolH));
    glDisable(GL_DEPTH_TEST);
    glUseProgram(mProgSky);
    glUniformMatrix4fv(mLocSkyInvVP, 1, GL_FALSE, invVP);
    glUniform4f(mLocSkyCamPos, camPos[0], camPos[1], camPos[2], mTimeSec);
    glUniform4f(mLocSkySunDir, sunDir[0], sunDir[1], sunDir[2], 2.2f);
    glUniform4f(mLocSkySunCol, sunCol[0], sunCol[1], sunCol[2], 1.0f);
    if (fixedTod) {
        glUniform4f(mLocSkyZenith, 0.025f, 0.095f, 0.130f, 0.55f);
        glUniform4f(mLocSkyHorizon, 0.068f, 0.195f, 0.235f, 1.0f);
    } else {
        int day = std::max(1, std::min(3, mEnv.day));
        float cloudD = (day == 1) ? 0.35f : ((day == 2) ? 0.62f : 0.88f);
        glUniform4f(mLocSkyZenith, 0.10f, 0.22f, 0.30f, cloudD);
        glUniform4f(mLocSkyHorizon, 0.24f, 0.42f, 0.48f, static_cast<float>(day));
    }
    glBindVertexArray(mEmptyVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    mSkyValid = true;
#else
    (void)invVP; (void)camPos; (void)sunDir; (void)sunCol; (void)fixedTod;
#endif
}

void OverhaulRenderer::RenderVolFogPass(const float invVP[16], const float camPos[3], const float sunDir[3],
                                        const float sunCol[3]) {
#if defined(__ANDROID__)
    mVolFogValid = false;
    if (!mProgVolFog || !mVolFogFbo || mQualityPreset >= 2) return;
    glBindFramebuffer(GL_FRAMEBUFFER, mVolFogFbo);
    glViewport(0, 0, static_cast<GLsizei>(mVolW), static_cast<GLsizei>(mVolH));
    glDisable(GL_DEPTH_TEST);
    glUseProgram(mProgVolFog);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, mHdrDepthTex);
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, mShadowTex[0]);
    glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, mShadowTex[1]);
    glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_3D, mTexErosion3D);
    glUniform1i(mLocVfDepth, 0);
    glUniform1i(mLocVfS0, 1);
    glUniform1i(mLocVfS1, 2);
    glUniform1i(mLocVfEros, 3);
    glUniformMatrix4fv(mLocVfInvVP, 1, GL_FALSE, invVP);
    glUniformMatrix4fv(mLocVfCas0, 1, GL_FALSE, mCascadeVP[0]);
    glUniformMatrix4fv(mLocVfCas1, 1, GL_FALSE, mCascadeVP[1]);
    glUniform4f(mLocVfCamPos, camPos[0], camPos[1], camPos[2], mTimeSec);
    glUniform4f(mLocVfSunDir, sunDir[0], sunDir[1], sunDir[2], 2.15f);
    glUniform4f(mLocVfSunCol, sunCol[0], sunCol[1], sunCol[2], 1.0f);
    glUniform4f(mLocVfFogCol, 0.042f, 0.135f, 0.168f, 1.0f);
    glUniform4f(mLocVfParams, 0.026f, 0.62f, 650.0f, 0.85f);
    glBindVertexArray(mEmptyVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    mVolFogValid = true;
#else
    (void)invVP; (void)camPos; (void)sunDir; (void)sunCol;
#endif
}

void OverhaulRenderer::OnRoomDrawToken(const OverhaulDrawToken& token, const OverhaulFrameInfo& frame) {
#if !defined(__ANDROID__)
    (void)token; (void)frame;
#else
    const int32_t roomNum = static_cast<int32_t>(token.arg1 & 0xFFu);
    if (!mEnabled || !ShouldRunHdrOverlay(frame.scene_id, roomNum)) return;
    if (!mGlReady && !mShaderAttempted) InitGL();
    if (!mGlReady || !mProgPbr) return;
    EnsureZoneLoaded(frame.scene_id);
    if (mRoomModel.primitives.empty() && mInstBatches.empty()) return;
    if (!EnsureFbos(frame.fb_width ? frame.fb_width : 1280, frame.fb_height ? frame.fb_height : 720)) return;

    GLint prevFbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);

    // Derive camera position & inverse view-projection analytically
    InvertMat4(frame.modelview_proj, mLastInvVP);
    const float* iv = mLastInvVP;
    float camW = iv[15] + iv[11];
    if (std::fabs(camW) > 1e-4f) {
        mLastCamPos[0] = (iv[12] + iv[8]) / camW;
        mLastCamPos[1] = (iv[13] + iv[9]) / camW;
        mLastCamPos[2] = (iv[14] + iv[10]) / camW;
    }

    mLastFixedTod = mFixedTimeOfDay[frame.scene_id];
    float sx = -0.45f, sy = 0.72f, sz = -0.53f;
    float sl = std::sqrt(sx * sx + sy * sy + sz * sz);
    mLastSunDir[0] = sx / sl; mLastSunDir[1] = sy / sl; mLastSunDir[2] = sz / sl;
    if (mLastFixedTod) {
        mLastSunCol[0] = 0.44f; mLastSunCol[1] = 0.76f; mLastSunCol[2] = 0.82f;
    } else {
        int day = std::max(1, std::min(3, mEnv.day));
        if (day == 2)      { mLastSunCol[0] = 0.95f; mLastSunCol[1] = 0.74f; mLastSunCol[2] = 0.48f; }
        else if (day == 3) { mLastSunCol[0] = 0.92f; mLastSunCol[1] = 0.42f; mLastSunCol[2] = 0.36f; }
        else               { mLastSunCol[0] = 0.46f; mLastSunCol[1] = 0.74f; mLastSunCol[2] = 0.80f; }
    }

    // 1. 2-cascade shadow map pass (before main world draw)
    RenderShadowCascades(mLastSunDir, mLastCamPos);

    if (mHasTimerQuery && mProfilerEnabled && mQueryWorld[mQueryIdx]) {
        gBeginQueryEXT(kGL_TIME_ELAPSED_EXT, mQueryWorld[mQueryIdx]);
    }

    // 2. Bind linear RGBA16F HDR target
    glBindFramebuffer(GL_FRAMEBUFFER, mHdrFbo);
    glViewport(0, 0, static_cast<GLsizei>(mFbW), static_cast<GLsizei>(mFbH));
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glClearColor(0.032f, 0.098f, 0.128f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    // 3. Build Frame UBO
    FrameUboData fu{};
    std::memcpy(fu.viewProj, frame.modelview_proj, sizeof(fu.viewProj));
    std::memcpy(fu.proj, frame.projection, sizeof(fu.proj));
    SetIdentity(fu.view);
    std::memcpy(fu.invViewProj, mLastInvVP, sizeof(fu.invViewProj));
    std::memcpy(fu.cascadeVP[0], mCascadeVP[0], sizeof(fu.cascadeVP[0]));
    std::memcpy(fu.cascadeVP[1], mCascadeVP[1], sizeof(fu.cascadeVP[1]));
    fu.cameraPos[0] = mLastCamPos[0]; fu.cameraPos[1] = mLastCamPos[1]; fu.cameraPos[2] = mLastCamPos[2];
    fu.cameraPos[3] = mTimeSec;
    fu.sunDir[0] = mLastSunDir[0]; fu.sunDir[1] = mLastSunDir[1]; fu.sunDir[2] = mLastSunDir[2]; fu.sunDir[3] = 2.35f;
    fu.sunColor[0] = mLastSunCol[0]; fu.sunColor[1] = mLastSunCol[1]; fu.sunColor[2] = mLastSunCol[2];
    fu.sunColor[3] = mLastFixedTod ? 1.0f : static_cast<float>(std::max(1, std::min(3, mEnv.day)));
    if (mLastFixedTod) {
        fu.skyColor[0] = 0.14f; fu.skyColor[1] = 0.34f; fu.skyColor[2] = 0.40f; fu.skyColor[3] = 1.20f;
        fu.groundColor[0] = 0.045f; fu.groundColor[1] = 0.085f; fu.groundColor[2] = 0.055f; fu.groundColor[3] = 0.0f;
        fu.fogUpperColor[0] = 0.029f; fu.fogUpperColor[1] = 0.108f; fu.fogUpperColor[2] = 0.142f; fu.fogUpperColor[3] = 0.052f;
        fu.fogGroundColor[0] = 0.075f; fu.fogGroundColor[1] = 0.155f; fu.fogGroundColor[2] = 0.165f; fu.fogGroundColor[3] = 0.40f;
    } else {
        fu.skyColor[0] = 0.16f; fu.skyColor[1] = 0.34f; fu.skyColor[2] = 0.40f; fu.skyColor[3] = 1.15f;
        fu.groundColor[0] = 0.05f; fu.groundColor[1] = 0.08f; fu.groundColor[2] = 0.05f; fu.groundColor[3] = mEnv.time_fp32;
        fu.fogUpperColor[0] = 0.11f; fu.fogUpperColor[1] = 0.26f; fu.fogUpperColor[2] = 0.32f; fu.fogUpperColor[3] = 0.048f;
        fu.fogGroundColor[0] = 0.18f; fu.fogGroundColor[1] = 0.30f; fu.fogGroundColor[2] = 0.31f; fu.fogGroundColor[3] = 0.36f;
    }
    fu.fogParams[0] = 8.5f;   // Layer 1 ground mist max height 0.85m
    fu.fogParams[1] = 180.0f; // Layer 3 upper-rim haze start 18m
    fu.fogParams[2] = 0.028f;
    fu.fogParams[3] = 0.62f;
    fu.viewport[0] = static_cast<float>(mFbW);
    fu.viewport[1] = static_cast<float>(mFbH);
    fu.viewport[2] = 1.0f / fu.viewport[0];
    fu.viewport[3] = 1.0f / fu.viewport[1];
    fu.flags[0] = static_cast<float>(mQualityPreset);
    fu.flags[1] = mShadowValid ? 1.0f : 0.0f;
    fu.flags[2] = 0.0f; // GTAO runs after depth pre-pass/world pass for next-frame or resolve modulation
    fu.flags[3] = 1.0f; // 3-layer fog ON

    glBindBuffer(GL_UNIFORM_BUFFER, mUboFrame);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(fu), &fu);
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, mUboFrame);

    // Lights UBO (live Tatl/torch emitters + static Zone lights)
    LightsUboData lu{};
    int lc = 0;
    for (uint32_t i = 0; i < mEnv.emitter_count && lc < 8; i++) {
        lu.lights[lc].posRadius[0] = mEnv.emitters[i].pos[0];
        lu.lights[lc].posRadius[1] = mEnv.emitters[i].pos[1];
        lu.lights[lc].posRadius[2] = mEnv.emitters[i].pos[2];
        lu.lights[lc].posRadius[3] = mEnv.emitters[i].radius;
        lu.lights[lc].colorIntensity[0] = mEnv.emitters[i].color[0];
        lu.lights[lc].colorIntensity[1] = mEnv.emitters[i].color[1];
        lu.lights[lc].colorIntensity[2] = mEnv.emitters[i].color[2];
        lu.lights[lc].colorIntensity[3] = mEnv.emitters[i].intensity;
        lc++;
    }
    for (const auto& slt : mStaticLights) {
        if (lc >= 8) break;
        lu.lights[lc].posRadius[0] = slt.pos[0];
        lu.lights[lc].posRadius[1] = slt.pos[1];
        lu.lights[lc].posRadius[2] = slt.pos[2];
        lu.lights[lc].posRadius[3] = slt.radius;
        lu.lights[lc].colorIntensity[0] = slt.color[0];
        lu.lights[lc].colorIntensity[1] = slt.color[1];
        lu.lights[lc].colorIntensity[2] = slt.color[2];
        lu.lights[lc].colorIntensity[3] = slt.intensity;
        lc++;
    }
    lu.count = lc;
    glBindBuffer(GL_UNIFORM_BUFFER, mUboLights);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(lu), &lu);
    glBindBufferBase(GL_UNIFORM_BUFFER, 1, mUboLights);

    glUseProgram(mProgPbr);
    glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_2D, mShadowTex[0]);
    glActiveTexture(GL_TEXTURE4); glBindTexture(GL_TEXTURE_2D, mShadowTex[1]);
    glActiveTexture(GL_TEXTURE5); glBindTexture(GL_TEXTURE_2D, mGtaoTex);
    glActiveTexture(GL_TEXTURE6); glBindTexture(GL_TEXTURE_3D, mTexErosion3D);
    glUniform1i(mLocPbrAlb, 0);
    glUniform1i(mLocPbrNrm, 1);
    glUniform1i(mLocPbrOrm, 2);
    glUniform1i(mLocPbrS0, 3);
    glUniform1i(mLocPbrS1, 4);
    glUniform1i(mLocPbrGtao, 5);
    glUniform1i(mLocPbrEros, 6);
    glUniform3f(mLocPbrMossCol, 0.09f, 0.20f, 0.07f);

    float ident[16];
    SetIdentity(ident);
    glUniformMatrix4fv(mLocPbrModel, 1, GL_FALSE, ident);
    glUniform1f(mLocPbrWindFreq, 1.6f);

    auto drawModel = [&](const LoadedGlbModel& mdl, uint32_t instCount, uint32_t flags) {
        glUniform1i(mLocPbrUseInst, instCount > 0 ? 1 : 0);
        glUniform1f(mLocPbrWindStr, (flags & 1u) ? 1.8f : 0.0f);
        glUniform1f(mLocPbrSss, (flags & 8u) ? 0.55f : 0.0f);
        for (const auto& p : mdl.primitives) {
            glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, p.albedoTex);
            glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, p.normalTex);
            glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, p.ormTex);
            glUniform4fv(mLocPbrBaseCol, 1, p.baseColor);
            glUniform1f(mLocPbrRoughMin, p.roughnessMin);
            glUniform1f(mLocPbrMetal, p.metallic);
            glUniform1f(mLocPbrAlphaCut, p.alphaCutoff);
            glUniform1f(mLocPbrMossStr, (flags & 1u) ? 0.0f : p.mossStrength);
            glUniform3fv(mLocPbrEmissive, 1, p.emissive);
            glBindVertexArray(p.vao);
            if (instCount > 0) {
                glDrawElementsInstanced(GL_TRIANGLES, static_cast<GLsizei>(p.indexCount), GL_UNSIGNED_INT, nullptr,
                                        static_cast<GLsizei>(instCount));
                mLastTris += (p.indexCount / 3u) * instCount;
            } else {
                glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(p.indexCount), GL_UNSIGNED_INT, nullptr);
                mLastTris += p.indexCount / 3u;
            }
            mLastDrawCalls++;
        }
    };

    if (!mRoomModel.primitives.empty()) drawModel(mRoomModel, 0, 0);
    for (const auto& b : mInstBatches) drawModel(b.model, b.count, b.flags);

    // 4. Multi-variant glowing yellow-green forest wisp-critters (callouts/)
    if (mProgSpores && mSporeVao && mSporeCount > 0) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        glDepthMask(GL_FALSE);
        glUseProgram(mProgSpores);
        glUniformMatrix4fv(mLocSporeVP, 1, GL_FALSE, frame.modelview_proj);
        glUniform3f(mLocSporeRight, 1.0f, 0.0f, 0.0f);
        glUniform3f(mLocSporeUp, 0.0f, 1.0f, 0.0f);
        glUniform1f(mLocSporeTime, mTimeSec);
        glBindVertexArray(mSporeVao);
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(mSporeCount));
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }

    if (mHasTimerQuery && mProfilerEnabled && mQueryWorld[mQueryIdx]) {
        gEndQueryEXT(kGL_TIME_ELAPSED_EXT);
    }

    glBindVertexArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
    mRenderedThisFrame = true;
#endif
}

void OverhaulRenderer::OnPreHudResolve(const OverhaulFrameInfo& frame) {
#if !defined(__ANDROID__)
    (void)frame;
#else
    if (!mEnabled || !mRenderedThisFrame || !ShouldRunHdrOverlay(frame.scene_id, frame.room_num) || !mProgResolve || !mHdrFbo) return;

    if (mHasTimerQuery && mProfilerEnabled && mQueryPost[mQueryIdx]) {
        gBeginQueryEXT(kGL_TIME_ELAPSED_EXT, mQueryPost[mQueryIdx]);
    }

    // 1. Half-res GTAO (capped <= 960x680)
    RenderGtaoPass(1);
    // 2. Quarter-res Hillaire Sky + Bayer volumetric clouds (capped <= 480x340)
    RenderSkyPass(mLastInvVP, mLastCamPos, mLastSunDir, mLastSunCol, mLastFixedTod);
    // 3. Quarter-res Volumetric Fog + subtle diagonal canopy god rays (capped <= 480x340)
    RenderVolFogPass(mLastInvVP, mLastCamPos, mLastSunDir, mLastSunCol);

    // 4. 6-mip Karis bloom downsample/upsample (mip 0 capped <= 960x680)
    if (mProgBloomDown && mProgBloomUp) {
        glDisable(GL_DEPTH_TEST);
        glBindVertexArray(mEmptyVao);
        glUseProgram(mProgBloomDown);
        uint32_t sw = mFbW, sh = mFbH;
        uint32_t src = mHdrColorTex;
        for (int i = 0; i < 6; i++) {
            glBindFramebuffer(GL_FRAMEBUFFER, mBloomFbo[i]);
            glViewport(0, 0, static_cast<GLsizei>(mBloomW[i]), static_cast<GLsizei>(mBloomH[i]));
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, src);
            glUniform1i(mLocBdSrc, 0);
            glUniform2f(mLocBdTexel, 1.0f / sw, 1.0f / sh);
            glUniform1i(mLocBdFirst, i == 0 ? 1 : 0);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            src = mBloomTex[i];
            sw = mBloomW[i]; sh = mBloomH[i];
        }
        glUseProgram(mProgBloomUp);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        for (int i = 4; i >= 0; i--) {
            glBindFramebuffer(GL_FRAMEBUFFER, mBloomFbo[i]);
            glViewport(0, 0, static_cast<GLsizei>(mBloomW[i]), static_cast<GLsizei>(mBloomH[i]));
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, mBloomTex[i + 1]);
            glUniform1i(mLocBuSrc, 0);
            glUniform2f(mLocBuTexel, 1.0f / mBloomW[i + 1], 1.0f / mBloomH[i + 1]);
            glUniform1f(mLocBuRadius, 1.0f);
            glDrawArrays(GL_TRIANGLES, 0, 3);
        }
        glDisable(GL_BLEND);
    }

    // 5. Composite Sky + VolFog/GodRays + Bloom -> AgX -> 32^3 LUT -> dither (strictly before HUD/ImGui!)
    glBindFramebuffer(GL_FRAMEBUFFER, frame.fb_fbo);
    glViewport(0, 0, static_cast<GLsizei>(frame.fb_width ? frame.fb_width : mFbW),
               static_cast<GLsizei>(frame.fb_height ? frame.fb_height : mFbH));
    glDisable(GL_DEPTH_TEST);
    glUseProgram(mProgResolve);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, mHdrColorTex);
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, mHdrDepthTex);
    glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, mSkyTex);
    glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_2D, mVolFogTex);
    glActiveTexture(GL_TEXTURE4); glBindTexture(GL_TEXTURE_2D, mBloomTex[0]);
    glActiveTexture(GL_TEXTURE5); glBindTexture(GL_TEXTURE_3D, mTexLut3D ? mTexLut3D : mTexErosion3D);
    glUniform1i(mLocResHdr, 0);
    glUniform1i(mLocResDepth, 1);
    glUniform1i(mLocResSky, 2);
    glUniform1i(mLocResVf, 3);
    glUniform1i(mLocResBloom, 4);
    glUniform1i(mLocResLut, 5);
    glUniform1f(mLocResExp, 1.0f);
    glUniform1f(mLocResBloomStr, 0.22f);
    glUniform1f(mLocResLutStr, mTexLut3D ? 0.85f : 0.0f);
    glUniform1f(mLocResSkyBlend, mSkyValid ? 1.0f : 0.0f);
    glUniform1f(mLocResVfBlend, mVolFogValid ? 0.65f : 0.0f);
    glUniform1f(mLocResTime, mTimeSec);
    glBindVertexArray(mEmptyVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glEnable(GL_DEPTH_TEST);

    if (mHasTimerQuery && mProfilerEnabled && mQueryPost[mQueryIdx]) {
        gEndQueryEXT(kGL_TIME_ELAPSED_EXT);
        mQueryIssued[mQueryIdx] = true;
    }

    if (!mLoggedActivePipeline) {
        mLoggedActivePipeline = true;
        char msg[256];
        std::snprintf(msg, sizeof(msg),
                      "ACTIVE PIPELINE scene=0x%02X room=%d: shadow=%d gtao=%d(%ux%u) sky=%d volfog=%d(%ux%u) bloom=%ux%u wisps=%u water=%s",
                      static_cast<unsigned>(frame.scene_id & 0xFF), frame.room_num,
                      mShadowValid ? 1 : 0, mGtaoValid ? 1 : 0, mGtaoW, mGtaoH,
                      mSkyValid ? 1 : 0, mVolFogValid ? 1 : 0, mVolW, mVolH,
                      mBloomW[0], mBloomH[0], mSporeCount, mProgWater ? "ready" : "off");
        Log(OVERHAUL_LOG_INFO, msg);
    }
#endif
}

void OverhaulRenderer::OnPresentFrame() {
    if (mRenderedThisFrame && mProfilerEnabled) {
        mQueryIdx = (mQueryIdx + 1) % kQueryRing;
    }
}

} // namespace overhaul
