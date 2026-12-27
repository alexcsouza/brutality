#include <SDL.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "app.h"
#include "ui_shared.h"

namespace mb {

namespace {

using namespace ui;
using namespace uid;

constexpr const char* kWindowFlagsName = "Brutality";

void logTagColors(LogLevel level, ImU32& bg, ImU32& fg) {
    switch (level) {
        case LogLevel::Info:
            bg = color::BlueSoft;
            fg = color::Blue;
            break;
        case LogLevel::Tx:
            bg = color::AccentSoft;
            fg = color::AccentText;
            break;
        case LogLevel::Rx:
            bg = color::GreenSoft;
            fg = color::Green;
            break;
        case LogLevel::Error:
            bg = color::RedSoft;
            fg = color::Red;
            break;
    }
}

const char* logTag(LogLevel level) {
    switch (level) {
        case LogLevel::Info:
            return "INFO";
        case LogLevel::Tx:
            return "TX";
        case LogLevel::Rx:
            return "RX";
        case LogLevel::Error:
            return "ERR";
    }
    return "INFO";
}

}  // namespace

bool App::modalOpen() const {
    return ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
}

void App::renderFrame() {
    using namespace ui;
    using namespace uid;

    OpResult result;
    while (engine_.pollResult(result)) handleResult(result);

    std::vector<uint8_t> midiInput;
    while (engine_.pollMidiInput(midiInput)) handleIncomingMidi(midiInput);

    panelDropRects_.clear();

    // Reflect current file information in the native window title.
    if (window_ != nullptr) {
        std::string docName = currentFile_.empty()
                                  ? "Untitled project"
                                  : std::filesystem::path(currentFile_).filename().string();
        if (docDirty_) docName += " *";
        const std::string title = "Brutality - " + docName;
        if (title != windowTitle_) {
            windowTitle_ = title;
            SDL_SetWindowTitle(window_, windowTitle_.c_str());
        }
    }

    if (!droppedFiles_.empty() && !isBusy() && !modalOpen()) {
        const std::string path = droppedFiles_.front();
        droppedFiles_.erase(droppedFiles_.begin());
        requestOpenFromDrop(path);
    }

    serviceSynthNote();
    updatePlayback();

    handleShortcuts();
    handleKeyboardInput();

    const uint64_t now = nowMs();
    toasts_.erase(std::remove_if(toasts_.begin(), toasts_.end(),
                                 [&](const ToastItem& t) { return t.expiresAtMs <= now; }),
                  toasts_.end());

    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(display);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::Begin("##bty_root", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground);
    ImGui::PopStyleVar(3);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(0.0f, 0.0f), display, color::Bg);
    // Soft warm glow under the top bar.
    dl->AddRectFilledMultiColor(ImVec2(0.0f, kTopH), ImVec2(display.x * 0.6f, kTopH + 220.0f),
                                rgb(0xFF5C35, 0.040f), rgb(0xFF5C35, 0.0f), rgb(0xFF5C35, 0.0f),
                                rgb(0xFF5C35, 0.0f));

    renderTopBar(display.x, kTopH);

    // Fixed header/footer with a vertically scrollable main content region.
    const float padY = 16.0f;
    const float mainH = std::max(1.0f, display.y - kTopH - kFootH);
    ImGui::SetCursorScreenPos(ImVec2(0.0f, kTopH));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
    ImGui::BeginChild("main_content", ImVec2(display.x, mainH), false,
                      ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_AlwaysVerticalScrollbar);
    ImGui::PopStyleVar(2);

    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float contentW = std::max(1.0f, avail.x);
    const float viewportH = std::max(1.0f, avail.y);

    // Responsive column widths: keep all three panes inside the horizontal screen width.
    const float usableW = std::max(1.0f, contentW - 2.0f * kPad - 2.0f * kGap);
    float leftW = leftPaneWidth_ > 0.0f ? leftPaneWidth_ : std::clamp(contentW * 0.19f, 180.0f, kLeftW);
    float rightW = rightPaneWidth_ > 0.0f ? rightPaneWidth_ : std::clamp(contentW * 0.21f, 205.0f, kRightW);
    leftW = std::clamp(leftW, 150.0f, std::max(150.0f, usableW * 0.45f));
    rightW = std::clamp(rightW, 170.0f, std::max(170.0f, usableW * 0.45f));
    const float minCenterW = 300.0f;
    if (usableW - leftW - rightW < minCenterW) {
        const float deficit = minCenterW - (usableW - leftW - rightW);
        const float slackLeft = std::max(0.0f, leftW - 160.0f);
        const float slackRight = std::max(0.0f, rightW - 180.0f);
        const float totalSlack = slackLeft + slackRight;
        if (totalSlack > 0.0f) {
            const float take = std::min(deficit, totalSlack);
            leftW -= take * (slackLeft / totalSlack);
            rightW -= take * (slackRight / totalSlack);
        }
    }
    float centerW = std::max(160.0f, usableW - leftW - rightW);
    if (leftW + centerW + rightW > usableW) {
        const float scale = usableW / (leftW + centerW + rightW);
        leftW *= scale;
        centerW *= scale;
        rightW *= scale;
    }

    // Content has a natural minimum height; taller viewports stretch the panes to fill.
    const float minPaneH = rightW < 294.0f ? 860.0f : 800.0f;
    const float paneH = std::max(viewportH - 2.0f * padY, minPaneH);
    const float totalH = paneH + 2.0f * padY;

    const float baseY = origin.y + padY;
    const float sidebarX = origin.x + kPad;
    const float centerX = sidebarX + leftW + kGap;
    const float inspectorX = origin.x + contentW - kPad - rightW;
    renderSidebar(sidebarX, baseY, leftW, paneH);
    renderCenter(centerX, baseY, centerW, paneH);
    renderInspector(inspectorX, baseY, rightW, paneH);

    // Draggable splitters in the gaps around the center editor.
    {
        ImDrawList* contentDl = ImGui::GetWindowDrawList();
        const float midY = baseY + paneH * 0.5f;
        auto resizeHandle = [&](const char* id, float x, bool rightSide, const char* tooltip) {
            ImGui::PushID(id);
            const float hitW = 14.0f;
            ImGui::SetCursorScreenPos(ImVec2(x - hitW * 0.5f, baseY));
            ImGui::InvisibleButton("##resize", ImVec2(hitW, paneH));
            const bool hovered = ImGui::IsItemHovered();
            const bool active = ImGui::IsItemActive();
            if (hovered || active) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            if (active && ImGui::IsMouseDown(0)) {
                const float dx = ImGui::GetIO().MouseDelta.x;
                if (!rightSide) {
                    const float maxW = std::max(150.0f, usableW - rightW - minCenterW);
                    leftW = std::clamp(leftW + dx, 150.0f, maxW);
                    if (leftPaneWidth_ != leftW) layoutConfigDirty_ = true;
                    leftPaneWidth_ = leftW;
                } else {
                    const float maxW = std::max(170.0f, usableW - leftW - minCenterW);
                    rightW = std::clamp(rightW - dx, 170.0f, maxW);
                    if (rightPaneWidth_ != rightW) layoutConfigDirty_ = true;
                    rightPaneWidth_ = rightW;
                }
            }
            if (hovered && ImGui::IsMouseDoubleClicked(0)) {
                if (!rightSide) leftPaneWidth_ = 0.0f;
                else rightPaneWidth_ = 0.0f;
                layoutConfigDirty_ = true;
            }
            if (ImGui::IsItemHovered() && !active) ImGui::SetTooltip("%s", tooltip);

            const ImU32 gripCol = active ? color::Accent
                                         : (hovered ? color::AccentText : withAlpha(color::BorderStrong, 0.85f));
            contentDl->AddRectFilled(ImVec2(x - 2.0f, midY - 28.0f), ImVec2(x + 2.0f, midY + 28.0f), gripCol, 2.0f);
            if (hovered || active) {
                contentDl->AddCircleFilled(ImVec2(x, midY - 10.0f), 1.4f, color::OnAccent, 8);
                contentDl->AddCircleFilled(ImVec2(x, midY), 1.4f, color::OnAccent, 8);
                contentDl->AddCircleFilled(ImVec2(x, midY + 10.0f), 1.4f, color::OnAccent, 8);
            }
            ImGui::PopID();
        };
        resizeHandle("left_resize", sidebarX + leftW + kGap * 0.5f, false,
                     "Drag to resize the left container · double-click to reset");
        resizeHandle("right_resize", inspectorX - kGap * 0.5f, true,
                     "Drag to resize the right container · double-click to reset");
    }
    processPanelDragAndDrop();

