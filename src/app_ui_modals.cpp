#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

#include "app.h"
#include "paths.h"
#include "ui_shared.h"

namespace mb {

namespace {

using namespace ui;
using namespace uid;

constexpr ImGuiWindowFlags kModalFlags =
    ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
    ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;

void tagColors(LogLevel level, ImU32& bg, ImU32& fg) {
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

const char* tagText(LogLevel level) {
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

bool isHexTraffic(LogLevel level, const std::string& text) {
    return (level == LogLevel::Tx || level == LogLevel::Rx) && text.rfind("F0", 0) == 0;
}

}  // namespace

void App::renderModals() {
    if (confirmPopupRequested_) {
        confirmPopupRequested_ = false;
        ImGui::OpenPopup("##confirm_modal");
    }
    renderConfirmModal();

    if (fileDialog_.popupRequested) {
        fileDialog_.popupRequested = false;
        ImGui::OpenPopup("##file_modal");
    }
    renderFileDialog();

    if (logPopupRequested_) {
        logPopupRequested_ = false;
        ImGui::OpenPopup("##log_modal");
    }
    renderLogModal();

    if (preferencesPopupRequested_) {
        preferencesPopupRequested_ = false;
        ImGui::OpenPopup("##prefs_modal");
    }
    renderPreferencesModal();

    if (helpPopupRequested_) {
        helpPopupRequested_ = false;
        ImGui::OpenPopup("##help_modal");
    }
    renderHelpModal();

    if (aboutPopupRequested_) {
        aboutPopupRequested_ = false;
        ImGui::OpenPopup("##about_modal");
    }
    renderAboutModal();
}

// ---------------------------------------------------------------------------
// Confirmation dialog
// ---------------------------------------------------------------------------

void App::renderConfirmModal() {
    using namespace ui;
    using namespace uid;

    const float W = 486.0f;
    const float bodyMaxW = W - 48.0f;
    const float bodyH = wrappedHeight(bodyMaxW, 3.0f, confirm_.body, fonts.body);
    const float H = 24.0f + 30.0f + 10.0f + bodyH + 24.0f + 38.0f + 24.0f;

    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(W, H), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 16.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, color::PanelRaised);
    ImGui::PushStyleColor(ImGuiCol_Border, color::BorderStrong);

    if (ImGui::BeginPopupModal("##confirm_modal", nullptr, kModalFlags)) {
        const ImVec2 p = ImGui::GetWindowPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();

        // Accent icon disc + title.
        const ImVec2 ic(p.x + 24.0f + 14.0f, p.y + 24.0f + 14.0f);
        const ImU32 accent = confirm_.destructive ? color::Accent : color::Blue;
        dl->AddCircleFilled(ic, 14.0f, withAlpha(accent, 0.16f), 24);
        drawIcon(dl, confirm_.destructive ? Icon::Info : Icon::Info, ic, 15.0f, accent, 1.8f);
        drawTiny(dl, ImVec2(p.x + 62.0f, p.y + 22.0f), color::Text, confirm_.title, fonts.displayBig, 22.0f);

        drawWrapped(dl, ImVec2(p.x + 24.0f, p.y + 64.0f), bodyMaxW, 3.0f, color::TextSoft, confirm_.body, fonts.body);

        const float btnY = p.y + H - 24.0f - 38.0f;
        const float confirmW = std::max(128.0f, measure(confirm_.confirmLabel, fonts.bodyMed).x + 44.0f);
        const float cancelW = 96.0f;
        const float gap = 10.0f;
        const float confirmX = p.x + W - 24.0f - confirmW;
        const float cancelX = confirmX - gap - cancelW;

        ButtonOptions cancelOpts;
        cancelOpts.variant = ButtonVariant::Secondary;
        ImGui::SetCursorScreenPos(ImVec2(cancelX, btnY));
        const bool cancel = button("confirm.cancel", "Cancel", ImVec2(cancelW, 38.0f), cancelOpts);

        ButtonOptions confirmOpts;
        confirmOpts.variant = confirm_.destructive ? ButtonVariant::Danger : ButtonVariant::Primary;
        ImGui::SetCursorScreenPos(ImVec2(confirmX, btnY));
        const bool ok = button("confirm.ok", confirm_.confirmLabel, ImVec2(confirmW, 38.0f), confirmOpts);

        const bool esc = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        if (cancel || esc) {
            confirm_ = ConfirmState{};
            ImGui::CloseCurrentPopup();
        } else if (ok) {
            executeConfirm();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
}

// ---------------------------------------------------------------------------
// File browser (open / save as)
// ---------------------------------------------------------------------------

void App::renderFileDialog() {
    using namespace ui;
    using namespace uid;

    const float W = 800.0f;
    const float H = 560.0f;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(W, H), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 16.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, color::PanelRaised);
    ImGui::PushStyleColor(ImGuiCol_Border, color::BorderStrong);

    if (!ImGui::BeginPopupModal("##file_modal", nullptr, kModalFlags)) {
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(3);
        return;
    }

    FileDialogState& fd = fileDialog_;
    if (fd.dirDirty) refreshFileEntries();

    const ImVec2 p = ImGui::GetWindowPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool closeDialog = false;
    bool confirmed = false;

    // Title.
    drawTiny(dl, ImVec2(p.x + 24.0f, p.y + 17.0f), color::Text, fd.saveMode ? "Save sequence file" : "Open sequence file",
             fonts.displayBig, 24.0f);
    drawText(dl, ImVec2(p.x + 25.0f, p.y + 50.0f), color::TextDim,
             "Arturia MicroBrute .mbseq format  ·  8 sequences per file", fonts.small);
    ImGui::SetCursorScreenPos(ImVec2(p.x + W - 24.0f - 34.0f, p.y + 18.0f));
    if (iconButton("fd.close", Icon::Close, ImVec2(34.0f, 34.0f), "Close (Esc)")) closeDialog = true;

    // Path row.
    const float pathY = p.y + 80.0f;
    const float iconBtn = 34.0f;
    {
        const std::filesystem::path parent = fd.dir.parent_path();
        const bool upEnabled = !parent.empty() && parent != fd.dir;
        ImGui::SetCursorScreenPos(ImVec2(p.x + 24.0f, pathY));
        if (iconButton("fd.up", Icon::Up, ImVec2(iconBtn, iconBtn), "Parent folder", upEnabled, false, 15.0f)) {
            enterFileDir(parent);
        }
        ImGui::SetCursorScreenPos(ImVec2(p.x + 24.0f + 40.0f, pathY));
        if (iconButton("fd.home", Icon::Home, ImVec2(iconBtn, iconBtn), "Home folder", true, false, 15.0f)) {
            enterFileDir(homeDirectory());
        }
        ImGui::SetCursorScreenPos(ImVec2(p.x + 24.0f + 80.0f, pathY));
        if (iconButton("fd.refresh", Icon::Refresh, ImVec2(iconBtn, iconBtn), "Refresh folder", true, false, 15.0f)) {
            fd.dirDirty = true;
        }

        const float boxX = p.x + 24.0f + 126.0f;
        const float boxW = p.x + W - 24.0f - boxX;
        dl->AddRectFilled(ImVec2(boxX, pathY), ImVec2(boxX + boxW, pathY + iconBtn), color::Inset, 9.0f);
        dl->AddRect(ImVec2(boxX + 0.5f, pathY + 0.5f), ImVec2(boxX + boxW - 0.5f, pathY + iconBtn - 0.5f), color::BorderSoft, 9.0f,
                    0, 1.0f);
        drawIcon(dl, Icon::Folder, ImVec2(boxX + 16.0f, pathY + iconBtn * 0.5f), 14.0f, color::Amber, 1.6f);
        const std::string pathText = tailFit(fd.dir.string(), boxW - 44.0f, fonts.monoSmall);
        drawText(dl, ImVec2(boxX + 30.0f, pathY + (iconBtn - 12.5f) * 0.5f - 0.5f), color::TextSoft, pathText, fonts.monoSmall);
    }

    // Column headers.
    const float listX = p.x + 24.0f;
    const float listW = W - 48.0f;
    const float listY = p.y + 146.0f;
    const float listH = 300.0f;
    const float sizeRight = listX + listW - 210.0f;
    const float modX = listX + listW - 190.0f;
    {
        const float hy = p.y + 128.0f;
        drawSpaced(dl, ImVec2(listX + 14.0f, hy), color::TextMuted, "NAME", fonts.monoSmall, 1.1f);
        const std::string sizeLabel = "SIZE";
        drawTiny(dl, ImVec2(sizeRight - tinyWidth(sizeLabel, fonts.monoSmall, 10.5f), hy + 0.5f), color::TextMuted, sizeLabel,
                 fonts.monoSmall, 10.5f);
        drawSpaced(dl, ImVec2(modX, hy), color::TextMuted, "MODIFIED", fonts.monoSmall, 1.1f);
    }

    // File list.
    dl->AddRectFilled(ImVec2(listX, listY), ImVec2(listX + listW, listY + listH), color::Inset, 10.0f);
    dl->AddRect(ImVec2(listX + 0.5f, listY + 0.5f), ImVec2(listX + listW - 0.5f, listY + listH - 0.5f), color::BorderSoft, 10.0f,
                0, 1.0f);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
    ImGui::SetCursorScreenPos(ImVec2(listX, listY));
    ImGui::BeginChild("fd.list", ImVec2(listW, listH), false, ImGuiWindowFlags_NoBackground);
    {
        ImDrawList* cl = ImGui::GetWindowDrawList();
        const float rowH = 32.0f;
        if (fd.entries.empty() && !fd.dirDirty) {
            drawTextCentered(cl, ImVec2(listX + listW * 0.5f, listY + listH * 0.5f - 8.0f), color::TextDim,
                             "No .mbseq files in this folder.", fonts.small);
            drawTextCentered(cl, ImVec2(listX + listW * 0.5f, listY + listH * 0.5f + 12.0f), color::TextMuted,
                             fd.saveMode ? "Type a file name below to save here." : "Browse to another folder on the left.",
                             fonts.small);
        }
        for (int i = 0; i < static_cast<int>(fd.entries.size()); ++i) {
            const FileEntry& entry = fd.entries[static_cast<size_t>(i)];
            ImGui::PushID(i);
            const float rowW = ImGui::GetContentRegionAvail().x;
            const bool clicked = ImGui::InvisibleButton("row", ImVec2(rowW, rowH));
            const bool hovered = ImGui::IsItemHovered();
            const ImVec2 rmin = ImGui::GetItemRectMin();
            const ImVec2 rmax = ImGui::GetItemRectMax();
            if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            const bool selected = i == fd.selected;
            if (selected) {
                cl->AddRectFilled(ImVec2(rmin.x + 4.0f, rmin.y + 1.0f), ImVec2(rmax.x - 4.0f, rmax.y - 1.0f), color::AccentSoft,
                                  7.0f);
                cl->AddRect(ImVec2(rmin.x + 4.5f, rmin.y + 1.5f), ImVec2(rmax.x - 4.5f, rmax.y - 1.5f), color::AccentBorder, 7.0f,
                            0, 1.0f);
            } else if (hovered) {
                cl->AddRectFilled(ImVec2(rmin.x + 4.0f, rmin.y + 1.0f), ImVec2(rmax.x - 4.0f, rmax.y - 1.0f), color::Card, 7.0f);
            }

            const float midY = rmin.y + rowH * 0.5f;
            if (entry.isDir) {
                drawIcon(cl, Icon::Folder, ImVec2(rmin.x + 22.0f, midY), 15.0f, color::Amber, 1.6f);
            } else {
                drawIcon(cl, Icon::File, ImVec2(rmin.x + 22.0f, midY), 15.0f, selected ? color::AccentText : color::TextDim,
                         1.5f);
            }
            const float nameX = rmin.x + 40.0f;
            const float nameMax = std::max(60.0f, sizeRight - 14.0f - nameX);
            drawText(cl, ImVec2(nameX, rmin.y + 7.0f), selected ? color::Text : (hovered ? color::Text : color::TextSoft),
                     fitText(fonts.bodyMed, entry.name, nameMax), fonts.bodyMed);
            if (!entry.isDir) {
                const std::string sizeText = formatFileSize(entry.size);
                const float sw = tinyWidth(sizeText, fonts.monoSmall, 10.5f);
                drawTiny(cl, ImVec2(sizeRight - sw, midY - 6.0f), color::TextDim, sizeText, fonts.monoSmall, 10.5f);
                drawText(cl, ImVec2(modX, midY - 8.0f), color::TextDim, formatFileTime(entry.modified), fonts.small);
            } else {
                drawText(cl, ImVec2(modX, midY - 8.0f), color::TextMuted, "Folder", fonts.small);
            }

            const bool dbl = hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
            if (clicked) {
                fd.selected = i;
                fd.error.clear();
                if (fd.saveMode && !entry.isDir) {
                    std::snprintf(fd.filenameBuffer, sizeof(fd.filenameBuffer), "%s", entry.name.c_str());
                }
            }
            if (dbl) {
                fd.selected = i;
                if (entry.isDir) {
                    enterFileDir(fd.dir / entry.name);
                    ImGui::PopID();
                    break;
                }
                fd.error.clear();
                if (fileDialogConfirm()) {
                    confirmed = true;
                    ImGui::PopID();
                    break;
                }
            }
            ImGui::PopID();
        }
        if (fd.dirDirty) ImGui::SetScrollY(0.0f);
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    if (fd.dirDirty) refreshFileEntries();

    // Feedback line.
    const float feedbackY = listY + listH + 12.0f;
    if (!fd.error.empty()) {
        dl->AddCircleFilled(ImVec2(listX + 7.0f, feedbackY + 8.0f), 5.0f, withAlpha(color::Red, 0.22f), 14);
        drawText(dl, ImVec2(listX + 18.0f, feedbackY), mixColor(color::Red, color::Text, 0.2f),
                 fitText(fonts.small, fd.error, listW - 20.0f), fonts.small);
    } else {
        const std::string hint = fd.saveMode
                                     ? "Existing files are protected - saving never overwrites a different file."
                                     : "Double-click a folder to browse or a file to open it. Only .mbseq files are listed.";
        drawText(dl, ImVec2(listX + 2.0f, feedbackY), color::TextMuted, fitText(fonts.small, hint, listW - 4.0f), fonts.small);
    }

    // Bottom row: file name (save mode) + action buttons.
    const float bottomY = p.y + H - 68.0f;
    bool submittedByEnter = false;
    const bool windowAppearing = ImGui::IsWindowAppearing();
    if (fd.saveMode) {
        drawSpaced(dl, ImVec2(p.x + 25.0f, bottomY - 20.0f), color::TextMuted, "FILE NAME", fonts.monoSmall, 1.1f);
        ImGui::SetCursorScreenPos(ImVec2(p.x + 24.0f, bottomY));
        ImGui::PushItemWidth(400.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(11.0f, 9.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, color::Inset);
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, color::Panel);
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, color::Inset);
        ImGui::PushStyleColor(ImGuiCol_Border, color::BorderStrong);
        ImGui::PushStyleColor(ImGuiCol_Text, color::Text);
        ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, withAlpha(color::Accent, 0.35f));
        if (windowAppearing) ImGui::SetKeyboardFocusHere();
        const ImGuiInputTextFlags inputFlags =
            ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_NoHorizontalScroll;
        submittedByEnter = ImGui::InputText("##fd_name", fd.filenameBuffer, sizeof(fd.filenameBuffer), inputFlags);
        if (ImGui::IsItemEdited()) fd.error.clear();
        ImGui::PopStyleColor(6);
        ImGui::PopStyleVar(2);
        ImGui::PopItemWidth();
    } else {
        drawText(dl, ImVec2(p.x + 25.0f, bottomY + 11.0f), color::TextDim,
                 "Select a file, then press Open or double-click it.", fonts.small);
    }

    const float primaryW = 112.0f;
    const float cancelW = 100.0f;
    const float gap = 10.0f;
    const float primaryX = p.x + W - 24.0f - primaryW;
    const float cancelX = primaryX - gap - cancelW;
    ButtonOptions cancelOpts;
    cancelOpts.variant = ButtonVariant::Secondary;
    ImGui::SetCursorScreenPos(ImVec2(cancelX, bottomY));
    if (button("fd.cancel", "Cancel", ImVec2(cancelW, 36.0f), cancelOpts)) closeDialog = true;

    ButtonOptions okOpts;
    okOpts.variant = ButtonVariant::Primary;
    okOpts.enabled = true;
    ImGui::SetCursorScreenPos(ImVec2(primaryX, bottomY));
    const bool okClicked = button("fd.ok", fd.saveMode ? "Save" : "Open", ImVec2(primaryW, 36.0f), okOpts);

    bool wantConfirm = okClicked || submittedByEnter;
    if (!fd.saveMode && !wantConfirm && ImGui::IsKeyPressed(ImGuiKey_Enter, false) == false &&
        ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) {
        // nothing
    }
    if (!fd.saveMode && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) &&
        !ImGui::IsAnyItemActive()) {
        wantConfirm = true;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) closeDialog = true;

