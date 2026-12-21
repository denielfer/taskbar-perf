#pragma once

#include <windows.h>
#include <string>
#include <vector>

struct TaskbarInfo {
    HWND taskbarHwnd = nullptr;
    HMONITOR monitor = nullptr;
    std::wstring monitorId;
    std::wstring deviceName;
    std::wstring friendlyName;
    RECT taskbarRect{};
    RECT monitorRect{};
    RECT workRect{};
    RECT trayNotifyRect{};
    bool hasTrayNotifyRect = false;
    UINT dpi = 96;
    bool isPrimary = false;
    bool isVisible = false;
    bool isFullscreenCovered = false;
};

bool MatchesMonitorId(const TaskbarInfo& tb, const std::wstring& monitorId);

// Tela cheia fora de foco: a barra do Windows (taskbarHwnd) perdeu o WS_EX_TOPMOST e, acima
// dela na ordem Z, ha uma janela comum (nao de ferramenta/transparente, visivel, nao minimizada)
// cobrindo monitorRect. Janelas do proprio app (painel e barras) sao ignoradas.
bool IsTaskbarDemotedByFullscreen(
    HWND taskbarHwnd,
    const RECT& monitorRect,
    HWND ownFlyoutHwnd,
    const std::vector<HWND>& ownBarHwnds);

// Os nomes/IDs dos monitores (QueryDisplayConfig) ficam em cache; invalidar em WM_DISPLAYCHANGE.
void InvalidateDisplayMetadataCache();

// detectFullscreen = false pula a deteccao de tela cheia (isFullscreenCovered fica false).
std::vector<TaskbarInfo> EnumerateAllDisplays(
    HWND ownFlyoutHwnd,
    const std::vector<HWND>& ownBarHwnds,
    bool detectFullscreen = true);

std::vector<TaskbarInfo> EnumerateTaskbars(
    bool allMonitors,
    const std::wstring& selectedMonitorId,
    HWND ownFlyoutHwnd,
    const std::vector<HWND>& ownBarHwnds,
    bool detectFullscreen = true);