    // Give the main content child its vertical scroll extent.
    ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + totalH));
    ImGui::Dummy(ImVec2(1.0f, 1.0f));
    ImGui::EndChild();

    if (layoutConfigDirty_ && !ImGui::IsMouseDown(0)) {
        saveLayoutConfig();
        layoutConfigDirty_ = false;
    }

    renderFooter(display.x, kFootH);
    renderToasts();
    renderModals();

    ImGui::End();
}

void App::handleShortcuts() {
    ImGuiIO& io = ImGui::GetIO();
    if (modalOpen()) return;

    const bool ctrl = io.KeyCtrl;
    const bool shift = io.KeyShift;

    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
        if (shift) redo();
        else undo();
        return;
    }
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Y, false)) {
        redo();
        return;
    }
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) {
        requestOpenDialog();
        return;
    }
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
        if (shift) requestSaveAs();
        else requestSave();
        return;
    }
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_R, false)) {
        requestReadAll();
        return;
    }
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Q, false)) {
        requestQuit();
        return;
    }
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_N, false)) {
        requestNewProject();
        return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_F1, false)) {
        helpPopupRequested_ = true;
        return;
    }
    if (io.WantTextInput) return;
    if (ctrl && !shift && !io.KeyAlt && !io.KeySuper) {
        if (ImGui::IsKeyPressed(ImGuiKey_X, false)) {
            cutSelection();
            return;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_C, false)) {
            copySelection();
            return;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_V, false)) {
            pasteClipboard();
            return;
        }
    }
    if (ctrl || io.KeyAlt || io.KeySuper) return;

    if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) {
        togglePlayPause();
        return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        if (playState_ != PlayState::Stopped) stopPlayback();
        return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) {
        auditionSelectedNote();
        return;
    }

    if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true) || ImGui::IsKeyPressed(ImGuiKey_RightArrow, true)) {
        const int dir = ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true) ? -1 : 1;
        if (shift) {
            selectSlot((selectedSlot_ + dir + kNumSequences) % kNumSequences);
        } else {
            selectStep(selectedStep_ + dir);
        }
        return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, true) || ImGui::IsKeyPressed(ImGuiKey_DownArrow, true)) {
        const int dir = ImGui::IsKeyPressed(ImGuiKey_UpArrow, true) ? 1 : -1;
        adjustSelectedNote(shift ? dir * 12 : dir);
        return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_X, false) || ImGui::IsKeyPressed(ImGuiKey_Delete, false) ||
        ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) {
        toggleStepRest(selectedSlot_, selectedStep_);
        return;
    }
    static const ImGuiKey digitKeys[8] = {ImGuiKey_1, ImGuiKey_2, ImGuiKey_3, ImGuiKey_4,
                                          ImGuiKey_5, ImGuiKey_6, ImGuiKey_7, ImGuiKey_8};
    for (int i = 0; i < 8; ++i) {
        if (ImGui::IsKeyPressed(digitKeys[i], false)) {
            selectSlot(i);
            return;
        }
    }
}

// ---------------------------------------------------------------------------
// Top bar
// ---------------------------------------------------------------------------

void App::renderTopBar(float width, float height) {
    using namespace ui;
    using namespace uid;

    const float top = kMenuBarH;
    const float barH = std::max(1.0f, height - kMenuBarH);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(0.0f, 0.0f), ImVec2(width, height), color::TopBar);
    dl->AddLine(ImVec2(0.0f, height - 0.5f), ImVec2(width, height - 0.5f), color::BorderSoft, 1.0f);

    renderMainMenu(width, height);

    if (toolbarsVisible_) renderToolbars(width, top, barH);

}

// ---------------------------------------------------------------------------
// Header toolbars (File / Edit / Device / Info)
// ---------------------------------------------------------------------------

