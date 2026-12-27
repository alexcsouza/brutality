#include "ui_kit.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "paths.h"

namespace ui {

Fonts fonts;

namespace {

ImFont* resolve(ImFont* f) {
    if (f != nullptr) return f;
    if (ImGui::GetCurrentContext() != nullptr) {
        ImFont* current = ImGui::GetFont();
        if (current != nullptr) return current;
    }
    return fonts.body;
}

float fontSizeOf(ImFont* f) {
    return f != nullptr ? f->FontSize : 15.0f;
}

bool isBlackKey(int pitchClass) {
    switch (pitchClass) {
        case 1:
        case 3:
        case 6:
        case 8:
        case 10:
            return true;
        default:
            return false;
    }
}

void drawArrowHead(ImDrawList* dl, ImVec2 tip, ImVec2 direction, float length, float width, ImU32 col) {
    const float len = std::sqrt(direction.x * direction.x + direction.y * direction.y);
    if (len < 0.0001f) return;
    const ImVec2 d{direction.x / len, direction.y / len};
    const ImVec2 perp{-d.y, d.x};
    const ImVec2 base{tip.x - d.x * length, tip.y - d.y * length};
    const ImVec2 a{base.x + perp.x * width, base.y + perp.y * width};
    const ImVec2 b{base.x - perp.x * width, base.y - perp.y * width};
    dl->AddTriangleFilled(tip, a, b, col);
}

std::vector<std::string> wrapLines(ImFont* font, float maxWidth, const std::string& text) {
    ImFont* f = resolve(font);
    const float fs = fontSizeOf(f);
    std::vector<std::string> lines;
    if (maxWidth < 8.0f) maxWidth = 8.0f;

    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        std::string paragraph = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        pos = (nl == std::string::npos) ? text.size() + 1 : nl + 1;

        if (paragraph.empty()) {
            lines.emplace_back("");
            continue;
        }
        std::string line;
        size_t i = 0;
        while (i < paragraph.size()) {
            while (i < paragraph.size() && paragraph[i] == ' ') ++i;
            size_t start = i;
            while (i < paragraph.size() && paragraph[i] != ' ') ++i;
            if (start == i) break;
            std::string word = paragraph.substr(start, i - start);
            std::string candidate = line.empty() ? word : line + " " + word;
            const float width = f->CalcTextSizeA(fs, FLT_MAX, 0.0f, candidate.c_str()).x;
            if (width <= maxWidth || line.empty()) {
                if (width <= maxWidth || line.empty()) {
                    // A single word wider than the line is hard-broken below.
                    if (line.empty() && f->CalcTextSizeA(fs, FLT_MAX, 0.0f, word.c_str()).x > maxWidth) {
                        std::string piece;
                        for (char c : word) {
                            std::string next = piece + c;
                            if (f->CalcTextSizeA(fs, FLT_MAX, 0.0f, next.c_str()).x > maxWidth && !piece.empty()) {
                                lines.push_back(piece);
                                piece.clear();
                            }
                            piece += c;
                        }
                        line = piece;
                    } else {
                        line = candidate;
                    }
                }
            } else {
                lines.push_back(line);
                line = word;
            }
        }
        if (!line.empty() || paragraph.empty()) lines.push_back(line);
    }
    if (lines.empty()) lines.emplace_back("");
    return lines;
}

}  // namespace

ImU32 mixColor(ImU32 a, ImU32 b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    const float ar = static_cast<float>(a & 0xFF), ag = static_cast<float>((a >> 8) & 0xFF),
                ab = static_cast<float>((a >> 16) & 0xFF), aa = static_cast<float>((a >> 24) & 0xFF);
    const float br = static_cast<float>(b & 0xFF), bg = static_cast<float>((b >> 8) & 0xFF),
                bb = static_cast<float>((b >> 16) & 0xFF), ba = static_cast<float>((b >> 24) & 0xFF);
    auto lerp = [t](float x, float y) { return static_cast<ImU32>(x + (y - x) * t + 0.5f); };
    return lerp(ar, br) | (lerp(ag, bg) << 8) | (lerp(ab, bb) << 16) | (lerp(aa, ba) << 24);
}

ImVec4 toVec4(ImU32 c) {
    return ImGui::ColorConvertU32ToFloat4(c);
}

ImU32 noteColor(int midi) {
    struct Stop {
        float t;
        ImU32 color;
    };
    static const Stop stops[] = {
        {0.00f, rgb(0x4C8DF6)},  // deep blue
        {0.26f, rgb(0x2CC0C8)},  // cyan / teal
        {0.50f, rgb(0x9BD35B)},  // lime
        {0.72f, rgb(0xF4C24E)},  // amber
        {1.00f, rgb(0xFF6A3D)},  // coral
    };
    const float t = std::clamp(static_cast<float>(midi - 24) / 72.0f, 0.0f, 1.0f);
    for (size_t i = 0; i + 1 < sizeof(stops) / sizeof(stops[0]); ++i) {
        if (t <= stops[i + 1].t) {
            const float local = (t - stops[i].t) / (stops[i + 1].t - stops[i].t);
            return mixColor(stops[i].color, stops[i + 1].color, std::clamp(local, 0.0f, 1.0f));
        }
    }
    return stops[sizeof(stops) / sizeof(stops[0]) - 1].color;
}

