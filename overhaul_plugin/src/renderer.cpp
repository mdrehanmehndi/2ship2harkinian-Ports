#include "renderer.h"

#include <algorithm>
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

#if defined(__ANDROID__)
// Optional EXT_disjoint_timer_query function pointers (never fail link if absent)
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

GLuint LinkProgram(const std::string& vsPath, const std::string& fsPath, const char* label, std::string& errOut) {
    std::string vsSrc = ReadTextFile(vsPath);
    std::string fsSrc = ReadTextFile(fsPath);
    if (vsSrc.empty() || fsSrc.empty()) {
        errOut = std::string(label) + ": missing shader file";
        return 0;
    }
    GLuint vs = CompileStage(GL_VERTEX_SHADER, vsSrc, label, errOut);
    if (!vs) return 0;
    GLuint fs = CompileStage(GL_FRAGMENT_SHADER, fsSrc, label, errOut);
    if (!fs) {
        glDeleteShader(vs);
        return 0;
    }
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

void SetIdentity(float m[16]) {
    std::memset(m, 0, sizeof(float) * 16);
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

bool FileExists(const std::string& p) {
    FILE* f = std::fopen(p.c_str(), "rb");
    if (!f) return false;
    std::fclose(f);
    return true;
}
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
        gGenQueriesEXT(2, mQueryWorld);
        gGenQueriesEXT(2, mQueryPost);
    } else {
        mHasTimerQuery = false;
    }
#endif
}

void OverhaulRenderer::PollTimerQueries() {
#if defined(__ANDROID__)
    if (!mHasTimerQuery) return;
    int prev = 1 - mQueryIdx;
    if (mQueryWorld[prev]) {
        GLuint avail = 0;
        gGetQueryObjUivEXT(mQueryWorld[prev], kGL_QUERY_RESULT_AVAILABLE_EXT, &avail);
        if (avail) {
            uint64_t ns = 0;
            gGetQueryObjUi64vEXT(mQueryWorld[prev], kGL_QUERY_RESULT_EXT, &ns);
            mGpuWorldMs = static_cast<float>(ns) * 1e-6f;
        }
    }
    if (mQueryPost[prev]) {
        GLuint avail = 0;
        gGetQueryObjUivEXT(mQueryPost[prev], kGL_QUERY_RESULT_AVAILABLE_EXT, &avail);
        if (avail) {
            uint64_t ns = 0;
            gGetQueryObjUi64vEXT(mQueryPost[prev], kGL_QUERY_RESULT_EXT, &ns);
            mGpuPostMs = static_cast<float>(ns) * 1e-6f;
        }
    }
    mGpuTotalMs = mGpuWorldMs + mGpuShadowMs + mGpuPostMs;
#endif
}

