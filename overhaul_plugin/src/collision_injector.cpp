#include "collision_injector.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace overhaul {

namespace {

#pragma pack(push, 1)
struct MmcdHeader {
    char magic[4]; // "MMCD"
    uint32_t version;
    uint32_t numVertices;
    uint32_t numPolygons;
    uint32_t numSurfaceTypes;
    int16_t minBounds[3];
    int16_t maxBounds[3];
    uint32_t reserved;
};

struct N64Vec3s {
    int16_t x;
    int16_t y;
    int16_t z;
};

struct N64CollisionPoly {
    uint16_t type;
    uint16_t vtxData[3];
    int16_t normal[3];
    int16_t dist;
};

struct N64SurfaceType {
    uint32_t data[2];
};
#pragma pack(pop)

static_assert(sizeof(MmcdHeader) == 36, "MmcdHeader must be 36 bytes");
static_assert(sizeof(N64Vec3s) == 6, "N64Vec3s must be 6 bytes");
static_assert(sizeof(N64CollisionPoly) == 16, "N64CollisionPoly must be 16 bytes");
static_assert(sizeof(N64SurfaceType) == 8, "N64SurfaceType must be 8 bytes");

constexpr uint32_t kMaxN64ColVerts = 0x1FFFu; // 13-bit vtx index mask in CollisionPoly

} // namespace

CollisionInjector::~CollisionInjector() {
    ReleaseAll();
}

void CollisionInjector::ReleaseScene(int32_t sceneId) {
    if (mOwned.sceneId == sceneId) {
        ReleaseAll();
    }
}

void CollisionInjector::ReleaseAll() {
    std::free(mOwned.vtxBuf);
    std::free(mOwned.polyBuf);
    std::free(mOwned.surfBuf);
    mOwned = {};
    mLastDeltaVerts = 0;
    mLastDeltaPolys = 0;
}