void loadFonts() {
    ImGuiIO& io = ImGui::GetIO();
    int idxBody = -1, idxBodyMed = -1, idxBodySemi = -1, idxSmall = -1, idxSmallMed = -1;
    int idxDisplay = -1, idxDisplayBig = -1, idxTile = -1, idxHero = -1;
    int idxMono = -1, idxMonoSmall = -1, idxMonoMed = -1;

    auto add = [&](const char* fileName, float pixels) -> int {
        const std::string path = mb::findAsset(std::string("fonts/") + fileName);
        if (path.empty()) return -1;
        ImFont* font = io.Fonts->AddFontFromFileTTF(path.c_str(), pixels);
        if (font == nullptr) return -1;
        return io.Fonts->Fonts.Size - 1;
    };

    idxBody = add("IBMPlexSans-Regular.ttf", 15.0f);
    idxBodyMed = add("IBMPlexSans-Medium.ttf", 15.0f);
    idxBodySemi = add("IBMPlexSans-SemiBold.ttf", 15.0f);
    idxSmall = add("IBMPlexSans-Regular.ttf", 13.0f);
    idxSmallMed = add("IBMPlexSans-Medium.ttf", 12.0f);
    idxDisplay = add("BarlowSemiCondensed-SemiBold.ttf", 21.0f);
    idxDisplayBig = add("BarlowSemiCondensed-Bold.ttf", 32.0f);
    idxTile = add("BarlowSemiCondensed-SemiBold.ttf", 19.0f);
    idxHero = add("BarlowSemiCondensed-Bold.ttf", 54.0f);
    idxMono = add("JetBrainsMono-Regular.ttf", 12.5f);
    idxMonoSmall = add("JetBrainsMono-Regular.ttf", 10.5f);
    idxMonoMed = add("JetBrainsMono-Medium.ttf", 13.0f);

    fonts.custom = idxBody >= 0 && idxBodyMed >= 0 && idxDisplayBig >= 0 && idxHero >= 0 && idxMono >= 0;
    if (!fonts.custom) io.Fonts->AddFontDefault();

    auto at = [&](int idx) -> ImFont* {
        if (idx >= 0 && idx < io.Fonts->Fonts.Size) return io.Fonts->Fonts[idx];
        return io.Fonts->Fonts[0];
    };
    ImFont* fallback = io.Fonts->Fonts[0];
    fonts.body = idxBody >= 0 ? at(idxBody) : fallback;
    fonts.bodyMed = idxBodyMed >= 0 ? at(idxBodyMed) : fonts.body;
    fonts.bodySemi = idxBodySemi >= 0 ? at(idxBodySemi) : fonts.bodyMed;
    fonts.small = idxSmall >= 0 ? at(idxSmall) : fonts.body;
    fonts.smallMed = idxSmallMed >= 0 ? at(idxSmallMed) : fonts.body;
    fonts.display = idxDisplay >= 0 ? at(idxDisplay) : fallback;
    fonts.displayBig = idxDisplayBig >= 0 ? at(idxDisplayBig) : fallback;
    fonts.tile = idxTile >= 0 ? at(idxTile) : fonts.display;
    fonts.hero = idxHero >= 0 ? at(idxHero) : fonts.displayBig;
    fonts.mono = idxMono >= 0 ? at(idxMono) : fallback;
    fonts.monoSmall = idxMonoSmall >= 0 ? at(idxMonoSmall) : fonts.mono;
    fonts.monoMed = idxMonoMed >= 0 ? at(idxMonoMed) : fonts.mono;
}

ImFont* fontOr(ImFont* f) {
    return resolve(f);
}

float lineHeight(ImFont* f) {
    ImFont* font = resolve(f);
    return fontSizeOf(font);
}

ImVec2 measure(const std::string& text, ImFont* font) {
    ImFont* f = resolve(font);
    return f->CalcTextSizeA(fontSizeOf(f), FLT_MAX, 0.0f, text.c_str());
}

void drawText(ImDrawList* dl, ImVec2 pos, ImU32 color, const std::string& text, ImFont* font) {
    ImFont* f = resolve(font);
    dl->AddText(f, fontSizeOf(f), ImVec2(std::floor(pos.x), std::floor(pos.y)), color, text.c_str());
}

void drawSpaced(ImDrawList* dl, ImVec2 pos, ImU32 color, const std::string& text, ImFont* font, float spacing) {
    ImFont* f = resolve(font);
    const float fs = fontSizeOf(f);
    float x = std::floor(pos.x);
    const float y = std::floor(pos.y);
    const char* begin = text.c_str();
    const char* end = begin + text.size();
    while (begin < end) {
        unsigned int codepoint = 0;
        const int bytes = ImTextCharFromUtf8(&codepoint, begin, end);
        if (bytes <= 0) break;
        const char* next = begin + bytes;
        if (codepoint == '\n') break;
        const float glyphWidth = f->CalcTextSizeA(fs, FLT_MAX, 0.0f, begin, next).x;
        if (codepoint != ' ') dl->AddText(f, fs, ImVec2(x, y), color, begin, next);
        x += glyphWidth + spacing;
        begin = next;
    }
}