    if (wantConfirm && !confirmed) {
        fd.error.clear();
        if (fileDialogConfirm()) confirmed = true;
        if (fd.dirDirty) refreshFileEntries();
    }

    if (confirmed || closeDialog) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
}

// ---------------------------------------------------------------------------
// Activity log
// ---------------------------------------------------------------------------

void App::renderLogModal() {
    using namespace ui;
    using namespace uid;

    const float W = 940.0f;
    const float H = 610.0f;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(W, H), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 16.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, color::PanelRaised);
    ImGui::PushStyleColor(ImGuiCol_Border, color::BorderStrong);

    if (!ImGui::BeginPopupModal("##log_modal", nullptr, kModalFlags)) {
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(3);
        return;
    }

    const ImVec2 p = ImGui::GetWindowPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool closeDialog = false;

    drawTiny(dl, ImVec2(p.x + 24.0f, p.y + 17.0f), color::Text, "Activity log", fonts.displayBig, 24.0f);
    drawText(dl, ImVec2(p.x + 25.0f, p.y + 50.0f), color::TextDim,
             "Connection events and raw SysEx traffic for this session", fonts.small);
    ImGui::SetCursorScreenPos(ImVec2(p.x + W - 24.0f - 34.0f, p.y + 18.0f));
    if (iconButton("log.close", Icon::Close, ImVec2(34.0f, 34.0f), "Close (Esc)")) closeDialog = true;

