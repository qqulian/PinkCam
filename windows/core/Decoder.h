#pragma once
#include <cstdint>
#include <vector>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>

namespace pinkcam {

/**
 * Обёртка над H.264-декодером Media Foundation (встроен в Windows, внешний
 * рантайм не требуется). На вход — Annex-B пакеты от NetworkReceiver, на
 * выход — кадр RGB24 (порядок R,G,B, строки сверху вниз) для Compositor.
 */
class Decoder {
public:
    ~Decoder() { Shutdown(); }

    bool Initialize(uint32_t width, uint32_t height);
    void Shutdown();

    /** Возвращает true и заполняет outRgb24, если готов полный декодированный кадр */
    bool DecodeNal(const std::vector<uint8_t>& nal, bool keyframe, std::vector<uint8_t>& outRgb24);

private:
    bool SelectNv12Output();
    bool ReadFrame(std::vector<uint8_t>& outRgb24);
    bool ConvertNv12(IMFSample* sample, std::vector<uint8_t>& outRgb24) const;

    IMFTransform* decoderTransform_ = nullptr;
    bool mfStarted_ = false;
    bool haveKeyframe_ = false;
    uint32_t width_ = 0, height_ = 0;             // ожидаемый размер кадра
    uint32_t stride_ = 0, codedHeight_ = 0;       // раскладка NV12 на выходе декодера
    LONGLONG nextSampleTime_ = 0;
};

} // namespace pinkcam
