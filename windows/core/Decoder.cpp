#include "Decoder.h"
#include <algorithm>
#include <cstring>
#include <mferror.h>

namespace pinkcam {

namespace {
constexpr LONGLONG kFrameDuration = 10'000'000 / 30; // в единицах по 100 нс

uint8_t Clamp8(int v) { return static_cast<uint8_t>(std::clamp(v, 0, 255)); }
}

bool Decoder::Initialize(uint32_t width, uint32_t height) {
    Shutdown();
    width_ = width;
    height_ = height;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED); // поток приёма видео, живёт до конца работы
    if (FAILED(MFStartup(MF_VERSION))) return false;
    mfStarted_ = true;

    // Только синхронные MFT: аппаратные асинхронны и требуют другой схемы вызовов.
    IMFActivate** activates = nullptr;
    UINT32 count = 0;
    MFT_REGISTER_TYPE_INFO inType{MFMediaType_Video, MFVideoFormat_H264};
    HRESULT hr = MFTEnumEx(MFT_CATEGORY_VIDEO_DECODER, MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_SORTANDFILTER,
                            &inType, nullptr, &activates, &count);
    if (FAILED(hr)) return false;
    hr = count ? activates[0]->ActivateObject(IID_PPV_ARGS(&decoderTransform_)) : E_FAIL;
    for (UINT32 i = 0; i < count; i++) activates[i]->Release();
    CoTaskMemFree(activates);
    if (FAILED(hr)) return false;

    // Без этого декодер копит несколько кадров, прежде чем отдать первый.
    IMFAttributes* attributes = nullptr;
    if (SUCCEEDED(decoderTransform_->GetAttributes(&attributes))) {
        attributes->SetUINT32(MF_LOW_LATENCY, TRUE);
        attributes->Release();
    }

    IMFMediaType* inputType = nullptr;
    if (FAILED(MFCreateMediaType(&inputType))) return false;
    inputType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    inputType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    MFSetAttributeSize(inputType, MF_MT_FRAME_SIZE, width_, height_);
    hr = decoderTransform_->SetInputType(0, inputType, 0);
    inputType->Release();
    if (FAILED(hr) || !SelectNv12Output()) {
        decoderTransform_->Release();
        decoderTransform_ = nullptr;
        return false;
    }

    decoderTransform_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
    return true;
}

// RGB декодер H.264 из Windows не выдаёт, поэтому берём NV12 и переводим сами.
bool Decoder::SelectNv12Output() {
    IMFMediaType* type = nullptr;
    for (DWORD i = 0; SUCCEEDED(decoderTransform_->GetOutputAvailableType(0, i, &type)); i++) {
        GUID subtype{};
        type->GetGUID(MF_MT_SUBTYPE, &subtype);
        if (subtype == MFVideoFormat_NV12 && SUCCEEDED(decoderTransform_->SetOutputType(0, type, 0))) {
            UINT32 w = 0, h = 0;
            MFGetAttributeSize(type, MF_MT_FRAME_SIZE, &w, &h);
            stride_ = MFGetAttributeUINT32(type, MF_MT_DEFAULT_STRIDE, w);
            codedHeight_ = h;
            type->Release();
            return true;
        }
        type->Release();
    }
    return false;
}

bool Decoder::DecodeNal(const std::vector<uint8_t>& nal, bool keyframe, std::vector<uint8_t>& outRgb24) {
    if (!decoderTransform_ || nal.empty()) return false;
    if (!haveKeyframe_ && !keyframe) return false; // до первого keyframe декодировать нечего
    haveKeyframe_ = true;

    IMFMediaBuffer* buffer = nullptr;
    if (FAILED(MFCreateMemoryBuffer(static_cast<DWORD>(nal.size()), &buffer))) return false;
    BYTE* ptr = nullptr;
    buffer->Lock(&ptr, nullptr, nullptr);
    memcpy(ptr, nal.data(), nal.size());
    buffer->Unlock();
    buffer->SetCurrentLength(static_cast<DWORD>(nal.size()));

    IMFSample* sample = nullptr;
    if (FAILED(MFCreateSample(&sample))) { buffer->Release(); return false; }
    sample->AddBuffer(buffer);
    buffer->Release();
    sample->SetSampleTime(nextSampleTime_);
    sample->SetSampleDuration(kFrameDuration);
    nextSampleTime_ += kFrameDuration;

    bool gotFrame = false;
    HRESULT hr = decoderTransform_->ProcessInput(0, sample, 0);
    if (hr == MF_E_NOTACCEPTING) { // сначала надо забрать готовые кадры
        while (ReadFrame(outRgb24)) gotFrame = true;
        decoderTransform_->ProcessInput(0, sample, 0);
    }
    sample->Release();
    while (ReadFrame(outRgb24)) gotFrame = true; // нужен только самый свежий кадр
    return gotFrame;
}

