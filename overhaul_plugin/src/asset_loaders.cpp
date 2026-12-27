#include "asset_loaders.h"
#include "OverhaulPluginABI.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

#define CGLTF_IMPLEMENTATION
#include "cgltf.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#include "stb_image.h"

namespace overhaul {

namespace {

#pragma pack(push, 1)
struct MminHeader {
    char magic[4]; // "MMIN"
    uint32_t version;
    uint32_t batchCount;
    uint32_t totalInstances;
    uint32_t reserved[4];
};

struct MminBatchHeader {
    char glbRelPath[128];
    uint32_t instanceCount;
    uint32_t flags;
    float maxDrawDist;
    uint32_t pad;
};
#pragma pack(pop)

static_assert(sizeof(MminHeader) == 32, "MminHeader must be 32 bytes");
static_assert(sizeof(MminBatchHeader) == 144, "MminBatchHeader must be 144 bytes");

uint32_t Hash3(uint32_t x, uint32_t y, uint32_t z) {
    uint32_t h = x * 374761393u + y * 668265263u + z * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

float ValueNoise3D(float x, float y, float z, int period) {
    int xi = static_cast<int>(std::floor(x));
    int yi = static_cast<int>(std::floor(y));
    int zi = static_cast<int>(std::floor(z));
    float fx = x - xi, fy = y - yi, fz = z - zi;
    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);
    fz = fz * fz * (3.0f - 2.0f * fz);
    auto sample = [period](int a, int b, int c) {
        int wa = ((a % period) + period) % period;
        int wb = ((b % period) + period) % period;
        int wc = ((c % period) + period) % period;
        return static_cast<float>(Hash3(wa, wb, wc) & 0xFFFFu) / 65535.0f;
    };
    float c000 = sample(xi, yi, zi), c100 = sample(xi + 1, yi, zi);
    float c010 = sample(xi, yi + 1, zi), c110 = sample(xi + 1, yi + 1, zi);
    float c001 = sample(xi, yi, zi + 1), c101 = sample(xi + 1, yi, zi + 1);
    float c011 = sample(xi, yi + 1, zi + 1), c111 = sample(xi + 1, yi + 1, zi + 1);
    float x00 = c000 + (c100 - c000) * fx;
    float x10 = c010 + (c110 - c010) * fx;
    float x01 = c001 + (c101 - c001) * fx;
    float x11 = c011 + (c111 - c011) * fx;
    float y0 = x00 + (x10 - x00) * fy;
    float y1 = x01 + (x11 - x01) * fy;
    return y0 + (y1 - y0) * fz;
}

#if defined(__ANDROID__)
GLenum VkAstcToGlInternalFormat(uint32_t vkFmt) {
    switch (vkFmt) {
        case 157: return GL_COMPRESSED_RGBA_ASTC_4x4;
        case 158: return GL_COMPRESSED_SRGB8_ALPHA8_ASTC_4x4;
        case 159: return GL_COMPRESSED_RGBA_ASTC_5x4;
        case 160: return GL_COMPRESSED_SRGB8_ALPHA8_ASTC_5x4;
        case 161: return GL_COMPRESSED_RGBA_ASTC_5x5;
        case 162: return GL_COMPRESSED_SRGB8_ALPHA8_ASTC_5x5;
        case 163: return GL_COMPRESSED_RGBA_ASTC_6x5;
        case 164: return GL_COMPRESSED_SRGB8_ALPHA8_ASTC_6x5;
        case 165: return GL_COMPRESSED_RGBA_ASTC_6x6;
        case 166: return GL_COMPRESSED_SRGB8_ALPHA8_ASTC_6x6;
        case 167: return GL_COMPRESSED_RGBA_ASTC_8x5;
        case 168: return GL_COMPRESSED_SRGB8_ALPHA8_ASTC_8x5;
        case 169: return GL_COMPRESSED_RGBA_ASTC_8x6;
        case 170: return GL_COMPRESSED_SRGB8_ALPHA8_ASTC_8x6;
        case 171: return GL_COMPRESSED_RGBA_ASTC_8x8;
        case 172: return GL_COMPRESSED_SRGB8_ALPHA8_ASTC_8x8;
        default: return 0;
    }
}

uint32_t UploadStbTexture(const uint8_t* data, size_t len, bool srgb) {
    int w = 0, h = 0, comp = 0;
    stbi_uc* px = stbi_load_from_memory(data, static_cast<int>(len), &w, &h, &comp, 4);
    if (!px || w <= 0 || h <= 0) {
        if (px) stbi_image_free(px);
        return 0;
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, srgb ? GL_SRGB8_ALPHA8 : GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    stbi_image_free(px);
    return tex;
}
#endif

} // namespace

void LoadedGlbModel::Destroy() {
#if defined(__ANDROID__)
    for (auto& p : primitives) {
        if (p.vao) glDeleteVertexArrays(1, &p.vao);
        if (p.vbo) glDeleteBuffers(1, &p.vbo);
        if (p.ebo) glDeleteBuffers(1, &p.ebo);
    }
#endif
    primitives.clear();
    totalTris = 0;
}

bool LoadInstancesBin(const char* path, std::vector<InstanceBatch>& outBatches) {
    outBatches.clear();
    FILE* f = std::fopen(path, "rb");
    if (!f) {
        return false;
    }
    MminHeader hdr{};
    if (std::fread(&hdr, 1, sizeof(hdr), f) != sizeof(hdr) ||
        std::memcmp(hdr.magic, "MMIN", 4) != 0 || hdr.version != 1) {
        std::fclose(f);
        return false;
    }
    outBatches.reserve(hdr.batchCount);
    for (uint32_t b = 0; b < hdr.batchCount; b++) {
        MminBatchHeader bh{};
        if (std::fread(&bh, 1, sizeof(bh), f) != sizeof(bh)) {
            break;
        }
        bh.glbRelPath[127] = '\0';
        InstanceBatch batch;
        batch.glbRelPath = bh.glbRelPath;
        batch.instanceCount = bh.instanceCount;
        batch.flags = bh.flags;
        batch.maxDrawDist = bh.maxDrawDist;
        batch.matrices.resize(static_cast<size_t>(bh.instanceCount) * 16u);
        if (bh.instanceCount > 0 &&
            std::fread(batch.matrices.data(), sizeof(float) * 16u, bh.instanceCount, f) != bh.instanceCount) {
            break;
        }
        outBatches.push_back(std::move(batch));
    }
    std::fclose(f);
    return !outBatches.empty();
}

uint32_t LoadKtx2AstcTexture(const char* path) {
#if !defined(__ANDROID__)
    (void)path;
    return 0;
#else
    FILE* f = std::fopen(path, "rb");
    if (!f) return 0;
    std::fseek(f, 0, SEEK_END);
    long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (sz < 104) {
        std::fclose(f);
        return 0;
    }
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    if (std::fread(buf.data(), 1, buf.size(), f) != buf.size()) {
        std::fclose(f);
        return 0;
    }
    std::fclose(f);

    static const uint8_t kMagic[12] = { 0xAB, 'K', 'T', 'X', ' ', '2', '0', 0xBB, '\r', '\n', 0x1A, '\n' };
    if (std::memcmp(buf.data(), kMagic, 12) != 0) return 0;

    uint32_t vkFmt = 0, w = 0, h = 0, levels = 0, supercomp = 0;
    std::memcpy(&vkFmt, buf.data() + 12, 4);
    std::memcpy(&w, buf.data() + 20, 4);
    std::memcpy(&h, buf.data() + 24, 4);
    std::memcpy(&levels, buf.data() + 40, 4);
    std::memcpy(&supercomp, buf.data() + 44, 4);
    if (supercomp != 0 || levels == 0) return 0;

    GLenum glFmt = VkAstcToGlInternalFormat(vkFmt);
    if (!glFmt) return 0;

    uint64_t byteOffset = 0, byteLen = 0;
    std::memcpy(&byteOffset, buf.data() + 80, 8);
    std::memcpy(&byteLen, buf.data() + 88, 8);
    if (byteOffset + byteLen > buf.size()) return 0;

    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glCompressedTexImage2D(GL_TEXTURE_2D, 0, glFmt, static_cast<GLsizei>(w), static_cast<GLsizei>(h),
                           0, static_cast<GLsizei>(byteLen), buf.data() + byteOffset);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    return tex;
#endif
}

uint32_t LoadCubeLut3D(const char* path) {
#if !defined(__ANDROID__)
    (void)path;
    return 0;
#else
    std::ifstream in(path);
    if (!in.is_open()) return 0;
    int size = 0;
    std::vector<float> rgb;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        if (line.rfind("TITLE", 0) == 0 || line.rfind("DOMAIN_", 0) == 0) continue;
        if (line.rfind("LUT_3D_SIZE", 0) == 0) {
            std::istringstream ss(line.substr(11));
            ss >> size;
            if (size > 0 && size <= 64) {
                rgb.reserve(static_cast<size_t>(size) * size * size * 4);
            }
            continue;
        }
        float r = 0, g = 0, b = 0;
        std::istringstream ss(line);
        if (ss >> r >> g >> b) {
            rgb.push_back(r);
            rgb.push_back(g);
            rgb.push_back(b);
            rgb.push_back(1.0f);
        }
    }
    if (size <= 0 || rgb.size() < static_cast<size_t>(size) * size * size * 4) {
        return 0;
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_3D, tex);
    glTexImage3D(GL_TEXTURE_3D, 0, GL_RGBA16F, size, size, size, 0, GL_RGBA, GL_FLOAT, rgb.data());
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    return tex;
#endif
}

uint32_t CreateErosionNoise3D(int size) {
#if !defined(__ANDROID__)
    (void)size;
    return 0;
#else
    std::vector<uint8_t> data(static_cast<size_t>(size) * size * size);
    for (int z = 0; z < size; z++) {
        for (int y = 0; y < size; y++) {
            for (int x = 0; x < size; x++) {
                float u = static_cast<float>(x) / size;
                float v = static_cast<float>(y) / size;
                float w = static_cast<float>(z) / size;
                float n = ValueNoise3D(u * 4.0f, v * 4.0f, w * 4.0f, 4) * 0.55f +
                          ValueNoise3D(u * 8.0f, v * 8.0f, w * 8.0f, 8) * 0.30f +
                          ValueNoise3D(u * 16.0f, v * 16.0f, w * 16.0f, 16) * 0.15f;
                int idx = (z * size + y) * size + x;
                data[idx] = static_cast<uint8_t>(std::max(0.0f, std::min(1.0f, n)) * 255.0f);
            }
        }
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_3D, tex);
    glTexImage3D(GL_TEXTURE_3D, 0, GL_R8, size, size, size, 0, GL_RED, GL_UNSIGNED_BYTE, data.data());
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_REPEAT);
    return tex;
#endif
}

