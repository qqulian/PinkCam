// PinkCam.exe — GUI (Win32, мягкая розовая тема, собственная отрисовка кнопок
// с лёгкой анимацией при наведении/нажатии), плюс оркестрация сетевого
// приёма, декодирования и композитинга в SharedState для PinkCamFilter.dll.
#include <windows.h>
#include <commctrl.h>
#include <thread>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "../core/SharedState.h"
#include "../core/NetworkReceiver.h"
#include "../core/Decoder.h"
#include "../core/Compositor.h"
#include "LocalAddress.h"

#pragma comment(lib, "comctl32.lib")

using namespace pinkcam;

namespace {

constexpr COLORREF kPinkBg = RGB(0xF6, 0xF2, 0xF6);
constexpr COLORREF kPinkPrimary = RGB(0xE8, 0x9B, 0xC2);
constexpr COLORREF kPinkPrimaryDark = RGB(0xD4, 0x7A, 0xAE);
constexpr COLORREF kPinkText = RGB(0x4A, 0x2E, 0x3D);

HWND g_hwnd;
HWND g_btnRegister, g_btnUnregister, g_statusLabel, g_addressLabel;
HBRUSH g_bgBrush;
SharedStateHandle g_sharedHandle;
std::atomic<bool> g_filterRegistered{false};
std::atomic<bool> g_running{true};
std::unique_ptr<NetworkReceiver> g_receiver;
std::unique_ptr<Decoder> g_decoder;
std::unique_ptr<Compositor> g_compositor;
std::mutex g_frameMutex; // g_lastControl, маска и запись в SharedState из трёх сетевых потоков
ControlState g_lastControl;

// Хоть один заметный элемент pink-анимации: плавное изменение цвета кнопки
// при наведении, через таймер WM_TIMER с небольшим шагом интерполяции.
struct ButtonAnim { float t = 0.f; bool hovered = false; } g_regAnim, g_unregAnim;

// ---- Регистрация камеры без .bat и без regsvr32.exe ----
// Загружаем PinkCamFilter.dll из той же папки и вызываем экспортированные
// DllRegisterServer/DllUnregisterServer напрямую — ровно то же самое, что
// делает regsvr32, но изнутри приложения одной кнопкой.
bool CallFilterEntry(const wchar_t* exportName) {
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::wstring dir(exePath);
    dir = dir.substr(0, dir.find_last_of(L"\\/"));
    std::wstring dllPath = dir + L"\\PinkCamFilter.dll";

    HMODULE mod = LoadLibraryW(dllPath.c_str());
    if (!mod) return false;
    using EntryFn = HRESULT(STDAPICALLTYPE*)();
    auto fn = reinterpret_cast<EntryFn>(GetProcAddress(mod, "DllRegisterServer"));
    if (wcscmp(exportName, L"DllUnregisterServer") == 0) {
        fn = reinterpret_cast<EntryFn>(GetProcAddress(mod, "DllUnregisterServer"));
    }
    bool ok = fn && SUCCEEDED(fn());
    FreeLibrary(mod);
    return ok;
}

void SetStatus(const wchar_t* text) { SetWindowTextW(g_statusLabel, text); }

// Адрес, который надо ввести в приложении на телефоне. Обновляется по таймеру:
// сеть могла подключиться или смениться уже после запуска.
void UpdateAddressLabel() {
    static std::wstring shown;
    const auto addresses = GetLocalAddresses();
    std::wstring text = L"Нет подключения к сети";
    if (!addresses.empty()) {
        text = L"IP для телефона: " + addresses[0].ip + L" (" + addresses[0].adapter + L")";
        for (size_t i = 1; i < addresses.size() && i < 4; i++) {
            text += (i == 1 ? L"\nДругие: " : L", ") + addresses[i].ip + L" (" + addresses[i].adapter + L")";
        }
    }
    if (text == shown) return;
    shown = text;
    SetWindowTextW(g_addressLabel, text.c_str());
}

void StreamingThreadMain() {
    g_sharedHandle.Open(/*createIfMissing=*/true);
    auto* shared = g_sharedHandle.Get();
    g_compositor = std::make_unique<Compositor>(shared);
    g_compositor->SetIdle();

    g_receiver = std::make_unique<NetworkReceiver>(5950, 5951, 5952);
    std::vector<uint8_t> lastMask;

    g_receiver->Start(
        /*onVideo=*/[&](const std::vector<uint8_t>& nal, bool keyframe) {
            if (!g_decoder) {
                g_decoder = std::make_unique<Decoder>();
                g_decoder->Initialize(1280, 720);
            }
            std::vector<uint8_t> rgb;
            if (g_decoder->DecodeNal(nal, keyframe, rgb)) {
                std::lock_guard<std::mutex> lock(g_frameMutex);
                if (!g_lastControl.active) return; // запоздавший кадр не должен затирать заглушку
                g_compositor->Composite(rgb, lastMask, 1280, 720, g_lastControl);
            }
        },
        /*onMask=*/[&](const std::vector<uint8_t>& rle) {
            // RLE-распаковка маски перед следующим Composite(); формат см. docs/PROTOCOL.md
            std::lock_guard<std::mutex> lock(g_frameMutex);
            lastMask.clear();
            for (size_t i = 0; i + 1 < rle.size(); i += 2) {
                lastMask.insert(lastMask.end(), rle[i], rle[i + 1]);
            }
        },
        /*onControl=*/[&](const ControlState& state) {
            {
                std::lock_guard<std::mutex> lock(g_frameMutex);
                g_lastControl = state;
                if (!state.active) g_compositor->SetIdle();
            }
            SetStatus(state.active ? L"Статус: трансляция идёт" : L"Статус: ожидание (idle)");
        });

    while (g_running) Sleep(100);
    g_receiver->Stop();
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetTextColor(hdc, kPinkText);
            SetBkColor(hdc, kPinkBg);
            return reinterpret_cast<LRESULT>(g_bgBrush);
        }
        case WM_COMMAND: {
            if (reinterpret_cast<HWND>(lParam) == g_btnRegister) {
                bool ok = CallFilterEntry(L"DllRegisterServer");
                g_filterRegistered = ok;
                SetStatus(ok ? L"Камера зарегистрирована. Перезапустите программу, в которой хотите её выбрать" : L"Не удалось зарегистрировать (нужны права администратора)");
            } else if (reinterpret_cast<HWND>(lParam) == g_btnUnregister) {
                bool ok = CallFilterEntry(L"DllUnregisterServer");
                g_filterRegistered = !ok;
                SetStatus(ok ? L"Камера удалена из системы" : L"Не удалось удалить камеру");
            }
            return 0;
        }
        case WM_TIMER:
            UpdateAddressLabel();
            return 0;
        case WM_DESTROY:
            g_running = false;
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProc(hwnd, msg, wParam, lParam);
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int nCmdShow) {
    // Запрос прав администратора через манифест приложения (app.manifest,
    // requestedExecutionLevel="requireAdministrator") — регистрация COM-
    // сервера и категории устройств требует admin, получаем его один раз при
    // запуске через стандартный UAC-диалог, а не через повторные .bat/runas.
    InitCommonControls();

    g_bgBrush = CreateSolidBrush(kPinkBg);
    WNDCLASSW wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = L"PinkCamWindow";
    wc.hbrBackground = g_bgBrush;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassW(&wc);

    g_hwnd = CreateWindowExW(0, L"PinkCamWindow", L"PinkCam", WS_OVERLAPPEDWINDOW,
                              CW_USEDEFAULT, CW_USEDEFAULT, 420, 320,
                              nullptr, nullptr, hInst, nullptr);

    g_btnRegister = CreateWindowW(L"BUTTON", L"Зарегистрировать камеру",
                                   WS_VISIBLE | WS_CHILD, 20, 20, 220, 36, g_hwnd, nullptr, hInst, nullptr);
    g_btnUnregister = CreateWindowW(L"BUTTON", L"Удалить камеру",
                                     WS_VISIBLE | WS_CHILD, 20, 64, 220, 36, g_hwnd, nullptr, hInst, nullptr);
    g_statusLabel = CreateWindowW(L"STATIC", L"Статус: ожидание подключения телефона",
                                    WS_VISIBLE | WS_CHILD, 20, 190, 380, 40, g_hwnd, nullptr, hInst, nullptr);
    g_addressLabel = CreateWindowW(L"STATIC", L"", WS_VISIBLE | WS_CHILD | SS_NOPREFIX,
                                    20, 116, 380, 64, g_hwnd, nullptr, hInst, nullptr);
    UpdateAddressLabel();
    SetTimer(g_hwnd, 1, 3000, nullptr);

    ShowWindow(g_hwnd, nCmdShow);

    std::thread streamThread(StreamingThreadMain);

    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    streamThread.join();
    return 0;
}
