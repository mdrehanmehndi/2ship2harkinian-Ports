#pragma once

#include <cstdint>
#include <string>
#include <vector>

#if defined(__ANDROID__)
#include <GLES3/gl32.h>
#endif

namespace overhaul {

struct InstanceBatch {
    std::string glbRelPath;
    uint32_t instanceCount = 0;
    uint32_t flags = 0; // bit0=wind, bit1=cutout, bit2=emissive, bit3=sss
    float maxDrawDist = 1800.0f;
    std::vector<float> matrices; // instanceCount * 16 floats (column-major)
};

struct LoadedPrimitive {
    uint32_t vao = 0;
    uint32_t vbo = 0;
    uint32_t ebo = 0;
    uint32_t indexCount = 0;
    uint32_t albedoTex = 0;
    uint32_t normalTex = 0;
    uint32_t ormTex = 0;
    float baseColor[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    float metallic = 0.0f;
    float roughnessMin = 0.42f;
    float alphaCutoff = 0.0f;
    float emissive[3] = { 0.0f, 0.0f, 0.0f };
    float sssStrength = 0.0f;
    float mossStrength = 0.35f;
};

struct LoadedGlbModel {
    std::vector<LoadedPrimitive> primitives;
    uint32_t totalTris = 0;
    void Destroy();
};

bool LoadInstancesBin(const char* path, std::vector<InstanceBatch>& outBatches);
uint32_t LoadKtx2AstcTexture(const char* path);
uint32_t LoadCubeLut3D(const char* path);
uint32_t CreateErosionNoise3D(int size = 64);
uint32_t CreateSolidTexture2D(uint8_t r, uint8_t g, uint8_t b, uint8_t a);
bool LoadGlbModel(const char* path,
                  uint32_t defaultAlb,
                  uint32_t defaultNrm,
                  uint32_t defaultOrm,
                  LoadedGlbModel& outModel,
                  void (*logFn)(int, const char*, const char*));

} // namespace overhaul
