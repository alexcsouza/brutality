// Brutality — MicroBrute sequence editor. Application entry point.
#define SDL_MAIN_HANDLED
#include <SDL.h>

#include <imgui.h>
#include <imgui_impl_sdl2.h>
#include <imgui_impl_sdlrenderer2.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "app.h"
#include "ui_kit.h"

namespace {

constexpr int kInitialWidth = 1500;
constexpr int kInitialHeight = 940;
constexpr int kMinWidth = 760;
constexpr int kMinHeight = 520;

void printUsage(const char* argv0) {
    std::printf(
        "Brutality %s - Arturia MicroBrute sequence editor\n"
        "\n"
        "Usage: %s [options] [file.mbseq]\n"
        "\n"
        "Options:\n"
        "  --open <path>       Open a .mbseq file at startup\n"
        "  --demo              Use the built-in virtual MicroBrute (no hardware needed)\n"
        "  --no-auto-connect   Do not connect to a MIDI port automatically at startup\n"
        "  --pipewire          Use the PipeWire MIDI backend instead of ALSA\n"
        "  --alsa              Use the ALSA sequencer MIDI backend (default)\n"
        "  --backend <name>    Select the MIDI backend: alsa or pipewire\n"
        "  -h, --help          Show this help and exit\n"
        "  -v, --version       Show the version and exit\n"
        "\n"
        "Keyboard shortcuts:\n"
        "  Space               Play / pause pattern preview\n"
        "  Left / Right        Select previous / next step\n"
        "  Shift+Left / Right  Select previous / next sequence\n"
        "  Up / Down           Pitch selected step by a semitone (Shift = octave)\n"
        "  X                   Toggle selected step between note and rest\n"
        "  Enter               Audition selected note\n"
        "  Ctrl+Z / Ctrl+Y     Undo / redo\n"
        "  Ctrl+O / Ctrl+S     Open / save .mbseq file (Ctrl+Shift+S = save as)\n"
        "  Ctrl+R              Read all sequences and settings from the device\n",
        BTY_VERSION, argv0);
}

void printVersion() {
    std::printf("Brutality %s\n", BTY_VERSION);
}

// Builds a small application icon (accent rounded square with four step bars).
SDL_Surface* makeAppIcon() {
    const int S = 64;
    SDL_Surface* surf = SDL_CreateRGBSurfaceWithFormat(0, S, S, 32, SDL_PIXELFORMAT_RGBA32);
    if (surf == nullptr) return nullptr;
    SDL_FillRect(surf, nullptr, SDL_MapRGBA(surf->format, 0, 0, 0, 0));

    const float radius = 15.0f;
    const float x0 = 4.0f, y0 = 4.0f, x1 = 60.0f, y1 = 60.0f;
    const float heights[4] = {0.34f, 0.62f, 0.88f, 0.48f};
    for (int y = 0; y < S; ++y) {
        for (int x = 0; x < S; ++x) {
            const float px = x + 0.5f;
            const float py = y + 0.5f;
            const float qx = std::max(x0 + radius - px, px - (x1 - radius));
            const float qy = std::max(y0 + radius - py, py - (y1 - radius));
            const float qxPos = std::max(qx, 0.0f);
            const float qyPos = std::max(qy, 0.0f);
            if (qxPos * qxPos + qyPos * qyPos > radius * radius) continue;

            Uint8 r = 0xFF, g = 0x5C, b = 0x35, a = 0xFF;
            // Step bars in the lower-middle of the icon.
            const float localX = px - 16.0f;
            if (localX >= 0.0f && localX < 4.0f * 7.5f + 2.0f && py >= 14.0f && py <= 50.0f) {
                int bar = static_cast<int>(localX / 8.0f);
                if (bar >= 0 && bar < 4) {
                    const float bx = localX - static_cast<float>(bar) * 8.0f;
                    const float h = 32.0f * heights[bar];
                    if (bx <= 4.6f && py >= 49.5f - h && py <= 49.5f) {
                        r = 0x1B;
                        g = 0x0B;
                        b = 0x06;
                    }
                }
            }
            auto* pixels = static_cast<Uint32*>(surf->pixels);
            pixels[y * (surf->pitch / 4) + x] = SDL_MapRGBA(surf->format, r, g, b, a);
        }
    }
    return surf;
}

void applyStyle() {
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowPadding = ImVec2(12.0f, 12.0f);
    style.FramePadding = ImVec2(10.0f, 6.0f);
    style.CellPadding = ImVec2(6.0f, 4.0f);
    style.ItemSpacing = ImVec2(8.0f, 8.0f);
    style.ItemInnerSpacing = ImVec2(6.0f, 6.0f);
    style.IndentSpacing = 16.0f;
    style.ScrollbarSize = 8.0f;
    style.GrabMinSize = 10.0f;

    style.WindowBorderSize = 0.0f;
    style.ChildBorderSize = 0.0f;
    style.PopupBorderSize = 1.0f;
    style.FrameBorderSize = 0.0f;
    style.TabBorderSize = 0.0f;

    style.WindowRounding = 0.0f;
    style.ChildRounding = 0.0f;
    style.FrameRounding = 8.0f;
    style.PopupRounding = 14.0f;
    style.ScrollbarRounding = 8.0f;
    style.GrabRounding = 6.0f;
    style.TabRounding = 8.0f;

    style.WindowTitleAlign = ImVec2(0.0f, 0.5f);
    style.WindowMenuButtonPosition = ImGuiDir_None;
    style.ColorButtonPosition = ImGuiDir_Right;

    style.AntiAliasedLines = true;
    style.AntiAliasedLinesUseTex = true;
    style.AntiAliasedFill = true;
    style.CurveTessellationTol = 1.0f;
    style.CircleTessellationMaxError = 0.30f;

    auto c = [](unsigned int hex, float a = 1.0f) { return ui::toVec4(ui::rgb(hex, a)); };
    ImVec4* col = style.Colors;
    col[ImGuiCol_Text] = ui::toVec4(ui::color::Text);
    col[ImGuiCol_TextDisabled] = ui::toVec4(ui::color::TextMuted);
    col[ImGuiCol_WindowBg] = ui::toVec4(ui::color::Bg);
    col[ImGuiCol_ChildBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    col[ImGuiCol_PopupBg] = ui::toVec4(ui::color::PanelRaised);
    col[ImGuiCol_Border] = ui::toVec4(ui::color::Border);
    col[ImGuiCol_BorderShadow] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    col[ImGuiCol_FrameBg] = ui::toVec4(ui::color::Inset);
    col[ImGuiCol_FrameBgHovered] = ui::toVec4(ui::color::Panel);
    col[ImGuiCol_FrameBgActive] = ui::toVec4(ui::color::Inset);
    col[ImGuiCol_TitleBg] = ui::toVec4(ui::color::TopBar);
    col[ImGuiCol_TitleBgActive] = ui::toVec4(ui::color::TopBar);
    col[ImGuiCol_MenuBarBg] = ui::toVec4(ui::color::TopBar);
    col[ImGuiCol_ScrollbarBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    col[ImGuiCol_ScrollbarGrab] = c(0x2E3745);
    col[ImGuiCol_ScrollbarGrabHovered] = c(0x3D4859);
    col[ImGuiCol_ScrollbarGrabActive] = ui::toVec4(ui::color::Accent);
    col[ImGuiCol_CheckMark] = ui::toVec4(ui::color::Accent);
    col[ImGuiCol_SliderGrab] = ui::toVec4(ui::color::Accent);
    col[ImGuiCol_SliderGrabActive] = ui::toVec4(ui::color::AccentHover);
    col[ImGuiCol_Button] = ui::toVec4(ui::color::Card);
    col[ImGuiCol_ButtonHovered] = ui::toVec4(ui::color::CardHover);
    col[ImGuiCol_ButtonActive] = ui::toVec4(ui::color::CardActive);
    col[ImGuiCol_Header] = ui::toVec4(ui::color::Card);
    col[ImGuiCol_HeaderHovered] = ui::toVec4(ui::color::CardHover);
    col[ImGuiCol_HeaderActive] = ui::toVec4(ui::color::CardActive);
    col[ImGuiCol_TextSelectedBg] = ui::toVec4(ui::color::AccentSoft);
    col[ImGuiCol_NavHighlight] = ui::toVec4(ui::color::Accent);
    col[ImGuiCol_ModalWindowDimBg] = c(0x04060A, 0.74f);
    col[ImGuiCol_DragDropTarget] = ui::toVec4(ui::color::Accent);
}

}  // namespace

int main(int argc, char** argv) {
    SDL_SetMainReady();

    mb::App::Options options;
    const char* backendEnv = std::getenv("BTY_MIDI_BACKEND");
    if (backendEnv != nullptr && backendEnv[0] != '\0') {
        const std::string envBackend = backendEnv;
        if (envBackend == "pipewire" || envBackend == "pw") {
            options.backend = mb::App::MidiBackend::Pipewire;
            options.backendSpecified = true;
        } else if (envBackend == "alsa") {
            options.backend = mb::App::MidiBackend::Alsa;
            options.backendSpecified = true;
        }
    }
    auto selectBackend = [&](const std::string& value) -> bool {
        if (value == "pipewire" || value == "pw") {
            options.backend = mb::App::MidiBackend::Pipewire;
            options.backendSpecified = true;
            return true;
        }
        if (value == "alsa") {
            options.backend = mb::App::MidiBackend::Alsa;
            options.backendSpecified = true;
            return true;
        }
        return false;
    };
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            printUsage(argv[0]);
            return 0;
        }
        if (arg == "-v" || arg == "--version") {
            printVersion();
            return 0;
        }
        if (arg == "--demo") {
            options.forceDemo = true;
            continue;
        }
        if (arg == "--no-auto-connect") {
            options.noAutoConnect = true;
            continue;
        }
        if (arg == "--pipewire") {
            options.backend = mb::App::MidiBackend::Pipewire;
            options.backendSpecified = true;
            continue;
        }
        if (arg == "--alsa") {
            options.backend = mb::App::MidiBackend::Alsa;
            options.backendSpecified = true;
            continue;
        }
        if (arg == "--backend") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "brutality: --backend requires a name (alsa or pipewire)\n");
                return 2;
            }
            const std::string value = argv[++i];
            if (!selectBackend(value)) {
                std::fprintf(stderr, "brutality: unknown MIDI backend '%s' (expected alsa or pipewire)\n",
                             value.c_str());
                return 2;
            }
            continue;
        }
        if (arg.rfind("--backend=", 0) == 0) {
            const std::string value = arg.substr(10);
            if (!selectBackend(value)) {
                std::fprintf(stderr, "brutality: unknown MIDI backend '%s' (expected alsa or pipewire)\n",
                             value.c_str());
                return 2;
            }
            continue;
        }
        if (arg == "--open") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "brutality: --open requires a file path\n");
                return 2;
            }
            options.openFile = argv[++i];
            continue;
        }
        if (arg.rfind("--open=", 0) == 0) {
            options.openFile = arg.substr(7);
            continue;
        }
        if (!arg.empty() && arg[0] == '-' && arg != "-") {
            std::fprintf(stderr, "brutality: unknown option '%s'\nTry '%s --help'.\n", arg.c_str(), argv[0]);
            return 2;
        }
        // Positional argument: treat as a file to open.
        if (options.openFile.empty()) options.openFile = arg;
    }

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
        std::fprintf(stderr, "brutality: SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 1);
    SDL_SetHint(SDL_HINT_VIDEO_X11_NET_WM_BYPASS_COMPOSITOR, "0");

    // Fit the initial window inside the usable desktop area on smaller displays.
    int windowWidth = kInitialWidth;
    int windowHeight = kInitialHeight;
    SDL_Rect usableBounds{};
    if (SDL_GetDisplayUsableBounds(0, &usableBounds) == 0 && usableBounds.w > 0 && usableBounds.h > 0) {
        windowWidth = std::min(kInitialWidth, std::max(1, usableBounds.w - 40));
        windowHeight = std::min(kInitialHeight, std::max(1, usableBounds.h - 60));
    }

    const Uint32 windowFlags = SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
    SDL_Window* window = SDL_CreateWindow("Brutality - MicroBrute sequence editor", SDL_WINDOWPOS_CENTERED,
                                          SDL_WINDOWPOS_CENTERED, windowWidth, windowHeight, windowFlags);
    if (window == nullptr) {
        std::fprintf(stderr, "brutality: SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    SDL_SetWindowMinimumSize(window, std::min(kMinWidth, windowWidth), std::min(kMinHeight, windowHeight));
    if (SDL_Surface* icon = makeAppIcon()) {
        SDL_SetWindowIcon(window, icon);
        SDL_FreeSurface(icon);
    }
    SDL_MaximizeWindow(window);

    Uint32 rendererFlags = SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC | SDL_RENDERER_TARGETTEXTURE;
    SDL_Renderer* renderer = SDL_CreateRenderer(window, -1, rendererFlags);
    bool hardwareRenderer = renderer != nullptr;
    if (renderer == nullptr) {
        rendererFlags = SDL_RENDERER_SOFTWARE | SDL_RENDERER_PRESENTVSYNC | SDL_RENDERER_TARGETTEXTURE;
        renderer = SDL_CreateRenderer(window, -1, rendererFlags);
    }
    if (renderer == nullptr) {
        rendererFlags = SDL_RENDERER_SOFTWARE | SDL_RENDERER_TARGETTEXTURE;
        renderer = SDL_CreateRenderer(window, -1, rendererFlags);
    }
    if (renderer == nullptr) {
        std::fprintf(stderr, "brutality: SDL_CreateRenderer failed: %s\n", SDL_GetError());
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, 11, 13, 16, 255);
    SDL_RenderClear(renderer);
    SDL_RenderPresent(renderer);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;  // lets text inputs receive keys
    io.ConfigInputTextCursorBlink = true;
    io.ConfigWindowsMoveFromTitleBarOnly = true;

    applyStyle();
    ui::loadFonts();

    if (!ImGui_ImplSDL2_InitForSDLRenderer(window, renderer)) {
        std::fprintf(stderr, "brutality: failed to initialise the SDL2 ImGui backend\n");
        ImGui::DestroyContext();
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    if (!ImGui_ImplSDLRenderer2_Init(renderer)) {
        std::fprintf(stderr, "brutality: failed to initialise the SDL_Renderer ImGui backend\n");
        ImGui_ImplSDL2_Shutdown();
        ImGui::DestroyContext();
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    int exitCode = 0;
    {
        mb::App app(options);
        app.setWindow(window);
        SDL_StartTextInput();
        const Uint32 windowId = SDL_GetWindowID(window);
        bool running = true;
        while (running) {
            const Uint64 frameStart = SDL_GetTicks64();
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                ImGui_ImplSDL2_ProcessEvent(&event);
                switch (event.type) {
                    case SDL_QUIT:
                        app.requestQuit();
                        break;
                    case SDL_WINDOWEVENT:
                        if (event.window.windowID == windowId && event.window.event == SDL_WINDOWEVENT_CLOSE) {
                            app.requestQuit();
                        }
                        break;
                    case SDL_DROPFILE:
                        if (event.drop.file != nullptr) {
                            app.onFileDropped(event.drop.file);
                            SDL_free(event.drop.file);
                        }
                        break;
                    default:
                        break;
                }
            }
            if (app.quitRequested()) break;

            // Skip rendering while minimised so we do not spin on a 0x0 window.
            if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) {
                SDL_Delay(16);
                continue;
            }

            ImGui_ImplSDLRenderer2_NewFrame();
            ImGui_ImplSDL2_NewFrame();
            ImGui::NewFrame();
            app.renderFrame();
            ImGui::Render();

            SDL_SetRenderDrawColor(renderer, 11, 13, 16, 255);
            SDL_RenderClear(renderer);
            ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), renderer);
            SDL_RenderPresent(renderer);

            // PresentVSync is a no-op on some software/headless drivers; keep the
            // UI at a sensible frame rate without busy-spinning.
            const Uint64 elapsed = SDL_GetTicks64() - frameStart;
            const Uint64 minFrameMs = hardwareRenderer ? 6 : 12;
            if (elapsed < minFrameMs) SDL_Delay(static_cast<Uint32>(minFrameMs - elapsed));
        }
        SDL_StopTextInput();
    }

    ImGui_ImplSDLRenderer2_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return exitCode;
}
