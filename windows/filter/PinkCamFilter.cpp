#include <streams.h>
#include <initguid.h> // до PinkCamFilter.h: здесь определяется CLSID_PinkCamFilter
#include "PinkCamFilter.h"

// ------------------------------------------------------------------
// CPinkCamStream
// ------------------------------------------------------------------

CPinkCamStream::CPinkCamStream(HRESULT* phr, CPinkCamFilter* pFilter)
    : CSourceStream(NAME("PinkCamStream"), phr, pFilter, L"Out") {
    // Открываем существующую shared memory (не создаём — её хозяин PinkCam.exe;
    // если exe ещё не запущен, фильтр просто отдаёт серый кадр по умолчанию,
    // пока приложение не поднимется и не создаст SharedState).
    shared_.Open(/*createIfMissing=*/false);
}

CPinkCamStream::~CPinkCamStream() {}

HRESULT CPinkCamStream::OnThreadCreate() {
    frameNumber_ = 0;
    if (!shared_.Get()) shared_.Open(false); // повторная попытка, если exe стартовал позже
    return S_OK;
}

HRESULT CPinkCamStream::GetMediaType(CMediaType* pMediaType) {
    CheckPointer(pMediaType, E_POINTER);

    VIDEOINFOHEADER* vih = reinterpret_cast<VIDEOINFOHEADER*>(
        pMediaType->AllocFormatBuffer(sizeof(VIDEOINFOHEADER)));
    if (!vih) return E_OUTOFMEMORY;
    ZeroMemory(vih, sizeof(VIDEOINFOHEADER));

    int w = 1280, h = 720;
    if (auto* s = shared_.Get(); s && s->width && s->height) { w = s->width; h = s->height; }

    vih->AvgTimePerFrame = frameLength_;
    vih->bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    vih->bmiHeader.biWidth = w;
    vih->bmiHeader.biHeight = h; // положительная высота — bottom-up, стандартно для RGB24
    vih->bmiHeader.biPlanes = 1;
    vih->bmiHeader.biBitCount = 24;
    vih->bmiHeader.biCompression = BI_RGB;
    vih->bmiHeader.biSizeImage = w * h * 3;

    pMediaType->SetType(&MEDIATYPE_Video);
    pMediaType->SetSubtype(&MEDIASUBTYPE_RGB24);
    pMediaType->SetFormatType(&FORMAT_VideoInfo);
    pMediaType->SetTemporalCompression(FALSE);
    pMediaType->SetSampleSize(vih->bmiHeader.biSizeImage);
    return S_OK;
}

HRESULT CPinkCamStream::DecideBufferSize(IMemAllocator* pAlloc, ALLOCATOR_PROPERTIES* pProps) {
    CheckPointer(pAlloc, E_POINTER);
    CheckPointer(pProps, E_POINTER);

    VIDEOINFOHEADER* vih = reinterpret_cast<VIDEOINFOHEADER*>(m_mt.Format());
    pProps->cBuffers = 2;
    pProps->cbBuffer = vih->bmiHeader.biSizeImage;

    ALLOCATOR_PROPERTIES actual;
    HRESULT hr = pAlloc->SetProperties(pProps, &actual);
    if (FAILED(hr)) return hr;
    return (actual.cbBuffer < pProps->cbBuffer) ? E_FAIL : S_OK;
}