    // Toolbar.
    const float toolY = p.y + 82.0f;
    const float toolH = 32.0f;
    {
        float x = p.x + 24.0f;
        ButtonOptions hideOpts;
        hideOpts.variant = logHideSysEx_ ? ButtonVariant::OutlineAccent : ButtonVariant::Secondary;
        hideOpts.icon = logHideSysEx_ ? Icon::Check : Icon::None;
        hideOpts.iconSize = 13.0f;
        hideOpts.font = fonts.smallMed;
        hideOpts.tooltip = "Hide the raw hexadecimal SysEx lines (TX / RX)";
        ImGui::SetCursorScreenPos(ImVec2(x, toolY));
        if (button("log.hide", "Hide SysEx bytes", ImVec2(146.0f, toolH), hideOpts)) logHideSysEx_ = !logHideSysEx_;
        x += 146.0f + 8.0f;

        ButtonOptions copyOpts;
        copyOpts.variant = ButtonVariant::Secondary;
        copyOpts.font = fonts.smallMed;
        copyOpts.enabled = !logs_.empty();
        copyOpts.tooltip = "Copy the visible log entries to the clipboard";
        ImGui::SetCursorScreenPos(ImVec2(x, toolY));
        if (button("log.copy", "Copy all", ImVec2(96.0f, toolH), copyOpts)) {
            std::string all;
            for (const auto& entry : logs_) {
                if (logHideSysEx_ && isHexTraffic(entry.level, entry.text)) continue;
                all += "[" + formatSessionTime(entry.timestampMs) + "] " + tagText(entry.level) + "  " + entry.text + "\n";
            }
            ImGui::SetClipboardText(all.c_str());
            statusIsError_ = false;
            statusMessage_ = "Activity log copied to clipboard";
            toast("Activity log copied to clipboard.", LogLevel::Info, 2200);
        }
        x += 96.0f + 8.0f;

        ButtonOptions clearOpts;
        clearOpts.variant = ButtonVariant::Ghost;
        clearOpts.font = fonts.smallMed;
        clearOpts.enabled = !logs_.empty();
        clearOpts.tooltip = "Clear all log entries";
        ImGui::SetCursorScreenPos(ImVec2(x, toolY));
        if (button("log.clear", "Clear", ImVec2(80.0f, toolH), clearOpts)) {
            logs_.clear();
            logScrolledTo_ = 0;
            logAutoScroll_ = true;
        }

        int visibleCount = 0;
        for (const auto& entry : logs_) {
            if (logHideSysEx_ && isHexTraffic(entry.level, entry.text)) continue;
            ++visibleCount;
        }
        const std::string countText = std::to_string(visibleCount) + (visibleCount == 1 ? " entry" : " entries");
        drawTextRight(dl, p.x + W - 24.0f, toolY + 9.0f, color::TextMuted, countText, fonts.small);
    }

