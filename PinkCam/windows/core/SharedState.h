#pragma once
#include <cstdint>
#include <windows.h>

// Общий мост между PinkCam.exe (GUI + сеть + декодирование + композитинг)
// и PinkCamFilter.dll (DirectShow source filter, который видят внешние
// приложения). Двойная буферизация кадра — фильтр читает индекс readyIndex
// без блокировок; запись атомарно свопает индекс только когда кадр готов
// целиком, так что фильтр никогда не отдаёт "разорванный" кадр.

namespace pinkcam {

constexpr wchar_t kSharedMemoryName[] = L"Local\\PinkCam_SharedState";
constexpr int kMaxWidth = 1920;
constexpr int kMaxHeight = 1080;
constexpr size_t kFrameBufferSize = static_cast<size_t>(kMaxWidth) * kMaxHeight * 3; // RGB24

enum class StreamState : uint32_t { Idle = 0, Streaming = 1 };

struct ColorCorrection {
    float brightness = 0.f;
    float contrast = 0.f;
    float saturation = 0.f;
    float temperature = 0.f;
    float vignette = 0.f;
};

#pragma pack(push, 1)
struct SharedState {
    volatile uint32_t state;         // StreamState
    volatile uint32_t readyIndex;    // 0 или 1 — какой из двух буферов сейчас валиден
    volatile uint32_t width;
    volatile uint32_t height;
    volatile uint32_t frameCounter;  // растёт на каждый готовый кадр, фильтр ждёт изменения
    ColorCorrection appliedColor;    // для отображения в GUI "что реально применено"
    uint8_t frameBuffer[2][kFrameBufferSize];
};
#pragma pack(pop)

/** RAII-обёртка над файлом отображения в памяти, общая для exe и dll. */
class SharedStateHandle {
public:
    bool Open(bool createIfMissing) {
        if (createIfMissing) {
            mapping_ = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                           sizeof(SharedState), kSharedMemoryName);
        } else {
            mapping_ = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, kSharedMemoryName);
        }
        if (!mapping_) return false;
        view_ = static_cast<SharedState*>(MapViewOfFile(mapping_, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedState)));
        return view_ != nullptr;
    }

    SharedState* Get() const { return view_; }

    ~SharedStateHandle() {
        if (view_) UnmapViewOfFile(view_);
        if (mapping_) CloseHandle(mapping_);
    }

private:
    HANDLE mapping_ = nullptr;
    SharedState* view_ = nullptr;
};

} // namespace pinkcam
