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
    void LoadManifest();
    void InitGL();
    void ShutdownGL();
    bool ReloadShaders();

    void SetEnvState(const OverhaulEnvState& env);
    void OnFrameBegin(const OverhaulFrameInfo& frame);
    void OnRoomDrawToken(const OverhaulDrawToken& token, const OverhaulFrameInfo& frame);
    void OnPreHudResolve(const OverhaulFrameInfo& frame);
    void OnPresentFrame();

    // Zero-IO O(1) lookups (cached from overhaul_manifest.json — NEVER touches /sdcard/ per frame!)
    bool IsZoneConfigured(int32_t sceneId) const;
    bool IsRoomActive(int32_t sceneId, int32_t roomNum) const;
    bool ShouldStripLighting(int32_t sceneId, int32_t roomNum) const;
    bool ShouldStripFog(int32_t sceneId, int32_t roomNum) const;
    bool ShouldStripShade(int32_t sceneId, int32_t roomNum) const;
    bool ShouldRunHdrOverlay(int32_t sceneId, int32_t roomNum) const;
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
    bool mProfilerEnabled = false; // only poll timer queries when profiler active
    int32_t mQualityPreset = 0;    // 0=30fps quality, 1=60fps balanced, 2=low

  private:
    bool EnsureFbos(uint32_t w, uint32_t h);
    void DestroyFbos();
    void CacheUniformLocations();
    void InitSporeParticles();
    void InitShadowProgram();
    void InitTimerQueries();
    void PollTimerQueries();
    void LoadZoneLightsJson(const char* path);
    void RenderShadowCascades(const float sunDir[3], const float center[3]);
    void RenderGtaoPass(uint32_t nearFarActive);
    void RenderSkyPass(const float invVP[16], const float camPos[3], const float sunDir[3],
                       const float sunCol[3], bool fixedTod);
    void RenderVolFogPass(const float invVP[16], const float camPos[3], const float sunDir[3],
                          const float sunCol[3]);
    void Log(int level, const char* msg) const;

    const OverhaulHostAPI* mHost = nullptr;
    std::string mRootDir = "/sdcard/Download/mm_overhaul";
    std::string mStatusText = "Initialized (passthrough)";

    // Cached manifest table (zero per-frame /sdcard/ IO!)
    bool mManifestLoaded = false;
    bool mActiveZone[256] = {};
    uint32_t mRoomMask[256] = {};
    bool mReplaceRoomFlag[256] = {};
    bool mStripLightingFlag[256] = {};
    bool mStripFogFlag[256] = {};
    bool mStripShadeFlag[256] = {};
    bool mHdrOverlayFlag[256] = {};
    bool mFixedTimeOfDay[256] = {};

    bool mGlReady = false;
    bool mShaderAttempted = false;
    bool mHasFloatFbo = false;
    bool mHasTimerQuery = false;
    bool mLoggedActivePipeline = false;
    uint32_t mShaderReloadCount = 0;

    // Programs
    uint32_t mProgShadow = 0;
    uint32_t mProgPbr = 0;
    uint32_t mProgGtao = 0;
    uint32_t mProgVolFog = 0;
    uint32_t mProgSky = 0;
    uint32_t mProgSpores = 0;
    uint32_t mProgWater = 0;
    uint32_t mProgBloomDown = 0;
    uint32_t mProgBloomUp = 0;
    uint32_t mProgResolve = 0;

    // Cached uniform locations (zero per-frame string hashing!)
    int32_t mLocPbrModel = -1, mLocPbrUseInst = -1, mLocPbrWindStr = -1, mLocPbrWindFreq = -1;
    int32_t mLocPbrAlb = -1, mLocPbrNrm = -1, mLocPbrOrm = -1, mLocPbrS0 = -1, mLocPbrS1 = -1;
    int32_t mLocPbrGtao = -1, mLocPbrEros = -1, mLocPbrMossCol = -1, mLocPbrBaseCol = -1;
    int32_t mLocPbrRoughMin = -1, mLocPbrMetal = -1, mLocPbrAlphaCut = -1, mLocPbrSss = -1;
    int32_t mLocPbrMossStr = -1, mLocPbrEmissive = -1;

    int32_t mLocShadVP = -1, mLocShadModel = -1, mLocShadUseInst = -1;

    int32_t mLocSporeVP = -1, mLocSporeRight = -1, mLocSporeUp = -1, mLocSporeTime = -1;

    int32_t mLocGtaoDepth = -1, mLocGtaoViewport = -1, mLocGtaoRadius = -1;
    int32_t mLocGtaoBias = -1, mLocGtaoIntensity = -1, mLocGtaoNear = -1, mLocGtaoFar = -1;

    int32_t mLocSkyInvVP = -1, mLocSkyCamPos = -1, mLocSkySunDir = -1, mLocSkySunCol = -1;
    int32_t mLocSkyZenith = -1, mLocSkyHorizon = -1;

    int32_t mLocVfDepth = -1, mLocVfS0 = -1, mLocVfS1 = -1, mLocVfEros = -1;
    int32_t mLocVfInvVP = -1, mLocVfCas0 = -1, mLocVfCas1 = -1;
    int32_t mLocVfCamPos = -1, mLocVfSunDir = -1, mLocVfSunCol = -1, mLocVfFogCol = -1, mLocVfParams = -1;

    int32_t mLocBdSrc = -1, mLocBdTexel = -1, mLocBdFirst = -1;
    int32_t mLocBuSrc = -1, mLocBuTexel = -1, mLocBuRadius = -1;

    int32_t mLocResHdr = -1, mLocResDepth = -1, mLocResSky = -1, mLocResVf = -1;
    int32_t mLocResBloom = -1, mLocResLut = -1, mLocResExp = -1, mLocResBloomStr = -1;
    int32_t mLocResLutStr = -1, mLocResSkyBlend = -1, mLocResVfBlend = -1, mLocResTime = -1;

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

    // Wisp/Spore particles VAO/VBO
    uint32_t mSporeVao = 0;
    uint32_t mSporeQuadVbo = 0;
    uint32_t mSporeInstVbo = 0;
    uint32_t mSporeCount = 0;

    // Pre-allocated FBOs with capped mobile resolutions
    uint32_t mFbW = 0, mFbH = 0;
    uint32_t mGtaoW = 0, mGtaoH = 0;
    uint32_t mVolW = 0, mVolH = 0;
    uint32_t mWaterW = 0, mWaterH = 0;
    uint32_t mBloomW[6] = {}, mBloomH[6] = {};

    uint32_t mHdrFbo = 0, mHdrColorTex = 0, mHdrDepthTex = 0;
    uint32_t mGtaoFbo = 0, mGtaoTex = 0;
    uint32_t mVolFogFbo = 0, mVolFogTex = 0;
    uint32_t mSkyFbo = 0, mSkyTex = 0;
    uint32_t mWaterReflFbo = 0, mWaterReflTex = 0;
    uint32_t mShadowFbo[2] = { 0, 0 };
    uint32_t mShadowTex[2] = { 0, 0 };
    uint32_t mBloomFbo[6] = { 0, 0, 0, 0, 0, 0 };
    uint32_t mBloomTex[6] = { 0, 0, 0, 0, 0, 0 };

    float mCascadeVP[2][16] = {};
    float mLastInvVP[16] = {};
    float mLastCamPos[3] = { 0.0f, 120.0f, 0.0f };
    float mLastSunDir[3] = { -0.45f, 0.72f, -0.53f };
    float mLastSunCol[3] = { 0.44f, 0.76f, 0.82f };
    bool mLastFixedTod = true;
    bool mShadowValid = false;
    bool mGtaoValid = false;
    bool mSkyValid = false;
    bool mVolFogValid = false;

    // Loaded zone data (loaded ONCE per scene, failure-cached!)
    int32_t mLoadedSceneId = -1;
    int32_t mLoadAttemptedSceneId = -1;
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

    // 3-frame async timer query ring buffer (never stalls GPU!)
    static constexpr int kQueryRing = 3;
    uint32_t mQueryWorld[kQueryRing] = {};
    uint32_t mQueryShadow[kQueryRing] = {};
    uint32_t mQueryPost[kQueryRing] = {};
    bool mQueryIssued[kQueryRing] = {};
    int mQueryIdx = 0;
};

} // namespace overhaul
