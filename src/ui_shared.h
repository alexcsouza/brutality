// Brutality — internal helpers shared by the app_ui*.cpp translation units.
#pragma once

#include <SDL.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "ui_kit.h"

namespace mb::uid {

using namespace ui;

constexpr float kPad = 18.0f;
constexpr float kMenuBarH = 31.0f;
constexpr float kTopH = 74.0f + kMenuBarH;
constexpr float kFootH = 34.0f;
constexpr float kGap = 16.0f;
constexpr float kLeftW = 264.0f;
constexpr float kRightW = 304.0f;

inline uint64_t nowMs() {
    return SDL_GetTicks64();
}

struct PanelScope {
    ImDrawList* dl = nullptr;
    ImVec2 p{};
    ImVec2 s{};
};

// Panels are laid out in cursor flow so they work inside scrolling child windows.
inline PanelScope beginPanel(ImVec2 size, ImU32 bg = color::Panel, ImU32 border = color::Border,
                             float rounding = 14.0f) {
    PanelScope ps;
    ps.p = ImGui::GetCursorScreenPos();
    ps.dl = ImGui::GetWindowDrawList();
    ps.s = size;
    ps.dl->AddRectFilled(ps.p, ImVec2(ps.p.x + size.x, ps.p.y + size.y), bg, rounding);
    if (border != 0) {
        ps.dl->AddRect(ImVec2(ps.p.x + 0.5f, ps.p.y + 0.5f), ImVec2(ps.p.x + size.x - 0.5f, ps.p.y + size.y - 0.5f),
                       border, rounding, 0, 1.0f);
    }
    return ps;
}

inline void endPanel(const PanelScope& ps) {
    ImGui::SetCursorScreenPos(ps.p);
    ImGui::Dummy(ps.s);
}

// Standard top-right minimize/expand affordance used by every container panel.
inline bool panelMinimizeButton(const char* id, ImVec2 pos, bool minimized) {
    ImGui::SetCursorScreenPos(pos);
    ButtonOptions opts;
    opts.variant = ButtonVariant::Secondary;
    opts.icon = minimized ? Icon::ChevronRight : Icon::ChevronDown;
    opts.iconSize = 11.0f;
    opts.tooltip = minimized ? "Expand container" : "Minimize container";
    return button(id, std::string(), ImVec2(24.0f, 24.0f), opts);
}

inline void gapY(float h) {
    ImGui::Dummy(ImVec2(1.0f, h));
}

inline bool hitBox(const char* id, ImVec2 pos, ImVec2 size) {
    ImGui::SetCursorScreenPos(pos);
    return ImGui::InvisibleButton(id, size);
}

inline void drawTiny(ImDrawList* dl, ImVec2 pos, ImU32 col, const std::string& text, ImFont* font, float size) {
    if (font == nullptr) return;
    dl->AddText(font, size, ImVec2(std::floor(pos.x), std::floor(pos.y)), col, text.c_str());
}

inline float tinyWidth(const std::string& text, ImFont* font, float size) {
    if (font == nullptr) return 0.0f;
    return font->CalcTextSizeA(size, FLT_MAX, 0.0f, text.c_str()).x;
}

inline void drawTextRight(ImDrawList* dl, float rightX, float y, ImU32 col, const std::string& text,
                          ImFont* font = nullptr) {
    ImFont* f = fontOr(font);
    const float w = measure(text, f).x;
    drawText(dl, ImVec2(rightX - w, y), col, text, f);
}

inline void drawTextCentered(ImDrawList* dl, ImVec2 center, ImU32 col, const std::string& text,
                             ImFont* font = nullptr) {
    ImFont* f = fontOr(font);
    const ImVec2 sz = measure(text, f);
    drawText(dl, ImVec2(center.x - sz.x * 0.5f, center.y - sz.y * 0.5f), col, text, f);
}

// Small rounded pill. Returns its total width.
inline float drawPill(ImDrawList* dl, ImVec2 pos, const std::string& text, ImU32 bg, ImU32 fg, ImFont* font = nullptr,
                      float h = 19.0f, float padX = 7.0f) {
    ImFont* f = font != nullptr ? font : fonts.monoSmall;
    const float fs = f->FontSize;
    const float tw = f->CalcTextSizeA(fs, FLT_MAX, 0.0f, text.c_str()).x;
    const float w = tw + padX * 2.0f;
    dl->AddRectFilled(pos, ImVec2(pos.x + w, pos.y + h), bg, h * 0.5f);
    dl->AddText(f, fs, ImVec2(pos.x + padX, pos.y + (h - fs) * 0.5f - 0.4f), fg, text.c_str());
    return w;
}

inline float pillWidth(const std::string& text, ImFont* font = nullptr, float padX = 7.0f) {
    ImFont* f = font != nullptr ? font : fonts.monoSmall;
    return f->CalcTextSizeA(f->FontSize, FLT_MAX, 0.0f, text.c_str()).x + padX * 2.0f;
}

inline std::string pad2(int value) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02d", value);
    return buf;
}

// Truncates a path from the left, keeping the tail visible.
inline std::string tailFit(const std::string& text, float maxWidth, ImFont* font = nullptr) {
    ImFont* f = fontOr(font);
    if (measure(text, f).x <= maxWidth) return text;
    size_t pos = 0;
    while (true) {
        const size_t slash = text.find('/', pos);
        if (slash == std::string::npos || slash + 1 >= text.size()) break;
        const std::string candidate = "..." + text.substr(slash);
        if (measure(candidate, f).x <= maxWidth) return candidate;
        pos = slash + 1;
    }
    return fitText(f, text, maxWidth);
}

inline std::string formatSessionTime(uint64_t ms) {
    const uint64_t minutes = ms / 60000;
    const uint64_t seconds = (ms / 1000) % 60;
    const uint64_t millis = ms % 1000;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%02llu:%02llu.%03llu", static_cast<unsigned long long>(minutes),
                  static_cast<unsigned long long>(seconds), static_cast<unsigned long long>(millis));
    return buf;
}

inline std::string formatFileTime(std::time_t t) {
    if (t == 0) return "-";
    std::tm tm{};
    localtime_r(&t, &tm);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &tm);
    return buf;
}

inline std::string formatFileSize(std::uintmax_t bytes) {
    char buf[32];
    if (bytes < 1024) return std::to_string(bytes) + " B";
    if (bytes < 1024 * 1024) {
        std::snprintf(buf, sizeof(buf), "%.1f KB", static_cast<double>(bytes) / 1024.0);
        return buf;
    }
    std::snprintf(buf, sizeof(buf), "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    return buf;
}

inline std::string hexByte(uint8_t v) {
    static const char* digits = "0123456789ABCDEF";
    std::string out;
    out.push_back(digits[(v >> 4) & 0x0F]);
    out.push_back(digits[v & 0x0F]);
    return out;
}

}  // namespace mb::uid
