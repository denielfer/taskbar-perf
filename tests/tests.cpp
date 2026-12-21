// Testes de unidade do TaskbarPerf (exe de console, sem janela do app nem mutex).
// Cada verificacao usa entradas sinteticas: nada depende do hardware de quem roda,
// exceto o Direct2D (WARP, em CPU) nos testes de desenho.
//
// Uso: TaskbarPerfTests.exe [--with-windows]   -> codigo 0 e "[PASS]" se tudo passar.
//      --with-windows: inclui o teste que cria janelas invisiveis sobre a tela (a CI usa).

#include "config.h"
#include "d2d_layered.h"
#include "flyout_window.h"
#include "metrics.h"
#include "taskbar_bar.h"
#include "taskbar_tracker.h"
#include "theme.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace {

int g_checks = 0;
int g_failures = 0;
const char* g_currentTest = "";

std::string Utf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::string Join(const std::vector<std::wstring>& v) {
    std::string s = "{";
    for (size_t i = 0; i < v.size(); ++i) {
        if (i) s += ", ";
        s += "\"" + Utf8(v[i]) + "\"";
    }
    return s + "}";
}

void Fail(const char* file, int line, const std::string& msg) {
    ++g_failures;
    std::printf("    [FAIL] %s (%s:%d): %s\n", g_currentTest, file, line, msg.c_str());
}