void App::renderToolbars(float width, float top, float barH) {
    using namespace ui;
    using namespace uid;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const bool narrow = width < 900.0f;
    const bool compact = width < 1100.0f;
    const bool showLabels = !compact && width >= 1250.0f;
    const float btnSize = narrow ? 20.0f : (compact ? 24.0f : 30.0f);
    const float btnGap = narrow ? 1.0f : (compact ? 2.0f : 4.0f);
    const float sepW = narrow ? 4.0f : (compact ? 5.0f : 7.0f);
    const float groupPad = narrow ? 2.0f : (compact ? 3.0f : 6.0f);
    const float gripW = narrow ? 6.0f : (compact ? 8.0f : 14.0f);
    const float groupGap = narrow ? 4.0f : (compact ? 5.0f : 8.0f);
    const float groupH = narrow ? 30.0f : (compact ? 36.0f : 42.0f);
    const float groupY = top + (barH - groupH) * 0.5f;
    const float btnY = groupY + (groupH - btnSize) * 0.5f;
    const float iconSize = narrow ? 10.0f : (compact ? 11.5f : 14.0f);
    const float pillW = narrow ? 64.0f : (compact ? 72.0f : (showLabels ? 190.0f : 165.0f));
    const float pillH = narrow ? 24.0f : (compact ? 28.0f : 36.0f);
    const float pillY = groupY + (groupH - pillH) * 0.5f;

    auto toolbarTitle = [](const std::string& id) -> const char* {
        if (id == "file") return "File";
        if (id == "edit") return "Edit";
        if (id == "device") return "Device";
        if (id == "info") return "Info";
        return "Toolbar";
    };
    auto toolbarLabel = [](const std::string& id) -> const char* {
        if (id == "file") return "FILE";
        if (id == "edit") return "EDIT";
        if (id == "device") return "DEVICE";
        if (id == "info") return "INFO";
        return "";
    };

    // Count visible elements per toolbar to compute widths consistently.
    auto rowWidth = [&](int buttons, int seps) {
        const int elements = buttons + seps;
        return static_cast<float>(buttons) * btnSize + static_cast<float>(seps) * sepW +
               static_cast<float>(elements) * btnGap;
    };
    auto groupWidth = [&](const std::string& id) {
        float content = 0.0f;
        if (id == "file") content = rowWidth(4, 1);
        else if (id == "edit") content = rowWidth(11, 2);
        else if (id == "device") content = pillW + rowWidth(3, 0);
        else if (id == "info") content = rowWidth(2, 0);
        float labelArea = 0.0f;
        if (showLabels) labelArea = spacedWidth(toolbarLabel(id), fonts.monoSmall, 1.0f) + 5.0f;
        return groupPad + gripW + labelArea + content - btnGap + groupPad;
    };

    struct ToolbarRect {
        std::string id;
        float x = 0.0f;
        float y = 0.0f;
        float w = 0.0f;
        float h = 0.0f;
    };
    std::vector<ToolbarRect> rects;

    const bool editable = canEdit();
    const Sequence& selectedSeq = project_[static_cast<size_t>(selectedSlot_)];
    const bool hasSelectedStep =
        editable && !selectedSeq.empty() && selectedStep_ >= 0 && selectedStep_ < selectedSeq.length;
    const int modifiedCount = pendingToDeviceCount();
    std::string sendTooltip = modifiedCount > 0
                                  ? "Send modified sequences to the MicroBrute (" + std::to_string(modifiedCount) + ")"
                                  : "Send the selected sequence to the MicroBrute";

    float x = 10.0f;
    for (const std::string& id : toolbarOrder_) {
        if (id != "file" && id != "edit" && id != "device" && id != "info") continue;
        const float groupW = groupWidth(id);
        const ImVec2 gp(x, groupY);
        const ImVec2 gs(groupW, groupH);
        const bool draggingThis = dragToolbarId_ == id;
        dl->AddRectFilled(gp, ImVec2(gp.x + gs.x, gp.y + gs.y), color::PanelRaised, 10.0f);
        dl->AddRect(ImVec2(gp.x + 0.5f, gp.y + 0.5f), ImVec2(gp.x + gs.x - 0.5f, gp.y + gs.y - 0.5f),
                    draggingThis ? color::AccentBorder : color::Border, 10.0f, 0, 1.0f);
        rects.push_back(ToolbarRect{id, x, groupY, groupW, groupH});

        // Drag grip.
        {
            const ImVec2 gripPos(x + groupPad, groupY + (groupH - 20.0f) * 0.5f);
            ImGui::SetCursorScreenPos(gripPos);
            ImGui::PushID(("toolbar_grip_" + id).c_str());
            ImGui::InvisibleButton("##grip", ImVec2(gripW, 20.0f));
            const bool hovered = ImGui::IsItemHovered();
            const bool active = ImGui::IsItemActive();
            if (hovered || active) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (active && ImGui::IsMouseDragging(0, 4.0f)) dragToolbarId_ = id;
            if (hovered && dragToolbarId_.empty()) {
                ImGui::SetTooltip("Drag to reorder the %s toolbar", toolbarTitle(id));
            }
            const ImU32 dotCol = draggingThis ? color::Accent : (hovered ? color::TextSoft : color::TextMuted);
            const float cx = gripPos.x + gripW * 0.5f;
            const float cy = gripPos.y + 10.0f;
            for (int row = -1; row <= 1; ++row) {
                for (int col = -1; col <= 1; col += 2) {
                    if (compact && col > 0) continue;
                    dl->AddCircleFilled(ImVec2(cx + static_cast<float>(col) * 2.0f,
                                               cy + static_cast<float>(row) * 4.0f),
                                        1.2f, dotCol, 8);
                }
            }
            ImGui::PopID();
        }

        float cx = x + groupPad + gripW;
        if (showLabels) {
            const char* label = toolbarLabel(id);
            drawSpaced(dl, ImVec2(cx, groupY + (groupH - fonts.monoSmall->FontSize) * 0.5f - 0.5f),
                       color::TextMuted, label, fonts.monoSmall, 1.0f);
            cx += spacedWidth(label, fonts.monoSmall, 1.0f) + 5.0f;
        }

        auto toolButton = [&](const char* buttonId, Icon icon, const char* tooltip, bool enabled,
                              ButtonVariant variant = ButtonVariant::Secondary, bool selected = false) -> bool {
            ButtonOptions opts;
            opts.variant = variant;
            opts.icon = icon;
            opts.iconSize = iconSize;
            opts.enabled = enabled;
            opts.selected = selected;
            opts.tooltip = tooltip;
            ImGui::SetCursorScreenPos(ImVec2(cx, btnY));
            const bool clicked = button(buttonId, std::string(), ImVec2(btnSize, btnSize), opts);
            cx += btnSize + btnGap;
            return clicked;
        };
        auto drawSeparator = [&]() {
            const float lx = cx + sepW * 0.5f;
            dl->AddLine(ImVec2(lx, groupY + 10.0f), ImVec2(lx, groupY + groupH - 10.0f), color::BorderSoft, 1.0f);
            cx += sepW + btnGap;
        };

        ImGui::PushID(id.c_str());
        if (id == "file") {
            if (toolButton("new", Icon::Plus, "New project (Ctrl+N)", editable)) requestNewProject();
            if (toolButton("open", Icon::Folder, "Open .mbseq file (Ctrl+O)", editable)) requestOpenDialog();
            if (toolButton("save", Icon::Save, "Save file (Ctrl+S)", editable)) requestSave();
            drawSeparator();
            if (toolButton("preferences", Icon::Preferences, "Preferences", true)) preferencesPopupRequested_ = true;
        } else if (id == "edit") {
            if (toolButton("cut", Icon::Cut, "Cut selected step (Ctrl+X)", hasSelectedStep)) cutSelection();
            if (toolButton("copy", Icon::Copy, "Copy selected step (Ctrl+C)", hasSelectedStep)) copySelection();
            if (toolButton("paste", Icon::Paste, "Paste step (Ctrl+V)", editable && hasStepClipboard_)) pasteClipboard();
            drawSeparator();
            if (toolButton("move_left", Icon::MoveLeft, "Move selected step left",
                           hasSelectedStep && selectedStep_ > 0)) {
                moveSelectedStep(-1);
            }
            if (toolButton("move_right", Icon::MoveRight, "Move selected step right",
                           hasSelectedStep && selectedStep_ + 1 < selectedSeq.length)) {
                moveSelectedStep(1);
            }
            if (toolButton("pan_left", Icon::PanLeft, "Pan sequence left",
                           editable && selectedSeq.length > 1)) {
                panSequence(-1);
            }
            if (toolButton("pan_right", Icon::PanRight, "Pan sequence right",
                           editable && selectedSeq.length > 1)) {
                panSequence(1);
            }
            drawSeparator();
            if (toolButton("insert", Icon::Plus, "Insert rest at selected step", editable)) insertStepAtSelection();
            if (toolButton("delete", Icon::Trash, "Delete selected step", hasSelectedStep)) deleteStepAtSelection();
        } else if (id == "device") {
            const ImVec2 devPos(cx, pillY);
            const ImVec2 devSize(pillW, pillH);
            const MidiPortInfo* info = selectedPortInfo();

            if (connected_) {
                dl->AddRectFilled(devPos, ImVec2(devPos.x + pillW, devPos.y + pillH), color::PanelRaised, 9.0f);
                dl->AddRect(ImVec2(devPos.x + 0.5f, devPos.y + 0.5f),
                            ImVec2(devPos.x + pillW - 0.5f, devPos.y + pillH - 0.5f),
                            withAlpha(color::Green, 0.32f), 9.0f, 0, 1.0f);
                const ImVec2 dotC(devPos.x + 12.0f, devPos.y + pillH * 0.5f);
                dl->AddCircleFilled(dotC, 6.0f, withAlpha(color::Green, 0.16f), 20);
                dl->AddCircleFilled(dotC, 3.2f, color::Green, 16);
                const std::string title = fitText(fonts.bodyMed, connectedPortLabel_, pillW - 26.0f);
                drawText(dl, ImVec2(devPos.x + 22.0f,
                                    devPos.y + (narrow ? (pillH - fonts.bodyMed->FontSize) * 0.5f - 0.5f
                                                       : (compact ? 1.5f : 4.0f))),
                         color::Text, title, fonts.bodyMed);
                if (!narrow) {
                    const std::string sub = isDemoConnected() ? "Demo device  ·  Firmware " + firmware_
                                                               : "Connected  ·  Firmware " + firmware_;
                    drawText(dl, ImVec2(devPos.x + 22.0f, devPos.y + (compact ? 15.0f : 21.0f)), color::TextDim,
                             fitText(fonts.small, sub, pillW - 28.0f), fonts.small);
                }
            } else {
                ImGui::PushID("device_selector");
                const bool clicked = hitBox("select", devPos, devSize);
                const bool hovered = ImGui::IsItemHovered();
                if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                const bool canOpen = !isBusy();
                const ImU32 bg = hovered && canOpen ? color::CardHover : color::PanelRaised;
                dl->AddRectFilled(devPos, ImVec2(devPos.x + pillW, devPos.y + pillH), bg, 9.0f);
                dl->AddRect(ImVec2(devPos.x + 0.5f, devPos.y + 0.5f),
                            ImVec2(devPos.x + pillW - 0.5f, devPos.y + pillH - 0.5f),
                            hovered && canOpen ? color::BorderStrong : color::Border, 9.0f, 0, 1.0f);
                const ImU32 dotCol = connecting_ ? color::Amber : color::TextMuted;
                const ImVec2 dotC(devPos.x + 12.0f, devPos.y + pillH * 0.5f);
                dl->AddCircleFilled(dotC, 3.2f, dotCol, 16);
                const std::string title =
                    info != nullptr ? fitText(fonts.bodyMed, portLabel(*info), pillW - 38.0f) : "No MIDI ports";
                drawText(dl, ImVec2(devPos.x + 22.0f,
                                    devPos.y + (narrow ? (pillH - fonts.bodyMed->FontSize) * 0.5f - 0.5f
                                                       : (compact ? 1.5f : 4.0f))),
                         color::Text, title, fonts.bodyMed);
                if (!narrow) {
                    const std::string sub = connecting_ ? "Opening MIDI port..."
                                                        : (info != nullptr && info->isDemo
                                                               ? "Built-in virtual device"
                                                               : (info != nullptr && info->isPipewire
                                                                      ? "PipeWire MIDI port"
                                                                      : "ALSA sequencer MIDI port"));
                    drawText(dl, ImVec2(devPos.x + 22.0f, devPos.y + (compact ? 15.0f : 21.0f)), color::TextDim,
                             fitText(fonts.small, sub, pillW - 28.0f), fonts.small);
                }
                drawIcon(dl, Icon::ChevronDown, ImVec2(devPos.x + pillW - 13.0f, devPos.y + pillH * 0.5f), 9.0f,
                         hovered ? color::TextSoft : color::TextDim, 1.7f);
                if (clicked && canOpen) {
                    refreshPorts();
                    ImGui::OpenPopup("##port_menu");
                }

                // Port menu.
                const int count = static_cast<int>(ports_.size());
                const float rowH = 48.0f;
                const float popupW = std::max(pillW + 70.0f, 360.0f);
                const float hintH = 34.0f;
                const float backendH = 32.0f;
                ImGui::SetNextWindowPos(
                    ImVec2(std::max(8.0f, std::min(devPos.x, width - popupW - 14.0f)), kTopH - 4.0f),
                    ImGuiCond_Appearing);
                ImGui::SetNextWindowSize(
                    ImVec2(popupW + 16.0f, 16.0f + static_cast<float>(count) * rowH + backendH + hintH),
                    ImGuiCond_Always);
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 8.0f));
                ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 13.0f);
                ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
                ImGui::PushStyleColor(ImGuiCol_PopupBg, color::PanelRaised);
                ImGui::PushStyleColor(ImGuiCol_Border, color::Border);
                if (ImGui::BeginPopup("##port_menu")) {
                    ImDrawList* pdl = ImGui::GetWindowDrawList();
                    const ImVec2 base = ImGui::GetCursorScreenPos();
                    const float rowW = popupW;
                    for (int i = 0; i < count; ++i) {
                        const MidiPortInfo& port = ports_[static_cast<size_t>(i)];
                        const ImVec2 rp(base.x, base.y + static_cast<float>(i) * rowH);
                        ImGui::SetCursorScreenPos(rp);
                        ImGui::PushID(i);
                        const bool rowClicked = ImGui::InvisibleButton("port_row", ImVec2(rowW, rowH - 2.0f));
                        const bool rowHovered = ImGui::IsItemHovered();
                        if (rowHovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                        const bool isSelected = i == selectedPort_;
                        if (isSelected) {
                            pdl->AddRectFilled(rp, ImVec2(rp.x + rowW, rp.y + rowH - 2.0f), color::AccentSoft, 9.0f);
                            pdl->AddRect(ImVec2(rp.x + 0.5f, rp.y + 0.5f),
                                         ImVec2(rp.x + rowW - 0.5f, rp.y + rowH - 2.5f), color::AccentBorder, 9.0f,
                                         0, 1.0f);
                        } else if (rowHovered) {
                            pdl->AddRectFilled(rp, ImVec2(rp.x + rowW, rp.y + rowH - 2.0f), color::Card, 9.0f);
                        }
                        const ImU32 dotCol =
                            port.isDemo ? color::Amber : (port.isMicroBrute ? color::Green : color::TextDim);
                        pdl->AddCircleFilled(ImVec2(rp.x + 15.0f, rp.y + 23.0f), 3.6f, dotCol, 16);
                        const char* typeLabel = port.isDemo ? "DEMO" : (port.isMicroBrute ? "MICROBRUTE" : "");
                        const std::string typeText = typeLabel;
                        const ImU32 pillBg = port.isDemo ? color::AmberSoft : color::GreenSoft;
                        const ImU32 pillFg = port.isDemo ? color::Amber : color::Green;
                        float pillWidthValue = 0.0f;
                        if (!typeText.empty()) pillWidthValue = pillWidth(typeText, fonts.monoSmall) + 2.0f;
                        const float rightLimit = rp.x + rowW - 10.0f - (isSelected ? 20.0f : 0.0f) -
                                                 (pillWidthValue > 0.0f ? pillWidthValue + 8.0f : 0.0f);
                        std::string title = portLabel(port);
                        title = fitText(fonts.bodyMed, title, std::max(60.0f, rightLimit - (rp.x + 28.0f)));
                        drawText(pdl, ImVec2(rp.x + 28.0f, rp.y + 5.0f), color::Text, title, fonts.bodyMed);
                        const std::string portSub =
                            port.isDemo ? "Works without hardware - patterns stay in this app"
                                        : port.id + (port.isPipewire ? "  ·  PipeWire MIDI port"
                                                                     : "  ·  ALSA MIDI port");
                        const std::string sub =
                            fitText(fonts.small, portSub, std::max(60.0f, rightLimit - (rp.x + 28.0f)));
                        drawText(pdl, ImVec2(rp.x + 28.0f, rp.y + 24.0f), color::TextDim, sub, fonts.small);
                        if (!typeText.empty()) {
                            drawPill(pdl,
                                     ImVec2(rp.x + rowW - 10.0f - pillWidthValue - (isSelected ? 22.0f : 0.0f),
                                            rp.y + 13.0f),
                                     typeText, pillBg, pillFg, fonts.monoSmall, 19.0f);
                        }
                        if (isSelected) {
                            drawIcon(pdl, Icon::Check, ImVec2(rp.x + rowW - 16.0f, rp.y + 22.0f), 12.0f,
                                     color::AccentText, 2.0f);
                        }
                        if (rowClicked) {
                            selectedPort_ = i;
                            ImGui::CloseCurrentPopup();
                            statusIsError_ = false;
                            statusMessage_ = "Selected " + portLabel(port);
                        }
                        ImGui::PopID();
                    }
                    // MIDI backend switch.
                    {
                        const ImVec2 backendPos(base.x + 8.0f, base.y + static_cast<float>(count) * rowH + 4.0f);
                        ImGui::SetCursorScreenPos(backendPos);
                        ImGui::PushID("midi_backend");
                        const bool backendClicked = ImGui::InvisibleButton("toggle", ImVec2(rowW, 24.0f));
                        const bool backendHovered = ImGui::IsItemHovered();
                        if (backendHovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                        pdl->AddRectFilled(backendPos, ImVec2(backendPos.x + rowW, backendPos.y + 24.0f),
                                           backendHovered ? color::CardHover : color::Card, 8.0f);
                        pdl->AddRect(ImVec2(backendPos.x + 0.5f, backendPos.y + 0.5f),
                                     ImVec2(backendPos.x + rowW - 0.5f, backendPos.y + 23.5f),
                                     backendHovered ? color::BorderStrong : color::Border, 8.0f, 0, 1.0f);
                        const std::string backendName = backend_ == MidiBackend::Pipewire ? "PipeWire" : "ALSA";
                        const std::string backendText = "MIDI backend: " + backendName + "  ·  click to switch";
                        drawText(pdl, ImVec2(backendPos.x + 10.0f, backendPos.y + 5.0f), color::TextSoft,
                                 fitText(fonts.small, backendText, rowW - 20.0f), fonts.small);
                        if (backendClicked) {
                            backend_ = backend_ == MidiBackend::Pipewire ? MidiBackend::Alsa : MidiBackend::Pipewire;
                            refreshPorts();
                            const bool pw = backend_ == MidiBackend::Pipewire;
                            statusIsError_ = pw && !pipewireSupportAvailable();
                            statusMessage_ =
                                pw ? (pipewireSupportAvailable() ? "MIDI backend: PipeWire"
                                                                 : "PipeWire support is not available in this build")
                                   : "MIDI backend: ALSA";
                        }
                        ImGui::PopID();
                    }
                    // Hint at the bottom of the menu.
                    const ImVec2 hintPos(base.x + 8.0f,
                                         base.y + static_cast<float>(count) * rowH + backendH + 4.0f);
                    drawIcon(pdl, Icon::Info, ImVec2(hintPos.x + 6.0f, hintPos.y + 7.0f), 11.0f, color::TextMuted,
                             1.4f);
                    drawText(pdl, ImVec2(hintPos.x + 18.0f, hintPos.y), color::TextMuted,
                             fitText(fonts.small,
                                     "Pick a port, then press Connect. MicroBrute USB ports are detected.",
                                     rowW - 20.0f),
                             fonts.small);
                    ImGui::SetCursorScreenPos(ImVec2(base.x, hintPos.y + hintH));
                    ImGui::Dummy(ImVec2(rowW, 1.0f));
                    ImGui::EndPopup();
                }
                ImGui::PopStyleColor(2);
                ImGui::PopStyleVar(3);
                ImGui::PopID();
            }
            cx += pillW + btnGap;

            if (connected_) {
                if (toolButton("connect", Icon::Usb, "Disconnect from the MicroBrute", canEdit() && !disconnecting_)) {
                    disconnectDevice();
                }
            } else {
                if (toolButton("connect", Icon::Usb,
                               "Connect to the selected MIDI port using the MicroBrute SysEx handshake",
                               !isBusy() && selectedPortInfo() != nullptr, ButtonVariant::Primary)) {
                    connectSelected(true);
                }
            }
            if (toolButton("read", Icon::Download, "Read all 8 sequences and clock settings from the MicroBrute (Ctrl+R)",
                           connected_ && canEdit())) {
                requestReadAll();
            }
            if (toolButton("send", Icon::Upload, sendTooltip.c_str(), connected_ && canEdit(),
                           modifiedCount > 0 ? ButtonVariant::OutlineAccent : ButtonVariant::Secondary)) {
                requestSendModifiedOrSelected();
            }
        } else if (id == "info") {
            if (toolButton("logs", Icon::File, "Activity log", true)) logPopupRequested_ = true;
            if (toolButton("shortcuts", Icon::Keyboard, "Show keyboard shortcuts (F1)", true)) helpPopupRequested_ = true;
        }
        ImGui::PopID();

        x += groupW + groupGap;
    }

    // Drag-and-drop reordering of toolbars within the header.
    if (!dragToolbarId_.empty()) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        std::string targetId;
        bool insertAfter = false;
        for (const ToolbarRect& rect : rects) {
            if (rect.id == dragToolbarId_) continue;
            if (mouse.x >= rect.x && mouse.x <= rect.x + rect.w && mouse.y >= rect.y - 6.0f &&
                mouse.y <= rect.y + rect.h + 6.0f) {
                targetId = rect.id;
                insertAfter = mouse.x >= rect.x + rect.w * 0.5f;
                break;
            }
        }
        if (!targetId.empty()) {
            const ToolbarRect* target = nullptr;
            for (const ToolbarRect& rect : rects) {
                if (rect.id == targetId) {
                    target = &rect;
                    break;
                }
            }
            if (target != nullptr) {
                const float lineX = insertAfter ? target->x + target->w + groupGap * 0.5f
                                                : target->x - groupGap * 0.5f;
                ImDrawList* fg = ImGui::GetForegroundDrawList();
                fg->AddRectFilled(ImVec2(lineX - 2.0f, groupY - 4.0f), ImVec2(lineX + 2.0f, groupY + groupH + 4.0f),
                                  withAlpha(color::Accent, 0.30f), 2.0f);
                fg->AddLine(ImVec2(lineX, groupY - 2.0f), ImVec2(lineX, groupY + groupH + 2.0f), color::Accent,
                            2.0f);
            }
        }
        if (!ImGui::IsMouseDown(0)) {
            if (!targetId.empty()) {
                auto sourceIt = std::find(toolbarOrder_.begin(), toolbarOrder_.end(), dragToolbarId_);
                if (sourceIt != toolbarOrder_.end()) {
                    const std::string sourceId = dragToolbarId_;
                    toolbarOrder_.erase(sourceIt);
                    auto targetIt = std::find(toolbarOrder_.begin(), toolbarOrder_.end(), targetId);
                    if (targetIt != toolbarOrder_.end()) {
                        const size_t index = static_cast<size_t>(targetIt - toolbarOrder_.begin()) +
                                             (insertAfter ? 1u : 0u);
                        toolbarOrder_.insert(toolbarOrder_.begin() + static_cast<long>(index), sourceId);
                        layoutConfigDirty_ = true;
                    }
                }
            }
            dragToolbarId_.clear();
        }
    }
}

