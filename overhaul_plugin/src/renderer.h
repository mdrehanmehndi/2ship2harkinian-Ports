#pragma once

#include "OverhaulPluginABI.h"
#include "asset_loaders.h"

#include <cstdint>
#include <string>
#include <vector>

namespace overhaul {

class OverhaulRenderer {
  public:
    OverhaulRenderer() = default;
    ~OverhaulRenderer();

    void SetHost(const OverhaulHostAPI* host);
    void InitGL();
    void ShutdownGL();
    bool ReloadShaders();

    void SetEnvState(const OverhaulEnvState& env);
    void OnFrameBegin(const OverhaulFrameInfo& frame);
    void OnRoomDrawToken(const OverhaulDrawToken& token, const OverhaulFrameInfo& frame);
    void OnPreHudResolve(const OverhaulFrameInfo& frame);
    void OnPresentFrame();

    bool HasActiveZone(int32_t sceneId) const;
    void EnsureZoneLoaded(int32_t sceneId);

    uint32_t GetShaderReloadCount() const { return mShaderReloadCount; }
    uint32_t GetLastDrawCalls() const { return mLastDrawCalls; }
    uint32_t GetLastTris() const { return mLastTris; }
    float GetGpuTotalMs() const { return mGpuTotalMs; }
    float GetGpuWorldMs() const { return mGpuWorldMs; }
    float GetGpuShadowMs() const { return mGpuShadowMs; }
    float GetGpuPostMs() const { return mGpuPostMs; }
    const char* GetStatusText() const { return mStatusText.c_str(); }

    bool mEnabled = false;
    bool mWaterEnabled = false;
    int32_t mQualityPreset = 0; // 0=30fps quality, 1=60fps balanced, 2=low

  private:
    bool EnsureFbos(uint32_t w, uint32_t h);
    void DestroyFbos();
    void InitSporeParticles();
    void InitTimerQueries();
    void PollTimerQueries();
    void LoadZoneLightsJson(const char* path);
    void Log(int level, const char* msg) const;

    const OverhaulHostAPI* mHost = nullptr;
    std::string mRootDir = "/sdcard/Download/mm_overhaul";
    std::string mStatusText = "Initialized";

    bool mGlReady = false;
    bool mHasFloatFbo = false;
    bool mHasTimerQuery = false;
    uint32_t mShaderReloadCount = 0;

    // Programs
    uint32_t mProgPbr = 0;
    uint32_t mProgGtao = 0;
    uint32_t mProgVolFog = 0;
    uint32_t mProgSky = 0;
    uint32_t mProgSpores = 0;
    uint32_t mProgWater = 0;
    uint32_t mProgBloomDown = 0;
    uint32_t mProgBloomUp = 0;
    uint32_t mProgResolve = 0;

    // Default textures & LUTs
    uint32_t mTexWhite = 0;
    uint32_t mTexFlatNormal = 0;
    uint32_t mTexDefaultOrm = 0;
    uint32_t mTexErosion3D = 0;
    uint32_t mTexLut3D = 0;

    // UBOs & fullscreen VAO
    uint32_t mUboFrame = 0;
    uint32_t mUboLights = 0;
    uint32_t mEmptyVao = 0;

    // Spore particles VAO/VBO
    uint32_t mSporeVao = 0;
    uint32_t mSporeQuadVbo = 0;
    uint32_t mSporeInstVbo = 0;
    uint32_t mSporeCount = 0;

    // Pre-allocated FBOs
    uint32_t mFbW = 0, mFbH = 0;
    uint32_t mHdrFbo = 0, mHdrColorTex = 0, mHdrDepthTex = 0;
    uint32_t mGtaoFbo = 0, mGtaoTex = 0;
    uint32_t mVolFogFbo = 0, mVolFogTex = 0;
    uint32_t mSkyFbo = 0, mSkyTex = 0;
    uint32_t mWaterReflFbo = 0, mWaterReflTex = 0;
    uint32_t mShadowFbo[2] = { 0, 0 };
    uint32_t mShadowTex[2] = { 0, 0 };
    uint32_t mBloomFbo[6] = { 0, 0, 0, 0, 0, 0 };
    uint32_t mBloomTex[6] = { 0, 0, 0, 0, 0, 0 };

    // Loaded zone data
    int32_t mLoadedSceneId = -1;
    LoadedGlbModel mRoomModel;
    struct RuntimeBatch {
        LoadedGlbModel model;
        uint32_t instVbo = 0;
        uint32_t count = 0;
        uint32_t flags = 0;
        float maxDrawDist = 1800.0f;
    };
    std::vector<RuntimeBatch> mInstBatches;

    // Environment & lights
    OverhaulEnvState mEnv{};
    struct StaticPointLight {
        float pos[3];
        float radius;
        float color[3];
        float intensity;
        uint32_t kind;
    };
    std::vector<StaticPointLight> mStaticLights;
    float mTimeSec = 0.0f;

    // Frame stats
    uint32_t mLastDrawCalls = 0;
    uint32_t mLastTris = 0;
    float mGpuTotalMs = 0.0f;
    float mGpuWorldMs = 0.0f;
    float mGpuShadowMs = 0.0f;
    float mGpuPostMs = 0.0f;
    bool mRenderedThisFrame = false;

    // Timer query handles (via eglGetProcAddress)
    uint32_t mQueryWorld[2] = { 0, 0 };
    uint32_t mQueryPost[2] = { 0, 0 };
    int mQueryIdx = 0;
};

} // namespace overhaul