float spacedWidth(const std::string& text, ImFont* font, float spacing) {
    ImFont* f = resolve(font);
    const float fs = fontSizeOf(f);
    float width = 0.0f;
    const char* begin = text.c_str();
    const char* end = begin + text.size();
    while (begin < end) {
        unsigned int codepoint = 0;
        const int bytes = ImTextCharFromUtf8(&codepoint, begin, end);
        if (bytes <= 0) break;
        const char* next = begin + bytes;
        width += f->CalcTextSizeA(fs, FLT_MAX, 0.0f, begin, next).x + spacing;
        begin = next;
    }
    return width > spacing ? width - spacing : width;
}

std::string fitText(ImFont* font, const std::string& text, float maxWidth) {
    ImFont* f = resolve(font);
    if (maxWidth <= 0.0f) return {};
    if (measure(text, f).x <= maxWidth) return text;
    const std::string suffix = "...";
    const float suffixWidth = measure(suffix, f).x;
    if (suffixWidth > maxWidth) return {};

    std::vector<size_t> boundaries;
    size_t i = 0;
    while (i < text.size()) {
        boundaries.push_back(i);
        unsigned int cp = 0;
        int n = ImTextCharFromUtf8(&cp, text.c_str() + i, text.c_str() + text.size());
        i += n > 0 ? static_cast<size_t>(n) : 1;
    }
    size_t low = 0, high = boundaries.size();
    while (low < high) {
        size_t mid = (low + high + 1) / 2;
        const std::string candidate = text.substr(0, boundaries[mid - 1]) + suffix;
        if (measure(candidate, f).x <= maxWidth) {
            low = mid;
        } else {
            high = mid - 1;
        }
    }
    if (low == 0) return {};
    return text.substr(0, boundaries[low - 1]) + suffix;
}

void drawWrapped(ImDrawList* dl, ImVec2 pos, float maxWidth, float lineGap, ImU32 color, const std::string& text,
                 ImFont* font) {
    ImFont* f = resolve(font);
    const float fs = fontSizeOf(f);
    const std::vector<std::string> lines = wrapLines(f, maxWidth, text);
    const float advance = fs * 1.36f + lineGap;
    for (size_t i = 0; i < lines.size(); ++i) {
        drawText(dl, ImVec2(pos.x, pos.y + static_cast<float>(i) * advance), color, lines[i], f);
    }
}

float wrappedHeight(float maxWidth, float lineGap, const std::string& text, ImFont* font) {
    ImFont* f = resolve(font);
    const float fs = fontSizeOf(f);
    const auto lines = wrapLines(f, maxWidth, text);
    return static_cast<float>(lines.size()) * (fs * 1.36f + lineGap) - lineGap;
}