HRESULT CPinkCamStream::FillBuffer(IMediaSample* pSample) {
    BYTE* dst = nullptr;
    pSample->GetPointer(&dst);
    long size = pSample->GetSize();

    auto* s = shared_.Get();
    if (!s) {
        // Shared memory ещё недоступна — серая заглушка вместо мусора в буфере.
        memset(dst, 128, size);
    } else {
        // Ждём, пока появится новый кадр (frameCounter изменится), не чаще
        // кадровой частоты — компоситор на стороне exe сам решает, с какой
        // частотой пишет новые кадры.
        uint32_t waitStart = GetTickCount();
        while (s->frameCounter == lastFrameCounter_ && GetTickCount() - waitStart < 33) {
            Sleep(1);
        }
        lastFrameCounter_ = s->frameCounter;
        uint32_t idx = s->readyIndex;
        const auto& bmi = reinterpret_cast<VIDEOINFOHEADER*>(m_mt.Format())->bmiHeader;
        const size_t rowBytes = static_cast<size_t>(s->width) * 3;
        if (s->width != static_cast<uint32_t>(bmi.biWidth) || s->height != static_cast<uint32_t>(bmi.biHeight) ||
            rowBytes * s->height > static_cast<size_t>(size)) {
            memset(dst, 128, size); // размер кадра не совпал с согласованным форматом
        } else {
            // В SharedState порядок R,G,B и строки сверху вниз, а RGB24 в
            // DirectShow — это B,G,R и строки снизу вверх.
            for (uint32_t y = 0; y < s->height; y++) {
                const uint8_t* src = s->frameBuffer[idx] + rowBytes * (s->height - 1 - y);
                BYTE* out = dst + rowBytes * y;
                for (size_t i = 0; i < rowBytes; i += 3) {
                    out[i] = src[i + 2];
                    out[i + 1] = src[i + 1];
                    out[i + 2] = src[i];
                }
            }
        }
    }

    REFERENCE_TIME start = frameNumber_ * frameLength_;
    REFERENCE_TIME stop = start + frameLength_;
    pSample->SetTime(&start, &stop);
    pSample->SetSyncPoint(TRUE);
    frameNumber_++;
    return S_OK;
}

// ------------------------------------------------------------------
// CPinkCamFilter
// ------------------------------------------------------------------

CPinkCamFilter::CPinkCamFilter(LPUNKNOWN lpunk, HRESULT* phr)
    : CSource(NAME("PinkCam"), lpunk, CLSID_PinkCamFilter) {
    CAutoLock cAutoLock(&m_cStateLock);
    new CPinkCamStream(phr, this);
}

CUnknown* WINAPI CPinkCamFilter::CreateInstance(LPUNKNOWN lpunk, HRESULT* phr) {
    auto* pNewFilter = new CPinkCamFilter(lpunk, phr);
    if (!pNewFilter) *phr = E_OUTOFMEMORY;
    return pNewFilter;
}

// ------------------------------------------------------------------
// Регистрация COM / категория видео-захвата (Video Capture Sources)
// ------------------------------------------------------------------

CFactoryTemplate g_Templates[1] = {
    {L"PinkCam", &CLSID_PinkCamFilter, CPinkCamFilter::CreateInstance, nullptr, nullptr},
};
int g_cTemplates = 1;

STDAPI DllRegisterServer() {
    HRESULT hr = AMovieDllRegisterServer2(TRUE);
    if (FAILED(hr)) return hr;

    // Регистрация в категории CLSID_VideoInputDeviceCategory — именно за счёт
    // этого «PinkCam» появляется в списке веб-камер у Zoom/Teams/Discord/OBS.
    ICreateDevEnum* devEnum = nullptr;
    hr = CoCreateInstance(CLSID_SystemDeviceEnum, nullptr, CLSCTX_INPROC_SERVER,
                           IID_ICreateDevEnum, reinterpret_cast<void**>(&devEnum));
    if (SUCCEEDED(hr)) {
        IMoniker* moniker = nullptr;
        IParseDisplayName* parser = nullptr;
        // Создание дружественного имени устройства через IFilterMapper2 — путь,
        // используемый большинством виртуальных камер для DirectShow.
        IFilterMapper2* mapper = nullptr;
        hr = CoCreateInstance(CLSID_FilterMapper2, nullptr, CLSCTX_INPROC_SERVER,
                               IID_IFilterMapper2, reinterpret_cast<void**>(&mapper));
        if (SUCCEEDED(hr)) {
            REGFILTER2 rf2{};
            rf2.dwVersion = 1;
            rf2.dwMerit = MERIT_DO_NOT_USE + 1;
            rf2.cPins = 0;
            rf2.rgPins = nullptr;
            mapper->RegisterFilter(CLSID_PinkCamFilter, L"PinkCam", nullptr,
                                    &CLSID_VideoInputDeviceCategory, nullptr, &rf2);
            mapper->Release();
        }
        devEnum->Release();
    }
    return S_OK;
}

STDAPI DllUnregisterServer() {
    IFilterMapper2* mapper = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FilterMapper2, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_IFilterMapper2, reinterpret_cast<void**>(&mapper));
    if (SUCCEEDED(hr)) {
        mapper->UnregisterFilter(&CLSID_VideoInputDeviceCategory, nullptr, CLSID_PinkCamFilter);
        mapper->Release();
    }
    return AMovieDllRegisterServer2(FALSE);
}
