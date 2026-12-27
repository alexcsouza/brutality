// Brutality — small custom-drawn widget toolkit on top of Dear ImGui.
#pragma once

#include <imgui.h>

#include <string>

namespace ui {

// Brand palette (0xRRGGBB, converted to ImGui's packed ABGR).
constexpr ImU32 rgb(unsigned int hex, float alpha = 1.0f) {
    const unsigned int r = (hex >> 16) & 0xFF;
    const unsigned int g = (hex >> 8) & 0xFF;
    const unsigned int b = hex & 0xFF;
    return (static_cast<ImU32>(alpha * 255.0f + 0.5f) << 24) | (b << 16) | (g << 8) | r;
}

namespace color {
constexpr ImU32 Bg = rgb(0x0B0D10);
constexpr ImU32 TopBar = rgb(0x0E1116);
constexpr ImU32 Footer = rgb(0x0A0C0F);
constexpr ImU32 Panel = rgb(0x12161C);
constexpr ImU32 PanelRaised = rgb(0x171C24);
constexpr ImU32 Card = rgb(0x1B212A);
constexpr ImU32 CardHover = rgb(0x232B36);
constexpr ImU32 CardActive = rgb(0x2B3441);
constexpr ImU32 Inset = rgb(0x0E1217);
constexpr ImU32 Border = rgb(0x28303B);
constexpr ImU32 BorderSoft = rgb(0x1F2630);
constexpr ImU32 BorderStrong = rgb(0x3A4452);
constexpr ImU32 Text = rgb(0xF2F0EA);
constexpr ImU32 TextSoft = rgb(0xC3C8D0);
constexpr ImU32 TextDim = rgb(0x8B94A3);
constexpr ImU32 TextMuted = rgb(0x5E6775);
constexpr ImU32 Accent = rgb(0xFF5C35);
constexpr ImU32 AccentHover = rgb(0xFF7352);
constexpr ImU32 AccentActive = rgb(0xE84B26);
constexpr ImU32 AccentSoft = rgb(0xFF5C35, 0.14f);
constexpr ImU32 AccentBorder = rgb(0xFF5C35, 0.48f);
constexpr ImU32 AccentText = rgb(0xFF8A6B);
constexpr ImU32 OnAccent = rgb(0x1B0B06);
constexpr ImU32 Green = rgb(0x46D39A);
constexpr ImU32 GreenSoft = rgb(0x46D39A, 0.14f);
constexpr ImU32 Amber = rgb(0xF5BE55);
constexpr ImU32 AmberSoft = rgb(0xF5BE55, 0.14f);
constexpr ImU32 Red = rgb(0xFF6B5E);
constexpr ImU32 RedSoft = rgb(0xFF6B5E, 0.12f);
constexpr ImU32 Blue = rgb(0x65A8FF);
constexpr ImU32 BlueSoft = rgb(0x65A8FF, 0.14f);
}  // namespace color

inline ImU32 withAlpha(ImU32 c, float alpha) {
    if (alpha < 0.0f) alpha = 0.0f;
    if (alpha > 1.0f) alpha = 1.0f;
    return (c & 0x00FFFFFFu) | (static_cast<ImU32>(alpha * 255.0f + 0.5f) << 24);
}

inline float alphaOf(ImU32 c) {
    return static_cast<float>((c >> 24) & 0xFF) / 255.0f;
}

ImU32 mixColor(ImU32 a, ImU32 b, float t);
ImVec4 toVec4(ImU32 c);
ImU32 noteColor(int midi);

struct Fonts {
    ImFont* body = nullptr;        // IBM Plex Sans Regular 15
    ImFont* bodyMed = nullptr;     // IBM Plex Sans Medium 15
    ImFont* bodySemi = nullptr;    // IBM Plex Sans SemiBold 15
    ImFont* small = nullptr;       // IBM Plex Sans Regular 13
    ImFont* smallMed = nullptr;    // IBM Plex Sans Medium 12
    ImFont* display = nullptr;     // Barlow Semi Condensed SemiBold 20
    ImFont* displayBig = nullptr;  // Barlow Semi Condensed Bold 31
    ImFont* tile = nullptr;        // Barlow Semi Condensed SemiBold 18
    ImFont* hero = nullptr;        // Barlow Semi Condensed Bold 52
    ImFont* mono = nullptr;        // JetBrains Mono Regular 12.5
    ImFont* monoSmall = nullptr;   // JetBrains Mono Regular 10.5
    ImFont* monoMed = nullptr;     // JetBrains Mono Medium 13
    bool custom = false;
};

extern Fonts fonts;

// Loads the bundled fonts from assets/fonts. Falls back to ImGui's built-in
// font if none are found, so the app still runs from anywhere.
void loadFonts();

enum class Icon {
    None,
    Play,
    Pause,
    Stop,
    Loop,
    Download,
    Upload,
    Undo,
    Redo,
    Folder,
    Save,
    Refresh,
    Plus,
    Minus,
    Trash,
    Reverse,
    ChevronLeft,
    ChevronRight,
    ChevronDown,
    Close,
    Check,
    Home,
    Up,
    File,
    Speaker,
    Rest,
    Note,
    Usb,
    Clock,
    Info,
    Edit,
    Cut,
    Copy,
    Paste,
    Preferences,
    MoveLeft,
    MoveRight,
    PanLeft,
    PanRight,
    Keyboard,
    Maximize,
    Restore,
};

void drawIcon(ImDrawList* dl, Icon icon, ImVec2 center, float size, ImU32 color, float thickness = 1.8f);

// Text helpers --------------------------------------------------------------
ImFont* fontOr(ImFont* f);
float lineHeight(ImFont* f = nullptr);
ImVec2 measure(const std::string& text, ImFont* font = nullptr);
void drawText(ImDrawList* dl, ImVec2 pos, ImU32 color, const std::string& text, ImFont* font = nullptr);
// Uppercase-style small label with manual letter spacing.
void drawSpaced(ImDrawList* dl, ImVec2 pos, ImU32 color, const std::string& text, ImFont* font = nullptr,
                float spacing = 1.1f);
float spacedWidth(const std::string& text, ImFont* font = nullptr, float spacing = 1.1f);
std::string fitText(ImFont* font, const std::string& text, float maxWidth);
void drawWrapped(ImDrawList* dl, ImVec2 pos, float maxWidth, float lineGap, ImU32 color, const std::string& text,
                 ImFont* font = nullptr);
float wrappedHeight(float maxWidth, float lineGap, const std::string& text, ImFont* font = nullptr);

// Widgets -------------------------------------------------------------------
enum class ButtonVariant { Primary, Secondary, Ghost, OutlineAccent, Danger };

struct ButtonOptions {
    ButtonVariant variant = ButtonVariant::Secondary;
    Icon icon = Icon::None;
    bool enabled = true;
    bool selected = false;
    const char* badge = nullptr;
    const char* tooltip = nullptr;
    ImFont* font = nullptr;
    float iconSize = 0.0f;
};

// Custom-drawn button. Returns true when clicked (and enabled).
bool button(const char* id, const std::string& label, ImVec2 size, const ButtonOptions& opts = {});
bool iconButton(const char* id, Icon icon, ImVec2 size, const char* tooltip = nullptr, bool enabled = true,
                bool selected = false, float iconSize = 17.0f);

// Segmented control. Returns true when the selection changed; clicked receives the segment index.
bool segmented(const char* id, const char* const* labels, int count, int selected, ImVec2 size, int& clicked,
               bool enabled = true, ImFont* font = nullptr);

// Simple icon-only toggle used for transport/loop controls.
bool toggleIcon(const char* id, Icon icon, ImVec2 size, bool active, const char* tooltip, bool enabled,
                ImFont* /*unused*/ = nullptr);

void drawSpinner(ImDrawList* dl, ImVec2 center, float radius, float thickness, ImU32 color, float phase);

void setTooltip(const char* text);

}  // namespace ui
