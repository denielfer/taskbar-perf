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

// Estado global (janela em foco etc.), calculado uma vez por enumeracao.
struct ForegroundState {
    HWND fg = nullptr;
    HMONITOR fgMonitor = nullptr;
    bool systemFullscreen = false;  // D3D exclusivo ou modo apresentacao
    bool detect = false;            // false: "Ocultar em tela cheia" desligado
};

// Decide se o monitor esta coberto por algo em tela cheia (a barra deve se esconder):
// D3D exclusivo/apresentacao no monitor da janela em foco, barra do Windows rebaixada por
// uma janela em tela cheia (mesmo sem foco) ou a janela em foco cobrindo o monitor.
bool IsMonitorFullscreenCovered(
    HMONITOR mon,
    const MONITORINFO& mi,
    bool isPrimary,
    HWND taskbarHwnd,
    const ForegroundState& fgState,
    HWND ownFlyoutHwnd,
    const std::vector<HWND>& ownBarHwnds);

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