void drawIcon(ImDrawList* dl, Icon icon, ImVec2 center, float size, ImU32 col, float thickness) {
    if (icon == Icon::None) return;
    const float s = size * 0.5f;
    const float cx = center.x;
    const float cy = center.y;
    const float th = thickness;
    auto pt = [&](float x, float y) { return ImVec2(cx + x * s, cy + y * s); };
    auto line = [&](float x1, float y1, float x2, float y2) { dl->AddLine(pt(x1, y1), pt(x2, y2), col, th); };
    auto poly = [&](std::initializer_list<ImVec2> points, bool closed) {
        dl->AddPolyline(points.begin(), static_cast<int>(points.size()), col, closed ? ImDrawFlags_Closed : 0, th);
    };

    switch (icon) {
        case Icon::None:
            break;
        case Icon::Play:
            dl->AddTriangleFilled(pt(-0.48f, -0.72f), pt(-0.48f, 0.72f), pt(0.74f, 0.0f), col);
            break;
        case Icon::Pause:
            dl->AddRectFilled(pt(-0.62f, -0.72f), pt(-0.18f, 0.72f), col, s * 0.10f);
            dl->AddRectFilled(pt(0.18f, -0.72f), pt(0.62f, 0.72f), col, s * 0.10f);
            break;
        case Icon::Stop:
            dl->AddRectFilled(pt(-0.62f, -0.62f), pt(0.62f, 0.62f), col, s * 0.18f);
            break;
        case Icon::Loop: {
            const float r = 0.62f * s;
            dl->PathArcTo(ImVec2(cx, cy), r, 3.14159265f * 0.94f, 3.14159265f * 1.92f, 18);
            dl->PathStroke(col, 0, th);
            {
                const float a = 3.14159265f * 1.92f;
                const ImVec2 end{cx + r * std::cos(a), cy + r * std::sin(a)};
                const ImVec2 dir{-std::sin(a), std::cos(a)};
                drawArrowHead(dl, ImVec2(end.x + dir.x * s * 0.38f, end.y + dir.y * s * 0.38f), dir, s * 0.42f,
                              s * 0.32f, col);
            }
            dl->PathArcTo(ImVec2(cx, cy), r, -3.14159265f * 0.06f, 3.14159265f * 0.92f, 18);
            dl->PathStroke(col, 0, th);
            {
                const float a = 3.14159265f * 0.92f;
                const ImVec2 end{cx + r * std::cos(a), cy + r * std::sin(a)};
                const ImVec2 dir{-std::sin(a), std::cos(a)};
                drawArrowHead(dl, ImVec2(end.x + dir.x * s * 0.38f, end.y + dir.y * s * 0.38f), dir, s * 0.42f,
                              s * 0.32f, col);
            }
            break;
        }
        case Icon::Download:
            line(0.0f, -0.82f, 0.0f, 0.20f);
            line(-0.42f, -0.22f, 0.0f, 0.20f);
            line(0.42f, -0.22f, 0.0f, 0.20f);
            poly({pt(-0.76f, 0.40f), pt(-0.76f, 0.80f), pt(0.76f, 0.80f), pt(0.76f, 0.40f)}, false);
            break;
        case Icon::Upload:
            line(0.0f, 0.30f, 0.0f, -0.84f);
            line(-0.42f, -0.44f, 0.0f, -0.84f);
            line(0.42f, -0.44f, 0.0f, -0.84f);
            poly({pt(-0.76f, 0.42f), pt(-0.76f, 0.82f), pt(0.76f, 0.82f), pt(0.76f, 0.42f)}, false);
            break;
        case Icon::Undo:
        case Icon::Redo: {
            const float m = icon == Icon::Undo ? 1.0f : -1.0f;
            dl->AddLine(ImVec2(cx + 0.74f * s * m, cy + 0.80f * s), ImVec2(cx + 0.74f * s * m, cy + 0.04f * s), col, th);
            dl->AddBezierCubic(ImVec2(cx + 0.74f * s * m, cy + 0.04f * s), ImVec2(cx + 0.74f * s * m, cy - 0.86f * s),
                               ImVec2(cx - 0.72f * s * m, cy - 0.86f * s), ImVec2(cx - 0.72f * s * m, cy + 0.04f * s), col,
                               th, 18);
            line(-0.34f * m, -0.34f, -0.72f * m, 0.08f);
            line(-1.10f * m, -0.34f, -0.72f * m, 0.08f);
            break;
        }
        case Icon::Folder:
            poly({pt(-0.84f, -0.52f), pt(-0.30f, -0.52f), pt(-0.12f, -0.30f), pt(0.84f, -0.30f), pt(0.84f, 0.62f),
                  pt(-0.84f, 0.62f)},
                 true);
            break;
        case Icon::Save:
            dl->AddRect(pt(-0.74f, -0.78f), pt(0.74f, 0.78f), col, s * 0.14f, 0, th);
            poly({pt(-0.34f, -0.78f), pt(-0.34f, -0.34f), pt(0.24f, -0.34f), pt(0.24f, -0.78f)}, false);
            poly({pt(-0.38f, 0.78f), pt(-0.38f, 0.16f), pt(0.38f, 0.16f), pt(0.38f, 0.78f)}, false);
            break;
        case Icon::Refresh: {
            const float r = 0.64f * s;
            const float a0 = -3.14159265f * 0.35f;
            const float a1 = 3.14159265f * 1.10f;
            dl->PathArcTo(ImVec2(cx, cy), r, a0, a1, 20);
            dl->PathStroke(col, 0, th);
            const ImVec2 end{cx + r * std::cos(a1), cy + r * std::sin(a1)};
            const ImVec2 dir{-std::sin(a1), std::cos(a1)};
            drawArrowHead(dl, ImVec2(end.x + dir.x * s * 0.36f, end.y + dir.y * s * 0.36f), dir, s * 0.44f, s * 0.32f,
                          col);
            break;
        }
        case Icon::Plus:
            line(-0.62f, 0.0f, 0.62f, 0.0f);
            line(0.0f, -0.62f, 0.0f, 0.62f);
            break;
        case Icon::Minus:
            line(-0.62f, 0.0f, 0.62f, 0.0f);
            break;
        case Icon::Trash:
            line(-0.72f, -0.44f, 0.72f, -0.44f);
            poly({pt(-0.26f, -0.44f), pt(-0.26f, -0.78f), pt(0.26f, -0.78f), pt(0.26f, -0.44f)}, false);
            poly({pt(-0.54f, -0.44f), pt(-0.44f, 0.78f), pt(0.44f, 0.78f), pt(0.54f, -0.44f)}, false);
            line(-0.16f, -0.12f, -0.12f, 0.46f);
            line(0.16f, -0.12f, 0.12f, 0.46f);
            break;
        case Icon::Reverse:
            line(-0.74f, -0.30f, 0.68f, -0.30f);
            line(0.30f, -0.64f, 0.72f, -0.30f);
            line(0.30f, 0.04f, 0.72f, -0.30f);
            line(0.74f, 0.34f, -0.68f, 0.34f);
            line(-0.30f, 0.0f, -0.72f, 0.34f);
            line(-0.30f, 0.68f, -0.72f, 0.34f);
            break;
        case Icon::ChevronLeft:
            line(0.25f, -0.58f, -0.33f, 0.0f);
            line(0.25f, 0.58f, -0.33f, 0.0f);
            break;
        case Icon::ChevronRight:
            line(-0.25f, -0.58f, 0.33f, 0.0f);
            line(-0.25f, 0.58f, 0.33f, 0.0f);
            break;
        case Icon::ChevronDown:
            line(-0.55f, -0.25f, 0.0f, 0.33f);
            line(0.55f, -0.25f, 0.0f, 0.33f);
            break;
        case Icon::Close:
            line(-0.58f, -0.58f, 0.58f, 0.58f);
            line(0.58f, -0.58f, -0.58f, 0.58f);
            break;
        case Icon::Check:
            line(-0.66f, 0.04f, -0.20f, 0.50f);
            line(-0.20f, 0.50f, 0.72f, -0.48f);
            break;
        case Icon::Home:
            poly({pt(-0.82f, -0.06f), pt(0.0f, -0.82f), pt(0.82f, -0.06f)}, false);
            poly({pt(-0.60f, -0.18f), pt(-0.60f, 0.72f), pt(0.60f, 0.72f), pt(0.60f, -0.18f)}, false);
            break;
        case Icon::Up:
            line(0.0f, 0.74f, 0.0f, -0.74f);
            line(-0.50f, -0.24f, 0.0f, -0.74f);
            line(0.50f, -0.24f, 0.0f, -0.74f);
            break;
        case Icon::File:
            poly({pt(-0.58f, -0.85f), pt(0.18f, -0.85f), pt(0.60f, -0.42f), pt(0.60f, 0.85f), pt(-0.58f, 0.85f)}, true);
            poly({pt(0.18f, -0.85f), pt(0.18f, -0.42f), pt(0.60f, -0.42f)}, false);
            line(-0.30f, 0.16f, 0.32f, 0.16f);
            line(-0.30f, 0.46f, 0.32f, 0.46f);
            break;
        case Icon::Speaker: {
            poly({pt(-0.86f, -0.24f), pt(-0.46f, -0.24f), pt(-0.04f, -0.64f), pt(-0.04f, 0.64f), pt(-0.46f, 0.24f),
                  pt(-0.86f, 0.24f)},
                 true);
            dl->PathArcTo(ImVec2(cx + 0.06f * s, cy), 0.36f * s, -0.85f, 0.85f, 12);
            dl->PathStroke(col, 0, th);
            dl->PathArcTo(ImVec2(cx + 0.06f * s, cy), 0.70f * s, -0.85f, 0.85f, 16);
            dl->PathStroke(col, 0, th);
            break;
        }
        case Icon::Rest:
            dl->AddLine(pt(-0.55f, 0.0f), pt(0.55f, 0.0f), col, th + 0.8f);
            break;
        case Icon::Note: {
            dl->AddCircleFilled(pt(-0.30f, 0.52f), s * 0.30f, col, 20);
            line(0.0f, 0.52f, 0.0f, -0.72f);
            dl->AddBezierCubic(pt(0.0f, -0.72f), pt(0.30f, -0.66f), pt(0.66f, -0.48f), pt(0.62f, -0.10f), col, th, 14);
            break;
        }
        case Icon::Usb:
            line(0.0f, -0.72f, 0.0f, 0.60f);
            line(-0.30f, -0.42f, 0.0f, -0.78f);
            line(0.30f, -0.42f, 0.0f, -0.78f);
            dl->AddCircleFilled(pt(0.0f, 0.70f), s * 0.18f, col, 16);
            poly({pt(0.0f, 0.24f), pt(-0.56f, -0.20f), pt(-0.56f, -0.44f)}, false);
            dl->AddRectFilled(pt(-0.72f, -0.62f), pt(-0.40f, -0.30f), col, s * 0.06f);
            poly({pt(0.0f, 0.0f), pt(0.56f, -0.40f), pt(0.56f, -0.52f)}, false);
            dl->AddCircleFilled(pt(0.56f, -0.58f), s * 0.16f, col, 16);
            break;
        case Icon::Clock:
            dl->AddCircle(ImVec2(cx, cy), s * 0.74f, col, 24, th);
            line(0.0f, 0.0f, 0.0f, -0.44f);
            line(0.0f, 0.0f, 0.34f, 0.14f);
            break;
        case Icon::Info:
            dl->AddCircle(ImVec2(cx, cy), s * 0.74f, col, 24, th);
            dl->AddCircleFilled(pt(0.0f, -0.36f), s * 0.11f, col, 12);
            line(0.0f, -0.06f, 0.0f, 0.42f);
            break;
        case Icon::Edit:
            line(-0.58f, 0.60f, 0.42f, -0.58f);
            line(0.42f, -0.58f, 0.64f, -0.36f);
            line(-0.58f, 0.60f, -0.36f, 0.58f);
            break;
        case Icon::Cut:
            dl->AddCircle(pt(-0.50f, -0.48f), s * 0.24f, col, 14, th);
            dl->AddCircle(pt(-0.50f, 0.48f), s * 0.24f, col, 14, th);
            line(-0.30f, -0.30f, 0.66f, 0.56f);
            line(-0.30f, 0.30f, 0.66f, -0.56f);
            break;
        case Icon::Copy:
            dl->AddRect(pt(-0.66f, -0.66f), pt(0.24f, 0.24f), col, s * 0.12f, 0, th);
            dl->AddRect(pt(-0.24f, -0.24f), pt(0.66f, 0.66f), col, s * 0.12f, 0, th);
            break;
        case Icon::Paste:
            dl->AddRect(pt(-0.56f, -0.56f), pt(0.56f, 0.78f), col, s * 0.12f, 0, th);
            dl->AddRectFilled(pt(-0.26f, -0.76f), pt(0.26f, -0.46f), col, s * 0.08f);
            line(-0.30f, -0.06f, 0.30f, -0.06f);
            line(-0.30f, 0.30f, 0.30f, 0.30f);
            break;
        case Icon::Preferences: {
            dl->AddCircle(ImVec2(cx, cy), s * 0.32f, col, 20, th);
            for (int i = 0; i < 8; ++i) {
                const float a = static_cast<float>(i) * 3.14159265f / 4.0f;
                const ImVec2 a0{cx + std::cos(a) * s * 0.48f, cy + std::sin(a) * s * 0.48f};
                const ImVec2 a1{cx + std::cos(a) * s * 0.78f, cy + std::sin(a) * s * 0.78f};
                dl->AddLine(a0, a1, col, th);
            }
            break;
        }
        case Icon::MoveLeft:
            line(0.66f, 0.0f, -0.32f, 0.0f);
            line(-0.32f, 0.0f, 0.08f, -0.42f);
            line(-0.32f, 0.0f, 0.08f, 0.42f);
            line(-0.68f, -0.52f, -0.68f, 0.52f);
            break;
        case Icon::MoveRight:
            line(-0.66f, 0.0f, 0.32f, 0.0f);
            line(0.32f, 0.0f, -0.08f, -0.42f);
            line(0.32f, 0.0f, -0.08f, 0.42f);
            line(0.68f, -0.52f, 0.68f, 0.52f);
            break;
        case Icon::PanLeft:
            line(0.70f, 0.0f, -0.12f, 0.0f);
            line(-0.12f, 0.0f, 0.26f, -0.40f);
            line(-0.12f, 0.0f, 0.26f, 0.40f);
            line(0.18f, 0.0f, -0.64f, 0.0f);
            line(-0.64f, 0.0f, -0.26f, -0.40f);
            line(-0.64f, 0.0f, -0.26f, 0.40f);
            break;
        case Icon::PanRight:
            line(-0.70f, 0.0f, 0.12f, 0.0f);
            line(0.12f, 0.0f, -0.26f, -0.40f);
            line(0.12f, 0.0f, -0.26f, 0.40f);
            line(-0.18f, 0.0f, 0.64f, 0.0f);
            line(0.64f, 0.0f, 0.26f, -0.40f);
            line(0.64f, 0.0f, 0.26f, 0.40f);
            break;
        case Icon::Keyboard:
            dl->AddRect(pt(-0.84f, -0.52f), pt(0.84f, 0.52f), col, s * 0.12f, 0, th);
            dl->AddCircleFilled(pt(-0.54f, -0.18f), s * 0.09f, col, 10);
            dl->AddCircleFilled(pt(-0.24f, -0.18f), s * 0.09f, col, 10);
            dl->AddCircleFilled(pt(0.06f, -0.18f), s * 0.09f, col, 10);
            dl->AddCircleFilled(pt(0.36f, -0.18f), s * 0.09f, col, 10);
            dl->AddCircleFilled(pt(0.58f, -0.18f), s * 0.09f, col, 10);
            dl->AddCircleFilled(pt(-0.44f, 0.20f), s * 0.09f, col, 10);
            dl->AddCircleFilled(pt(-0.14f, 0.20f), s * 0.09f, col, 10);
            dl->AddCircleFilled(pt(0.16f, 0.20f), s * 0.09f, col, 10);
            dl->AddCircleFilled(pt(0.48f, 0.20f), s * 0.09f, col, 10);
            break;
        case Icon::Maximize:
            dl->AddRect(pt(-0.68f, -0.68f), pt(0.68f, 0.68f), col, s * 0.12f, 0, th);
            break;
        case Icon::Restore:
            dl->AddRect(pt(-0.34f, -0.74f), pt(0.74f, 0.34f), col, s * 0.10f, 0, th);
            dl->AddRect(pt(-0.74f, -0.34f), pt(0.34f, 0.74f), col, s * 0.10f, 0, th);
            break;
    }
}

