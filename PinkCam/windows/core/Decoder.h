#pragma once
#include <cstdint>
#include <vector>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>

namespace pinkcam {

/**
 * Обёртка над аппаратным H.264-декодером Media Foundation (встроен в
 * Windows, внешний рантайм не требуется). На вход — Annex-B NAL-пакеты от
 * NetworkReceiver, на выход — кадр в формате NV12/RGB32 для Compositor.
 */
class Decoder {
public:
    bool Initialize(uint32_t width, uint32_t height);
    void Shutdown();

    /** Возвращает true и заполняет outRgb24, если готов полный декодированный кадр */
    bool DecodeNal(const std::vector<uint8_t>& nal, bool keyframe, std::vector<uint8_t>& outRgb24);

private:
    IMFTransform* decoderTransform_ = nullptr;
    uint32_t width_ = 0, height_ = 0;
    bool haveSps_ = false, havePps_ = false;
};

} // namespace pinkcam