bool Decoder::ReadFrame(std::vector<uint8_t>& outRgb24) {
    for (int attempt = 0; attempt < 3; attempt++) {
        MFT_OUTPUT_STREAM_INFO info{};
        decoderTransform_->GetOutputStreamInfo(0, &info);

        MFT_OUTPUT_DATA_BUFFER out{};
        if (!(info.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES)) {
            IMFMediaBuffer* buffer = nullptr;
            if (FAILED(MFCreateMemoryBuffer(info.cbSize, &buffer))) return false;
            if (FAILED(MFCreateSample(&out.pSample))) { buffer->Release(); return false; }
            out.pSample->AddBuffer(buffer);
            buffer->Release();
        }
        DWORD status = 0;
        HRESULT hr = decoderTransform_->ProcessOutput(0, 1, &out, &status);
        if (out.pEvents) out.pEvents->Release();
        bool ok = SUCCEEDED(hr) && out.pSample && ConvertNv12(out.pSample, outRgb24);
        if (out.pSample) out.pSample->Release();
        if (hr != MF_E_TRANSFORM_STREAM_CHANGE) return ok;
        // Декодер прочитал SPS и уточнил формат — подтверждаем и повторяем.
        if (!SelectNv12Output()) return false;
    }
    return false;
}

bool Decoder::ConvertNv12(IMFSample* sample, std::vector<uint8_t>& outRgb24) const {
    IMFMediaBuffer* buffer = nullptr;
    if (FAILED(sample->ConvertToContiguousBuffer(&buffer))) return false;
    BYTE* data = nullptr;
    DWORD len = 0;
    bool ok = false;
    if (SUCCEEDED(buffer->Lock(&data, nullptr, &len))) {
        ok = stride_ >= width_ && codedHeight_ >= height_ &&
             len >= static_cast<size_t>(stride_) * codedHeight_ * 3 / 2;
        if (ok) {
            outRgb24.resize(static_cast<size_t>(width_) * height_ * 3);
            uint8_t* dst = outRgb24.data();
            const BYTE* chroma = data + static_cast<size_t>(stride_) * codedHeight_;
            for (uint32_t y = 0; y < height_; y++) {
                const BYTE* lumaRow = data + static_cast<size_t>(y) * stride_;
                const BYTE* uvRow = chroma + static_cast<size_t>(y / 2) * stride_;
                for (uint32_t x = 0; x < width_; x++, dst += 3) {
                    // BT.601 full range (так кодирует Encoder.kt), коэффициенты * 65536
                    int l = (lumaRow[x] << 16) + 32768;
                    int u = uvRow[x & ~1u] - 128;
                    int v = uvRow[x | 1u] - 128;
                    dst[0] = Clamp8((l + 91881 * v) >> 16);
                    dst[1] = Clamp8((l - 22554 * u - 46802 * v) >> 16);
                    dst[2] = Clamp8((l + 116130 * u) >> 16);
                }
            }
        }
        buffer->Unlock();
    }
    buffer->Release();
    return ok;
}

void Decoder::Shutdown() {
    if (decoderTransform_) { decoderTransform_->Release(); decoderTransform_ = nullptr; }
    if (mfStarted_) { MFShutdown(); mfStarted_ = false; }
    haveKeyframe_ = false;
}

} // namespace pinkcam
