#include "OverhaulPluginABI.h"
#include "collision_injector.h"
#include "renderer.h"

#include <cstdio>
#include <cstring>

namespace {

const OverhaulHostAPI* gHost = nullptr;
overhaul::CollisionInjector gColInjector;
overhaul::OverhaulRenderer gRenderer;

OverhaulConfig gConfig = {
    sizeof(OverhaulConfig),
    1, /* enabled: honors overhaul_manifest.json per-scene flags (ALL false right now = 100% safe vanilla!) */
    0, /* strip_lighting: controlled by overhaul_manifest.json */
    0, /* strip_fog: controlled by overhaul_manifest.json */
    0, /* strip_shade: controlled by overhaul_manifest.json */
    0, /* hdr_enabled: controlled by overhaul_manifest.json */
    0, /* safe_disabled */
    0, /* quality_preset: 0=30fps quality */
    0, /* debug_flags */
    { 0 }
};

OverhaulStats gStats = {
    sizeof(OverhaulStats),
    0, 0, 0, 0, 0, -1, 0, 0,
    0.0f, 0.0f, 0.0f, 0.0f,
    "unknown", "unknown", "Overhaul v1.1 zero-overhead passthrough ready",
    { 0 }
};

void SyncStats() {
    gStats.shader_reload_count = gRenderer.GetShaderReloadCount();
    gStats.draw_calls = gRenderer.GetLastDrawCalls();
    gStats.triangles = gRenderer.GetLastTris();
    gStats.gpu_total_ms = gRenderer.GetGpuTotalMs();
    gStats.gpu_world_ms = gRenderer.GetGpuWorldMs();
    gStats.gpu_shadow_ms = gRenderer.GetGpuShadowMs();
    gStats.gpu_post_ms = gRenderer.GetGpuPostMs();
    std::strncpy(gStats.status_text, gRenderer.GetStatusText(), sizeof(gStats.status_text) - 1);
    gStats.status_text[sizeof(gStats.status_text) - 1] = '\0';
}

int PluginInit(const OverhaulHostAPI* host) {
    gHost = host;
    if (!gHost || gHost->abi_version != OVERHAUL_ABI_VERSION) {
        return -1;
    }
    if (gHost->get_gles_info) {
        gHost->get_gles_info(gStats.gles_version, sizeof(gStats.gles_version),
                             gStats.gles_renderer, sizeof(gStats.gles_renderer),
                             &gStats.gles_has_float_fbo, &gStats.gles_has_timer_query);
    }
    gRenderer.SetHost(gHost); // loads overhaul_manifest.json ONCE — zero per-frame disk I/O!
    gRenderer.mEnabled = (gConfig.enabled != 0 && gConfig.safe_disabled == 0);
    gRenderer.mQualityPreset = gConfig.quality_preset;
    gRenderer.mProfilerEnabled = false; // enable on demand only; avoids timer-query driver overhead
    if (gHost->log_message) {
        gHost->log_message(OVERHAUL_LOG_INFO, "MMOverhaul",
                           "MMOverhaul v1.1 loaded (zero-overhead passthrough, cached manifest, capped FBOs, full pass stack)");
    }
    SyncStats();
    return 0;
}

void PluginShutdown() {
    gRenderer.ShutdownGL();
    gColInjector.ReleaseAll();
    gHost = nullptr;
}

const OverhaulConfig* PluginGetConfig() {
    return &gConfig;
}

const OverhaulStats* PluginGetStats() {
    SyncStats();
    return &gStats;
}

void PluginSetEnabled(int enabled) {
    gConfig.enabled = enabled ? 1 : 0;
    if (gConfig.enabled) gConfig.safe_disabled = 0;
    gRenderer.mEnabled = (gConfig.enabled != 0 && gConfig.safe_disabled == 0);
    SyncStats();
}

void PluginReloadShaders() {
    gRenderer.ReloadShaders();
    SyncStats();
}

void PluginSafeDisable() {
    gConfig.enabled = 0;
    gConfig.strip_lighting = 0;
    gConfig.strip_fog = 0;
    gConfig.strip_shade = 0;
    gConfig.hdr_enabled = 0;
    gConfig.safe_disabled = 1;
    gRenderer.mEnabled = false;
    gColInjector.ReleaseAll();
    SyncStats();
}

// HOT O(1) array/bitmask lookups — ZERO /sdcard/ fopen() calls during boot, menus, or N64 display list replay!
// Respects explicit per-scene manifest flags so vanilla actors (Link, Epona, Skull Kid) NEVER break!
int PluginShouldStripLighting() {
    return (gConfig.enabled && !gConfig.safe_disabled &&
            gRenderer.ShouldStripLighting(static_cast<int32_t>(gStats.active_scene_id), gStats.active_room_num)) ? 1 : 0;
}

int PluginShouldStripFog() {
    return (gConfig.enabled && !gConfig.safe_disabled &&
            gRenderer.ShouldStripFog(static_cast<int32_t>(gStats.active_scene_id), gStats.active_room_num)) ? 1 : 0;
}

int PluginShouldStripShade() {
    return (gConfig.enabled && !gConfig.safe_disabled &&
            gRenderer.ShouldStripShade(static_cast<int32_t>(gStats.active_scene_id), gStats.active_room_num)) ? 1 : 0;
}

int PluginShouldReplaceRoom(int32_t sceneId, int32_t roomNum) {
    gStats.active_scene_id = static_cast<uint32_t>(sceneId);
    gStats.active_room_num = roomNum;
    return (gConfig.enabled && !gConfig.safe_disabled && gRenderer.IsRoomActive(sceneId, roomNum)) ? 1 : 0;
}

// STRICT LAZY GL INIT: do NOT compile shaders or allocate FBOs on boot logo / Start menu!
void PluginOnGlInit() {
    // Intentionally deferred until first active opted-in room draw
}

void PluginOnGlShutdown() {
    gRenderer.ShutdownGL();
}

void PluginOnFrameBegin(const OverhaulFrameInfo* frame) {
    if (!frame) return;
    gStats.frames_rendered = frame->frame_index;
    gStats.active_scene_id = static_cast<uint32_t>(frame->scene_id);
    gStats.active_room_num = frame->room_num;
    gRenderer.OnFrameBegin(*frame);
}

void PluginOnPreWorldDraw(const OverhaulFrameInfo*) {}

void PluginOnDeferredToken(const OverhaulDrawToken* token, const OverhaulFrameInfo* frame) {
    if (!token || !frame) return;
    if (token->token_type == OVERHAUL_TOK_ROOM_DRAW) {
        gRenderer.OnRoomDrawToken(*token, *frame);
    }
}

void PluginOnPreHudResolve(const OverhaulFrameInfo* frame) {
    if (!frame) return;
    gRenderer.OnPreHudResolve(*frame);
}

void PluginOnPresentFrame() {
    gRenderer.OnPresentFrame();
}

void PluginOnEnvUpdate(const OverhaulEnvState* env) {
    if (!env) return;
    gStats.active_scene_id = static_cast<uint32_t>(env->scene_id);
    gStats.active_room_num = env->room_num;
    gRenderer.SetEnvState(*env);
}

int PluginRequestCollisionHeader(int32_t sceneId,
                                 const OverhaulCollisionHeader* vanilla,
                                 OverhaulCollisionHeader* outPatched) {
    if (!gConfig.enabled || gConfig.safe_disabled || !gHost) return 0;
    if (!gRenderer.IsZoneConfigured(sceneId)) return 0;
    const char* root = gHost->get_overhaul_root_dir ? gHost->get_overhaul_root_dir() : "/sdcard/Download/mm_overhaul";
    return gColInjector.RequestPatchedHeader(root, sceneId, vanilla, outPatched, gHost->log_message) ? 1 : 0;
}

void PluginReleaseSceneCollision(int32_t sceneId) {
    gColInjector.ReleaseScene(sceneId);
}

// ENVIRONMENT ONLY for Zone 1: never suppress Link / Skull Kid / Epona / Tatl!
int PluginOnHeroLimbEvent(const OverhaulHeroLimbEvent*) {
    return 0;
}

const OverhaulPluginAPI gPluginAPI = {
    OVERHAUL_ABI_VERSION,
    sizeof(OverhaulPluginAPI),
    "MMOverhaul-Zone1",
    "1.1.0",
    PluginInit,
    PluginShutdown,
    PluginGetConfig,
    PluginGetStats,
    PluginSetEnabled,
    PluginReloadShaders,
    PluginSafeDisable,
    PluginShouldStripLighting,
    PluginShouldStripFog,
    PluginShouldStripShade,
    PluginShouldReplaceRoom,
    PluginOnGlInit,
    PluginOnGlShutdown,
    PluginOnFrameBegin,
    PluginOnPreWorldDraw,
    PluginOnDeferredToken,
    PluginOnPreHudResolve,
    PluginOnPresentFrame,
    PluginOnEnvUpdate,
    PluginRequestCollisionHeader,
    PluginReleaseSceneCollision,
    PluginOnHeroLimbEvent,
    { 0 }
};

} // namespace

extern "C" __attribute__((visibility("default")))
const OverhaulPluginAPI* Overhaul_GetPluginAPI(void) {
    return &gPluginAPI;
}
