#include "ControlState.h"
#include <cstdlib>
#include <cstring>

namespace pinkcam {

namespace {
// Минимальный извлекатель значения по ключу из плоского JSON-объекта без
// вложенных массивов/объектов (focusPoint — единственное вложение, разбирается
// отдельно вызовом с префиксом "focusPoint").
std::string ExtractRaw(const std::string& json, const std::string& key) {
    std::string pattern = "\"" + key + "\"";
    size_t pos = json.find(pattern);
    if (pos == std::string::npos) return "";
    pos = json.find(':', pos);
    if (pos == std::string::npos) return "";
    pos++;
    while (pos < json.size() && (json[pos] == ' ')) pos++;
    size_t end = pos;
    if (json[pos] == '"') {
        end = json.find('"', pos + 1);
        return json.substr(pos + 1, end - pos - 1);
    }
    if (json[pos] == '{') {
        int depth = 0;
        do {
            if (json[end] == '{') depth++;
            if (json[end] == '}') depth--;
            end++;
        } while (depth > 0 && end < json.size());
        return json.substr(pos, end - pos);
    }
    while (end < json.size() && json[end] != ',' && json[end] != '}') end++;
    return json.substr(pos, end - pos);
}
}

ControlState ParseControlJson(const std::string& json) {
    ControlState s;
    s.seq = strtoull(ExtractRaw(json, "seq").c_str(), nullptr, 10);
    s.active = ExtractRaw(json, "active") == "true";
    if (auto v = ExtractRaw(json, "blurMode"); !v.empty()) s.blurMode = v;
    if (auto v = ExtractRaw(json, "zoom"); !v.empty()) s.zoom = strtof(v.c_str(), nullptr);
    if (auto v = ExtractRaw(json, "panX"); !v.empty()) s.panX = strtof(v.c_str(), nullptr);
    if (auto v = ExtractRaw(json, "panY"); !v.empty()) s.panY = strtof(v.c_str(), nullptr);
    if (auto v = ExtractRaw(json, "focusMode"); !v.empty()) s.focusMode = v;
    if (auto fp = ExtractRaw(json, "focusPoint"); !fp.empty()) {
        if (auto x = ExtractRaw(fp, "x"); !x.empty()) s.focusX = strtof(x.c_str(), nullptr);
        if (auto y = ExtractRaw(fp, "y"); !y.empty()) s.focusY = strtof(y.c_str(), nullptr);
    }
    if (auto v = ExtractRaw(json, "brightness"); !v.empty()) s.brightness = strtof(v.c_str(), nullptr);
    if (auto v = ExtractRaw(json, "contrast"); !v.empty()) s.contrast = strtof(v.c_str(), nullptr);
    if (auto v = ExtractRaw(json, "saturation"); !v.empty()) s.saturation = strtof(v.c_str(), nullptr);
    if (auto v = ExtractRaw(json, "temperature"); !v.empty()) s.temperature = strtof(v.c_str(), nullptr);
    if (auto v = ExtractRaw(json, "vignette"); !v.empty()) s.vignette = strtof(v.c_str(), nullptr);
    s.requestKeyframe = ExtractRaw(json, "requestKeyframe") == "true";
    return s;
}

} // namespace pinkcam
