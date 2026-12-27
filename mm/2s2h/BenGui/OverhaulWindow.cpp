#include "OverhaulWindow.h"

#include <imgui.h>
#include <overhaul/OverhaulHostBridge.h>

void OverhaulWindow::InitElement() {
}

void OverhaulWindow::DrawElement() {
    const OverhaulConfig* cfg = OverhaulHost_GetConfig();
    const OverhaulStats* st = OverhaulHost_GetStats();

    ImGui::Text("Load State: %s", OverhaulHost_GetLoadStateName());
    ImGui::Text("Plugin: %s (%s)", OverhaulHost_GetPluginName(), OverhaulHost_GetPluginVersion());
    ImGui::Text("Boot Guard Cleared: %s", OverhaulHost_GetBootGuardCleared() ? "YES" : "NO");

    const char* err = OverhaulHost_GetLastError();
    if (err && err[0] != '\0') {
        ImGui::TextWrapped("Info/Error: %s", err);
    }

    ImGui::Separator();
    ImGui::Text("GLES: %s", OverhaulHost_GetHostGlesVersion());
    ImGui::Text("Renderer: %s", OverhaulHost_GetHostGlesRenderer());
    ImGui::Text("EXT_color_buffer_float: %s", OverhaulHost_GetHostHasFloatFbo() ? "YES" : "NO");
    ImGui::Text("EXT_disjoint_timer_query: %s", OverhaulHost_GetHostHasTimerQuery() ? "YES" : "NO");

    ImGui::Separator();
    ImGui::Text("Overhaul Enabled: %s", cfg->enabled ? "ON" : "OFF");
    ImGui::Text("Safe Disabled: %s", cfg->safe_disabled ? "YES" : "NO");
    ImGui::Text("Shader Reloads: %u", st->shader_reload_count);
    ImGui::Text("Scene: 0x%02X  Room: %d", static_cast<unsigned>(st->active_scene_id), st->active_room_num);
    ImGui::Text("GPU Total: %.2f ms (World %.2f | Shadow %.2f | Post %.2f)",
                st->gpu_total_ms, st->gpu_world_ms, st->gpu_shadow_ms, st->gpu_post_ms);
    ImGui::Text("Status: %s", st->status_text);

    ImGui::Separator();
    if (ImGui::Button("Toggle Overhaul")) {
        OverhaulHost_ToggleEnabled();
    }
    ImGui::SameLine();
    if (ImGui::Button("Reload Shaders")) {
        OverhaulHost_ReloadShaders();
    }
    ImGui::SameLine();
    if (ImGui::Button("Safe Disable")) {
        OverhaulHost_SafeDisable();
    }
}