// ---------------------------------------------------------------------------
// Main menu bar (File / Edit / View / Help)
// ---------------------------------------------------------------------------

void App::renderMainMenu(float width, float height) {
    (void)width;
    (void)height;
    using namespace ui;

    struct PanelMenuEntry {
        const char* label;
        const char* id;
        bool sepBefore;
    };
    static const PanelMenuEntry kPanelEntries[] = {
        {"Sequence Info", "center.header", false},
        {"Player", "center.transport", false},
        {"Step Grid", "center.grid", false},
        {"Pitch Lane", "center.pitch", false},
        {"Inspector", "inspector.step", true},
        {"Clock Settings", "inspector.clock", false},
        {"Shortcuts", "sidebar.shortcuts", false},
        {"Sequences", "sidebar.sequences", false},
        {"Sequence Tools", "inspector.tools", false},
    };

    const bool editable = canEdit();
    const Sequence& selectedSeq = project_[static_cast<size_t>(selectedSlot_)];
    const bool hasSelectedStep =
        editable && !selectedSeq.empty() && selectedStep_ >= 0 && selectedStep_ < selectedSeq.length;

    // Use Dear ImGui's native main menu bar and menu widgets so the menus follow
    // the application's native ImGui window/menu style and behavior.
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(12.0f, 8.0f));
    if (ImGui::BeginMainMenuBar()) {
        // Application icon at the left edge of the menu bar, before the menus.
        {
            ImDrawList* menuDl = ImGui::GetWindowDrawList();
            const ImVec2 menuPos = ImGui::GetWindowPos();
            const ImVec2 menuSize = ImGui::GetWindowSize();
            const float iconSize = 22.0f;
            const ImVec2 iconPos(menuPos.x + 8.0f, menuPos.y + (menuSize.y - iconSize) * 0.5f);
            menuDl->AddRectFilled(iconPos, ImVec2(iconPos.x + iconSize, iconPos.y + iconSize), color::Accent, 6.0f);
            const float heights[4] = {0.34f, 0.62f, 0.88f, 0.48f};
            for (int i = 0; i < 4; ++i) {
                const float h = 11.0f * heights[i];
                const ImVec2 a(iconPos.x + 4.5f + static_cast<float>(i) * 3.8f, iconPos.y + 17.0f - h);
                menuDl->AddRectFilled(a, ImVec2(a.x + 2.2f, iconPos.y + 17.0f), color::OnAccent, 1.0f);
            }
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 30.0f);
        }
        if (ImGui::BeginMenu("File")) {
            if (ImGui::MenuItem("New", "Ctrl+N", false, editable)) requestNewProject();
            if (ImGui::MenuItem("Open", "Ctrl+O", false, editable)) requestOpenDialog();
            if (ImGui::MenuItem("Save", "Ctrl+S", false, editable)) requestSave();
            if (ImGui::MenuItem("Save as...", "Ctrl+Shift+S", false, editable)) requestSaveAs();
            ImGui::Separator();
            if (ImGui::MenuItem("Preferences")) preferencesPopupRequested_ = true;
            ImGui::Separator();
            if (ImGui::MenuItem("Exit", "Ctrl+Q")) requestQuit();
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu("Edit")) {
            if (ImGui::MenuItem("Cut", "Ctrl+X", false, hasSelectedStep)) cutSelection();
            if (ImGui::MenuItem("Copy", "Ctrl+C", false, hasSelectedStep)) copySelection();
            if (ImGui::MenuItem("Paste", "Ctrl+V", false, editable && hasStepClipboard_)) pasteClipboard();
            ImGui::Separator();
            if (ImGui::MenuItem("Move Left", nullptr, false, hasSelectedStep && selectedStep_ > 0)) {
                moveSelectedStep(-1);
            }
            if (ImGui::MenuItem("Move Right", nullptr, false,
                                hasSelectedStep && selectedStep_ + 1 < selectedSeq.length)) {
                moveSelectedStep(1);
            }
            if (ImGui::MenuItem("Pan Left", nullptr, false, editable && selectedSeq.length > 1)) panSequence(-1);
            if (ImGui::MenuItem("Pan Right", nullptr, false, editable && selectedSeq.length > 1)) panSequence(1);
            ImGui::Separator();
            if (ImGui::MenuItem("Insert", nullptr, false, editable)) insertStepAtSelection();
            if (ImGui::MenuItem("Delete", nullptr, false, hasSelectedStep)) deleteStepAtSelection();
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu("View")) {
            if (ImGui::MenuItem("Toolbars", nullptr, toolbarsVisible_)) {
                toolbarsVisible_ = !toolbarsVisible_;
                layoutConfigDirty_ = true;
            }
            if (ImGui::BeginMenu("Panels")) {
                for (const PanelMenuEntry& entry : kPanelEntries) {
                    if (entry.sepBefore) ImGui::Separator();
                    const bool visible = !isPanelHidden(entry.id);
                    if (ImGui::MenuItem(entry.label, nullptr, visible)) {
                        togglePanelHidden(entry.id);
                    }
                }
                ImGui::EndMenu();
            }
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu("Help")) {
            if (ImGui::MenuItem("Help", "F1")) helpPopupRequested_ = true;
            if (ImGui::MenuItem("About")) aboutPopupRequested_ = true;
            ImGui::EndMenu();
        }

        ImGui::EndMainMenuBar();
    }
    ImGui::PopStyleVar();
}

