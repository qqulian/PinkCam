#pragma once
#include <cstdint>
#include <string>

namespace pinkcam {

// Зеркало ControlState.kt — см. docs/PROTOCOL.md. Разбор JSON выполняется
// простым ручным парсером в ControlState.cpp (без добавления тяжёлой
// JSON-библиотеки как внешней зависимости сборки, ради "без лишних
// внешних рантаймов" из ТЗ) — формат фиксированный и небольшой.
struct ControlState {
    uint64_t seq = 0;
    bool active = false;
    std::string blurMode = "off";
    float zoom = 1.0f;
    float panX = 0.f, panY = 0.f;
    std::string focusMode = "auto";
    float focusX = 0.5f, focusY = 0.5f;
    float brightness = 0.f, contrast = 0.f, saturation = 0.f, temperature = 0.f, vignette = 0.f;
    bool requestKeyframe = false;
};

ControlState ParseControlJson(const std::string& json);

} // namespace pinkcam