bool button(const char* id, const std::string& label, ImVec2 size, const ButtonOptions& opts) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 sz{std::max(1.0f, size.x), std::max(1.0f, size.y)};
    ImGui::InvisibleButton(id, sz);
    const bool anyHovered = ImGui::IsItemHovered();
    const bool hovered = anyHovered && opts.enabled;
    const bool held = ImGui::IsItemActive() && opts.enabled;
    const bool clicked = opts.enabled && ImGui::IsItemDeactivated() && hovered;
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    ImU32 bg = color::Card;
    ImU32 bgHover = color::CardHover;
    ImU32 bgActive = color::CardActive;
    ImU32 border = color::Border;
    ImU32 text = color::Text;
    ImU32 iconCol = color::Text;
    ImU32 badgeBg = color::Accent;
    ImU32 badgeText = color::OnAccent;

    switch (opts.variant) {
        case ButtonVariant::Primary:
            bg = color::Accent;
            bgHover = color::AccentHover;
            bgActive = color::AccentActive;
            border = 0;
            text = color::OnAccent;
            iconCol = color::OnAccent;
            badgeBg = withAlpha(color::OnAccent, 0.16f);
            badgeText = color::OnAccent;
            break;
        case ButtonVariant::Secondary:
            bg = color::PanelRaised;
            bgHover = color::CardHover;
            bgActive = color::CardActive;
            border = color::Border;
            text = color::Text;
            iconCol = color::TextSoft;
            badgeBg = color::Accent;
            badgeText = color::OnAccent;
            break;
        case ButtonVariant::Ghost:
            bg = 0;
            bgHover = color::Card;
            bgActive = color::CardActive;
            border = 0;
            text = color::TextDim;
            iconCol = color::TextDim;
            badgeBg = color::Accent;
            badgeText = color::OnAccent;
            break;
        case ButtonVariant::OutlineAccent:
            bg = color::AccentSoft;
            bgHover = rgb(0xFF5C35, 0.22f);
            bgActive = rgb(0xFF5C35, 0.30f);
            border = color::AccentBorder;
            text = color::AccentText;
            iconCol = color::AccentText;
            badgeBg = color::Accent;
            badgeText = color::OnAccent;
            break;
        case ButtonVariant::Danger:
            bg = color::RedSoft;
            bgHover = rgb(0xFF6B5E, 0.20f);
            bgActive = rgb(0xFF6B5E, 0.28f);
            border = rgb(0xFF6B5E, 0.34f);
            text = color::Red;
            iconCol = color::Red;
            badgeBg = color::Red;
            badgeText = color::OnAccent;
            break;
    }
    if (opts.selected && opts.variant == ButtonVariant::Secondary) {
        bg = color::AccentSoft;
        bgHover = rgb(0xFF5C35, 0.22f);
        bgActive = rgb(0xFF5C35, 0.30f);
        border = color::AccentBorder;
        text = color::AccentText;
        iconCol = color::AccentText;
    }

    if (!opts.enabled) {
        bg = opts.variant == ButtonVariant::Ghost || opts.variant == ButtonVariant::Primary ? color::PanelRaised
                                                                                           : color::Panel;
        bgHover = bg;
        bgActive = bg;
        border = color::BorderSoft;
        text = color::TextMuted;
        iconCol = color::TextMuted;
        badgeBg = color::Border;
        badgeText = color::TextMuted;
    } else if (held) {
        bg = bgActive;
    } else if (hovered) {
        bg = bgHover;
        if (opts.variant == ButtonVariant::Ghost) {
            text = color::Text;
            iconCol = color::Text;
        }
    }

    const float rounding = std::min(10.0f, sz.y * 0.34f);
    if (alphaOf(bg) > 0.0f) dl->AddRectFilled(p, ImVec2(p.x + sz.x, p.y + sz.y), bg, rounding);
    if (alphaOf(border) > 0.0f) {
        dl->AddRect(ImVec2(p.x + 0.5f, p.y + 0.5f), ImVec2(p.x + sz.x - 0.5f, p.y + sz.y - 0.5f), border, rounding, 0,
                    1.0f);
    }

    ImFont* f = opts.font != nullptr ? opts.font : fonts.bodyMed;
    if (!fonts.custom && f == nullptr) f = ImGui::GetFont();
    const float textW = label.empty() ? 0.0f : measure(label, f).x;
    const float fs = fontSizeOf(f);
    const float iconSize = opts.iconSize > 0.0f ? opts.iconSize : fs * 1.08f;
    const float iconW = opts.icon != Icon::None ? iconSize : 0.0f;
    const std::string badge = opts.badge != nullptr ? opts.badge : "";
    const float badgeTextW = badge.empty() ? 0.0f : measure(badge, fonts.monoSmall).x;
    const float badgeW = badge.empty() ? 0.0f : badgeTextW + 14.0f;
    const float badgeH = 19.0f;
    const float gap1 = (iconW > 0.0f && (textW > 0.0f || badgeW > 0.0f)) ? 8.0f : 0.0f;
    const float gap2 = (textW > 0.0f && badgeW > 0.0f) ? 8.0f : 0.0f;
    const float totalW = iconW + gap1 + textW + gap2 + badgeW;
    float x = p.x + (sz.x - totalW) * 0.5f;
    const float cy = p.y + sz.y * 0.5f;

    if (iconW > 0.0f) {
        drawIcon(dl, opts.icon, ImVec2(x + iconSize * 0.5f, cy), iconSize, iconCol, std::max(1.6f, iconSize * 0.095f));
        x += iconW + gap1;
    }
    if (textW > 0.0f) {
        drawText(dl, ImVec2(x, p.y + (sz.y - fs) * 0.5f - 0.5f), text, label, f);
        x += textW + gap2;
    }
    if (badgeW > 0.0f) {
        const ImVec2 bp{x, cy - badgeH * 0.5f};
        dl->AddRectFilled(bp, ImVec2(bp.x + badgeW, bp.y + badgeH), badgeBg, badgeH * 0.5f);
        drawText(dl, ImVec2(bp.x + 7.0f, bp.y + (badgeH - measure(badge, fonts.monoSmall).y) * 0.5f - 0.3f), badgeText,
                 badge, fonts.monoSmall);
    }

    if (anyHovered && opts.tooltip != nullptr && opts.tooltip[0] != '\0') setTooltip(opts.tooltip);
    return clicked;
}