// ---------------------------------------------------------------------------
// Sidebar
// ---------------------------------------------------------------------------

void App::renderSidebar(float x, float y, float width, float height) {
    using namespace ui;
    using namespace uid;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
    ImGui::SetCursorScreenPos(ImVec2(x, y));
    ImGui::BeginChild("sidebar_pane", ImVec2(width, height), false,
                      ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollWithMouse);
    {
        const float w = ImGui::GetContentRegionAvail().x;
        bool first = true;
        for (const std::string& id : leftPanels_) {
            if (isPanelHidden(id.c_str())) continue;
            if (!first) gapY(12.0f);
            first = false;
            renderSideContainer(id, w, "left");
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
}

void App::renderSideContainer(const std::string& id, float w, const char* column) {
    using namespace ui;
    using namespace uid;
    ImDrawList* dl = ImGui::GetWindowDrawList();

    if (id == "sidebar.sequences") {
        {
            const bool minimized = isPanelMinimized("sidebar.sequences");
            const float rowH = 50.0f;
            const float rowGap = 4.0f;
            const float headerH = 38.0f;
            const float expandedH =
                headerH + static_cast<float>(kNumSequences) * rowH + static_cast<float>(kNumSequences - 1) * rowGap + 10.0f;
            const float panelH = minimized ? 40.0f : expandedH;
            PanelScope ps = beginPanel(ImVec2(w, panelH));
            const ImVec2 p = ps.p;
            registerPanelSurface(id, column, p.x, p.y, ps.s.x, ps.s.y);
            drawSpaced(dl, ImVec2(p.x + 14.0f, p.y + 12.0f), color::TextDim, "SEQUENCES", fonts.smallMed, 1.5f);
            drawTextRight(dl, p.x + w - 70.0f, p.y + 13.0f, color::TextMuted, "8 PATTERNS", fonts.monoSmall);
            panelDragHandle(id, p.x + w - 64.0f, p.y + 8.0f);
            if (panelMinimizeButton("sidebar.sequences.min", ImVec2(p.x + w - 36.0f, p.y + 8.0f), minimized)) {
                if (renamingSlot_ >= 0) commitRenameSequence();
                togglePanelMinimized("sidebar.sequences");
            }

            if (!minimized) {
                float rowY = p.y + headerH;
                for (int i = 0; i < kNumSequences; ++i) {
                    Sequence& seq = project_[static_cast<size_t>(i)];
                    const bool selected = i == selectedSlot_;
                    const bool modified = unsavedToDevice_[static_cast<size_t>(i)];
                    const bool playingThis = playState_ != PlayState::Stopped && playSlot_ == i;
                    const ImVec2 rp(p.x + 10.0f, rowY);
                    const float rowW = w - 20.0f;

                    ImGui::PushID(i);
                    const bool clicked = hitBox("seq_row", rp, ImVec2(rowW, rowH));
                    const bool hovered = ImGui::IsItemHovered();
                    ImGui::PopID();

                    const ImU32 rowBg = selected ? color::PanelRaised : (hovered ? color::Card : color::Inset);
                    const ImU32 rowBorder =
                        selected ? color::AccentBorder : (hovered ? color::Border : color::BorderSoft);
                    dl->AddRectFilled(rp, ImVec2(rp.x + rowW, rp.y + rowH), rowBg, 9.0f);
                    dl->AddRect(ImVec2(rp.x + 0.5f, rp.y + 0.5f), ImVec2(rp.x + rowW - 0.5f, rp.y + rowH - 0.5f),
                                rowBorder, 9.0f, 0, selected ? 1.4f : 1.0f);
                    if (selected) {
                        dl->AddRectFilled(ImVec2(rp.x + 1.0f, rp.y + 9.0f), ImVec2(rp.x + 4.0f, rp.y + rowH - 9.0f),
                                          color::Accent, 1.5f);
                    }
                    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

                    // Index badge.
                    const ImVec2 bp(rp.x + 8.0f, rp.y + 11.0f);
                    dl->AddRectFilled(bp, ImVec2(bp.x + 28.0f, bp.y + 28.0f), selected ? color::Accent : color::Card, 7.0f);
                    const std::string num = pad2(i + 1);
                    const ImVec2 numSz = measure(num, fonts.monoMed);
                    drawText(dl, ImVec2(bp.x + (28.0f - numSz.x) * 0.5f, bp.y + (28.0f - numSz.y) * 0.5f - 0.5f),
                             selected ? color::OnAccent : (hovered ? color::Text : color::TextDim), num, fonts.monoMed);

                    // Text block and mini pattern.
                    const float textX = rp.x + 44.0f;
                    const float miniW = 54.0f;
                    const float miniH = 34.0f;
                    const float miniX = rp.x + rowW - miniW - 24.0f;
                    const float miniY = rp.y + 8.0f;
                    const float textMax = std::max(40.0f, miniX - textX - 6.0f);

                    if (renamingSlot_ == i) {
                        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0f, 2.0f));
                        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 5.0f);
                        ImGui::PushStyleColor(ImGuiCol_FrameBg, color::Inset);
                        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, color::Card);
                        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, color::Card);
                        ImGui::PushStyleColor(ImGuiCol_Border, color::AccentBorder);
                        ImGui::PushStyleColor(ImGuiCol_Text, color::Text);
                        ImGui::SetCursorScreenPos(ImVec2(textX, rp.y + 4.0f));
                        ImGui::SetNextItemWidth(textMax);
                        if (renameFocusRequested_) {
                            ImGui::SetKeyboardFocusHere();
                            renameFocusRequested_ = false;
                        }
                        const bool submitted =
                            ImGui::InputText("##seq_name", renameBuffer_, sizeof(renameBuffer_),
                                             ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
                        const bool deactivated = ImGui::IsItemDeactivated();
                        const bool escape = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
                        ImGui::PopStyleColor(5);
                        ImGui::PopStyleVar(2);
                        if (submitted) {
                            commitRenameSequence();
                        } else if (deactivated) {
                            if (escape) cancelRenameSequence();
                            else commitRenameSequence();
                        }
                    } else {
                        drawText(dl, ImVec2(textX, rp.y + 7.0f),
                                 selected ? color::Text : (hovered ? color::Text : color::TextSoft),
                                 fitText(fonts.bodyMed, sequenceDisplayName(seq, i), textMax), fonts.bodyMed);
                    }

                    std::string sub;
                    if (seq.empty()) {
                        sub = "Empty";
                    } else {
                        sub = std::to_string(seq.length) + " step" + (seq.length == 1 ? "" : "s") + "  ·  " +
                              std::to_string(seq.noteCount()) + " note" + (seq.noteCount() == 1 ? "" : "s");
                    }
                    drawText(dl, ImVec2(textX, rp.y + 28.0f), color::TextDim, fitText(fonts.small, sub, textMax),
                             fonts.small);

                    dl->AddRectFilled(ImVec2(miniX, miniY), ImVec2(miniX + miniW, miniY + miniH), color::Inset, 6.0f);
                    if (!seq.empty()) {
                        const float innerX = miniX + 4.0f;
                        const float innerW = miniW - 8.0f;
                        const float bottom = miniY + miniH - 4.0f;
                        const int n = std::max(1, seq.length);
                        const float stepW = innerW / static_cast<float>(n);
                        for (int s = 0; s < seq.length && s < kMaxSteps; ++s) {
                            if (seq.isNoteAt(s)) {
                                const float norm =
                                    std::clamp((static_cast<float>(seq.at(s)) - 24.0f) / 72.0f, 0.0f, 1.0f);
                                const float h = 6.0f + norm * 18.0f;
                                const float bw = std::max(1.2f, std::min(4.0f, stepW * 0.58f));
                                const float bx = innerX + static_cast<float>(s) * stepW + (stepW - bw) * 0.5f;
                                dl->AddRectFilled(ImVec2(bx, bottom - h), ImVec2(bx + bw, bottom), noteColor(seq.at(s)),
                                                  1.0f);
                            } else {
                                const float cx = innerX + (static_cast<float>(s) + 0.5f) * stepW;
                                dl->AddCircleFilled(ImVec2(cx, bottom - 1.5f), 0.8f,
                                                    withAlpha(color::TextMuted, 0.65f), 6);
                            }
                        }
                    } else {
                        drawTextCentered(dl, ImVec2(miniX + miniW * 0.5f, miniY + miniH * 0.5f), color::TextMuted,
                                         "empty", fonts.monoSmall);
                    }

                    const ImVec2 dotPos(rp.x + rowW - 12.0f, rp.y + 12.0f);
                    if (modified) {
                        dl->AddCircleFilled(dotPos, 5.0f, withAlpha(color::Accent, 0.22f), 16);
                        dl->AddCircleFilled(dotPos, 2.8f, color::Accent, 14);
                    }
                    if (playingThis && playState_ == PlayState::Playing) {
                        dl->AddCircleFilled(dotPos, 2.8f, color::Green, 14);
                    }

                    if (clicked && renamingSlot_ != i) selectSlot(i);
                    const bool doubleClicked =
                        hovered && ImGui::IsMouseDoubleClicked(0) && ImGui::GetIO().MousePos.x < miniX &&
                        renamingSlot_ < 0 && canEdit();
                    if (doubleClicked) beginRenameSequence(i);
                    if (hovered && !ImGui::IsMouseDown(0) && renamingSlot_ != i) {
                        std::string tip = "Select " + sequenceDisplayName(seq, i) +
                                          "  ·  double-click the name to rename";
                        if (modified) tip += "  ·  modified, not yet sent";
                        ImGui::SetTooltip("%s", tip.c_str());
                    }
                    rowY += rowH + rowGap;
                }
            }
            endPanel(ps);
        }
    } else if (id == "sidebar.shortcuts") {
        {
            const bool minimized = isPanelMinimized("sidebar.shortcuts");
            struct Row {
                const char* key;
                const char* action;
            };
            static const Row rows[] = {
                {"SPACE", "Play / pause pattern"},
                {"X", "Toggle note / rest"},
                {"ARROWS", "Pick step, up/down pitches"},
                {"ENTER", "Audition selected note"},
                {"CTRL+S", "Save file"},
            };
            const float rowH = 21.0f;
            const float expandedH =
                36.0f + static_cast<float>(sizeof(rows) / sizeof(rows[0])) * rowH + 8.0f;
            PanelScope ps = beginPanel(ImVec2(w, minimized ? 40.0f : expandedH), color::Panel, color::Border);
            const ImVec2 p = ps.p;
            registerPanelSurface(id, column, p.x, p.y, ps.s.x, ps.s.y);
            drawSpaced(dl, ImVec2(p.x + 14.0f, p.y + 12.0f), color::TextDim, "SHORTCUTS", fonts.smallMed, 1.4f);
            panelDragHandle(id, p.x + w - 64.0f, p.y + 8.0f);
            if (panelMinimizeButton("sidebar.shortcuts.min", ImVec2(p.x + w - 36.0f, p.y + 8.0f), minimized)) {
                togglePanelMinimized("sidebar.shortcuts");
            }
            if (!minimized) {
                for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
                    const float y = p.y + 34.0f + static_cast<float>(i) * rowH;
                    const float kw = pillWidth(rows[i].key, fonts.monoSmall, 6.0f);
                    dl->AddRectFilled(ImVec2(p.x + 14.0f, y), ImVec2(p.x + 14.0f + kw, y + 17.0f), color::Inset, 5.0f);
                    dl->AddRect(ImVec2(p.x + 14.5f, y + 0.5f), ImVec2(p.x + 14.0f + kw - 0.5f, y + 16.5f),
                                color::BorderSoft, 5.0f, 0, 1.0f);
                    drawText(dl, ImVec2(p.x + 19.0f, y + 2.0f), color::TextSoft, rows[i].key, fonts.monoSmall);
                    drawText(dl, ImVec2(p.x + 86.0f, y + 1.0f), color::TextDim,
                             fitText(fonts.small, rows[i].action, w - 100.0f), fonts.small);
                }
            }
            endPanel(ps);
        }
    } else {
        renderInspectorContainer(id, w, column);
    }
}