#define CHECK(cond)                                                    \
    do {                                                               \
        ++g_checks;                                                    \
        if (!(cond)) Fail(__FILE__, __LINE__, #cond);                  \
    } while (0)

#define CHECK_EQ(actual, expected)                                                         \
    do {                                                                                   \
        ++g_checks;                                                                        \
        const auto a_ = (actual);                                                          \
        const auto e_ = (expected);                                                        \
        if (!(a_ == e_)) {                                                                 \
            Fail(__FILE__, __LINE__, std::string(#actual) + " = " + std::to_string(a_) +   \
                " (esperado " + std::to_string(e_) + ")");                                 \
        }                                                                                  \
    } while (0)

#define CHECK_WSTR(actual, expected)                                                       \
    do {                                                                                   \
        ++g_checks;                                                                        \
        const std::wstring a_ = (actual);                                                  \
        const std::wstring e_ = (expected);                                                \
        if (a_ != e_) {                                                                    \
            Fail(__FILE__, __LINE__, std::string(#actual) + " = \"" + Utf8(a_) +           \
                "\" (esperado \"" + Utf8(e_) + "\")");                                     \
        }                                                                                  \
    } while (0)

#define CHECK_PINS(cfg, ...)                                                               \
    do {                                                                                   \
        ++g_checks;                                                                        \
        const std::vector<std::wstring> e_ = __VA_ARGS__;                                  \
        if ((cfg).pinnedIds != e_) {                                                       \
            Fail(__FILE__, __LINE__, "pins = " + Join((cfg).pinnedIds) +                   \
                " (esperado " + Join(e_) + ")");                                           \
        }                                                                                  \
    } while (0)

// ---------------------------------------------------------------------------
// Snapshot sintetico

GpuMetrics MakeGpu(int index, uint32_t occurrence, LONG luidLow) {
    GpuMetrics g;
    g.luid.LowPart = static_cast<DWORD>(luidLow);
    g.luid.HighPart = 0;
    g.index = index;
    g.vendorId = 0xABCD;
    g.deviceId = 0x1234;
    g.subSysId = 0x00F0F0F0;
    g.revision = 0x0A;
    g.occurrence = occurrence;
    g.name = L"GPU de teste";
    g.utilizationPct = 18.0;
    g.tempC = 56.0;
    g.vramUsedGb = 5.3;
    g.vramTotalGb = 16.0;
    return g;
}

// Ordem proposital: o disco C: e a rede fisica NAO sao os primeiros da lista.
SystemSnapshot MakeSnapshot() {
    SystemSnapshot s;
    s.cpu.utilizationPct = 37.0;
    s.cpu.speedGhz = 4.2;
    s.cpu.logicalCores = 16;
    s.ram.usedGb = 12.34;
    s.ram.totalGb = 32.0;
    s.ram.usedPct = 38.6;

    DiskMetrics d0;
    d0.index = 0;
    d0.instanceName = L"0 D:";
    d0.driveLetters = L"D:";
    d0.mediaType = L"HDD";
    d0.activePct = 3.0;
    DiskMetrics d1;
    d1.index = 1;
    d1.instanceName = L"1 C:";
    d1.driveLetters = L"C:";
    d1.mediaType = L"SSD (NVMe)";
    d1.activePct = 12.0;
    d1.readMBs = 1.5;
    d1.writeMBs = 0.25;
    s.disks = {d0, d1};

    NetMetrics vpn;
    vpn.luid = 0x0035000000000042ull;
    vpn.name = L"VPN";
    vpn.description = L"Adaptador virtual";
    vpn.isPhysical = false;
    NetMetrics eth;
    eth.luid = 0x0006000000000007ull;
    eth.name = L"Ethernet";
    eth.description = L"Placa de rede";
    eth.isPhysical = true;
    eth.recvBps = 1500000.0;
    eth.sendBps = 48000.0;
    s.nets = {vpn, eth};

    s.gpus = {MakeGpu(0, 0, 0x1111)};

    // Historico com variacao para os graficos terem o que desenhar.
    for (int i = 0; i < 60; ++i) {
        const float v = static_cast<float>(20 + (i * 37) % 70);
        s.cpu.history.Push(v);
        s.ram.history.Push(38.0f);
        s.gpus[0].history.Push(v / 2.0f);
        s.disks[1].history.Push(static_cast<float>((i * 13) % 100));
        s.nets[1].recvHistory.Push(v * 20000.0f);
        s.nets[1].sendHistory.Push(v * 1000.0f);
    }
    s.nets[1].maxScaleBps = 2000000.0;
    return s;
}

const wchar_t* kGpuPin = L"gpu:pci:ABCD-1234-00F0F0F0-0A-0";
const wchar_t* kEthPin = L"net:luid:0006000000000007";

AppConfig ConfigWithPins(std::vector<std::wstring> pins) {
    AppConfig cfg;
    cfg.pinnedIds = std::move(pins);
    cfg.hasSavedPins = true;
    return cfg;
}

AppConfig DefaultConfig(const SystemSnapshot& snap) {
    AppConfig cfg;
    cfg.EnsureDefaultPins(snap);
    return cfg;
}

// ---------------------------------------------------------------------------
// RingBuffer

void TestRingBuffer() {
    RingBuffer<4> rb;
    CHECK_EQ(rb.Count(), size_t{0});
    CHECK_EQ(rb.Latest(), 0.0f);
    CHECK_EQ(rb.AtOldest(0), 0.0f);
    CHECK_EQ(rb.MaxValue(), 0.0f);

    rb.Push(1.0f);
    rb.Push(7.0f);
    rb.Push(3.0f);
    CHECK_EQ(rb.Count(), size_t{3});
    CHECK_EQ(rb.AtOldest(0), 1.0f);
    CHECK_EQ(rb.AtOldest(2), 3.0f);
    CHECK_EQ(rb.AtOldest(3), 0.0f);  // fora do que ja foi gravado
    CHECK_EQ(rb.Latest(), 3.0f);
    CHECK_EQ(rb.MaxValue(), 7.0f);

    // Da a volta: o mais antigo passa a ser o 2o gravado.
    rb.Push(4.0f);
    rb.Push(5.0f);
    rb.Push(6.0f);
    CHECK_EQ(rb.Count(), size_t{4});
    CHECK_EQ(rb.AtOldest(0), 3.0f);
    CHECK_EQ(rb.AtOldest(1), 4.0f);
    CHECK_EQ(rb.AtOldest(3), 6.0f);
    CHECK_EQ(rb.AtOldest(4), 0.0f);
    CHECK_EQ(rb.Latest(), 6.0f);
    CHECK_EQ(rb.MaxValue(), 6.0f);  // o 7 ja saiu

    RingBuffer<60> big;
    for (int i = 1; i <= 65; ++i) big.Push(static_cast<float>(i));
    CHECK_EQ(big.Count(), size_t{60});
    CHECK_EQ(big.AtOldest(0), 6.0f);
    CHECK_EQ(big.AtOldest(59), 65.0f);
    CHECK_EQ(big.Latest(), 65.0f);
    CHECK_EQ(big.MaxValue(), 65.0f);
}

// ---------------------------------------------------------------------------
// Formatacao

void TestFormatting() {
    CHECK_WSTR(FormatDecimalComma(12.34, 1), L"12,3");
    CHECK_WSTR(FormatDecimalComma(0.0, 0), L"0");
    CHECK_WSTR(FormatDecimalComma(-1.25, 2), L"-1,25");
    CHECK_WSTR(FormatDecimalComma(1024.5, 1), L"1024,5");

    CHECK_WSTR(FormatDetailedBps(0.0), L"0 Kbps");
    CHECK_WSTR(FormatDetailedBps(40.0), L"0 Kbps");
    CHECK_WSTR(FormatDetailedBps(100.0), L"0,1 Kbps");
    CHECK_WSTR(FormatDetailedBps(9500.0), L"9,5 Kbps");
    CHECK_WSTR(FormatDetailedBps(10000.0), L"10 Kbps");
    CHECK_WSTR(FormatDetailedBps(999000.0), L"999 Kbps");
    CHECK_WSTR(FormatDetailedBps(1000000.0), L"1,0 Mbps");
    CHECK_WSTR(FormatDetailedBps(1500000.0), L"1,5 Mbps");
    CHECK_WSTR(FormatDetailedBps(99900000.0), L"99,9 Mbps");
    CHECK_WSTR(FormatDetailedBps(100000000.0), L"100 Mbps");
    CHECK_WSTR(FormatDetailedBps(1000000000.0), L"1,0 Gbps");
    CHECK_WSTR(FormatDetailedBps(2500000000.0), L"2,5 Gbps");

    CHECK_WSTR(FormatDiskSpeedMBs(0.0), L"0 KB/s");
    CHECK_WSTR(FormatDiskSpeedMBs(0.0009), L"0 KB/s");
    CHECK_WSTR(FormatDiskSpeedMBs(0.25), L"256 KB/s");
    CHECK_WSTR(FormatDiskSpeedMBs(1.0), L"1,0 MB/s");
    CHECK_WSTR(FormatDiskSpeedMBs(99.94), L"99,9 MB/s");
    CHECK_WSTR(FormatDiskSpeedMBs(100.0), L"100 MB/s");
    CHECK_WSTR(FormatDiskSpeedMBs(1023.0), L"1023 MB/s");
    CHECK_WSTR(FormatDiskSpeedMBs(1024.0), L"1,0 GB/s");
    CHECK_WSTR(FormatDiskSpeedMBs(3072.0), L"3,0 GB/s");
}

// ---------------------------------------------------------------------------
// Pins

void TestPinIds() {
    const SystemSnapshot snap = MakeSnapshot();
    CHECK_WSTR(PinIdForGpu(snap.gpus[0]), kGpuPin);
    CHECK_WSTR(PinIdForNet(snap.nets[1]), kEthPin);
    CHECK_WSTR(PinIdForDisk(snap.disks[1]), L"disk:1");
    CHECK_WSTR(LegacyLuidPinIdForGpu(snap.gpus[0]), L"gpu:luid:0000000000001111");
}

void TestTogglePin() {
    AppConfig cfg = ConfigWithPins({L"cpu"});
    CHECK(!cfg.TogglePin(L"cpu"));  // nunca deixa a barra sem nenhum bloco
    CHECK_PINS(cfg, {L"cpu"});
    CHECK(cfg.TogglePin(L"ram"));
    CHECK_PINS(cfg, {L"cpu", L"ram"});
    CHECK(cfg.TogglePin(L"cpu"));
    CHECK_PINS(cfg, {L"ram"});
    CHECK(!cfg.TogglePin(L""));
    CHECK(!cfg.TogglePin(L"a;b"));   // ';' e o separador no config.ini
    CHECK(!cfg.TogglePin(L"a\nb"));
    CHECK(!cfg.TogglePin(L"a\rb"));
    CHECK_PINS(cfg, {L"ram"});
    CHECK(cfg.IsPinned(L"ram"));
    CHECK(!cfg.IsPinned(L"cpu"));
}

void TestDefaultPins() {
    const SystemSnapshot snap = MakeSnapshot();
    AppConfig cfg;
    cfg.EnsureDefaultPins(snap);
    // Disco com C: (nao o primeiro) e rede fisica (nao a primeira).
    CHECK_PINS(cfg, {L"cpu", L"ram", kGpuPin, L"disk:1", kEthPin});

    // Pins salvos pelo usuario ficam como estao.
    AppConfig saved = ConfigWithPins({L"ram"});
    saved.EnsureDefaultPins(snap);
    CHECK_PINS(saved, {L"ram"});

    // "Salvo" mas vazio: volta ao padrao.
    AppConfig savedEmpty = ConfigWithPins({});
    savedEmpty.EnsureDefaultPins(snap);
    CHECK_EQ(savedEmpty.pinnedIds.size(), size_t{5});

    // Sem disco com C: e sem rede fisica: o primeiro de cada.
    SystemSnapshot other = snap;
    other.disks[1].driveLetters = L"E:";
    other.nets[1].isPhysical = false;
    AppConfig cfgOther;
    cfgOther.EnsureDefaultPins(other);
    CHECK_PINS(cfgOther, {L"cpu", L"ram", kGpuPin, L"disk:0", L"net:luid:0035000000000042"});

    AppConfig bare;
    bare.EnsureDefaultPins(SystemSnapshot{});
    CHECK_PINS(bare, {L"cpu", L"ram"});
}

void TestMigrateLegacyPins() {
    SystemSnapshot two = MakeSnapshot();
    // Duas placas iguais: so a "occurrence" (e o LUID do boot atual) as separa.
    two.gpus = {MakeGpu(0, 0, 0x1111), MakeGpu(1, 1, 0x2222)};
    const std::wstring pci0 = PinIdForGpu(two.gpus[0]);
    const std::wstring pci1 = PinIdForGpu(two.gpus[1]);
    CHECK(pci0 != pci1);

    {
        AppConfig cfg = ConfigWithPins({L"cpu", L"gpu:1"});
        CHECK(cfg.MigrateLegacyPins(two));
        CHECK_PINS(cfg, {L"cpu", pci1});
    }
    {
        AppConfig cfg = ConfigWithPins({L"gpu:luid:0000000000002222"});
        CHECK(cfg.MigrateLegacyPins(two));
        CHECK_PINS(cfg, {pci1});
    }
    {
        // LUID de outro boot com duas placas: nao da para saber qual era.
        AppConfig cfg = ConfigWithPins({L"gpu:luid:00000000DEADBEEF"});
        CHECK(!cfg.MigrateLegacyPins(two));
        CHECK_PINS(cfg, {L"gpu:luid:00000000DEADBEEF"});
    }
    {
        // ...com uma placa so, e ela.
        AppConfig cfg = ConfigWithPins({L"gpu:luid:00000000DEADBEEF"});
        CHECK(cfg.MigrateLegacyPins(MakeSnapshot()));
        CHECK_PINS(cfg, {kGpuPin});
    }
    {
        AppConfig cfg = ConfigWithPins({L"net:Ethernet", L"net:Desconhecida"});
        CHECK(cfg.MigrateLegacyPins(two));
        CHECK_PINS(cfg, {kEthPin, L"net:Desconhecida"});
    }
    {
        // A migracao nao pode deixar o mesmo bloco duas vezes.
        AppConfig cfg = ConfigWithPins({L"cpu", L"gpu:0", pci0, L"net:Ethernet", kEthPin});
        CHECK(cfg.MigrateLegacyPins(two));
        CHECK_PINS(cfg, {L"cpu", pci0, kEthPin});
    }
    {
        // Ja no formato novo, ou nao reconhecido: nada muda.
        AppConfig cfg = ConfigWithPins({L"cpu", pci0, kEthPin, L"gpu:abc", L"gpu:1234", L"disk:1"});
        const auto before = cfg.pinnedIds;
        CHECK(!cfg.MigrateLegacyPins(two));
        CHECK(cfg.pinnedIds == before);
    }
}

// ---------------------------------------------------------------------------
// Blocos da barra (rotulos/valores) e layout

void TestBarTiles() {
    const SystemSnapshot snap = MakeSnapshot();
    const auto tiles = TaskbarBarWindow::DescribeTiles(DefaultConfig(snap), snap);
    CHECK_EQ(tiles.size(), size_t{5});
    if (tiles.size() == 5) {
        CHECK_WSTR(tiles[0].label, L"CPU");
        CHECK_WSTR(tiles[0].value, L"37%");
        CHECK_WSTR(tiles[1].label, L"RAM");
        CHECK_WSTR(tiles[1].value, L"12,3 GB");
        CHECK_WSTR(tiles[2].label, L"GPU");
        CHECK_WSTR(tiles[2].value, L"18% 56\u00B0");
        CHECK_WSTR(tiles[2].value2, L"5,3 GB");
        CHECK_WSTR(tiles[3].label, L"Disco C:");
        CHECK_WSTR(tiles[3].value, L"L: 1,5 MB/s");
        CHECK_WSTR(tiles[3].value2, L"E: 256 KB/s");
        CHECK_WSTR(tiles[4].label, L"Ethernet");
        CHECK_WSTR(tiles[4].value, L"\u2193 1,5 Mbps");
        CHECK_WSTR(tiles[4].value2, L"\u2191 48 Kbps");
    }

    // So o que esta fixado, na ordem fixa da barra (CPU, RAM, GPU, discos, redes).
    {
        const auto t = TaskbarBarWindow::DescribeTiles(ConfigWithPins({kEthPin, L"ram"}), snap);
        CHECK_EQ(t.size(), size_t{2});
        if (t.size() == 2) {
            CHECK_WSTR(t[0].label, L"RAM");
            CHECK_WSTR(t[1].label, L"Ethernet");
        }
    }
    // Pin de dispositivo que sumiu: a barra nao fica vazia, mostra a CPU.
    {
        const auto t = TaskbarBarWindow::DescribeTiles(ConfigWithPins({L"disk:9"}), snap);
        CHECK_EQ(t.size(), size_t{1});
        if (!t.empty()) CHECK_WSTR(t[0].label, L"CPU");
    }
    // Duas GPUs: rotulo com indice; sem temperatura e sem VRAM conhecida.
    {
        SystemSnapshot s = snap;
        s.gpus = {MakeGpu(0, 0, 0x1111), MakeGpu(1, 1, 0x2222)};
        s.gpus[1].tempC = -1.0;
        s.gpus[1].vramUsedGb = -1.0;
        const auto t = TaskbarBarWindow::DescribeTiles(
            ConfigWithPins({PinIdForGpu(s.gpus[0]), PinIdForGpu(s.gpus[1])}), s);
        CHECK_EQ(t.size(), size_t{2});
        if (t.size() == 2) {
            CHECK_WSTR(t[0].label, L"GPU 0");
            CHECK_WSTR(t[1].label, L"GPU 1");
            CHECK_WSTR(t[1].value, L"18%");
            CHECK_WSTR(t[1].value2, L"-- GB");
        }
    }
    // Disco com varias letras: rotulo pelo numero do disco.
    {
        SystemSnapshot s = snap;
        s.disks[1].driveLetters = L"C: F:";
        const auto t = TaskbarBarWindow::DescribeTiles(ConfigWithPins({L"disk:1"}), s);
        CHECK_EQ(t.size(), size_t{1});
        if (!t.empty()) CHECK_WSTR(t[0].label, L"Disco 1");
    }
}

void TestBarLayout() {
    const SystemSnapshot snap = MakeSnapshot();
    const AppConfig cfg = DefaultConfig(snap);
    float w = 0.0f;
    float h = 0.0f;

    // 2*8 de margem + 4*6 de espaco + 80 (CPU) + 98 (RAM) + 102 (GPU) + 116 (disco) + 116 (rede)
    TaskbarBarWindow::ComputeLayoutDip(cfg, snap, 1000.0f, 48.0f, w, h);
    CHECK_EQ(w, 552.0f);
    CHECK_EQ(h, 42.0f);

    // Espaco menor que o necessario: encolhe ate o limite.
    TaskbarBarWindow::ComputeLayoutDip(cfg, snap, 491.0f, 48.0f, w, h);
    CHECK_EQ(w, 491.0f);
    // Limite absurdo (<= 80) e ignorado.
    TaskbarBarWindow::ComputeLayoutDip(cfg, snap, 80.0f, 48.0f, w, h);
    CHECK_EQ(w, 552.0f);
    TaskbarBarWindow::ComputeLayoutDip(cfg, snap, 0.0f, 48.0f, w, h);
    CHECK_EQ(w, 552.0f);

    TaskbarBarWindow::ComputeLayoutDip(ConfigWithPins({L"ram"}), snap, 1000.0f, 48.0f, w, h);
    CHECK_EQ(w, 16.0f + 98.0f);
    TaskbarBarWindow::ComputeLayoutDip(ConfigWithPins({L"cpu", L"ram"}), snap, 1000.0f, 48.0f, w, h);
    CHECK_EQ(w, 16.0f + 6.0f + 80.0f + 98.0f);
    TaskbarBarWindow::ComputeLayoutDip(ConfigWithPins({L"disk:9"}), snap, 1000.0f, 48.0f, w, h);
    CHECK_EQ(w, 16.0f + 80.0f);

    // Altura: barra do Windows - 6, entre 32 e 44.
    TaskbarBarWindow::ComputeLayoutDip(cfg, snap, 1000.0f, 30.0f, w, h);
    CHECK_EQ(h, 32.0f);
    TaskbarBarWindow::ComputeLayoutDip(cfg, snap, 1000.0f, 40.0f, w, h);
    CHECK_EQ(h, 34.0f);
    TaskbarBarWindow::ComputeLayoutDip(cfg, snap, 1000.0f, 72.0f, w, h);
    CHECK_EQ(h, 44.0f);
}

// ---------------------------------------------------------------------------
// Escolha de monitor (config "MonitorId")

void TestMatchesMonitorId() {
    TaskbarInfo tb;
    tb.monitorId = L"\\\\?\\DISPLAY#ABC123#7&1&0&UID264#{e6f07b5f}";
    tb.deviceName = L"\\\\.\\DISPLAY1";
    CHECK(MatchesMonitorId(tb, tb.monitorId));
    CHECK(MatchesMonitorId(tb, L"\\\\?\\display#abc123#7&1&0&uid264#{E6F07B5F}"));  // sem caixa
    CHECK(MatchesMonitorId(tb, L"\\\\.\\DISPLAY1"));  // config antigo, pelo nome GDI
    CHECK(!MatchesMonitorId(tb, L"\\\\.\\DISPLAY2"));
    CHECK(!MatchesMonitorId(tb, L"\\\\?\\DISPLAY#OUTRO#7&1&0&UID268#{e6f07b5f}"));
    CHECK(!MatchesMonitorId(tb, L""));

    TaskbarInfo semId;
    semId.deviceName = L"\\\\.\\DISPLAY3";
    CHECK(MatchesMonitorId(semId, L"\\\\.\\DISPLAY3"));
    CHECK(!MatchesMonitorId(semId, L"\\\\.\\DISPLAY1"));
    CHECK(!MatchesMonitorId(TaskbarInfo{}, L"x"));
}

// ---------------------------------------------------------------------------
// Tela cheia fora de foco (IsTaskbarDemotedByFullscreen), com janelas de verdade.
// Cria uma "barra do Windows" falsa e uma janela cobrindo o monitor principal, as duas
// invisiveis (camada com alfa 0) e sem ativar. So roda com --with-windows (a CI usa):
// por uma fracao de segundo a janela invisivel fica sobre a tela e segura os cliques.

bool g_withWindows = false;

LRESULT CALLBACK TestWndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    return DefWindowProcW(h, m, w, l);
}

HWND MakeInvisibleWindow(const RECT& r, DWORD exStyle) {
    HWND h = CreateWindowExW(exStyle | WS_EX_LAYERED | WS_EX_NOACTIVATE, L"TaskbarPerfTestWnd", L"",
        WS_POPUP, r.left, r.top, r.right - r.left, r.bottom - r.top,
        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (h) {
        SetLayeredWindowAttributes(h, 0, 0, LWA_ALPHA);
    }
    return h;
}

void SetExStyleBit(HWND h, LONG bit, bool on) {
    LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
    ex = on ? (ex | bit) : (ex & ~bit);
    SetWindowLongW(h, GWL_EXSTYLE, ex);
    SetWindowPos(h, nullptr, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

void TestFullscreenDemotion() {
    if (!g_withWindows) {
        std::printf("    (pulado: rode com --with-windows)\n");
        return;
    }
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi);
    const RECT mon = mi.rcMonitor;
    const RECT barRect{mon.left, mon.bottom - 48, mon.right, mon.bottom};
    const RECT half{mon.left, mon.top, mon.left + (mon.right - mon.left) / 2, mon.bottom};

    HWND bar = MakeInvisibleWindow(barRect, WS_EX_TOOLWINDOW);
    HWND cover = MakeInvisibleWindow(mon, 0);
    CHECK(bar != nullptr);
    CHECK(cover != nullptr);
    if (!bar || !cover) {
        if (bar) DestroyWindow(bar);
        if (cover) DestroyWindow(cover);
        return;
    }
    const UINT showFlags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW;
    // Ordem Z: a janela que cobre por cima, a barra logo abaixo dela.
    auto restack = [&]() {
        SetWindowPos(cover, HWND_TOP, 0, 0, 0, 0, showFlags);
        SetWindowPos(bar, cover, 0, 0, 0, 0, showFlags);
    };
    const std::vector<HWND> none;

    // Sem nada cobrindo: falso (confere tambem o ambiente).
    SetWindowPos(bar, HWND_TOP, 0, 0, 0, 0, showFlags);
    CHECK(!IsTaskbarDemotedByFullscreen(bar, mon, nullptr, none));

    restack();
    CHECK(IsTaskbarDemotedByFullscreen(bar, mon, nullptr, none));

    // A barra ainda e "sempre visivel": o Explorer nao a rebaixou, nao ha tela cheia, mesmo
    // com uma janela (tambem sempre visivel) cobrindo o monitor por cima dela.
    SetWindowPos(cover, HWND_TOPMOST, 0, 0, 0, 0, showFlags);
    SetWindowPos(bar, HWND_TOPMOST, 0, 0, 0, 0, showFlags);
    SetWindowPos(bar, cover, 0, 0, 0, 0, showFlags);
    CHECK(!IsTaskbarDemotedByFullscreen(bar, mon, nullptr, none));
    SetWindowPos(bar, HWND_NOTOPMOST, 0, 0, 0, 0, showFlags);
    SetWindowPos(cover, HWND_NOTOPMOST, 0, 0, 0, 0, showFlags);
    restack();
    CHECK(IsTaskbarDemotedByFullscreen(bar, mon, nullptr, none));

    // Sobreposicoes (ferramenta ou transparentes a cliques) nao contam.
    SetExStyleBit(cover, WS_EX_TOOLWINDOW, true);
    CHECK(!IsTaskbarDemotedByFullscreen(bar, mon, nullptr, none));
    SetExStyleBit(cover, WS_EX_TOOLWINDOW, false);
    SetExStyleBit(cover, WS_EX_TRANSPARENT, true);
    CHECK(!IsTaskbarDemotedByFullscreen(bar, mon, nullptr, none));
    SetExStyleBit(cover, WS_EX_TRANSPARENT, false);
    restack();
    CHECK(IsTaskbarDemotedByFullscreen(bar, mon, nullptr, none));

    // Janela do proprio app cobrindo: ignorada.
    CHECK(!IsTaskbarDemotedByFullscreen(bar, mon, nullptr, {cover}));
    CHECK(!IsTaskbarDemotedByFullscreen(bar, mon, cover, none));

    // So meio monitor: nao e tela cheia.
    SetWindowPos(cover, nullptr, half.left, half.top, half.right - half.left, half.bottom - half.top,
        SWP_NOZORDER | SWP_NOACTIVATE);
    CHECK(!IsTaskbarDemotedByFullscreen(bar, mon, nullptr, none));
    SetWindowPos(cover, nullptr, mon.left, mon.top, mon.right - mon.left, mon.bottom - mon.top,
        SWP_NOZORDER | SWP_NOACTIVATE);
    CHECK(IsTaskbarDemotedByFullscreen(bar, mon, nullptr, none));

    // Escondida ou abaixo da barra: nao conta.
    ShowWindow(cover, SW_HIDE);
    CHECK(!IsTaskbarDemotedByFullscreen(bar, mon, nullptr, none));
    restack();
    SetWindowPos(cover, bar, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    CHECK(!IsTaskbarDemotedByFullscreen(bar, mon, nullptr, none));
    restack();
    CHECK(IsTaskbarDemotedByFullscreen(bar, mon, nullptr, none));

    // Barra do Windows escondida (ocultacao automatica etc.) ou inexistente.
    ShowWindow(bar, SW_HIDE);
    CHECK(!IsTaskbarDemotedByFullscreen(bar, mon, nullptr, none));
    CHECK(!IsTaskbarDemotedByFullscreen(nullptr, mon, nullptr, none));

    DestroyWindow(cover);
    DestroyWindow(bar);
}

// Regressao do bug: video em tela cheia num monitor e o foco em outro monitor deixavam a
// barra desenhada por cima do video, porque so a janela em foco era considerada.
void TestFullscreenWithoutFocusRegression() {
    if (!g_withWindows) {
        std::printf("    (pulado: rode com --with-windows)\n");
        return;
    }
    HMONITOR hmon = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(hmon, &mi);
    const RECT mon = mi.rcMonitor;
    const RECT barRect{mon.left, mon.bottom - 48, mon.right, mon.bottom};
    const RECT smallRect{mon.left, mon.top, mon.left + 200, mon.top + 150};

    HWND bar = MakeInvisibleWindow(barRect, WS_EX_TOOLWINDOW);
    HWND video = MakeInvisibleWindow(mon, 0);       // o "video em tela cheia"
    HWND elsewhere = MakeInvisibleWindow(smallRect, 0);  // a janela em foco, "no outro monitor"
    CHECK(bar && video && elsewhere);
    if (!bar || !video || !elsewhere) {
        if (bar) DestroyWindow(bar);
        if (video) DestroyWindow(video);
        if (elsewhere) DestroyWindow(elsewhere);
        return;
    }
    const UINT showFlags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW;
    SetWindowPos(elsewhere, HWND_TOP, 0, 0, 0, 0, showFlags);
    SetWindowPos(video, elsewhere, 0, 0, 0, 0, showFlags);
    SetWindowPos(bar, video, 0, 0, 0, 0, showFlags);  // o Explorer deixa a barra atras do video

    // Um HMONITOR que nao e o deste monitor: o foco esta "no outro monitor".
    HMONITOR otherMonitor = reinterpret_cast<HMONITOR>(static_cast<INT_PTR>(-7));
    ForegroundState focusElsewhere;
    focusElsewhere.detect = true;
    focusElsewhere.fg = elsewhere;
    focusElsewhere.fgMonitor = otherMonitor;
    const std::vector<HWND> none;

    // O cenario do bug: tem que esconder.
    CHECK(IsMonitorFullscreenCovered(hmon, mi, true, bar, focusElsewhere, nullptr, none));

    // "Ocultar em tela cheia" desligado: nunca esconde.
    ForegroundState off = focusElsewhere;
    off.detect = false;
    CHECK(!IsMonitorFullscreenCovered(hmon, mi, true, bar, off, nullptr, none));

    // Sem o video (escondido): o outro monitor em foco nao esconde a barra daqui.
    ShowWindow(video, SW_HIDE);
    CHECK(!IsMonitorFullscreenCovered(hmon, mi, true, bar, focusElsewhere, nullptr, none));

    // O caminho antigo continua valendo: o proprio video em foco, mesmo antes de o
    // Explorer rebaixar a barra (ainda sempre visivel).
    SetWindowPos(video, HWND_TOP, 0, 0, 0, 0, showFlags);
    SetWindowPos(bar, HWND_TOPMOST, 0, 0, 0, 0, showFlags);
    ForegroundState focusOnVideo;
    focusOnVideo.detect = true;
    focusOnVideo.fg = video;
    focusOnVideo.fgMonitor = hmon;
    CHECK(IsMonitorFullscreenCovered(hmon, mi, true, bar, focusOnVideo, nullptr, none));
    // ...e com a barra sempre visivel e o foco em outro monitor, nao esconde.
    CHECK(!IsMonitorFullscreenCovered(hmon, mi, true, bar, focusElsewhere, nullptr, none));

    // D3D exclusivo/apresentacao: so no monitor da janela em foco.
    ForegroundState d3d = focusElsewhere;
    d3d.fg = nullptr;
    d3d.systemFullscreen = true;
    CHECK(!IsMonitorFullscreenCovered(hmon, mi, true, bar, d3d, nullptr, none));
    d3d.fgMonitor = hmon;
    CHECK(IsMonitorFullscreenCovered(hmon, mi, true, bar, d3d, nullptr, none));

    DestroyWindow(elsewhere);
    DestroyWindow(video);
    DestroyWindow(bar);
}

// ---------------------------------------------------------------------------
// Desenho (Direct2D via WARP)

struct PixelStats {
    size_t total = 0;
    size_t strong = 0;      // alfa >= 128: conteudo, nao o fundo quase transparente da barra
    size_t brightText = 0;  // claro, cinza e opaco: texto no tema escuro
    size_t notDominant = 0; // diferente da cor mais comum (fundo opaco do painel)
};

PixelStats Analyze(const D2DSurface& surf, int fromRow = 0) {
    PixelStats st;
    const auto px = surf.CopyPixels();
    const int w = surf.Width();
    std::map<uint32_t, size_t> freq;
    for (size_t i = static_cast<size_t>(fromRow) * static_cast<size_t>(w); i < px.size(); ++i) {
        const uint32_t p = px[i];
        ++freq[p];
        ++st.total;
        const unsigned a = p >> 24;
        const unsigned r = (p >> 16) & 0xFF;
        const unsigned g = (p >> 8) & 0xFF;
        const unsigned b = p & 0xFF;
        if (a >= 128) ++st.strong;
        if (a >= 200 && r >= 170 && g >= 170 && b >= 170 &&
            std::abs(static_cast<int>(r) - static_cast<int>(b)) < 24) {
            ++st.brightText;
        }
    }
    size_t dominant = 0;
    for (const auto& [color, count] : freq) dominant = std::max(dominant, count);
    st.notDominant = st.total - dominant;
    return st;
}

D2DResources* g_d2d = nullptr;

void TestBarRender() {
    if (!g_d2d) {
        Fail(__FILE__, __LINE__, "Direct2D indisponivel");
        return;
    }
    const SystemSnapshot snap = MakeSnapshot();
    const AppConfig cfg5 = DefaultConfig(snap);
    const AppConfig cfg1 = ConfigWithPins({L"cpu"});
    const ThemeColors dark = GetThemeColors(false);
    const ThemeColors light = GetThemeColors(true);

    D2DSurface s5;
    CHECK(TaskbarBarWindow::RenderToSurface(*g_d2d, s5, 552.0f, 42.0f, 96, snap, cfg5, false, dark));
    CHECK_EQ(s5.Width(), 552);
    CHECK_EQ(s5.Height(), 42);
    const PixelStats p5 = Analyze(s5);

    D2DSurface s1;
    CHECK(TaskbarBarWindow::RenderToSurface(*g_d2d, s1, 552.0f, 42.0f, 96, snap, cfg1, false, dark));
    const PixelStats p1 = Analyze(s1);

    std::printf("    barra: 5 blocos strong=%zu texto=%zu | 1 bloco strong=%zu texto=%zu (de %zu)\n",
        p5.strong, p5.brightText, p1.strong, p1.brightText, p5.total);

    // O fundo da barra e quase transparente: conteudo de verdade e opaco.
    CHECK(p5.strong >= p5.total / 8);
    CHECK(p5.strong < p5.total);         // nao e um retangulo cheio
    CHECK(p5.brightText >= 150);         // tem texto
    CHECK(p5.strong > p1.strong * 3);    // cada bloco desenha alguma coisa
    CHECK(p5.brightText > p1.brightText * 3);
    CHECK(p1.strong > 0);

    // Passar o mouse muda o fundo.
    D2DSurface hover;
    CHECK(TaskbarBarWindow::RenderToSurface(*g_d2d, hover, 552.0f, 42.0f, 96, snap, cfg5, true, dark));
    CHECK(hover.CopyPixels() != s5.CopyPixels());

    // DPI 144: superficie 1,5x e mesma proporcao de conteudo.
    D2DSurface hi;
    CHECK(TaskbarBarWindow::RenderToSurface(*g_d2d, hi, 552.0f, 42.0f, 144, snap, cfg5, false, dark));
    CHECK_EQ(hi.Width(), 828);
    CHECK_EQ(hi.Height(), 63);
    const PixelStats ph = Analyze(hi);
    CHECK(ph.strong > p5.strong * 3 / 2);

    // Tema claro tambem desenha (texto escuro: nao conta como "brightText").
    D2DSurface sl;
    CHECK(TaskbarBarWindow::RenderToSurface(*g_d2d, sl, 552.0f, 42.0f, 96, snap, cfg5, false, light));
    const PixelStats pl = Analyze(sl);
    CHECK(pl.strong >= pl.total / 8);
    CHECK(sl.CopyPixels() != s5.CopyPixels());

    // Barra encolhida (tela estreita): ainda desenha os 5 blocos sem sair da superficie.
    D2DSurface narrow;
    CHECK(TaskbarBarWindow::RenderToSurface(*g_d2d, narrow, 491.0f, 42.0f, 96, snap, cfg5, false, dark));
    CHECK_EQ(narrow.Width(), 491);
    const PixelStats pn = Analyze(narrow);
    CHECK(pn.strong > p1.strong * 3);
}

void TestFlyoutRender() {
    if (!g_d2d) {
        Fail(__FILE__, __LINE__, "Direct2D indisponivel");
        return;
    }
    const SystemSnapshot snap = MakeSnapshot();
    const AppConfig cfg = DefaultConfig(snap);
    const ThemeColors dark = GetThemeColors(false);

    // Altura do conteudo cresce com cada dispositivo listado.
    SystemSnapshot fewer = snap;
    fewer.disks.pop_back();
    const float hAll = FlyoutWindow::ComputeContentHeightDip(snap);
    const float hFewer = FlyoutWindow::ComputeContentHeightDip(fewer);
    CHECK(hAll > hFewer + 20.0f);

    D2DSurface full;
    float contentH = 0.0f;
    CHECK(FlyoutWindow::RenderToSurface(*g_d2d, full, FlyoutWindow::kWidthDip, 540.0f, 96, snap, cfg, dark,
        0.0f, -1, -1, -1, -1, contentH));
    CHECK_EQ(contentH, hAll);
    // Abaixo do cabecalho: cartoes, textos e graficos (o fundo do painel e opaco e liso).
    const PixelStats pf = Analyze(full, 80);

    D2DSurface empty;
    float contentEmpty = 0.0f;
    CHECK(FlyoutWindow::RenderToSurface(*g_d2d, empty, FlyoutWindow::kWidthDip, 540.0f, 96, SystemSnapshot{},
        ConfigWithPins({L"cpu"}), dark, 0.0f, -1, -1, -1, -1, contentEmpty));
    const PixelStats pe = Analyze(empty, 80);

    std::printf("    painel: conteudo=%.0f dip, fora do fundo=%zu (sem dispositivos: %zu) de %zu\n",
        contentH, pf.notDominant, pe.notDominant, pf.total);
    CHECK(pf.notDominant >= pf.total / 5);
    CHECK(pf.brightText >= 500);
    CHECK(pf.notDominant > pe.notDominant + pf.total / 10);
}

// ---------------------------------------------------------------------------
// config.ini (numa pasta temporaria)

std::wstring MakeTempDir() {
    wchar_t base[MAX_PATH]{};
    GetTempPathW(MAX_PATH, base);
    std::wstring dir = std::wstring(base) + L"TaskbarPerfTests-" + std::to_wstring(GetCurrentProcessId()) +
        L"-" + std::to_wstring(GetTickCount64());
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

void RemoveDir(const std::wstring& dir) {
    std::wstring from = dir;
    from.push_back(L'\0');  // SHFileOperation pede lista terminada em dois nulos
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    op.fFlags = FOF_NO_UI;
    SHFileOperationW(&op);
}

bool WriteBytes(const std::wstring& path, const std::string& bytes) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const bool ok = WriteFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
        written == bytes.size();
    CloseHandle(h);
    return ok;
}

std::string ReadBytes(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    std::string out(65536, '\0');
    DWORD got = 0;
    ReadFile(h, out.data(), static_cast<DWORD>(out.size()), &got, nullptr);
    CloseHandle(h);
    out.resize(got);
    return out;
}

std::wstring IniValue(const std::wstring& ini, const wchar_t* sec, const wchar_t* key) {
    wchar_t buf[512]{};
    GetPrivateProfileStringW(sec, key, L"", buf, ARRAYSIZE(buf), ini.c_str());
    return buf;
}

void TestConfigFile() {
    const std::wstring dir = MakeTempDir();
    const std::wstring ini = dir + L"\\config.ini";
    OverrideConfigDirForTests(dir);

    // Sem arquivo: padroes.
    {
        const AppConfig c = LoadConfig();
        CHECK(c.pinnedIds.empty());
        CHECK(!c.hasSavedPins);
        CHECK(!c.allMonitors);
        CHECK(c.monitorId.empty());
        CHECK(c.alignRight);
        CHECK(c.hideOnFullscreen);
        CHECK_EQ(c.refreshMs, 1000u);
    }

    // Ida e volta, com Unicode (pin de rede antigo e nome de monitor).
    {
        AppConfig c;
        c.pinnedIds = {L"cpu", L"net:Wi-Fi da sala \u00E7\u00E3o", L"disk:1"};
        c.monitorId = L"\\\\?\\DISPLAY#Tela-\u00E7\u00E3o#1";
        c.allMonitors = true;  // monitorId preenchido vence
        c.alignRight = false;
        c.hideOnFullscreen = false;
        c.refreshMs = 2000;
        SaveConfig(c);

        const std::string raw = ReadBytes(ini);
        CHECK(raw.size() >= 2 && static_cast<unsigned char>(raw[0]) == 0xFF &&
              static_cast<unsigned char>(raw[1]) == 0xFE);  // UTF-16LE

        const AppConfig r = LoadConfig();
        CHECK(r.pinnedIds == c.pinnedIds);
        CHECK(r.hasSavedPins);
        CHECK_WSTR(r.monitorId, c.monitorId);
        CHECK(!r.allMonitors);
        CHECK(!r.alignRight);
        CHECK(!r.hideOnFullscreen);
        CHECK_EQ(r.refreshMs, 2000u);
    }
    {
        AppConfig c;
        c.pinnedIds = {L"ram", L"id;quebrado", L"cpu"};  // ';' nao pode ir para o arquivo
        c.allMonitors = true;
        c.refreshMs = 250;
        SaveConfig(c);
        const AppConfig r = LoadConfig();
        CHECK_PINS(r, {L"ram", L"cpu"});
        CHECK(r.allMonitors);
        CHECK(r.monitorId.empty());
        CHECK(r.alignRight);
        CHECK(r.hideOnFullscreen);
        CHECK_EQ(r.refreshMs, 250u);
    }

    // Valores editados a mao.
    WritePrivateProfileStringW(L"Metrics", L"PinnedItems", L"cpu;;ram;cpu;", ini.c_str());
    WritePrivateProfileStringW(L"Behavior", L"RefreshMs", L"100", ini.c_str());
    {
        const AppConfig r = LoadConfig();
        CHECK_PINS(r, {L"cpu", L"ram"});
        CHECK_EQ(r.refreshMs, 1000u);
    }
    WritePrivateProfileStringW(L"Behavior", L"RefreshMs", L"5000", ini.c_str());
    CHECK_EQ(LoadConfig().refreshMs, 5000u);
    WritePrivateProfileStringW(L"Behavior", L"RefreshMs", L"6000", ini.c_str());
    CHECK_EQ(LoadConfig().refreshMs, 1000u);

    // Arquivo antigo em UTF-8 (editado no Bloco de Notas): convertido para UTF-16 sem perder acentos.
    CHECK(WriteBytes(ini, "[Extra]\r\nNome=\xC3\xA7\xC3\xA3o\r\n"));
    SaveConfig(ConfigWithPins({L"cpu"}));
    CHECK_WSTR(IniValue(ini, L"Extra", L"Nome"), L"\u00E7\u00E3o");
    CHECK_WSTR(IniValue(ini, L"Metrics", L"PinnedItems"), L"cpu");

    // ...e em ANSI (o que o WritePrivateProfileString gravava), quando a code page e a 1252.
    if (GetACP() == 1252) {
        CHECK(WriteBytes(ini, "[Extra]\r\nNome=\xE7\xE3o\r\n"));
        SaveConfig(ConfigWithPins({L"cpu"}));
        CHECK_WSTR(IniValue(ini, L"Extra", L"Nome"), L"\u00E7\u00E3o");
    } else {
        std::printf("    (ANSI pulado: code page %u)\n", GetACP());
    }

    OverrideConfigDirForTests(L"");
    RemoveDir(dir);
}

// ---------------------------------------------------------------------------

struct TestCase {
    const char* name;
    void (*fn)();
};

}  // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--with-windows") == 0) g_withWindows = true;
    }
    setvbuf(stdout, nullptr, _IONBF, 0);  // sem buffer: um travamento ainda deixa o log
    SetConsoleOutputCP(CP_UTF8);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    const HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    WNDCLASSW wc{};
    wc.lpfnWndProc = TestWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"TaskbarPerfTestWnd";
    RegisterClassW(&wc);

    D2DResources d2d;
    if (d2d.Initialize()) {
        g_d2d = &d2d;
    }

    const TestCase tests[] = {
        {"RingBuffer", TestRingBuffer},
        {"Formatacao", TestFormatting},
        {"IDs de pin", TestPinIds},
        {"TogglePin", TestTogglePin},
        {"Pins padrao", TestDefaultPins},
        {"Migracao de pins", TestMigrateLegacyPins},
        {"Blocos da barra", TestBarTiles},
        {"Layout da barra", TestBarLayout},
        {"MonitorId", TestMatchesMonitorId},
        {"Tela cheia sem foco", TestFullscreenDemotion},
        {"Regressao: tela cheia com foco em outro monitor", TestFullscreenWithoutFocusRegression},
        {"Desenho da barra", TestBarRender},
        {"Desenho do painel", TestFlyoutRender},
        {"config.ini", TestConfigFile},
    };

    for (const auto& t : tests) {
        g_currentTest = t.name;
        const int before = g_failures;
        std::printf("- %s\n", t.name);
        t.fn();
        if (g_failures == before) {
            std::printf("    ok\n");
        }
    }

    g_d2d = nullptr;
    if (SUCCEEDED(hrCo)) CoUninitialize();

    if (g_failures) {
        std::printf("[FAIL] %d de %d verificacoes falharam\n", g_failures, g_checks);
        return 1;
    }
    std::printf("[PASS] %d verificacoes\n", g_checks);
    return 0;
}
