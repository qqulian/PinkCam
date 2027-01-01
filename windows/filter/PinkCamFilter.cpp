#include <streams.h>
#include <initguid.h> // до PinkCamFilter.h: здесь определяется CLSID_PinkCamFilter
#include "PinkCamFilter.h"

// PinkCam.exe всегда пишет кадры этого размера (см. StreamingThreadMain).
static constexpr int kOutputWidth = 1280;
static constexpr int kOutputHeight = 720;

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

    const int w = kOutputWidth, h = kOutputHeight;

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

// Сравниваем только то, что влияет на кадр: программы вправе поменять,
// например, частоту кадров или не заполнить biSizeImage.
HRESULT CPinkCamStream::CheckMediaType(const CMediaType* pMediaType) {
    CheckPointer(pMediaType, E_POINTER);
    if (*pMediaType->Type() != MEDIATYPE_Video || *pMediaType->Subtype() != MEDIASUBTYPE_RGB24 ||
        *pMediaType->FormatType() != FORMAT_VideoInfo || !pMediaType->Format() ||
        pMediaType->FormatLength() < sizeof(VIDEOINFOHEADER)) return VFW_E_TYPE_NOT_ACCEPTED;
    const auto& bmi = reinterpret_cast<const VIDEOINFOHEADER*>(pMediaType->Format())->bmiHeader;
    return bmi.biWidth == kOutputWidth && bmi.biHeight == kOutputHeight && bmi.biBitCount == 24
        ? S_OK : VFW_E_TYPE_NOT_ACCEPTED;
}

STDMETHODIMP CPinkCamStream::NonDelegatingQueryInterface(REFIID riid, void** ppv) {
    CheckPointer(ppv, E_POINTER);
    if (riid == IID_IAMStreamConfig) return GetInterface(static_cast<IAMStreamConfig*>(this), ppv);
    if (riid == IID_IKsPropertySet) return GetInterface(static_cast<IKsPropertySet*>(this), ppv);
    return CSourceStream::NonDelegatingQueryInterface(riid, ppv);
}

STDMETHODIMP CPinkCamStream::SetFormat(AM_MEDIA_TYPE* pmt) {
    if (!pmt) return S_OK; // сброс к формату по умолчанию, он у нас один
    CMediaType requested(*pmt);
    return CheckMediaType(&requested);
}

STDMETHODIMP CPinkCamStream::GetFormat(AM_MEDIA_TYPE** ppmt) {
    CheckPointer(ppmt, E_POINTER);
    CMediaType type;
    HRESULT hr = GetMediaType(&type);
    if (FAILED(hr)) return hr;
    *ppmt = CreateMediaType(&type);
    return *ppmt ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP CPinkCamStream::GetNumberOfCapabilities(int* piCount, int* piSize) {
    CheckPointer(piCount, E_POINTER);
    CheckPointer(piSize, E_POINTER);
    *piCount = 1;
    *piSize = sizeof(VIDEO_STREAM_CONFIG_CAPS);
    return S_OK;
}

STDMETHODIMP CPinkCamStream::GetStreamCaps(int iIndex, AM_MEDIA_TYPE** ppmt, BYTE* pSCC) {
    CheckPointer(pSCC, E_POINTER);
    if (iIndex < 0) return E_INVALIDARG;
    if (iIndex > 0) return S_FALSE;
    HRESULT hr = GetFormat(ppmt);
    if (FAILED(hr)) return hr;

    const SIZE size{kOutputWidth, kOutputHeight};
    auto* caps = reinterpret_cast<VIDEO_STREAM_CONFIG_CAPS*>(pSCC);
    ZeroMemory(caps, sizeof(*caps));
    caps->guid = FORMAT_VideoInfo;
    caps->InputSize = caps->MinCroppingSize = caps->MaxCroppingSize = size;
    caps->MinOutputSize = caps->MaxOutputSize = size;
    caps->CropGranularityX = caps->CropGranularityY = 1;
    caps->MinFrameInterval = caps->MaxFrameInterval = frameLength_;
    caps->MinBitsPerSecond = caps->MaxBitsPerSecond = kOutputWidth * kOutputHeight * 24 * 30;
    return S_OK;
}

STDMETHODIMP CPinkCamStream::Set(REFGUID, DWORD, LPVOID, DWORD, LPVOID, DWORD) { return E_NOTIMPL; }

STDMETHODIMP CPinkCamStream::Get(REFGUID propSet, DWORD id, LPVOID, DWORD, LPVOID data, DWORD dataSize, DWORD* returned) {
    if (propSet != AMPROPSETID_Pin) return E_PROP_SET_UNSUPPORTED;
    if (id != AMPROPERTY_PIN_CATEGORY) return E_PROP_ID_UNSUPPORTED;
    if (!data && !returned) return E_POINTER;
    if (returned) *returned = sizeof(GUID);
    if (!data) return S_OK; // спрашивают только размер
    if (dataSize < sizeof(GUID)) return E_UNEXPECTED;
    *static_cast<GUID*>(data) = PIN_CATEGORY_CAPTURE;
    return S_OK;
}

STDMETHODIMP CPinkCamStream::QuerySupported(REFGUID propSet, DWORD id, DWORD* support) {
    if (propSet != AMPROPSETID_Pin) return E_PROP_SET_UNSUPPORTED;
    if (id != AMPROPERTY_PIN_CATEGORY) return E_PROP_ID_UNSUPPORTED;
    if (support) *support = KSPROPERTY_SUPPORT_GET;
    return S_OK;
}

HRESULT CPinkCamStream::DecideBufferSize(IMemAllocator* pAlloc, ALLOCATOR_PROPERTIES* pProps) {
    CheckPointer(pAlloc, E_POINTER);
    CheckPointer(pProps, E_POINTER);

    pProps->cBuffers = 2;
    pProps->cbBuffer = kOutputWidth * kOutputHeight * 3;

    ALLOCATOR_PROPERTIES actual;
    HRESULT hr = pAlloc->SetProperties(pProps, &actual);
    if (FAILED(hr)) return hr;
    return (actual.cbBuffer < pProps->cbBuffer) ? E_FAIL : S_OK;
}

HRESULT CPinkCamStream::FillBuffer(IMediaSample* pSample) {
    BYTE* dst = nullptr;
    pSample->GetPointer(&dst);
    long size = pSample->GetSize();

    // PinkCam.exe могли запустить уже после программы, открывшей камеру.
    if (!shared_.Get() && GetTickCount() - lastOpenAttempt_ > 1000) {
        lastOpenAttempt_ = GetTickCount();
        shared_.Open(false);
    }
    auto* s = shared_.Get();
    if (!s) {
        // Shared memory ещё недоступна — серая заглушка вместо мусора в буфере.
        memset(dst, 128, size);
        Sleep(33);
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
        const size_t rowBytes = static_cast<size_t>(kOutputWidth) * 3;
        if (s->width != kOutputWidth || s->height != kOutputHeight || rowBytes * kOutputHeight > static_cast<size_t>(size)) {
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
            hr = mapper->RegisterFilter(CLSID_PinkCamFilter, L"PinkCam", nullptr,
                                    &CLSID_VideoInputDeviceCategory, nullptr, &rf2);
            mapper->Release();
        }
        devEnum->Release();
    }
    return hr; // иначе GUI сообщит об успехе, даже если камера не появилась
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