    // Entries.
    const float listX = p.x + 24.0f;
    const float listY = p.y + 126.0f;
    const float listW = W - 48.0f;
    const float listH = H - 126.0f - 24.0f;
    dl->AddRectFilled(ImVec2(listX, listY), ImVec2(listX + listW, listY + listH), color::Inset, 10.0f);
    dl->AddRect(ImVec2(listX + 0.5f, listY + 0.5f), ImVec2(listX + listW - 0.5f, listY + listH - 0.5f), color::BorderSoft, 10.0f,
                0, 1.0f);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 10.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
    ImGui::SetCursorScreenPos(ImVec2(listX, listY));
    ImGui::BeginChild("log.list", ImVec2(listW, listH), false, ImGuiWindowFlags_NoBackground);
    {
        ImDrawList* cl = ImGui::GetWindowDrawList();
        int shown = 0;
        const float textX = 140.0f;
        for (const auto& entry : logs_) {
            if (logHideSysEx_ && isHexTraffic(entry.level, entry.text)) continue;
            ++shown;
            const ImVec2 rp = ImGui::GetCursorScreenPos();
            const float innerW = ImGui::GetContentRegionAvail().x;
            const float textMax = std::max(80.0f, innerW - textX);
            const float textH = wrappedHeight(textMax, 2.0f, entry.text, fonts.mono);
            const float rowH = std::max(19.0f, textH) + 9.0f;

            drawTiny(cl, ImVec2(rp.x, rp.y + 3.0f), color::TextMuted, formatSessionTime(entry.timestampMs), fonts.monoSmall,
                     10.5f);
            ImU32 bg = color::Card;
            ImU32 fg = color::TextDim;
            tagColors(entry.level, bg, fg);
            const float pillW = 38.0f;
            cl->AddRectFilled(ImVec2(rp.x + 78.0f, rp.y + 1.0f), ImVec2(rp.x + 78.0f + pillW, rp.y + 19.0f), bg, 4.5f);
            const std::string tag = tagText(entry.level);
            const float tw = tinyWidth(tag, fonts.monoSmall, 9.5f);
            drawTiny(cl, ImVec2(rp.x + 78.0f + (pillW - tw) * 0.5f, rp.y + 3.8f), fg, tag, fonts.monoSmall, 9.5f);

            ImU32 textCol = color::TextSoft;
            if (entry.level == LogLevel::Error) textCol = mixColor(color::Red, color::Text, 0.35f);
            else if (entry.level == LogLevel::Info) textCol = color::Text;
            drawWrapped(cl, ImVec2(rp.x + textX, rp.y + 1.0f), textMax, 2.0f, textCol, entry.text, fonts.mono);
            ImGui::Dummy(ImVec2(1.0f, rowH));
        }
        if (shown == 0) {
            drawText(cl, ImVec2(ImGui::GetCursorScreenPos().x, ImGui::GetCursorScreenPos().y + 4.0f), color::TextDim,
                     "No activity to show yet. Connect to a device to see the SysEx traffic.", fonts.small);
        }
        if (logAutoScroll_ && logScrolledTo_ != logs_.size()) {
            ImGui::SetScrollHereY(1.0f);
            logScrolledTo_ = logs_.size();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);

    if (closeDialog || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
}


// ---------------------------------------------------------------------------
// Preferences / Help / About modals
// ---------------------------------------------------------------------------

void App::renderPreferencesModal() {
    using namespace ui;
    using namespace uid;

    const float W = 520.0f;
    const float H = 300.0f;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(W, H), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 16.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, color::PanelRaised);
    ImGui::PushStyleColor(ImGuiCol_Border, color::BorderStrong);

    if (!ImGui::BeginPopupModal("##prefs_modal", nullptr, kModalFlags)) {
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(3);
        return;
    }

    const ImVec2 p = ImGui::GetWindowPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool closeDialog = false;

    drawTiny(dl, ImVec2(p.x + 24.0f, p.y + 17.0f), color::Text, "Preferences", fonts.displayBig, 24.0f);
    drawText(dl, ImVec2(p.x + 25.0f, p.y + 50.0f), color::TextDim, "Workspace and display settings", fonts.small);
    ImGui::SetCursorScreenPos(ImVec2(p.x + W - 24.0f - 34.0f, p.y + 18.0f));
    if (iconButton("prefs.close", Icon::Close, ImVec2(34.0f, 34.0f), "Close (Esc)")) closeDialog = true;

    // Toolbars visibility.
    drawSpaced(dl, ImVec2(p.x + 28.0f, p.y + 92.0f), color::TextMuted, "TOOLBARS", fonts.smallMed, 1.2f);
    drawText(dl, ImVec2(p.x + 29.0f, p.y + 114.0f), color::TextSoft,
             "Show the device, transport, and file action controls in the top bar.", fonts.small);
    {
        const char* labels[2] = {"HIDDEN", "VISIBLE"};
        const int selected = toolbarsVisible_ ? 1 : 0;
        int clicked = -1;
        ImGui::SetCursorScreenPos(ImVec2(p.x + W - 28.0f - 176.0f, p.y + 98.0f));
        if (segmented("prefs.toolbars", labels, 2, selected, ImVec2(176.0f, 30.0f), clicked, true, fonts.smallMed)) {
            toolbarsVisible_ = clicked == 1;
            layoutConfigDirty_ = true;
        }
    }

    dl->AddLine(ImVec2(p.x + 28.0f, p.y + 156.0f), ImVec2(p.x + W - 28.0f, p.y + 156.0f), color::BorderSoft, 1.0f);

    // Workspace layout reset.
    drawSpaced(dl, ImVec2(p.x + 28.0f, p.y + 174.0f), color::TextMuted, "WORKSPACE LAYOUT", fonts.smallMed, 1.2f);
    drawWrapped(dl, ImVec2(p.x + 29.0f, p.y + 196.0f), W - 220.0f, 2.0f, color::TextSoft,
                "Restore the default panel order, widths, visibility, and minimized states.", fonts.small);
    {
        ButtonOptions resetOpts;
        resetOpts.variant = ButtonVariant::Secondary;
        resetOpts.icon = Icon::Refresh;
        resetOpts.iconSize = 14.0f;
        resetOpts.tooltip = "Restore the default workspace layout";
        ImGui::SetCursorScreenPos(ImVec2(p.x + W - 28.0f - 156.0f, p.y + 184.0f));
        if (button("prefs.reset_layout", "Reset layout", ImVec2(156.0f, 34.0f), resetOpts)) resetLayout();
    }

    ButtonOptions closeOpts;
    closeOpts.variant = ButtonVariant::Primary;
    ImGui::SetCursorScreenPos(ImVec2(p.x + W - 24.0f - 100.0f, p.y + H - 24.0f - 38.0f));
    if (button("prefs.done", "Done", ImVec2(100.0f, 38.0f), closeOpts)) closeDialog = true;

    if (closeDialog || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
}

void App::renderHelpModal() {
    using namespace ui;
    using namespace uid;

    const float W = 720.0f;
    const float H = 570.0f;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(W, H), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 16.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, color::PanelRaised);
    ImGui::PushStyleColor(ImGuiCol_Border, color::BorderStrong);

    if (!ImGui::BeginPopupModal("##help_modal", nullptr, kModalFlags)) {
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(3);
        return;
    }

    const ImVec2 p = ImGui::GetWindowPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool closeDialog = false;

    drawTiny(dl, ImVec2(p.x + 24.0f, p.y + 17.0f), color::Text, "Help", fonts.displayBig, 24.0f);
    drawText(dl, ImVec2(p.x + 25.0f, p.y + 50.0f), color::TextDim, "Brutality quick reference", fonts.small);
    ImGui::SetCursorScreenPos(ImVec2(p.x + W - 24.0f - 34.0f, p.y + 18.0f));
    if (iconButton("help.close", Icon::Close, ImVec2(34.0f, 34.0f), "Close (Esc)")) closeDialog = true;

    drawSpaced(dl, ImVec2(p.x + 28.0f, p.y + 86.0f), color::TextMuted, "KEYBOARD SHORTCUTS", fonts.smallMed, 1.2f);

    struct ShortcutRow {
        const char* key;
        const char* action;
    };
    static const ShortcutRow rows[] = {
        {"Space", "Play / pause the pattern"},
        {"Enter", "Audition the selected note"},
        {"Esc", "Stop playback or close a popup"},
        {"Left / Right", "Select previous / next step"},
        {"Shift+Left / Right", "Select previous / next sequence"},
        {"Up / Down", "Pitch selected step (Shift = octave)"},
        {"X / Delete / Backspace", "Toggle selected step note / rest"},
        {"1 - 8", "Select sequence"},
        {"Ctrl+Z / Ctrl+Y", "Undo / redo"},
        {"Ctrl+C / Ctrl+X / Ctrl+V", "Copy, cut, paste selected step"},
        {"Ctrl+N", "Create a new project"},
        {"Ctrl+O / Ctrl+S", "Open / save (Ctrl+Shift+S = save as)"},
        {"Ctrl+R", "Read all sequences and settings from device"},
        {"Ctrl+Q", "Exit Brutality"},
        {"F1", "Open this help window"},
    };
    const float rowH = 24.0f;
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
        const float y = p.y + 110.0f + static_cast<float>(i) * rowH;
        if ((i & 1u) == 0u) {
            dl->AddRectFilled(ImVec2(p.x + 24.0f, y - 1.0f), ImVec2(p.x + W - 24.0f, y + rowH - 3.0f),
                              withAlpha(color::Card, 0.45f), 5.0f);
        }
        drawText(dl, ImVec2(p.x + 34.0f, y + 3.0f), color::TextSoft, rows[i].key, fonts.monoSmall);
        drawText(dl, ImVec2(p.x + 250.0f, y + 2.0f), color::TextDim, rows[i].action, fonts.small);
    }