bool iconButton(const char* id, Icon icon, ImVec2 size, const char* tooltip, bool enabled, bool selected,
                float iconSize) {
    ButtonOptions opts;
    opts.variant = ButtonVariant::Ghost;
    opts.icon = icon;
    opts.iconSize = iconSize;
    opts.enabled = enabled;
    opts.selected = selected;
    opts.tooltip = tooltip;
    return button(id, std::string(), size, opts);
}

bool toggleIcon(const char* id, Icon icon, ImVec2 size, bool active, const char* tooltip, bool enabled,
                ImFont*) {
    ButtonOptions opts;
    opts.variant = active ? ButtonVariant::OutlineAccent : ButtonVariant::Ghost;
    opts.icon = icon;
    opts.iconSize = std::min(size.x, size.y) * 0.42f;
    opts.enabled = enabled;
    opts.selected = false;
    opts.tooltip = tooltip;
    return button(id, std::string(), size, opts);
}

bool segmented(const char* id, const char* const* labels, int count, int selected, ImVec2 size, int& clicked,
               bool enabled, ImFont* font) {
    clicked = -1;
    if (count <= 0) return false;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 sz{std::max(1.0f, size.x), std::max(1.0f, size.y)};
    ImFont* f = font != nullptr ? font : fonts.smallMed;
    const float fs = fontSizeOf(f);
    const float segW = sz.x / static_cast<float>(count);
    const float rounding = std::min(9.0f, sz.y * 0.34f);

    dl->AddRectFilled(p, ImVec2(p.x + sz.x, p.y + sz.y), color::Inset, rounding);
    dl->AddRect(ImVec2(p.x + 0.5f, p.y + 0.5f), ImVec2(p.x + sz.x - 0.5f, p.y + sz.y - 0.5f), color::BorderSoft,
                rounding, 0, 1.0f);

    ImGui::PushID(id);
    bool changed = false;
    const float pad = 3.0f;
    for (int i = 0; i < count; ++i) {
        ImGui::PushID(i);
        ImGui::SetCursorScreenPos(ImVec2(p.x + segW * static_cast<float>(i), p.y));
        ImGui::InvisibleButton("##seg", ImVec2(segW, sz.y));
        const bool hovered = ImGui::IsItemHovered() && enabled;
        const bool isSelected = i == selected;
        if (enabled && ImGui::IsItemDeactivated() && hovered) {
            clicked = i;
            changed = true;
        }
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

        const ImVec2 r0{p.x + segW * static_cast<float>(i) + pad, p.y + pad};
        const ImVec2 r1{p.x + segW * static_cast<float>(i + 1) - pad, p.y + sz.y - pad};
        ImU32 bg = 0;
        ImU32 textCol = enabled ? color::TextDim : color::TextMuted;
        if (isSelected) {
            bg = enabled ? color::Accent : withAlpha(color::Accent, 0.28f);
            textCol = enabled ? color::OnAccent : color::TextDim;
        } else if (hovered) {
            bg = withAlpha(color::Card, 0.85f);
            textCol = color::Text;
        }
        if (bg != 0) dl->AddRectFilled(r0, r1, bg, std::max(2.0f, rounding - 2.0f));
        if (labels[i] != nullptr) {
            const float tw = measure(labels[i], f).x;
            drawText(dl, ImVec2((r0.x + r1.x - tw) * 0.5f, p.y + (sz.y - fs) * 0.5f - 0.4f), textCol, labels[i], f);
        }
        ImGui::PopID();
    }
    ImGui::PopID();
    if (enabled && clicked >= 0 && clicked == selected) return false;
    return changed;
}

void drawSpinner(ImDrawList* dl, ImVec2 center, float radius, float thickness, ImU32 color, float phase) {
    const float a0 = phase;
    const float a1 = phase + 4.3f;
    dl->PathArcTo(center, radius, a0, a1, 20);
    dl->PathStroke(color, 0, thickness);
}

void setTooltip(const char* text) {
    if (text == nullptr || text[0] == '\0') return;
    ImGui::SetTooltip("%s", text);
}

}  // namespace ui