// ---------------------------------------------------------------------------
// Footer
// ---------------------------------------------------------------------------

void App::renderFooter(float width, float height) {
    using namespace ui;
    using namespace uid;

    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float y0 = display.y - height;
    dl->AddRectFilled(ImVec2(0.0f, y0), ImVec2(width, display.y), color::Footer);
    dl->AddLine(ImVec2(0.0f, y0 + 0.5f), ImVec2(width, y0 + 0.5f), color::BorderSoft, 1.0f);

    const float midY = y0 + height * 0.5f;

    // Version on the far right.
    const std::string version = std::string("Brutality ") + BTY_VERSION;
    const float verW = tinyWidth(version, fonts.monoSmall, 10.5f);
    drawTiny(dl, ImVec2(width - 18.0f - verW, midY - 5.5f), color::TextMuted, version, fonts.monoSmall, 10.5f);

    // Activity snippet.
    const float logW = std::min(430.0f, width * 0.34f);
    const float logX = width - 18.0f - verW - 16.0f - logW;
    ImGui::PushID("footer_log");
    const bool logClicked = hitBox("open", ImVec2(logX, y0 + 4.0f), ImVec2(logW, height - 8.0f));
    const bool logHovered = ImGui::IsItemHovered();
    ImGui::PopID();
    if (logHovered) {
        dl->AddRectFilled(ImVec2(logX, y0 + 4.0f), ImVec2(logX + logW, display.y - 4.0f), color::Panel, 6.0f);
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
    if (logClicked) logPopupRequested_ = true;

    // Choose the most recent visible log line.
    const LogEntry* lastLog = nullptr;
    for (auto it = logs_.rbegin(); it != logs_.rend(); ++it) {
        const bool isHex = (it->level == LogLevel::Tx || it->level == LogLevel::Rx);
        if (logHideSysEx_ && isHex) continue;
        lastLog = &(*it);
        break;
    }
    if (lastLog != nullptr) {
        ImU32 bg = color::Card;
        ImU32 fg = color::TextDim;
        logTagColors(lastLog->level, bg, fg);
        const float pillW = 34.0f;
        dl->AddRectFilled(ImVec2(logX + 8.0f, midY - 8.5f), ImVec2(logX + 8.0f + pillW, midY + 8.5f), bg, 4.5f);
        const std::string tag = logTag(lastLog->level);
        const float tagW = tinyWidth(tag, fonts.monoSmall, 9.5f);
        drawTiny(dl, ImVec2(logX + 8.0f + (pillW - tagW) * 0.5f, midY - 5.4f), fg, tag, fonts.monoSmall, 9.5f);
        drawText(dl, ImVec2(logX + 8.0f + pillW + 8.0f, midY - 7.5f), color::TextDim,
                 fitText(fonts.small, lastLog->text, logW - pillW - 24.0f), fonts.small);
    } else {
        drawText(dl, ImVec2(logX + 8.0f, midY - 7.5f), color::TextMuted, "Activity log", fonts.small);
    }

    // Progress block (between the left status and the log snippet).
    const ProgressInfo progress = engine_.progress();
    const bool showProgress = progress.active && isBusy();
    float leftLimit = logX - 16.0f;
    if (showProgress) {
        const float cancelW = 68.0f;
        const float barW = 150.0f;
        const float cancelX = leftLimit - cancelW;
        const float barX = cancelX - 12.0f - barW;
        ButtonOptions cancelOpts;
        cancelOpts.variant = ButtonVariant::Secondary;
        cancelOpts.font = fonts.smallMed;
        cancelOpts.enabled = true;
        cancelOpts.tooltip = "Cancel the current MIDI operation";
        ImGui::SetCursorScreenPos(ImVec2(cancelX, midY - 11.0f));
        if (button("footer.cancel", "Cancel", ImVec2(cancelW, 22.0f), cancelOpts)) cancelOperation();

        float frac = 0.0f;
        if (progress.total > 0) frac = static_cast<float>(progress.done) / static_cast<float>(progress.total);
        frac = std::clamp(frac, 0.0f, 1.0f);
        dl->AddRectFilled(ImVec2(barX, midY - 2.5f), ImVec2(barX + barW, midY + 2.5f), color::Inset, 2.5f);
        if (frac > 0.0f) {
            dl->AddRectFilled(ImVec2(barX, midY - 2.5f), ImVec2(barX + barW * frac, midY + 2.5f), color::Accent, 2.5f);
        }
        const std::string label = progress.label.empty() ? "Working..." : progress.label;
        const float labelX = barX - 12.0f;
        const float labelMax = labelX - 10.0f - (kPad + 4.0f);
        if (labelMax > 60.0f) {
            drawTextRight(dl, labelX, midY - 7.5f, color::TextDim, fitText(fonts.small, label, labelMax), fonts.small);
        }
        leftLimit = barX - 12.0f;
    }

    // Left status.
    {
        const bool busyPulse = connecting_ || disconnecting_ || isBusy();
        ImU32 dotCol = connected_ ? color::Green : color::TextMuted;
        if (statusIsError_) dotCol = color::Red;
        else if (busyPulse) dotCol = color::Amber;
        const float t = static_cast<float>(nowMs() % 1000) / 1000.0f;
        const float pulse = busyPulse ? 0.55f + 0.45f * std::sin(t * 6.2831853f) : 1.0f;
        const ImVec2 dotC(kPad + 5.0f, midY);
        dl->AddCircleFilled(dotC, 5.5f, withAlpha(dotCol, 0.18f * pulse), 18);
        dl->AddCircleFilled(dotC, 3.2f, withAlpha(dotCol, 0.55f + 0.45f * pulse), 14);

        const float textX = kPad + 18.0f;
        float maxTextW = std::max(60.0f, leftLimit - textX);
        const ImU32 textCol = statusIsError_ ? mixColor(color::Red, color::Text, 0.25f) : color::TextSoft;
        std::string status = statusMessage_;
        float rightAfter = textX + std::min(maxTextW, measure(status, fonts.small).x);
        drawText(dl, ImVec2(textX, midY - 7.5f), textCol, fitText(fonts.small, status, maxTextW), fonts.small);

        if (connected_ && isDemoConnected()) {
            const std::string demo = "DEMO DEVICE";
            const float pw = pillWidth(demo, fonts.monoSmall, 6.0f) + 2.0f;
            const float px = rightAfter + 12.0f;
            if (px + pw < leftLimit) {
                drawPill(dl, ImVec2(px, midY - 9.5f), demo, color::AmberSoft, color::Amber, fonts.monoSmall, 19.0f, 6.0f);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Toasts
// ---------------------------------------------------------------------------

void App::renderToasts() {
    using namespace ui;
    using namespace uid;

    if (toasts_.empty()) return;
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    // Toasts live in the foreground list so child panes and popups never hide them.
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const uint64_t now = nowMs();
    const float toastW = std::min(390.0f, display.x - 40.0f);
    const float textMaxW = toastW - 56.0f;
    float y = display.y - kFootH - 14.0f;

    for (int i = static_cast<int>(toasts_.size()) - 1; i >= 0; --i) {
        const ToastItem& t = toasts_[static_cast<size_t>(i)];
        if (t.expiresAtMs <= now) continue;
        const uint64_t remaining = t.expiresAtMs - now;
        const float fade = std::clamp(static_cast<float>(remaining) / 180.0f, 0.0f, 1.0f);
        const float textH = wrappedHeight(textMaxW, 2.0f, t.text, fonts.small);
        const float h = std::max(46.0f, textH + 26.0f);
        y -= h;
        const ImVec2 p(display.x - 20.0f - toastW, y);

        ImU32 accent = color::Blue;
        ImU32 border = color::Border;
        switch (t.style) {
            case LogLevel::Info:
                accent = color::Blue;
                border = color::Border;
                break;
            case LogLevel::Tx:
                accent = color::Accent;
                border = color::AccentBorder;
                break;
            case LogLevel::Rx:
                accent = color::Green;
                border = withAlpha(color::Green, 0.45f);
                break;
            case LogLevel::Error:
                accent = color::Red;
                border = withAlpha(color::Red, 0.5f);
                break;
        }
        const float slide = (1.0f - fade) * 14.0f;
        const ImVec2 q(p.x + slide, p.y);
        dl->AddRectFilled(ImVec2(q.x + 2.0f, q.y + 4.0f), ImVec2(q.x + toastW + 2.0f, q.y + h + 4.0f),
                          rgb(0x000000, 0.28f * fade), 12.0f);
        dl->AddRectFilled(q, ImVec2(q.x + toastW, q.y + h), withAlpha(color::PanelRaised, fade), 12.0f);
        dl->AddRect(ImVec2(q.x + 0.5f, q.y + 0.5f), ImVec2(q.x + toastW - 0.5f, q.y + h - 0.5f), withAlpha(border, fade),
                    12.0f, 0, 1.0f);
        dl->AddRectFilled(ImVec2(q.x + 1.0f, q.y + 10.0f), ImVec2(q.x + 4.0f, q.y + h - 10.0f), withAlpha(accent, fade),
                          1.5f);
        const ImVec2 ic(q.x + 24.0f, q.y + h * 0.5f);
        dl->AddCircleFilled(ic, 11.0f, withAlpha(accent, 0.16f * fade), 24);
        drawIcon(dl, t.style == LogLevel::Info ? Icon::Info : (t.style == LogLevel::Error ? Icon::Info : Icon::Check), ic,
                 13.0f, withAlpha(accent, fade), 1.8f);
        drawWrapped(dl, ImVec2(q.x + 44.0f, q.y + (h - textH) * 0.5f), textMaxW, 2.0f, withAlpha(color::Text, fade), t.text,
                    fonts.small);
        y -= 8.0f;
    }
}

}  // namespace mb
