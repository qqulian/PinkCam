#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "SharedState.h"
#include "ControlState.h"

namespace pinkcam {

/**
 * Берёт декодированный RGB24-кадр + опциональную alpha-маску, применяет
 * блюр (по режиму), цветокоррекцию и виньетку, пишет результат в неактивный
 * буфер SharedState и атомарно свопает readyIndex.
 */
class Compositor {
public:
    explicit Compositor(SharedState* shared) : shared_(shared) {}

    void Composite(const std::vector<uint8_t>& rgb24,
                    const std::vector<uint8_t>& mask, // пусто если маски нет
                    uint32_t width, uint32_t height,
                    const ControlState& ctrl);

    /** Переводит виртуальную камеру в заглушку (idle) — см. docs/ARCHITECTURE.md */
    void SetIdle();

private:
    void ApplyColorCorrection(std::vector<uint8_t>& rgb, const ControlState& ctrl);
    void ApplyBlur(std::vector<uint8_t>& rgb, const std::vector<uint8_t>& mask,
                    uint32_t width, uint32_t height, const std::string& mode);
    void ApplyVignette(std::vector<uint8_t>& rgb, uint32_t width, uint32_t height, float amount);
    void WriteIdlePlaceholder(uint32_t width, uint32_t height);

    SharedState* shared_;
};

} // namespace pinkcam