uint32_t CreateSolidTexture2D(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
#if !defined(__ANDROID__)
    (void)r; (void)g; (void)b; (void)a;
    return 0;
#else
    uint8_t px[4] = { r, g, b, a };
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    return tex;
#endif
}

bool LoadGlbModel(const char* path,
                  uint32_t defaultAlb,
                  uint32_t defaultNrm,
                  uint32_t defaultOrm,
                  LoadedGlbModel& outModel,
                  void (*logFn)(int, const char*, const char*)) {
#if !defined(__ANDROID__)
    (void)path; (void)defaultAlb; (void)defaultNrm; (void)defaultOrm; (void)outModel; (void)logFn;
    return false;
#else
    cgltf_options opts{};
    cgltf_data* data = nullptr;
    if (cgltf_parse_file(&opts, path, &data) != cgltf_result_success) {
        return false;
    }
    if (cgltf_load_buffers(&opts, data, path) != cgltf_result_success) {
        cgltf_free(data);
        return false;
    }

    outModel.Destroy();

    auto loadTexFromView = [&](const cgltf_texture_view& tv, bool srgb, uint32_t fallback) -> uint32_t {
        if (!tv.texture || !tv.texture->image) return fallback;
        const cgltf_image* img = tv.texture->image;
        if (img->buffer_view && img->buffer_view->buffer && img->buffer_view->buffer->data) {
            const auto* raw = static_cast<const uint8_t*>(img->buffer_view->buffer->data) + img->buffer_view->offset;
            uint32_t t = UploadStbTexture(raw, img->buffer_view->size, srgb);
            return t ? t : fallback;
        }
        return fallback;
    };

    for (size_t mi = 0; mi < data->meshes_count; mi++) {
        const cgltf_mesh& mesh = data->meshes[mi];
        for (size_t pi = 0; pi < mesh.primitives_count; pi++) {
            const cgltf_primitive& prim = mesh.primitives[pi];
            if (prim.type != cgltf_primitive_type_triangles) continue;

            const cgltf_accessor* accPos = nullptr;
            const cgltf_accessor* accNrm = nullptr;
            const cgltf_accessor* accUv = nullptr;
            const cgltf_accessor* accTan = nullptr;
            for (size_t ai = 0; ai < prim.attributes_count; ai++) {
                const auto& a = prim.attributes[ai];
                if (a.type == cgltf_attribute_type_position) accPos = a.data;
                else if (a.type == cgltf_attribute_type_normal) accNrm = a.data;
                else if (a.type == cgltf_attribute_type_texcoord && a.index == 0) accUv = a.data;
                else if (a.type == cgltf_attribute_type_tangent) accTan = a.data;
            }
            if (!accPos || accPos->count == 0) continue;

            const size_t vc = accPos->count;
            std::vector<float> vtx(vc * 12u, 0.0f); // pos(3) + nrm(3) + uv(2) + tan(4)
            for (size_t i = 0; i < vc; i++) {
                float p[3] = { 0, 0, 0 };
                cgltf_accessor_read_float(accPos, i, p, 3);
                vtx[i * 12 + 0] = p[0];
                vtx[i * 12 + 1] = p[1];
                vtx[i * 12 + 2] = p[2];
                if (accNrm) {
                    float n[3] = { 0, 1, 0 };
                    cgltf_accessor_read_float(accNrm, i, n, 3);
                    vtx[i * 12 + 3] = n[0];
                    vtx[i * 12 + 4] = n[1];
                    vtx[i * 12 + 5] = n[2];
                } else {
                    vtx[i * 12 + 4] = 1.0f;
                }
                if (accUv) {
                    float uv[2] = { 0, 0 };
                    cgltf_accessor_read_float(accUv, i, uv, 2);
                    vtx[i * 12 + 6] = uv[0];
                    vtx[i * 12 + 7] = uv[1];
                }
                if (accTan) {
                    float tn[4] = { 1, 0, 0, 1 };
                    cgltf_accessor_read_float(accTan, i, tn, 4);
                    vtx[i * 12 + 8] = tn[0];
                    vtx[i * 12 + 9] = tn[1];
                    vtx[i * 12 + 10] = tn[2];
                    vtx[i * 12 + 11] = tn[3];
                } else {
                    vtx[i * 12 + 8] = 1.0f;
                    vtx[i * 12 + 11] = 1.0f;
                }
            }

            std::vector<uint32_t> indices;
            if (prim.indices) {
                indices.resize(prim.indices->count);
                for (size_t i = 0; i < prim.indices->count; i++) {
                    indices[i] = static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, i));
                }
            } else {
                indices.resize(vc);
                for (size_t i = 0; i < vc; i++) indices[i] = static_cast<uint32_t>(i);
            }

            LoadedPrimitive lp{};
            lp.albedoTex = defaultAlb;
            lp.normalTex = defaultNrm;
            lp.ormTex = defaultOrm;
            lp.indexCount = static_cast<uint32_t>(indices.size());

            if (prim.material) {
                const cgltf_material& mat = *prim.material;
                if (mat.has_pbr_metallic_roughness) {
                    const auto& mr = mat.pbr_metallic_roughness;
                    std::memcpy(lp.baseColor, mr.base_color_factor, sizeof(lp.baseColor));
                    lp.metallic = mr.metallic_factor;
                    lp.roughnessMin = std::max(0.42f, mr.roughness_factor);
                    lp.albedoTex = loadTexFromView(mr.base_color_texture, true, defaultAlb);
                    lp.ormTex = loadTexFromView(mr.metallic_roughness_texture, false, defaultOrm);
                }
                lp.normalTex = loadTexFromView(mat.normal_texture, false, defaultNrm);
                std::memcpy(lp.emissive, mat.emissive_factor, sizeof(lp.emissive));
                if (mat.alpha_mode == cgltf_alpha_mode_mask) {
                    lp.alphaCutoff = mat.alpha_cutoff > 0.0f ? mat.alpha_cutoff : 0.45f;
                }
            }

            glGenVertexArrays(1, &lp.vao);
            glBindVertexArray(lp.vao);
            glGenBuffers(1, &lp.vbo);
            glBindBuffer(GL_ARRAY_BUFFER, lp.vbo);
            glBufferData(GL_ARRAY_BUFFER, vtx.size() * sizeof(float), vtx.data(), GL_STATIC_DRAW);
            glGenBuffers(1, &lp.ebo);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, lp.ebo);
            glBufferData(GL_ELEMENT_ARRAY_BUFFER, indices.size() * sizeof(uint32_t), indices.data(), GL_STATIC_DRAW);

            const GLsizei stride = static_cast<GLsizei>(12 * sizeof(float));
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(0));
            glEnableVertexAttribArray(1);
            glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(3 * sizeof(float)));
            glEnableVertexAttribArray(2);
            glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(6 * sizeof(float)));
            glEnableVertexAttribArray(3);
            glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(8 * sizeof(float)));
            glBindVertexArray(0);

            outModel.totalTris += lp.indexCount / 3u;
            outModel.primitives.push_back(lp);
        }
    }

    cgltf_free(data);
    if (logFn) {
        char msg[256];
        std::snprintf(msg, sizeof(msg), "Loaded GLB '%s': %zu prims, %u tris",
                      path, outModel.primitives.size(), outModel.totalTris);
        logFn(OVERHAUL_LOG_INFO, "MMOverhaulGLB", msg);
    }
    return !outModel.primitives.empty();
#endif
}

} // namespace overhaul