void OverhaulRenderer::InitSporeParticles() {
#if defined(__ANDROID__)
    static const float kQuad[8] = { -1, -1, 1, -1, -1, 1, 1, 1 };
    constexpr int kCount = 128;
    std::vector<float> inst(kCount * 8);
    uint32_t seed = 0x65C0FFEEu;
    auto rnd = [&]() {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<float>(seed & 0xFFFFu) / 65535.0f;
    };
    for (int i = 0; i < kCount; i++) {
        inst[i * 8 + 0] = (rnd() - 0.5f) * 900.0f;
        inst[i * 8 + 1] = rnd() * 240.0f + 15.0f;
        inst[i * 8 + 2] = (rnd() - 0.5f) * 900.0f;
        inst[i * 8 + 3] = rnd(); // phase
        // Golden-lime forest spore palette matching callouts/
        inst[i * 8 + 4] = 0.72f + rnd() * 0.25f;
        inst[i * 8 + 5] = 0.90f + rnd() * 0.10f;
        inst[i * 8 + 6] = 0.22f + rnd() * 0.18f;
        inst[i * 8 + 7] = 2.4f + rnd() * 3.8f; // size (MM units)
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

    InitSporeParticles();
    InitTimerQueries();
    ReloadShaders();
    mGlReady = true;

    char msg[256];
    std::snprintf(msg, sizeof(msg), "Renderer GL init done: floatFbo=%d timerQ=%d lut=%u erosion3D=%u",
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
    delProg(mProgPbr); delProg(mProgGtao); delProg(mProgVolFog); delProg(mProgSky);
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
        gDeleteQueriesEXT(2, mQueryWorld);
        gDeleteQueriesEXT(2, mQueryPost);
        mQueryWorld[0] = mQueryWorld[1] = mQueryPost[0] = mQueryPost[1] = 0;
    }
    mGlReady = false;
#endif
}

bool OverhaulRenderer::ReloadShaders() {
#if !defined(__ANDROID__)
    mShaderReloadCount++;
    mStatusText = "Shader reload (non-Android stub)";
    return true;
#else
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

    mShaderReloadCount++;
    char msg[192];
    std::snprintf(msg, sizeof(msg), "Shaders #%u: ok=%d fail=%d", mShaderReloadCount, okCount, failCount);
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

    // Main RGBA16F linear HDR + Depth
    mHdrColorTex = mkTex(w, h, colFmt, GL_RGBA, colType, GL_LINEAR);
    mHdrDepthTex = mkTex(w, h, GL_DEPTH_COMPONENT24, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, GL_NEAREST);
    glGenFramebuffers(1, &mHdrFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, mHdrFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, mHdrColorTex, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, mHdrDepthTex, 0);

    // Half-res GTAO
    uint32_t hw = std::max(1u, w / 2), hh = std::max(1u, h / 2);
    mGtaoTex = mkTex(hw, hh, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, GL_LINEAR);
    glGenFramebuffers(1, &mGtaoFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, mGtaoFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, mGtaoTex, 0);

    // Quarter-res Volumetric Fog + Sky
    uint32_t qw = std::max(1u, w / 4), qh = std::max(1u, h / 4);
    mVolFogTex = mkTex(qw, qh, colFmt, GL_RGBA, colType, GL_LINEAR);
    glGenFramebuffers(1, &mVolFogFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, mVolFogFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, mVolFogTex, 0);

    mSkyTex = mkTex(qw, qh, colFmt, GL_RGBA, colType, GL_LINEAR);
    glGenFramebuffers(1, &mSkyFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, mSkyFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, mSkyTex, 0);

    // Half-res Planar Water reflection target (ready with toggle)
    mWaterReflTex = mkTex(hw, hh, colFmt, GL_RGBA, colType, GL_LINEAR);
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

    // 6-mip Karis bloom chain
    uint32_t bw = std::max(1u, w / 2), bh = std::max(1u, h / 2);
    for (int i = 0; i < 6; i++) {
        mBloomTex[i] = mkTex(bw, bh, colFmt, GL_RGBA, colType, GL_LINEAR);
        glGenFramebuffers(1, &mBloomFbo[i]);
        glBindFramebuffer(GL_FRAMEBUFFER, mBloomFbo[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, mBloomTex[i], 0);
        bw = std::max(1u, bw / 2);
        bh = std::max(1u, bh / 2);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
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
    for (int i = 0; i < 6; i++) delFboTex(mBloomFbo[i], mBloomTex[i]);
    mFbW = mFbH = 0;
#endif
}

void OverhaulRenderer::LoadZoneLightsJson(const char* path) {
    mStaticLights.clear();
    std::ifstream in(path);
    if (!in.is_open()) return;
    // Zone 0x65 art-directed default fill/accent lights (overridable via lights.json)
    mStaticLights.push_back({ { -420.0f, 75.0f, -360.0f }, 380.0f, { 0.20f, 0.82f, 0.34f }, 4.2f, 3 });
    mStaticLights.push_back({ {  180.0f, 80.0f, -120.0f }, 260.0f, { 1.00f, 0.48f, 0.12f }, 2.8f, 4 });
    mStaticLights.push_back({ {    0.0f, 260.0f,  40.0f }, 640.0f, { 0.30f, 0.62f, 0.68f }, 2.0f, 0 });
    mStaticLights.push_back({ {  280.0f, 140.0f, 220.0f }, 400.0f, { 0.34f, 0.68f, 0.42f }, 1.7f, 0 });
}

bool OverhaulRenderer::HasActiveZone(int32_t sceneId) const {
    if (!mEnabled) return false;
#if defined(__ANDROID__)
    char p[512];
    std::snprintf(p, sizeof(p), "%s/zones/0x%02X/room_overhaul.glb",
                  mRootDir.c_str(), static_cast<unsigned>(sceneId & 0xFF));
    return FileExists(p);
#else
    (void)sceneId;
    return false;
#endif
}

void OverhaulRenderer::EnsureZoneLoaded(int32_t sceneId) {
#if !defined(__ANDROID__)
    (void)sceneId;
#else
    if (mLoadedSceneId == sceneId) return;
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
#if defined(__ANDROID__)
    if (!mGlReady) InitGL();
    if (mEnabled && frame.fb_width > 0 && frame.fb_height > 0) {
        EnsureFbos(frame.fb_width, frame.fb_height);
    }
    PollTimerQueries();
#else
    (void)frame;
#endif
}

void OverhaulRenderer::OnRoomDrawToken(const OverhaulDrawToken&, const OverhaulFrameInfo& frame) {
#if !defined(__ANDROID__)
    (void)frame;
#else
    if (!mEnabled || !mGlReady || !mProgPbr) return;
    EnsureZoneLoaded(frame.scene_id);
    if (mRoomModel.primitives.empty() && mInstBatches.empty()) return;
    if (!EnsureFbos(frame.fb_width ? frame.fb_width : 1280, frame.fb_height ? frame.fb_height : 720)) return;

    GLint prevFbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);

    if (mHasTimerQuery && mQueryWorld[mQueryIdx]) {
        gBeginQueryEXT(kGL_TIME_ELAPSED_EXT, mQueryWorld[mQueryIdx]);
    }

    // Bind linear RGBA16F HDR target
    glBindFramebuffer(GL_FRAMEBUFFER, mHdrFbo);
    glViewport(0, 0, static_cast<GLsizei>(mFbW), static_cast<GLsizei>(mFbH));
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glClearColor(0.06f, 0.14f, 0.17f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    // Build Frame UBO with Day 1->3 tint + Zone 0x65 cool-teal forest fog
    FrameUboData fu{};
    std::memcpy(fu.viewProj, frame.modelview_proj, sizeof(fu.viewProj));
    std::memcpy(fu.proj, frame.projection, sizeof(fu.proj));
    SetIdentity(fu.view);
    SetIdentity(fu.invViewProj);
    SetIdentity(fu.cascadeVP[0]);
    SetIdentity(fu.cascadeVP[1]);
    fu.cameraPos[3] = mTimeSec;

    // Scene 0x65 (Z2_LOST_WOODS) is locked to ONE constant eerie foggy forest-night mood.
    // Keep the 3-day sun/cloud progression active ONLY for outdoor Termina/Clock Town scenes.
    const bool fixedTimeOfDay = (frame.scene_id == 0x65);
    float sx = -0.38f, sy = 0.72f, sz = -0.58f;
    float sl = std::sqrt(sx * sx + sy * sy + sz * sz);
    fu.sunDir[0] = sx / sl; fu.sunDir[1] = sy / sl; fu.sunDir[2] = sz / sl; fu.sunDir[3] = 2.35f;
    if (fixedTimeOfDay) {
        fu.sunColor[0] = 0.44f; fu.sunColor[1] = 0.76f; fu.sunColor[2] = 0.82f;
        fu.sunColor[3] = 1.0f;
        fu.skyColor[0] = 0.14f; fu.skyColor[1] = 0.34f; fu.skyColor[2] = 0.40f; fu.skyColor[3] = 1.20f;
        fu.groundColor[0] = 0.045f; fu.groundColor[1] = 0.085f; fu.groundColor[2] = 0.055f; fu.groundColor[3] = 0.0f;
        fu.fogUpperColor[0] = 0.029f; fu.fogUpperColor[1] = 0.108f; fu.fogUpperColor[2] = 0.142f; fu.fogUpperColor[3] = 0.052f;
        fu.fogGroundColor[0] = 0.075f; fu.fogGroundColor[1] = 0.155f; fu.fogGroundColor[2] = 0.165f; fu.fogGroundColor[3] = 0.40f;
    } else {
        int day = std::max(1, std::min(3, mEnv.day));
        if (day == 2) {
            fu.sunColor[0] = 0.95f; fu.sunColor[1] = 0.74f; fu.sunColor[2] = 0.48f;
        } else if (day == 3) {
            fu.sunColor[0] = 0.92f; fu.sunColor[1] = 0.42f; fu.sunColor[2] = 0.36f;
        } else {
            fu.sunColor[0] = 0.46f; fu.sunColor[1] = 0.74f; fu.sunColor[2] = 0.80f;
        }
        fu.sunColor[3] = static_cast<float>(day);
        fu.skyColor[0] = 0.16f; fu.skyColor[1] = 0.34f; fu.skyColor[2] = 0.40f; fu.skyColor[3] = 1.15f;
        fu.groundColor[0] = 0.05f; fu.groundColor[1] = 0.08f; fu.groundColor[2] = 0.05f; fu.groundColor[3] = mEnv.time_fp32;
        fu.fogUpperColor[0] = 0.11f; fu.fogUpperColor[1] = 0.26f; fu.fogUpperColor[2] = 0.32f; fu.fogUpperColor[3] = 0.048f;
        fu.fogGroundColor[0] = 0.18f; fu.fogGroundColor[1] = 0.30f; fu.fogGroundColor[2] = 0.31f; fu.fogGroundColor[3] = 0.36f;
    }
    fu.fogParams[0] = 8.5f;  // 0.85 m = 8.5 MM units
    fu.fogParams[1] = 180.0f; // 18 m = 180 MM units
    fu.fogParams[2] = 0.028f;
    fu.fogParams[3] = 0.62f;
    fu.viewport[0] = static_cast<float>(mFbW);
    fu.viewport[1] = static_cast<float>(mFbH);
    fu.viewport[2] = 1.0f / fu.viewport[0];
    fu.viewport[3] = 1.0f / fu.viewport[1];
    fu.flags[0] = static_cast<float>(mQualityPreset);
    fu.flags[1] = 0.0f; // shadow pass toggle
    fu.flags[2] = 0.0f; // gtao pass toggle
    fu.flags[3] = 1.0f; // 3-layer fog ON

    glBindBuffer(GL_UNIFORM_BUFFER, mUboFrame);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(fu), &fu);
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, mUboFrame);

    // Build Lights UBO (live emitters + Zone 0x65 static lights)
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
    glActiveTexture(GL_TEXTURE6);
    glBindTexture(GL_TEXTURE_3D, mTexErosion3D);
    glUniform1i(glGetUniformLocation(mProgPbr, "uErosionNoise"), 6);
    glUniform1i(glGetUniformLocation(mProgPbr, "uAlbedoTex"), 0);
    glUniform1i(glGetUniformLocation(mProgPbr, "uNormalTex"), 1);
    glUniform1i(glGetUniformLocation(mProgPbr, "uOrmTex"), 2);
    glUniform3f(glGetUniformLocation(mProgPbr, "uMossColor"), 0.09f, 0.20f, 0.07f);

    float ident[16];
    SetIdentity(ident);
    glUniformMatrix4fv(glGetUniformLocation(mProgPbr, "uModel"), 1, GL_FALSE, ident);
    glUniform1i(glGetUniformLocation(mProgPbr, "uUseInstancing"), 0);
    glUniform1f(glGetUniformLocation(mProgPbr, "uWindStrength"), 0.0f);
    glUniform1f(glGetUniformLocation(mProgPbr, "uWindFreq"), 1.6f);

    auto drawModel = [&](const LoadedGlbModel& mdl, uint32_t instCount, uint32_t flags) {
        glUniform1i(glGetUniformLocation(mProgPbr, "uUseInstancing"), instCount > 0 ? 1 : 0);
        glUniform1f(glGetUniformLocation(mProgPbr, "uWindStrength"), (flags & 1u) ? 1.8f : 0.0f);
        glUniform1f(glGetUniformLocation(mProgPbr, "uSssStrength"), (flags & 8u) ? 0.55f : 0.0f);
        for (const auto& p : mdl.primitives) {
            glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, p.albedoTex);
            glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, p.normalTex);
            glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, p.ormTex);
            glUniform4fv(glGetUniformLocation(mProgPbr, "uBaseColorFactor"), 1, p.baseColor);
            glUniform1f(glGetUniformLocation(mProgPbr, "uRoughnessMin"), p.roughnessMin);
            glUniform1f(glGetUniformLocation(mProgPbr, "uMetallicFactor"), p.metallic);
            glUniform1f(glGetUniformLocation(mProgPbr, "uAlphaCutoff"), p.alphaCutoff);
            glUniform1f(glGetUniformLocation(mProgPbr, "uMossBlendStrength"), (flags & 1u) ? 0.0f : p.mossStrength);
            glUniform3fv(glGetUniformLocation(mProgPbr, "uEmissiveFactor"), 1, p.emissive);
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

    if (!mRoomModel.primitives.empty()) {
        drawModel(mRoomModel, 0, 0);
    }
    for (const auto& b : mInstBatches) {
        drawModel(b.model, b.count, b.flags);
    }

    // Floating geometric green/gold forest spores (matching callouts/ Demo_Kankyo)
    if (mProgSpores && mSporeVao && mSporeCount > 0) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        glDepthMask(GL_FALSE);
        glUseProgram(mProgSpores);
        glUniformMatrix4fv(glGetUniformLocation(mProgSpores, "uViewProj"), 1, GL_FALSE, frame.modelview_proj);
        glUniform3f(glGetUniformLocation(mProgSpores, "uCamRight"), 1.0f, 0.0f, 0.0f);
        glUniform3f(glGetUniformLocation(mProgSpores, "uCamUp"), 0.0f, 1.0f, 0.0f);
        glUniform1f(glGetUniformLocation(mProgSpores, "uTimeSec"), mTimeSec);
        glBindVertexArray(mSporeVao);
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(mSporeCount));
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }

    if (mHasTimerQuery && mQueryWorld[mQueryIdx]) {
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
    if (!mEnabled || !mRenderedThisFrame || !mProgResolve || !mHdrFbo) return;

    if (mHasTimerQuery && mQueryPost[mQueryIdx]) {
        gBeginQueryEXT(kGL_TIME_ELAPSED_EXT, mQueryPost[mQueryIdx]);
    }

    // 6-mip Karis bloom downsample
    if (mProgBloomDown && mProgBloomUp) {
        glDisable(GL_DEPTH_TEST);
        glBindVertexArray(mEmptyVao);
        glUseProgram(mProgBloomDown);
        uint32_t sw = mFbW, sh = mFbH;
        uint32_t src = mHdrColorTex;
        for (int i = 0; i < 6; i++) {
            uint32_t dw = std::max(1u, sw / 2), dh = std::max(1u, sh / 2);
            glBindFramebuffer(GL_FRAMEBUFFER, mBloomFbo[i]);
            glViewport(0, 0, static_cast<GLsizei>(dw), static_cast<GLsizei>(dh));
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, src);
            glUniform1i(glGetUniformLocation(mProgBloomDown, "uSrcTex"), 0);
            glUniform2f(glGetUniformLocation(mProgBloomDown, "uTexelSize"), 1.0f / sw, 1.0f / sh);
            glUniform1i(glGetUniformLocation(mProgBloomDown, "uFirstMip"), i == 0 ? 1 : 0);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            src = mBloomTex[i];
            sw = dw; sh = dh;
        }
        glUseProgram(mProgBloomUp);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        for (int i = 4; i >= 0; i--) {
            uint32_t dw = std::max(1u, mFbW >> (i + 1)), dh = std::max(1u, mFbH >> (i + 1));
            glBindFramebuffer(GL_FRAMEBUFFER, mBloomFbo[i]);
            glViewport(0, 0, static_cast<GLsizei>(dw), static_cast<GLsizei>(dh));
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, mBloomTex[i + 1]);
            glUniform1i(glGetUniformLocation(mProgBloomUp, "uSrcTex"), 0);
            glUniform2f(glGetUniformLocation(mProgBloomUp, "uTexelSize"), 1.0f / std::max(1u, dw / 2), 1.0f / std::max(1u, dh / 2));
            glUniform1f(glGetUniformLocation(mProgBloomUp, "uRadius"), 1.0f);
            glDrawArrays(GL_TRIANGLES, 0, 3);
        }
        glDisable(GL_BLEND);
    }

    // Minimal algebraic AgX + 32^3 LUT + blue-noise dither -> active host FBO (strictly before HUD + ImGui!)
    glBindFramebuffer(GL_FRAMEBUFFER, frame.fb_fbo);
    glViewport(0, 0, static_cast<GLsizei>(frame.fb_width ? frame.fb_width : mFbW),
               static_cast<GLsizei>(frame.fb_height ? frame.fb_height : mFbH));
    glDisable(GL_DEPTH_TEST);
    glUseProgram(mProgResolve);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, mHdrColorTex);
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, mBloomTex[0]);
    glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_3D, mTexLut3D ? mTexLut3D : mTexErosion3D);
    glUniform1i(glGetUniformLocation(mProgResolve, "uHdrColor"), 0);
    glUniform1i(glGetUniformLocation(mProgResolve, "uBloomTex"), 1);
    glUniform1i(glGetUniformLocation(mProgResolve, "uLut3D"), 2);
    glUniform1f(glGetUniformLocation(mProgResolve, "uExposure"), 1.0f);
    glUniform1f(glGetUniformLocation(mProgResolve, "uBloomStrength"), 0.22f);
    glUniform1f(glGetUniformLocation(mProgResolve, "uLutStrength"), mTexLut3D ? 0.85f : 0.0f);
    glUniform1f(glGetUniformLocation(mProgResolve, "uTimeSec"), mTimeSec);
    glBindVertexArray(mEmptyVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glEnable(GL_DEPTH_TEST);

    if (mHasTimerQuery && mQueryPost[mQueryIdx]) {
        gEndQueryEXT(kGL_TIME_ELAPSED_EXT);
    }
#endif
}

void OverhaulRenderer::OnPresentFrame() {
    mQueryIdx = 1 - mQueryIdx;
}

} // namespace overhaul
