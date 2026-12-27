#include "OverhaulPluginABI.h"

#include <cstdio>
#include <cstring>

#if defined(__ANDROID__)
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <android/log.h>
#endif

namespace {

const OverhaulHostAPI* gHost = nullptr;

OverhaulConfig gConfig = {
    sizeof(OverhaulConfig),
    0, /* enabled: inactive by default in dummy probe */
    0, /* strip_lighting */
    0, /* strip_fog */
    0, /* strip_shade */
    0, /* hdr_enabled */
    0, /* safe_disabled */
    0, /* quality_preset */
    0, /* debug_flags */
    { 0 }
};

OverhaulStats gStats = {
    sizeof(OverhaulStats),
    0, /* shader_reload_count */
    0, /* frames_rendered */
    0, /* draw_calls */
    0, /* triangles */
    0, /* active_scene_id */
    -1, /* active_room_num */
    0, /* gles_has_float_fbo */
    0, /* gles_has_timer_query */
    0.0f, 0.0f, 0.0f, 0.0f,
    "unknown",
    "unknown",
    "Dummy hotfix v1 ready",
    { 0 }
};

void LogMsg(int level, const char* msg) {
    if (gHost && gHost->log_message) {
        gHost->log_message(level, "MMOverhaul", msg);
        return;
    }
#if defined(__ANDROID__)
    int prio = ANDROID_LOG_INFO;
    if (level == OVERHAUL_LOG_DEBUG) prio = ANDROID_LOG_DEBUG;
    else if (level == OVERHAUL_LOG_WARN) prio = ANDROID_LOG_WARN;
    else if (level == OVERHAUL_LOG_ERROR) prio = ANDROID_LOG_ERROR;
    __android_log_print(prio, "MMOverhaul", "%s", msg ? msg : "");
#else
    fprintf(stderr, "[MMOverhaul][%d] %s\n", level, msg ? msg : "");
#endif
}

void ProbeGlesExtensions() {
#if defined(__ANDROID__)
    auto fnGetString = reinterpret_cast<const GLubyte* (*)(GLenum)>(eglGetProcAddress("glGetString"));
    auto fnGetIntegerv = reinterpret_cast<void (*)(GLenum, GLint*)>(eglGetProcAddress("glGetIntegerv"));
    auto fnGetStringi = reinterpret_cast<const GLubyte* (*)(GLenum, GLuint)>(eglGetProcAddress("glGetStringi"));
    if (!fnGetString) fnGetString = glGetString;
    if (!fnGetIntegerv) fnGetIntegerv = glGetIntegerv;
    if (!fnGetStringi) fnGetStringi = glGetStringi;

    const char* ver = reinterpret_cast<const char*>(fnGetString(GL_VERSION));
    const char* ren = reinterpret_cast<const char*>(fnGetString(GL_RENDERER));
    int hasFloatFbo = 0;
    int hasTimerQuery = 0;

    if (ver && ver[0] != '\0') {
        strncpy(gStats.gles_version, ver, sizeof(gStats.gles_version) - 1);
        gStats.gles_version[sizeof(gStats.gles_version) - 1] = '\0';
    }
    if (ren && ren[0] != '\0') {
        strncpy(gStats.gles_renderer, ren, sizeof(gStats.gles_renderer) - 1);
        gStats.gles_renderer[sizeof(gStats.gles_renderer) - 1] = '\0';
    }

    GLint numExt = 0;
    fnGetIntegerv(GL_NUM_EXTENSIONS, &numExt);
    for (GLint i = 0; i < numExt; i++) {
        const char* ext = reinterpret_cast<const char*>(fnGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
        if (!ext) continue;
        if (strcmp(ext, "GL_EXT_color_buffer_float") == 0) {
            hasFloatFbo = 1;
        }
        if (strncmp(ext, "GL_EXT_disjoint_timer_query", 27) == 0) {
            hasTimerQuery = 1;
        }
    }

    gStats.gles_has_float_fbo = hasFloatFbo;
    gStats.gles_has_timer_query = hasTimerQuery;

    char msg[384];
    snprintf(msg, sizeof(msg),
             "Dummy probe GLES: version='%s' renderer='%s' EXT_color_buffer_float=%d EXT_disjoint_timer_query=%d (numExt=%d)",
             gStats.gles_version, gStats.gles_renderer, hasFloatFbo, hasTimerQuery, static_cast<int>(numExt));
    LogMsg(OVERHAUL_LOG_INFO, msg);
#else
    if (gHost && gHost->get_gles_info) {
        gHost->get_gles_info(gStats.gles_version, sizeof(gStats.gles_version),
                             gStats.gles_renderer, sizeof(gStats.gles_renderer),
                             &gStats.gles_has_float_fbo, &gStats.gles_has_timer_query);
    }
#endif
}

int PluginInit(const OverhaulHostAPI* host) {
    gHost = host;
    if (!gHost || gHost->abi_version != OVERHAUL_ABI_VERSION) {
        return -1;
    }
    LogMsg(OVERHAUL_LOG_INFO, "MMOverhaul dummy hotfix v1 loaded");
    ProbeGlesExtensions();
    strncpy(gStats.status_text, "Dummy hotfix v1 loaded (inactive)", sizeof(gStats.status_text) - 1);
    gStats.status_text[sizeof(gStats.status_text) - 1] = '\0';
    return 0;
}

void PluginShutdown() {
    LogMsg(OVERHAUL_LOG_INFO, "MMOverhaul dummy hotfix v1 shutdown");
    gHost = nullptr;
}

const OverhaulConfig* PluginGetConfig() {
    return &gConfig;
}

const OverhaulStats* PluginGetStats() {
    return &gStats;
}

void PluginSetEnabled(int enabled) {
    gConfig.enabled = enabled ? 1 : 0;
    snprintf(gStats.status_text, sizeof(gStats.status_text),
             "Dummy v1 (%s)", gConfig.enabled ? "toggle ON - no-op" : "inactive");
    LogMsg(OVERHAUL_LOG_INFO, gStats.status_text);
}

void PluginReloadShaders() {
    gStats.shader_reload_count++;
    snprintf(gStats.status_text, sizeof(gStats.status_text),
             "Dummy v1 reload #%u (no-op)", gStats.shader_reload_count);
    LogMsg(OVERHAUL_LOG_INFO, gStats.status_text);
}

void PluginSafeDisable() {
    gConfig.enabled = 0;
    gConfig.strip_lighting = 0;
    gConfig.strip_fog = 0;
    gConfig.strip_shade = 0;
    gConfig.hdr_enabled = 0;
    gConfig.safe_disabled = 1;
    strncpy(gStats.status_text, "Safe disabled by user", sizeof(gStats.status_text) - 1);
    LogMsg(OVERHAUL_LOG_WARN, gStats.status_text);
}

int PluginShouldStripLighting() { return 0; }
int PluginShouldStripFog() { return 0; }
int PluginShouldStripShade() { return 0; }
int PluginShouldReplaceRoom(int32_t, int32_t) { return 0; }

void PluginOnGlInit() {
    ProbeGlesExtensions();
}

void PluginOnGlShutdown() {}

void PluginOnFrameBegin(const OverhaulFrameInfo* frame) {
    if (!frame) return;
    gStats.frames_rendered = frame->frame_index;
    gStats.active_scene_id = static_cast<uint32_t>(frame->scene_id);
    gStats.active_room_num = frame->room_num;
}

void PluginOnPreWorldDraw(const OverhaulFrameInfo*) {}
void PluginOnDeferredToken(const OverhaulDrawToken*, const OverhaulFrameInfo*) {}
void PluginOnPreHudResolve(const OverhaulFrameInfo*) {}
void PluginOnPresentFrame() {}

void PluginOnEnvUpdate(const OverhaulEnvState* env) {
    if (!env) return;
    gStats.active_scene_id = static_cast<uint32_t>(env->scene_id);
    gStats.active_room_num = env->room_num;
}

int PluginRequestCollisionHeader(int32_t, const OverhaulCollisionHeader*, OverhaulCollisionHeader*) {
    return 0;
}

void PluginReleaseSceneCollision(int32_t) {}

int PluginOnHeroLimbEvent(const OverhaulHeroLimbEvent*) {
    return 0;
}

const OverhaulPluginAPI gPluginAPI = {
    OVERHAUL_ABI_VERSION,
    sizeof(OverhaulPluginAPI),
    "MMOverhaul-DummyProbe",
    "0.1.0-probe",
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