bool CollisionInjector::RequestPatchedHeader(const char* rootDir,
                                             int32_t sceneId,
                                             const OverhaulCollisionHeader* vanilla,
                                             OverhaulCollisionHeader* outPatched,
                                             void (*logFn)(int, const char*, const char*)) {
    if (!rootDir || !vanilla || !outPatched) {
        return false;
    }

    char path[512];
    std::snprintf(path, sizeof(path), "%s/zones/0x%02X/room_col_delta.bin",
                  rootDir, static_cast<unsigned>(sceneId & 0xFF));
    FILE* f = std::fopen(path, "rb");
    if (!f) {
        return false;
    }

    MmcdHeader hdr{};
    if (std::fread(&hdr, 1, sizeof(hdr), f) != sizeof(hdr) ||
        std::memcmp(hdr.magic, "MMCD", 4) != 0 || hdr.version != 1) {
        if (logFn) logFn(OVERHAUL_LOG_WARN, "MMOverhaulCol", "Invalid MMCD header in room_col_delta.bin");
        std::fclose(f);
        return false;
    }

    if (hdr.numVertices == 0 || hdr.numPolygons == 0) {
        std::fclose(f);
        return false;
    }

    const uint32_t totalVerts = static_cast<uint32_t>(vanilla->num_vertices) + hdr.numVertices;
    const uint32_t totalPolys = static_cast<uint32_t>(vanilla->num_polygons) + hdr.numPolygons;
    if (totalVerts > kMaxN64ColVerts) {
        char msg[192];
        std::snprintf(msg, sizeof(msg),
                      "Collision delta exceeds N64 13-bit vtx limit (%u + %u > %u); skipping",
                      vanilla->num_vertices, hdr.numVertices, kMaxN64ColVerts);
        if (logFn) logFn(OVERHAUL_LOG_ERROR, "MMOverhaulCol", msg);
        std::fclose(f);
        return false;
    }

    ReleaseAll();

    const uint32_t baseVerts = vanilla->num_vertices;
    const uint32_t basePolys = vanilla->num_polygons;
    const uint32_t addSurf = hdr.numSurfaceTypes;

    mOwned.vtxBuf = static_cast<uint8_t*>(std::malloc(totalVerts * sizeof(N64Vec3s)));
    mOwned.polyBuf = static_cast<uint8_t*>(std::malloc(totalPolys * sizeof(N64CollisionPoly)));
    const uint32_t totalSurf = std::max<uint32_t>(1u, addSurf + 64u);
    mOwned.surfBuf = static_cast<uint8_t*>(std::calloc(totalSurf, sizeof(N64SurfaceType)));

    if (!mOwned.vtxBuf || !mOwned.polyBuf || !mOwned.surfBuf) {
        ReleaseAll();
        std::fclose(f);
        return false;
    }

    if (baseVerts > 0 && vanilla->vtx_list) {
        std::memcpy(mOwned.vtxBuf, vanilla->vtx_list, baseVerts * sizeof(N64Vec3s));
    }
    if (basePolys > 0 && vanilla->poly_list) {
        std::memcpy(mOwned.polyBuf, vanilla->poly_list, basePolys * sizeof(N64CollisionPoly));
    }

    // Track highest surfaceType index referenced by vanilla polys so we append cleanly without overwriting
    uint16_t baseSurfCount = 0;
    const auto* vPolys = reinterpret_cast<const N64CollisionPoly*>(vanilla->poly_list);
    for (uint32_t i = 0; i < basePolys && vPolys; i++) {
        if (vPolys[i].type + 1 > baseSurfCount) {
            baseSurfCount = static_cast<uint16_t>(vPolys[i].type + 1);
        }
    }
    const uint32_t finalSurfCount = static_cast<uint32_t>(baseSurfCount) + addSurf;
    std::free(mOwned.surfBuf);
    mOwned.surfBuf = static_cast<uint8_t*>(std::calloc(std::max<uint32_t>(1u, finalSurfCount), sizeof(N64SurfaceType)));
    if (!mOwned.surfBuf) {
        ReleaseAll();
        std::fclose(f);
        return false;
    }
    if (baseSurfCount > 0 && vanilla->surface_type_list) {
        std::memcpy(mOwned.surfBuf, vanilla->surface_type_list, baseSurfCount * sizeof(N64SurfaceType));
    }

    // Read delta vertices
    auto* dstVerts = reinterpret_cast<N64Vec3s*>(mOwned.vtxBuf) + baseVerts;
    if (std::fread(dstVerts, sizeof(N64Vec3s), hdr.numVertices, f) != hdr.numVertices) {
        ReleaseAll();
        std::fclose(f);
        return false;
    }

    // Read delta polygons and rebase vertex/surface indices (camera-blocking flags kept OFF ignore bits!)
    auto* dstPolys = reinterpret_cast<N64CollisionPoly*>(mOwned.polyBuf) + basePolys;
    if (std::fread(dstPolys, sizeof(N64CollisionPoly), hdr.numPolygons, f) != hdr.numPolygons) {
        ReleaseAll();
        std::fclose(f);
        return false;
    }
    for (uint32_t i = 0; i < hdr.numPolygons; i++) {
        N64CollisionPoly& p = dstPolys[i];
        p.type = static_cast<uint16_t>(p.type + baseSurfCount);
        const uint16_t ia = static_cast<uint16_t>((p.vtxData[0] & 0x1FFFu) + baseVerts);
        const uint16_t ib = static_cast<uint16_t>((p.vtxData[1] & 0x1FFFu) + baseVerts);
        const uint16_t ic = static_cast<uint16_t>((p.vtxData[2] & 0x1FFFu) + baseVerts);
        // Preserve zero ignore flags -> solid for BOTH Link AND Camera!
        p.vtxData[0] = ia & 0x1FFFu;
        p.vtxData[1] = ib & 0x1FFFu;
        p.vtxData[2] = ic & 0x1FFFu;
    }

    // Read delta SurfaceTypes
    if (addSurf > 0) {
        auto* dstSurf = reinterpret_cast<N64SurfaceType*>(mOwned.surfBuf) + baseSurfCount;
        std::fread(dstSurf, sizeof(N64SurfaceType), addSurf, f);
    }
    std::fclose(f);

    // Expand min/max bounds to enclose all vanilla + delta vertices
    OverhaulVec3s minB = vanilla->min_bounds;
    OverhaulVec3s maxB = vanilla->max_bounds;
    for (uint32_t i = 0; i < hdr.numVertices; i++) {
        minB.x = std::min(minB.x, dstVerts[i].x);
        minB.y = std::min(minB.y, dstVerts[i].y);
        minB.z = std::min(minB.z, dstVerts[i].z);
        maxB.x = std::max(maxB.x, dstVerts[i].x);
        maxB.y = std::max(maxB.y, dstVerts[i].y);
        maxB.z = std::max(maxB.z, dstVerts[i].z);
    }

    *outPatched = *vanilla;
    outPatched->struct_size = sizeof(OverhaulCollisionHeader);
    outPatched->min_bounds = minB;
    outPatched->max_bounds = maxB;
    outPatched->num_vertices = static_cast<uint16_t>(totalVerts);
    outPatched->num_polygons = static_cast<uint16_t>(totalPolys);
    outPatched->vtx_list = mOwned.vtxBuf;
    outPatched->poly_list = mOwned.polyBuf;
    outPatched->surface_type_list = mOwned.surfBuf;

    mOwned.sceneId = sceneId;
    mLastDeltaVerts = hdr.numVertices;
    mLastDeltaPolys = hdr.numPolygons;

    char msg[256];
    std::snprintf(msg, sizeof(msg),
                  "Injected MMCD delta for scene 0x%02X: +%u verts (+%u polys), total %u/%u verts, bounds=[%d,%d,%d..%d,%d,%d]",
                  static_cast<unsigned>(sceneId & 0xFF),
                  hdr.numVertices, hdr.numPolygons, totalVerts, kMaxN64ColVerts,
                  minB.x, minB.y, minB.z, maxB.x, maxB.y, maxB.z);
    if (logFn) logFn(OVERHAUL_LOG_INFO, "MMOverhaulCol", msg);
    return true;
}

} // namespace overhaul