    const float noteY = p.y + 110.0f + static_cast<float>(sizeof(rows) / sizeof(rows[0])) * rowH + 10.0f;
    drawWrapped(dl, ImVec2(p.x + 29.0f, noteY), W - 58.0f, 2.0f, color::TextMuted,
                "Use the File, Edit, View, and Help menus in the top bar for project actions, step editing, "
                "and showing or hiding workspace panels.",
                fonts.small);

    ButtonOptions closeOpts;
    closeOpts.variant = ButtonVariant::Primary;
    ImGui::SetCursorScreenPos(ImVec2(p.x + W - 24.0f - 100.0f, p.y + H - 24.0f - 38.0f));
    if (button("help.done", "Close", ImVec2(100.0f, 38.0f), closeOpts)) closeDialog = true;

    if (closeDialog || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
}

void App::renderAboutModal() {
    using namespace ui;
    using namespace uid;

    const float W = 540.0f;
    const float H = 340.0f;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(W, H), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 16.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, color::PanelRaised);
    ImGui::PushStyleColor(ImGuiCol_Border, color::BorderStrong);

    if (!ImGui::BeginPopupModal("##about_modal", nullptr, kModalFlags)) {
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(3);
        return;
    }

    const ImVec2 p = ImGui::GetWindowPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool closeDialog = false;

