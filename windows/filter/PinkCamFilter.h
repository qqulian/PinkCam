#pragma once
// Классический DirectShow source filter поверх Microsoft BaseClasses
// (strmbase) — тот же механизм, на котором исторически строятся все
// виртуальные веб-камеры для DirectShow-приложений (Zoom, старые версии
// Teams/Discord, OBS как источник). BaseClasses подтягиваются CMake'ом
// автоматически из Microsoft/Windows-classic-samples при конфигурации
// (см. windows/CMakeLists.txt) — это исходники для сборки, а не рантайм-
// зависимость после установки, так что требование "без лишних внешних
// рантаймов" соблюдено.
#include <streams.h>
#include "../core/SharedState.h"

// {7B3F7B9E-7A33-4D1E-9E7B-ABCDEF123456}
DEFINE_GUID(CLSID_PinkCamFilter,
    0x7b3f7b9e, 0x7a33, 0x4d1e, 0x9e, 0x7b, 0xab, 0xcd, 0xef, 0x12, 0x34, 0x56);

// IAMStreamConfig и IKsPropertySet обязательны: по ним программы узнают, что это
// выход видеозахвата и какие форматы он отдаёт. Без них камера есть в списке
// устройств, но не открывается.
class CPinkCamStream : public CSourceStream, public IAMStreamConfig, public IKsPropertySet {
public:
    CPinkCamStream(HRESULT* phr, class CPinkCamFilter* pFilter);
    ~CPinkCamStream();

    DECLARE_IUNKNOWN
    STDMETHODIMP NonDelegatingQueryInterface(REFIID riid, void** ppv) override;

    HRESULT FillBuffer(IMediaSample* pSample) override;
    HRESULT GetMediaType(CMediaType* pMediaType) override;
    HRESULT DecideBufferSize(IMemAllocator* pAlloc, ALLOCATOR_PROPERTIES* pProps) override;
    HRESULT CheckMediaType(const CMediaType* pMediaType) override;
    HRESULT OnThreadCreate() override;

    // IAMStreamConfig
    STDMETHODIMP SetFormat(AM_MEDIA_TYPE* pmt) override;
    STDMETHODIMP GetFormat(AM_MEDIA_TYPE** ppmt) override;
    STDMETHODIMP GetNumberOfCapabilities(int* piCount, int* piSize) override;
    STDMETHODIMP GetStreamCaps(int iIndex, AM_MEDIA_TYPE** ppmt, BYTE* pSCC) override;

    // IKsPropertySet
    STDMETHODIMP Set(REFGUID propSet, DWORD id, LPVOID instance, DWORD instanceSize, LPVOID data, DWORD dataSize) override;
    STDMETHODIMP Get(REFGUID propSet, DWORD id, LPVOID instance, DWORD instanceSize, LPVOID data, DWORD dataSize, DWORD* returned) override;
    STDMETHODIMP QuerySupported(REFGUID propSet, DWORD id, DWORD* support) override;

private:
    pinkcam::SharedStateHandle shared_;
    DWORD lastOpenAttempt_ = 0;
    uint32_t lastFrameCounter_ = 0;
    LONGLONG frameNumber_ = 0;
    REFERENCE_TIME frameLength_ = UNITS / 30; // 30 fps по умолчанию, см. SharedState.width/height
};

class CPinkCamFilter : public CSource {
public:
    static CUnknown* WINAPI CreateInstance(LPUNKNOWN lpunk, HRESULT* phr);

private:
    CPinkCamFilter(LPUNKNOWN lpunk, HRESULT* phr);
};

// Регистрация/удаление вызываются напрямую из PinkCam.exe через
// LoadLibrary+GetProcAddress на DllRegisterServer/DllUnregisterServer —
// никаких regsvr32.exe и .bat не требуется, см. windows/gui/App.cpp.
STDAPI DllRegisterServer();
STDAPI DllUnregisterServer();
