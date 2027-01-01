#include "Compositor.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace pinkcam {

namespace {
uint8_t Clamp8(float v) { return static_cast<uint8_t>(std::clamp(v, 0.f, 255.f)); }

// Простой box-blur фиксированного радиуса — быстрый и достаточный для
// веб-камеры 720p в реальном времени на CPU; радиус можно увеличить за счёт
// нескольких проходов (приближение к гауссиане) без смены алгоритма.
void BoxBlur(std::vector<uint8_t>& rgb, uint32_t width, uint32_t height, int radius) {
    std::vector<uint8_t> src = rgb;
    for (uint32_t y = 0; y < height; y++) {
        for (uint32_t x = 0; x < width; x++) {
            int sum[3] = {0, 0, 0};
            int n = 0;
            for (int dy = -radius; dy <= radius; dy++) {
                int sy = static_cast<int>(y) + dy;
                if (sy < 0 || sy >= static_cast<int>(height)) continue;
                for (int dx = -radius; dx <= radius; dx++) {
                    int sx = static_cast<int>(x) + dx;
                    if (sx < 0 || sx >= static_cast<int>(width)) continue;
                    size_t idx = (static_cast<size_t>(sy) * width + sx) * 3;
                    sum[0] += src[idx]; sum[1] += src[idx + 1]; sum[2] += src[idx + 2];
                    n++;
                }
            }
            size_t idx = (static_cast<size_t>(y) * width + x) * 3;
            rgb[idx] = static_cast<uint8_t>(sum[0] / n);
            rgb[idx + 1] = static_cast<uint8_t>(sum[1] / n);
            rgb[idx + 2] = static_cast<uint8_t>(sum[2] / n);
        }
    }
}
}

void Compositor::ApplyColorCorrection(std::vector<uint8_t>& rgb, const ControlState& ctrl) {
    float brightness = ctrl.brightness * 80.f;      // -80..+80
    float contrast = 1.f + ctrl.contrast;           // 0..2
    float satFactor = 1.f + ctrl.saturation;        // 0..2
    float tempShift = ctrl.temperature * 30.f;       // к оранжевому/синему

    for (size_t i = 0; i + 2 < rgb.size(); i += 3) {
        float r = rgb[i], g = rgb[i + 1], b = rgb[i + 2];
        r += tempShift; b -= tempShift;
        r = (r - 128.f) * contrast + 128.f + brightness;
        g = (g - 128.f) * contrast + 128.f + brightness;
        b = (b - 128.f) * contrast + 128.f + brightness;

        float gray = 0.299f * r + 0.587f * g + 0.114f * b;
        r = gray + (r - gray) * satFactor;
        g = gray + (g - gray) * satFactor;
        b = gray + (b - gray) * satFactor;

        rgb[i] = Clamp8(r); rgb[i + 1] = Clamp8(g); rgb[i + 2] = Clamp8(b);
    }
}

void Compositor::ApplyBlur(std::vector<uint8_t>& rgb, const std::vector<uint8_t>& mask,
                            uint32_t width, uint32_t height, const std::string& mode) {
    if (mode == "off") return;
    if (mode == "full") { BoxBlur(rgb, width, height, 6); return; }

    // background / subject требуют маски; если она ещё не пришла (см.
    // NoOpSegmentation на Android) — деградируем до лёгкого блюра всего
    // кадра, а не делаем вид, что ничего не нужно размывать.
    if (mask.size() != static_cast<size_t>(width) * height) { BoxBlur(rgb, width, height, 3); return; }

    std::vector<uint8_t> blurred = rgb;
    BoxBlur(blurred, width, height, 8);

    bool blurBackground = (mode == "background");
    for (size_t p = 0; p < static_cast<size_t>(width) * height; p++) {
        float alpha = mask[p] / 255.f; // 1.0 = человек
        float blurWeight = blurBackground ? (1.f - alpha) : alpha;
        for (int c = 0; c < 3; c++) {
            size_t idx = p * 3 + c;
            rgb[idx] = Clamp8(rgb[idx] * (1.f - blurWeight) + blurred[idx] * blurWeight);
        }
    }
}

void Compositor::ApplyVignette(std::vector<uint8_t>& rgb, uint32_t width, uint32_t height, float amount) {
    if (amount <= 0.f) return;
    float cx = width / 2.f, cy = height / 2.f;
    float maxDist = std::sqrt(cx * cx + cy * cy);
    for (uint32_t y = 0; y < height; y++) {
        for (uint32_t x = 0; x < width; x++) {
            float dist = std::sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy)) / maxDist;
            float factor = 1.f - amount * dist * dist;
            size_t idx = (static_cast<size_t>(y) * width + x) * 3;
            rgb[idx] = Clamp8(rgb[idx] * factor);
            rgb[idx + 1] = Clamp8(rgb[idx + 1] * factor);
            rgb[idx + 2] = Clamp8(rgb[idx + 2] * factor);
        }
    }
}

void Compositor::Composite(const std::vector<uint8_t>& rgb24, const std::vector<uint8_t>& mask,
                            uint32_t width, uint32_t height, const ControlState& ctrl) {
    std::vector<uint8_t> frame = rgb24;
    ApplyBlur(frame, mask, width, height, ctrl.blurMode);
    ApplyColorCorrection(frame, ctrl);
    ApplyVignette(frame, width, height, ctrl.vignette);

    uint32_t writeIndex = 1 - shared_->readyIndex;
    memcpy(shared_->frameBuffer[writeIndex], frame.data(), frame.size());
    shared_->width = width;
    shared_->height = height;
    shared_->appliedColor = {ctrl.brightness, ctrl.contrast, ctrl.saturation, ctrl.temperature, ctrl.vignette};
    shared_->state = static_cast<uint32_t>(StreamState::Streaming);
    shared_->readyIndex = writeIndex;        // атомарный свап для читателя
    InterlockedIncrement(&shared_->frameCounter);
}

void Compositor::WriteIdlePlaceholder(uint32_t width, uint32_t height) {
    uint32_t writeIndex = 1 - shared_->readyIndex;
    uint8_t* buf = shared_->frameBuffer[writeIndex];
    // Мягкий розовый фон-заглушка (см. docs/ARCHITECTURE.md) — заливка
    // сплошным цветом RGB(246, 230, 240), не чёрный и не «последний кадр».
    for (size_t p = 0; p < static_cast<size_t>(width) * height; p++) {
        buf[p * 3 + 0] = 246; buf[p * 3 + 1] = 230; buf[p * 3 + 2] = 240;
    }
    shared_->width = width;
    shared_->height = height;
    shared_->readyIndex = writeIndex;
    InterlockedIncrement(&shared_->frameCounter);
}

void Compositor::SetIdle() {
    shared_->state = static_cast<uint32_t>(StreamState::Idle);
    WriteIdlePlaceholder(shared_->width ? shared_->width : 1280, shared_->height ? shared_->height : 720);
}

} // namespace pinkcam