    // Accent app mark.
    dl->AddRectFilled(ImVec2(p.x + 24.0f, p.y + 26.0f), ImVec2(p.x + 64.0f, p.y + 66.0f), color::Accent, 11.0f);
    const float heights[4] = {0.34f, 0.62f, 0.88f, 0.48f};
    for (int i = 0; i < 4; ++i) {
        const float h = 20.0f * heights[i];
        const ImVec2 a(p.x + 33.0f + static_cast<float>(i) * 6.1f, p.y + 56.5f - h);
        dl->AddRectFilled(a, ImVec2(a.x + 3.6f, p.y + 56.5f), color::OnAccent, 1.6f);
    }
    drawTiny(dl, ImVec2(p.x + 78.0f, p.y + 22.0f), color::Text, "About Brutality", fonts.displayBig, 24.0f);
    drawText(dl, ImVec2(p.x + 80.0f, p.y + 54.0f), color::TextDim, std::string("Version ") + BTY_VERSION,
             fonts.small);
    ImGui::SetCursorScreenPos(ImVec2(p.x + W - 24.0f - 34.0f, p.y + 18.0f));
    if (iconButton("about.close", Icon::Close, ImVec2(34.0f, 34.0f), "Close (Esc)")) closeDialog = true;

    drawWrapped(dl, ImVec2(p.x + 29.0f, p.y + 102.0f), W - 58.0f, 3.0f, color::TextSoft,
                "Brutality is an unofficial native Linux sequence editor for the Arturia MicroBrute. "
                "It reads, edits, and writes the instrument's internal sequences over USB MIDI SysEx, "
                "supports portable .mbseq files, and includes a virtual MicroBrute for use without hardware.",
                fonts.body);

    drawWrapped(dl, ImVec2(p.x + 29.0f, p.y + 188.0f), W - 58.0f, 3.0f, color::TextMuted,
                "Not affiliated with, endorsed by, or supported by Arturia. MicroBrute is a trademark of its "
                "respective owner. Built with SDL2, Dear ImGui, ALSA, and optional PipeWire.",
                fonts.small);

    ButtonOptions closeOpts;
    closeOpts.variant = ButtonVariant::Primary;
    ImGui::SetCursorScreenPos(ImVec2(p.x + W - 24.0f - 100.0f, p.y + H - 24.0f - 38.0f));
    if (button("about.done", "Close", ImVec2(100.0f, 38.0f), closeOpts)) closeDialog = true;

    if (closeDialog || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
}

}  // namespace mb
