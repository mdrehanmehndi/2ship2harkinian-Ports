#pragma once

#include "OverhaulPluginABI.h"
#include <cstdint>

namespace overhaul {

class CollisionInjector {
  public:
    CollisionInjector() = default;
    ~CollisionInjector();

    // Loads zones/<scene_hex>/room_col_delta.bin, clones vanilla header,
    // appends vertices/polygons/surfaceTypes, and expands bounds.
    // Returns true if outPatched was populated (memory owned by this class).
    bool RequestPatchedHeader(const char* rootDir,
                              int32_t sceneId,
                              const OverhaulCollisionHeader* vanilla,
                              OverhaulCollisionHeader* outPatched,
                              void (*logFn)(int, const char*, const char*));

    void ReleaseScene(int32_t sceneId);
    void ReleaseAll();

    uint32_t GetLastDeltaVerts() const { return mLastDeltaVerts; }
    uint32_t GetLastDeltaPolys() const { return mLastDeltaPolys; }

  private:
    struct OwnedSceneCol {
        int32_t sceneId = -1;
        uint8_t* vtxBuf = nullptr;
        uint8_t* polyBuf = nullptr;
        uint8_t* surfBuf = nullptr;
    };

    OwnedSceneCol mOwned;
    uint32_t mLastDeltaVerts = 0;
    uint32_t mLastDeltaPolys = 0;
};

} // namespace overhaul
