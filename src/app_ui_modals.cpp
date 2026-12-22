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

}  // namespace mb
