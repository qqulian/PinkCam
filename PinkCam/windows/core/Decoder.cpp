#include "Decoder.h"
#include <mfreadwrite.h>
#include <codecapi.h>

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mf.lib")
#pragma comment(lib, "mfuuid.lib")

namespace pinkcam {

bool Decoder::Initialize(uint32_t width, uint32_t height) {
    width_ = width;
    height_ = height;
    MFStartup(MF_VERSION);

    // Поиск системного аппаратного H.264-декодера через MFTEnumEx
    // (CLSID_CMSH264DecoderMFT входит в состав Windows с Vista+, отдельная
    // установка не нужна — это и есть "без внешних рантаймов").
    IMFActivate** activates = nullptr;
    UINT32 count = 0;
    MFT_REGISTER_TYPE_INFO inType{MFMediaType_Video, MFVideoFormat_H264};
    HRESULT hr = MFTEnumEx(MFT_CATEGORY_VIDEO_DECODER,
                            MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_HARDWARE,
                            &inType, nullptr, &activates, &count);
    if (FAILED(hr) || count == 0) return false;

    hr = activates[0]->ActivateObject(IID_PPV_ARGS(&decoderTransform_));
    for (UINT32 i = 0; i < count; i++) activates[i]->Release();
    CoTaskMemFree(activates);
    if (FAILED(hr)) return false;

    IMFMediaType* inputType = nullptr;
    MFCreateMediaType(&inputType);
    inputType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    inputType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    MFSetAttributeSize(inputType, MF_MT_FRAME_SIZE, width_, height_);
    decoderTransform_->SetInputType(0, inputType, 0);
    inputType->Release();

    IMFMediaType* outputType = nullptr;
    MFCreateMediaType(&outputType);
    outputType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    outputType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    MFSetAttributeSize(outputType, MF_MT_FRAME_SIZE, width_, height_);
    decoderTransform_->SetOutputType(0, outputType, 0);
    outputType->Release();

    decoderTransform_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
    return true;
}

bool Decoder::DecodeNal(const std::vector<uint8_t>& nal, bool keyframe, std::vector<uint8_t>& outRgb24) {
    if (!decoderTransform_) return false;

    IMFMediaBuffer* buffer = nullptr;
    MFCreateMemoryBuffer(static_cast<DWORD>(nal.size()), &buffer);
    BYTE* ptr = nullptr;
    buffer->Lock(&ptr, nullptr, nullptr);
    memcpy(ptr, nal.data(), nal.size());
    buffer->Unlock();
    buffer->SetCurrentLength(static_cast<DWORD>(nal.size()));

    IMFSample* sample = nullptr;
    MFCreateSample(&sample);
    sample->AddBuffer(buffer);
    buffer->Release();

    HRESULT hr = decoderTransform_->ProcessInput(0, sample, 0);
    sample->Release();
    if (FAILED(hr)) return false;

    MFT_OUTPUT_DATA_BUFFER outBuf{};
    DWORD status = 0;
    IMFSample* outSample = nullptr;
    MFCreateSample(&outSample);
    IMFMediaBuffer* outMediaBuf = nullptr;
    // Размер RGB32: width*height*4 — переводится в RGB24 при копировании ниже,
    // чтобы совпадать с форматом SharedState::frameBuffer.
    MFCreateMemoryBuffer(width_ * height_ * 4, &outMediaBuf);
    outSample->AddBuffer(outMediaBuf);
    outBuf.pSample = outSample;

    hr = decoderTransform_->ProcessOutput(0, 1, &outBuf, &status);
    outMediaBuf->Release();
    if (FAILED(hr)) { outSample->Release(); return false; }

    BYTE* rgb32 = nullptr;
    DWORD len = 0;
    IMFMediaBuffer* resultBuf = nullptr;
    outSample->GetBufferByIndex(0, &resultBuf);
    resultBuf->Lock(&rgb32, nullptr, &len);

    outRgb24.resize(static_cast<size_t>(width_) * height_ * 3);
    for (size_t i = 0, px = 0; px < static_cast<size_t>(width_) * height_; px++, i += 4) {
        outRgb24[px * 3 + 0] = rgb32[i + 0];
        outRgb24[px * 3 + 1] = rgb32[i + 1];
        outRgb24[px * 3 + 2] = rgb32[i + 2];
    }
    resultBuf->Unlock();
    resultBuf->Release();
    outSample->Release();
    return true;
}

void Decoder::Shutdown() {
    if (decoderTransform_) { decoderTransform_->Release(); decoderTransform_ = nullptr; }
    MFShutdown();
}

} // namespace pinkcam
