#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

#include "app.h"
#include "ui_shared.h"

namespace mb {

namespace {

void computePitchRange(const Sequence& seq, int& low, int& high) {
    int lo = 127;
    int hi = 0;
    for (int i = 0; i < seq.length; ++i) {
        if (seq.isNoteAt(i)) {
            lo = std::min(lo, static_cast<int>(seq.at(i)));
            hi = std::max(hi, static_cast<int>(seq.at(i)));
        }
    }
    if (lo > hi) {
        lo = 48;
        hi = 72;
    }
    low = std::min(lo - 4, 48);
    high = std::max(hi + 4, 72);
    if (high - low < 24) {
        const int mid = (high + low) / 2;
        low = mid - 12;
        high = mid + 12;
    }
    low = std::max(12, low);
    high = std::min(114, high);
}

}  // namespace

void App::renderCenter(float x, float y, float width, float height) {
    using namespace ui;
    using namespace uid;

    if (!ImGui::IsMouseDown(0)) rollDragUndoPushed_ = false;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::SetCursorScreenPos(ImVec2(x, y));
    ImGui::BeginChild("center_pane", ImVec2(width, height), false,
                      ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollWithMouse);
    {
        const int slot = selectedSlot_;
        Sequence& seq = project_[static_cast<size_t>(slot)];
        const float w = ImGui::GetContentRegionAvail().x;
        const bool playingThis = playState_ != PlayState::Stopped && playSlot_ == slot;

        const bool headerHidden = isPanelHidden("center.header");
        const bool gridHidden = isPanelHidden("center.grid");
        const bool pitchHidden = isPanelHidden("center.pitch");
        const bool transportHidden = isPanelHidden("center.transport");
        const bool headerMinimized = isPanelMinimized("center.header");
        const bool gridMinimized = isPanelMinimized("center.grid");
        const bool pitchMinimized = isPanelMinimized("center.pitch");
        const bool transportMinimized = isPanelMinimized("center.transport");

        const bool narrow = w < 580.0f;
        const int cols = narrow ? 8 : 16;
        const int rows = kMaxSteps / cols;
        const float pad = 14.0f;
        const float headerH = 26.0f;
        const float gapHeader = 10.0f;
        const float tileGap = 6.0f;
        const float rowGap = narrow ? 6.0f : 7.0f;
        const float tileW = std::floor((w - 2.0f * pad - static_cast<float>(cols - 1) * tileGap) / static_cast<float>(cols));
        const float tileH = narrow ? 30.0f : 52.0f;
        const float gridExpandedH = pad + headerH + gapHeader + static_cast<float>(rows) * tileH +
                                    static_cast<float>(rows - 1) * rowGap + pad;
        const float seqHeaderExpandedH = 84.0f;
        const float seqHeaderH = headerHidden ? 0.0f : (headerMinimized ? 40.0f : seqHeaderExpandedH);
        const float gridH = gridHidden ? 0.0f : (gridMinimized ? 40.0f : gridExpandedH);
        const float transportH = transportHidden ? 0.0f : (transportMinimized ? 40.0f : 70.0f);
        const float fixedH = seqHeaderH + gridH + transportH;
        const int fixedCount = (headerHidden ? 0 : 1) + (gridHidden ? 0 : 1) + (transportHidden ? 0 : 1);
        const int visibleCount = fixedCount + (pitchHidden ? 0 : 1);
        const float gapTotal = visibleCount > 1 ? static_cast<float>(visibleCount - 1) * 12.0f : 0.0f;
        const float pianoAvail = height - fixedH - gapTotal;
        const float pianoH = pitchHidden ? 0.0f : (pitchMinimized ? 40.0f : std::max(124.0f, pianoAvail));

        // ------------------------------------------------------------------
        // Sequence header
        // ------------------------------------------------------------------
        auto drawSequenceHeader = [&](float panelH) {
            PanelScope ps = beginPanel(ImVec2(w, panelH));
            ImDrawList* dl = ps.dl;
            const ImVec2 p = ps.p;
            registerPanelSurface("center.header", "center", p.x, p.y, ps.s.x, ps.s.y);
            const std::string title = sequenceDisplayName(seq, slot);
            panelDragHandle("center.header", p.x + w - 64.0f, p.y + 8.0f);
            if (panelMinimizeButton("center.header.min", ImVec2(p.x + w - 36.0f, p.y + 8.0f), headerMinimized)) {
                togglePanelMinimized("center.header");
            }

            if (headerMinimized) {
                drawText(dl, ImVec2(p.x + 18.0f, p.y + 11.0f), color::Text,
                         fitText(fonts.display, title, std::max(80.0f, w - 96.0f)), fonts.display);
            } else {
                const std::string shownTitle =
                    fitText(fonts.displayBig, title, std::max(90.0f, w - 286.0f));
                drawText(dl, ImVec2(p.x + 18.0f, p.y + 9.0f), color::Text, shownTitle, fonts.displayBig);
                const float titleW = measure(shownTitle, fonts.displayBig).x;
                const float renameX = p.x + 18.0f + titleW + 8.0f;
                ButtonOptions renameOpts;
                renameOpts.variant = ButtonVariant::Secondary;
                renameOpts.icon = Icon::Edit;
                renameOpts.iconSize = 13.0f;
                renameOpts.enabled = canEdit();
                renameOpts.tooltip = "Rename this sequence";
                ImGui::SetCursorScreenPos(ImVec2(renameX, p.y + 14.0f));
                if (button("center.rename", std::string(), ImVec2(24.0f, 24.0f), renameOpts)) {
                    beginRenameSequence(slot);
                }

                float tagX = renameX + 24.0f + 10.0f;
                if (unsavedToDevice_[static_cast<size_t>(slot)]) {
                    const float pw = drawPill(dl, ImVec2(tagX, p.y + 22.0f), "MODIFIED", color::AccentSoft,
                                              color::AccentText, fonts.monoSmall, 20.0f);
                    tagX += pw + 6.0f;
                }
                if (playingThis) {
                    std::string label = playState_ == PlayState::Playing ? "PLAYING" : "PAUSED";
                    if (playbackOutput_ == PlaybackOutput::Synth) label += " · SYNTH";
                    drawPill(dl, ImVec2(tagX, p.y + 22.0f), label, color::GreenSoft, color::Green, fonts.monoSmall,
                             20.0f);
                }

                auto plural = [](int n, const char* one, const char* many) {
                    return std::to_string(n) + " " + (n == 1 ? one : many);
                };
                const std::string meta = plural(seq.length, "step", "steps") + "  ·  " +
                                         plural(seq.noteCount(), "note", "notes") + "  ·  " +
                                         plural(seq.restCount(), "rest", "rests");
                drawText(dl, ImVec2(p.x + 19.0f, p.y + 51.0f), color::TextDim, meta, fonts.small);

                std::string fileText = "Not saved to a file";
                if (!currentFile_.empty()) {
                    fileText = "File: " + std::filesystem::path(currentFile_).filename().string();
                }
                const float fileMax = std::max(80.0f, w * 0.34f);
                const float undoRedoW = 36.0f + 4.0f + 36.0f + 12.0f;
                drawTextRight(dl, p.x + w - 18.0f - 56.0f - undoRedoW + 4.0f, p.y + 56.0f, color::TextMuted,
                              fitText(fonts.small, fileText, std::min(fileMax, std::max(60.0f, w * 0.34f - undoRedoW))),
                              fonts.small);

                const float redoRight = p.x + w - 72.0f;
                const ImVec2 redoPos(redoRight - 36.0f, p.y + 12.0f);
                const ImVec2 undoPos(redoRight - 36.0f - 4.0f - 36.0f, p.y + 12.0f);
                ImGui::SetCursorScreenPos(undoPos);
                if (iconButton("center.undo", Icon::Undo, ImVec2(36.0f, 36.0f), "Undo (Ctrl+Z)",
                               canEdit() && !undoStack_.empty(), false, 16.0f)) {
                    undo();
                }
                ImGui::SetCursorScreenPos(redoPos);
                if (iconButton("center.redo", Icon::Redo, ImVec2(36.0f, 36.0f), "Redo (Ctrl+Shift+Z)",
                               canEdit() && !redoStack_.empty(), false, 16.0f)) {
                    redo();
                }
            }
            endPanel(ps);
        };

        // ------------------------------------------------------------------
        // Step grid
        // ------------------------------------------------------------------
        auto drawStepGrid = [&](float panelH) {
            PanelScope ps = beginPanel(ImVec2(w, panelH));
            ImDrawList* dl = ps.dl;
            const ImVec2 p = ps.p;
            registerPanelSurface("center.grid", "center", p.x, p.y, ps.s.x, ps.s.y);
            panelDragHandle("center.grid", p.x + w - 64.0f, p.y + 10.0f);
            if (panelMinimizeButton("center.grid.min", ImVec2(p.x + w - 36.0f, p.y + 10.0f), gridMinimized)) {
                togglePanelMinimized("center.grid");
            }
            drawSpaced(dl, ImVec2(p.x + pad, p.y + (gridMinimized ? 12.0f : pad + 7.0f)), color::TextDim, "STEP GRID",
                       fonts.smallMed, 1.4f);

            if (!gridMinimized) {
            // Length segmented control on the right.
            const char* lengthLabels[4] = {"8", "16", "32", "64"};
            const int lengthValues[4] = {8, 16, 32, 64};
            const float segW = 148.0f;
            const float segH = 26.0f;
            const ImVec2 segPos(p.x + w - pad - segW - 58.0f, p.y + pad);
            int lengthSelected = -1;
            for (int i = 0; i < 4; ++i) {
                if (seq.length == lengthValues[i]) lengthSelected = i;
            }
            drawTextRight(dl, segPos.x - 9.0f, p.y + pad + 6.5f, color::TextMuted, "LENGTH", fonts.monoSmall);
            ImGui::SetCursorScreenPos(segPos);
            int lengthClicked = -1;
            if (segmented("grid.length", lengthLabels, 4, lengthSelected, ImVec2(segW, segH), lengthClicked, canEdit(),
                          fonts.monoSmall)) {
                setSelectedLength(lengthValues[lengthClicked]);
            }

            // Hint text between the section label and the length control.
            const float hintX = p.x + pad + 88.0f;
            const float hintMax = segPos.x - 58.0f - hintX;
            if (hintMax > 110.0f) {
                drawText(dl, ImVec2(hintX, p.y + pad + 6.0f), color::TextMuted,
                         fitText(fonts.small, "Click a step to inspect  ·  double-click toggles rest", hintMax), fonts.small);
            }

            const float gridTop = p.y + pad + headerH + gapHeader;
            for (int step = 0; step < kMaxSteps; ++step) {
                const int col = step % cols;
                const int row = step / cols;
                const ImVec2 tp(p.x + pad + static_cast<float>(col) * (tileW + tileGap),
                                gridTop + static_cast<float>(row) * (tileH + rowGap));
                const ImVec2 ts(tileW, tileH);

                const bool active = step < seq.length;
                const bool wasActive = active;
                const bool isPlaying = playingThis && step == playStep_;

                ImGui::PushID(step);
                const bool clicked = hitBox("tile", tp, ts);
                const bool hovered = ImGui::IsItemHovered();
                const bool dbl = hovered && ImGui::IsMouseDoubleClicked(0);
                if (clicked && canEdit()) {
                    if (!active) {
                        // Clicking an unlit step extends the sequence with a rest.
                        writeStepRest(slot, step, true);
                    } else {
                        selectStep(step);
                    }
                }
                if (dbl && wasActive && canEdit()) toggleStepRest(slot, step);

                const bool nowActive = step < seq.length;
                const bool nowNote = nowActive && seq.isNoteAt(step);
                const bool nowSelected = step == selectedStep_;

                ImU32 bg = color::Inset;
                ImU32 border = color::BorderSoft;
                ImU32 numCol = color::TextMuted;
                float borderThick = 1.0f;
                const float rounding = 9.0f;

                if (nowNote) {
                    const ImU32 c = noteColor(seq.at(step));
                    bg = mixColor(color::Panel, c, nowSelected ? 0.27f : (hovered ? 0.24f : 0.16f));
                    border = nowSelected ? color::Accent : withAlpha(c, hovered ? 0.78f : 0.42f);
                    numCol = withAlpha(mixColor(c, color::Text, 0.35f), 0.85f);
                } else if (nowActive) {
                    bg = nowSelected ? color::Card : (hovered ? color::PanelRaised : color::Inset);
                    border = nowSelected ? color::Accent : (hovered ? color::BorderStrong : color::BorderSoft);
                    numCol = withAlpha(color::TextDim, 0.9f);
                } else {
                    bg = withAlpha(color::Inset, 0.55f);
                    border = nowSelected ? color::Accent
                                         : (hovered && canEdit() ? color::BorderStrong
                                                                 : withAlpha(color::BorderSoft, 0.6f));
                    numCol = nowSelected ? color::AccentText : withAlpha(color::TextMuted, 0.65f);
                }
                if (nowSelected) borderThick = 2.0f;

                dl->AddRectFilled(tp, ImVec2(tp.x + ts.x, tp.y + ts.y), bg, rounding);
                if (nowSelected && nowActive) {
                    // Soft accent halo behind the selected tile's border.
                    dl->AddRect(ImVec2(tp.x - 2.0f, tp.y - 2.0f), ImVec2(tp.x + ts.x + 2.0f, tp.y + ts.y + 2.0f),
                                withAlpha(color::Accent, 0.22f), rounding + 2.0f, 0, 2.0f);
                }
                dl->AddRect(ImVec2(tp.x + 0.5f, tp.y + 0.5f), ImVec2(tp.x + ts.x - 0.5f, tp.y + ts.y - 0.5f), border,
                            rounding, 0, borderThick);

                const ImVec2 center(tp.x + ts.x * 0.5f, tp.y + ts.y * 0.5f);
                drawTiny(dl, ImVec2(tp.x + 6.0f, tp.y + 4.5f), numCol, pad2(step + 1), fonts.monoSmall, 9.5f);

                if (nowNote) {
                    const uint8_t note = seq.at(step);
                    const ImU32 c = noteColor(note);
                    const std::string name = noteName(note);
                    ImFont* font = fonts.smallMed;
                    float fs = 12.0f;
                    if (tileW >= 44.0f) {
                        font = fonts.tile;
                        fs = font->FontSize;
                    } else if (tileW >= 36.0f) {
                        font = fonts.bodySemi;
                        fs = 14.0f;
                    }
                    const float tw = tinyWidth(name, font, fs);
                    drawTiny(dl, ImVec2(center.x - tw * 0.5f, center.y - fs * 0.5f + 0.5f), mixColor(c, color::Text, 0.63f),
                             name, font, fs);
                    const float stripW = std::min(tileW - 18.0f, 26.0f);
                    if (stripW > 6.0f) {
                        dl->AddRectFilled(ImVec2(center.x - stripW * 0.5f, tp.y + tileH - 8.0f),
                                          ImVec2(center.x + stripW * 0.5f, tp.y + tileH - 5.0f),
                                          withAlpha(c, hovered || nowSelected ? 0.95f : 0.72f), 1.5f);
                    }
                } else if (nowActive) {
                    const ImU32 restCol = withAlpha(color::TextDim, hovered || nowSelected ? 0.95f : 0.55f);
                    drawIcon(dl, Icon::Rest, ImVec2(center.x, center.y + 1.0f), std::min(tileW * 0.45f, 17.0f), restCol, 2.0f);
                    const float stripW = std::min(tileW - 18.0f, 26.0f);
                    if (stripW > 6.0f) {
                        dl->AddRectFilled(ImVec2(center.x - stripW * 0.5f, tp.y + tileH - 8.0f),
                                          ImVec2(center.x + stripW * 0.5f, tp.y + tileH - 5.0f),
                                          withAlpha(color::BorderStrong, hovered || nowSelected ? 0.9f : 0.6f), 1.5f);
                    }
                } else if (hovered && canEdit()) {
                    drawIcon(dl, Icon::Plus, center, 10.0f, withAlpha(color::TextDim, 0.75f), 1.6f);
                }

                if (isPlaying && nowActive) {
                    dl->AddRect(ImVec2(tp.x + 3.0f, tp.y + 3.0f), ImVec2(tp.x + ts.x - 3.0f, tp.y + ts.y - 3.0f),
                                color::Green, rounding - 2.5f, 0, 1.8f);
                    dl->AddCircleFilled(ImVec2(tp.x + ts.x - 9.0f, tp.y + 9.5f), 2.6f, color::Green, 12);
                }

                if (hovered && canEdit()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                if (hovered && !ImGui::IsMouseDown(0)) {
                    std::string tip;
                    if (nowNote) {
                        tip = "Step " + pad2(step + 1) + "  ·  " + noteName(seq.at(step)) + "  (MIDI " +
                              std::to_string(static_cast<int>(seq.at(step))) + ")";
                    } else if (nowActive) {
                        tip = "Step " + pad2(step + 1) + "  ·  Rest";
                    } else {
                        tip = "Step " + pad2(step + 1) + "  ·  Outside sequence. Click to extend.";
                    }
                    ImGui::SetTooltip("%s", tip.c_str());
                }
                ImGui::PopID();
            }
            }
            endPanel(ps);
        };

        // ------------------------------------------------------------------
        // Piano roll / pitch lane
        // ------------------------------------------------------------------
        auto drawPitchLane = [&](float panelH) {
            PanelScope ps = beginPanel(ImVec2(w, panelH));
            ImDrawList* dl = ps.dl;
            const ImVec2 p = ps.p;
            registerPanelSurface("center.pitch", "center", p.x, p.y, ps.s.x, ps.s.y);
            panelDragHandle("center.pitch", p.x + w - 64.0f, p.y + 8.0f);
            if (panelMinimizeButton("center.pitch.min", ImVec2(p.x + w - 36.0f, p.y + 8.0f), pitchMinimized)) {
                togglePanelMinimized("center.pitch");
            }
            drawSpaced(dl, ImVec2(p.x + 14.0f, p.y + (pitchMinimized ? 12.0f : 13.0f)), color::TextDim, "PITCH LANE",
                       fonts.smallMed, 1.4f);

            if (pitchMinimized) {
                endPanel(ps);
            } else {
            const float hintX = p.x + 14.0f + 90.0f;
            const float hintMax = w - 28.0f - 90.0f - 76.0f - 30.0f;
            if (hintMax > 120.0f) {
                drawText(dl, ImVec2(hintX, p.y + 12.0f), color::TextMuted,
                         fitText(fonts.small, "Click or drag across steps to draw notes", hintMax), fonts.small);
            }

            int low = 48;
            int high = 72;
            computePitchRange(seq, low, high);
            std::string rangeText = noteName(low) + " - " + noteName(high);
            drawTextRight(dl, p.x + w - 70.0f, p.y + 13.0f, color::TextMuted, rangeText, fonts.monoSmall);

            const float labelW = 30.0f;
            const float laneX0 = p.x + 14.0f + labelW;
            const float laneX1 = p.x + w - 14.0f;
            const float laneY0 = p.y + 40.0f;
            const float laneY1 = p.y + panelH - 14.0f;
            const float laneW = std::max(40.0f, laneX1 - laneX0);
            const float laneH = std::max(24.0f, laneY1 - laneY0);
            const int pitchCount = high - low + 1;
            const float rowH = laneH / static_cast<float>(pitchCount);
            const float colW = laneW / 64.0f;
            auto yForPitch = [&](int pitch) { return laneY0 + static_cast<float>(high - pitch) * rowH; };

            dl->AddRectFilled(ImVec2(laneX0, laneY0), ImVec2(laneX1, laneY0 + laneH), color::Inset, 10.0f);
            dl->AddRect(ImVec2(laneX0 + 0.5f, laneY0 + 0.5f), ImVec2(laneX1 - 0.5f, laneY0 + laneH - 0.5f), color::BorderSoft,
                        10.0f, 0, 1.0f);

            dl->PushClipRect(ImVec2(laneX0 + 1.0f, laneY0 + 1.0f), ImVec2(laneX1 - 1.0f, laneY0 + laneH - 1.0f), true);

            // Octave bands.
            for (int octave = -1; octave <= 10; ++octave) {
                const int cNote = (octave + 1) * 12;
                if (cNote + 11 < low || cNote > high) continue;
                const float top = yForPitch(std::min(high, cNote + 11));
                const float bottom = yForPitch(std::max(low, cNote)) + rowH;
                if (((octave % 2) + 2) % 2 == 0) {
                    dl->AddRectFilled(ImVec2(laneX0, top), ImVec2(laneX1, bottom), rgb(0xFFFFFF, 0.022f));
                }
                if (cNote >= low && cNote <= high) {
                    const float y = yForPitch(cNote);
                    dl->AddLine(ImVec2(laneX0, y), ImVec2(laneX1, y), withAlpha(color::Border, 0.6f), 1.0f);
                }
            }

            // Beat markers.
            for (int step = 0; step <= 64; ++step) {
                if (step == 64) break;
                const float x = laneX0 + static_cast<float>(step) * colW;
                if (step % 4 == 0) {
                    dl->AddLine(ImVec2(x, laneY0), ImVec2(x, laneY0 + laneH),
                                withAlpha(color::Border, step % 16 == 0 ? 0.55f : 0.3f), 1.0f);
                }
            }
            // Inactive region beyond the sequence length.
            if (seq.length < 64) {
                const float x = laneX0 + static_cast<float>(std::max(0, seq.length)) * colW;
                const float x0 = std::clamp(x, laneX0 + 1.0f, laneX1 - 1.0f);
                dl->AddRectFilled(ImVec2(x0, laneY0), ImVec2(laneX1, laneY1), rgb(0x090B0E, 0.62f));
                dl->AddLine(ImVec2(x0, laneY0), ImVec2(x0, laneY1), withAlpha(color::BorderStrong, 0.85f), 1.0f);
            }

            // Selected step column.
            if (seq.length > 0 && selectedStep_ >= 0 && selectedStep_ < seq.length) {
                const float sx0 = laneX0 + static_cast<float>(selectedStep_) * colW;
                dl->AddRectFilled(ImVec2(sx0, laneY0), ImVec2(sx0 + colW, laneY1), withAlpha(color::Accent, 0.12f));
                dl->AddLine(ImVec2(sx0, laneY0), ImVec2(sx0, laneY1), withAlpha(color::Accent, 0.42f), 1.0f);
                dl->AddLine(ImVec2(sx0 + colW, laneY0), ImVec2(sx0 + colW, laneY1), withAlpha(color::Accent, 0.42f), 1.0f);
            }
            // Playhead column.
            const bool playingHere = playingThis && playStep_ >= 0 && playStep_ < seq.length;
            if (playingHere) {
                const float px = laneX0 + static_cast<float>(playStep_) * colW;
                dl->AddRectFilled(ImVec2(px, laneY0), ImVec2(px + colW, laneY1), withAlpha(color::Green, 0.11f));
                dl->AddRectFilled(ImVec2(px, laneY0), ImVec2(px + colW, laneY0 + 2.5f), color::Green);
            }

            // Notes and rests.
            const float noteH = std::clamp(rowH * 0.86f, 5.0f, 13.0f);
            const float insetX = std::min(1.6f, colW * 0.1f);
            for (int step = 0; step < seq.length; ++step) {
                const float x0 = laneX0 + static_cast<float>(step) * colW + insetX;
                const float x1 = laneX0 + static_cast<float>(step + 1) * colW - insetX;
                if (seq.isNoteAt(step)) {
                    const int pitch = seq.at(step);
                    const float yc = yForPitch(pitch) + rowH * 0.5f;
                    const ImU32 c = noteColor(pitch);
                    const float h = std::max(noteH, 5.0f);
                    dl->AddRectFilled(ImVec2(x0, yc - h * 0.5f), ImVec2(std::max(x1, x0 + 2.0f), yc + h * 0.5f), c, 2.4f);
                    if (step == selectedStep_ || (playingHere && step == playStep_)) {
                        dl->AddRect(ImVec2(x0 - 0.6f, yc - h * 0.5f - 0.6f),
                                    ImVec2(std::max(x1, x0 + 2.0f) + 0.6f, yc + h * 0.5f + 0.6f),
                                    withAlpha(color::Text, 0.82f), 3.0f, 0, 1.2f);
                    }
                } else {
                    const float cx = (x0 + x1) * 0.5f;
                    const bool hot = step == selectedStep_ || (playingHere && step == playStep_);
                    dl->AddRectFilled(ImVec2(cx - 2.6f, laneY1 - 8.0f), ImVec2(cx + 2.6f, laneY1 - 5.4f),
                                      withAlpha(color::TextDim, hot ? 0.95f : 0.55f), 1.3f);
                }
            }

            if (seq.empty()) {
                drawTextCentered(dl, ImVec2((laneX0 + laneX1) * 0.5f, (laneY0 + laneY1) * 0.5f), color::TextDim,
                                 "This sequence is empty. Click a step tile above to start.", fonts.small);
            }
            dl->PopClipRect();

            // Octave labels on the left.
            for (int octave = 0; octave <= 9; ++octave) {
                const int cNote = (octave + 1) * 12;
                if (cNote < low || cNote > high) continue;
                const float yc = yForPitch(cNote) + rowH * 0.5f;
                if (yc < laneY0 + 2.0f || yc > laneY1 - 2.0f) continue;
                drawTextRight(dl, laneX0 - 7.0f, yc - 6.0f, color::TextMuted, noteName(cNote), fonts.monoSmall);
            }

            // Interaction.
            ImGui::PushID("piano");
            ImGui::SetCursorScreenPos(ImVec2(laneX0, laneY0));
            ImGui::InvisibleButton("lane", ImVec2(laneW, laneH));
            const bool hovered = ImGui::IsItemHovered();
            const bool activeItem = ImGui::IsItemActive();
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            const bool inside = mouse.x >= laneX0 && mouse.x < laneX1 && mouse.y >= laneY0 && mouse.y < laneY1;
            const int hoverStep = static_cast<int>((mouse.x - laneX0) / colW);
            const int hoverPitch = std::clamp(high - static_cast<int>((mouse.y - laneY0) / rowH), 1, 126);

            if (activeItem && ImGui::IsMouseDown(0) && canEdit() && inside && hoverStep >= 0 && hoverStep < seq.length) {
                const bool changed = writeStepNote(slot, hoverStep, static_cast<uint8_t>(hoverPitch), !rollDragUndoPushed_);
                if (changed) rollDragUndoPushed_ = true;
                rollDragStep_ = hoverStep;
            }
            if (hovered && !ImGui::IsMouseDown(0)) {
                ImGui::SetMouseCursor(canEdit() ? ImGuiMouseCursor_Hand : ImGuiMouseCursor_Arrow);
                if (canEdit() && inside && hoverStep >= 0 && hoverStep < seq.length) {
                    const float x0 = laneX0 + static_cast<float>(hoverStep) * colW + insetX;
                    const float x1 = laneX0 + static_cast<float>(hoverStep + 1) * colW - insetX;
                    const float yc = yForPitch(hoverPitch) + rowH * 0.5f;
                    const float h = std::max(noteH, 5.0f);
                    const ImU32 c = noteColor(hoverPitch);
                    dl->AddRectFilled(ImVec2(x0, yc - h * 0.5f), ImVec2(std::max(x1, x0 + 2.0f), yc + h * 0.5f),
                                      withAlpha(c, 0.38f), 2.4f);
                    dl->AddRect(ImVec2(x0 - 0.5f, yc - h * 0.5f - 0.5f),
                                ImVec2(std::max(x1, x0 + 2.0f) + 0.5f, yc + h * 0.5f + 0.5f), withAlpha(color::Text, 0.55f),
                                3.0f, 0, 1.0f);
                    ImGui::SetTooltip("Step %s  ·  %s (MIDI %d)", pad2(hoverStep + 1).c_str(),
                                      noteName(hoverPitch).c_str(), hoverPitch);
                }
            }
            ImGui::PopID();
            endPanel(ps);
            }
        };

        // ------------------------------------------------------------------
        // Transport bar
        // ------------------------------------------------------------------
        auto drawTransport = [&](float panelH) {
            PanelScope ps = beginPanel(ImVec2(w, panelH));
            ImDrawList* dl = ps.dl;
            const ImVec2 p = ps.p;
            registerPanelSurface("center.transport", "center", p.x, p.y, ps.s.x, ps.s.y);
            panelDragHandle("center.transport", p.x + w - 64.0f, p.y + (transportMinimized ? 8.0f : 23.0f));
            if (panelMinimizeButton("center.transport.min",
                                    ImVec2(p.x + w - 36.0f, p.y + (transportMinimized ? 8.0f : 23.0f)),
                                    transportMinimized)) {
                togglePanelMinimized("center.transport");
            }
            if (transportMinimized) {
                drawSpaced(dl, ImVec2(p.x + 14.0f, p.y + 12.0f), color::TextDim, "TRANSPORT", fonts.smallMed, 1.4f);
                drawTextRight(dl, p.x + w - 70.0f, p.y + 13.0f, color::TextMuted,
                              playState_ == PlayState::Playing ? "PLAYING" : (playState_ == PlayState::Paused ? "PAUSED" : "SPACE TO PLAY"),
                              fonts.monoSmall);
                endPanel(ps);
            } else {
            const float cy = p.y + panelH * 0.5f;

            const bool playing = playState_ == PlayState::Playing;
            const bool paused = playState_ == PlayState::Paused;

            ImGui::SetCursorScreenPos(ImVec2(p.x + 12.0f, p.y + 12.0f));
            ButtonOptions playOpts;
            playOpts.variant = ButtonVariant::Primary;
            playOpts.icon = playing ? Icon::Pause : Icon::Play;
            playOpts.iconSize = 17.0f;
            playOpts.enabled = canPlay();
            playOpts.tooltip = playbackOutput_ == PlaybackOutput::Synth ? "Play / pause on the MicroBrute synth via USB/MIDI (Space)"
                                                                        : "Play / pause preview (Space)";
            if (button("tr.play", std::string(), ImVec2(46.0f, 46.0f), playOpts)) togglePlayPause();

            ImGui::SetCursorScreenPos(ImVec2(p.x + 12.0f + 46.0f + 6.0f, p.y + 18.0f));
            if (iconButton("tr.stop", Icon::Stop, ImVec2(34.0f, 34.0f), "Stop (Esc)", playState_ != PlayState::Stopped, false,
                           13.0f)) {
                stopPlayback();
            }
            ImGui::SetCursorScreenPos(ImVec2(p.x + 12.0f + 46.0f + 6.0f + 34.0f + 4.0f, p.y + 18.0f));
            if (toggleIcon("tr.loop", Icon::Loop, ImVec2(34.0f, 34.0f), loop_, "Loop playback", true)) loop_ = !loop_;

            // Tempo.
            {
                const float tx = p.x + 154.0f;
                drawSpaced(dl, ImVec2(tx, p.y + 12.0f), color::TextMuted, "TEMPO", fonts.smallMed, 1.1f);
                ButtonOptions mini;
                mini.variant = ButtonVariant::Secondary;
                mini.font = fonts.bodySemi;
                mini.enabled = true;
                ImGui::SetCursorScreenPos(ImVec2(tx, p.y + 31.0f));
                if (button("tr.bpm_minus", "-", ImVec2(24.0f, 26.0f), mini)) {
                    bpm_ = std::max(40, bpm_ - (ImGui::GetIO().KeyShift ? 10 : 1));
                }
                const ImVec2 valPos(tx + 26.0f, p.y + 31.0f);
                dl->AddRectFilled(valPos, ImVec2(valPos.x + 46.0f, valPos.y + 26.0f), color::Inset, 7.0f);
                dl->AddRect(ImVec2(valPos.x + 0.5f, valPos.y + 0.5f), ImVec2(valPos.x + 45.5f, valPos.y + 25.5f),
                            color::BorderSoft, 7.0f, 0, 1.0f);
                const std::string bpmText = std::to_string(bpm_);
                const ImVec2 bpmSize = measure(bpmText, fonts.bodySemi);
                drawText(dl, ImVec2(valPos.x + (46.0f - bpmSize.x) * 0.5f, valPos.y + (26.0f - bpmSize.y) * 0.5f),
                         color::Text, bpmText, fonts.bodySemi);
                if (hitBox("tr.bpm_val", valPos, ImVec2(46.0f, 26.0f))) {
                    const float wheel = ImGui::GetIO().MouseWheel;
                    if (wheel != 0.0f) bpm_ = std::clamp(bpm_ + (wheel > 0 ? 1 : -1) * (ImGui::GetIO().KeyShift ? 10 : 1), 40, 220);
                }
                if (ImGui::IsItemHovered()) {
                    if (ImGui::IsMouseDoubleClicked(0)) bpm_ = 110;
                    ImGui::SetTooltip("Preview tempo: scroll or use - / + (Shift = 10 BPM). Double-click for 110 BPM.");
                }
                ImGui::SetCursorScreenPos(ImVec2(tx + 26.0f + 46.0f + 2.0f, p.y + 31.0f));
                if (button("tr.bpm_plus", "+", ImVec2(24.0f, 26.0f), mini)) {
                    bpm_ = std::min(220, bpm_ + (ImGui::GetIO().KeyShift ? 10 : 1));
                }
                drawText(dl, ImVec2(tx + 26.0f + 46.0f + 2.0f + 24.0f + 6.0f, p.y + 37.0f), color::TextMuted, "BPM",
                         fonts.small);
            }

            dl->AddLine(ImVec2(p.x + 294.0f, p.y + 15.0f), ImVec2(p.x + 294.0f, p.y + 55.0f), color::BorderSoft, 1.0f);

            // Right side: audition + synth output + audio indicator. On narrow
            // windows the audio indicator collapses to a single status dot so
            // the playhead readout keeps its room.
            const bool compactTransport = w < 760.0f;
            const float transportRight = p.x + w - 70.0f;
            const float audW = compactTransport ? 96.0f : 104.0f;
            const float audX = transportRight - audW;
            const float synthW = compactTransport ? 78.0f : 94.0f;
            const float synthX = audX - 8.0f - synthW;
            const float audioW = compactTransport ? 20.0f : 86.0f;
            const float audioX = synthX - 8.0f - audioW;

            const float playX = p.x + 304.0f;
            const float playW = std::max(40.0f, audioX - 8.0f - playX);
            {
                const int stepLength = currentStepLength();
                std::string lenLabel = "1/16";
                if (stepLength == 4) lenLabel = "1/4";
                else if (stepLength == 8) lenLabel = "1/8";
                else if (stepLength == 32) lenLabel = "1/32";
                const std::string cap =
                    (compactTransport ? "PLAYHEAD · " + lenLabel + " NOTE" : "PLAYHEAD  ·  " + lenLabel + " NOTE");
                drawSpaced(dl, ImVec2(playX, p.y + 12.0f), color::TextMuted, fitText(fonts.monoSmall, cap, playW), fonts.monoSmall,
                           1.0f);

                const bool transportActive = (playing || paused) && playSlot_ == slot;
                const int shownStep = transportActive ? playStep_ : selectedStep_;
                const int length = std::max(1, seq.length);
                std::string stepText = "Step " + pad2(std::min(shownStep, length - 1) + 1) + " / " + pad2(length);
                if (measure(stepText, fonts.bodyMed).x > playW) {
                    stepText = pad2(std::min(shownStep, length - 1) + 1) + " / " + std::to_string(length);
                }
                drawText(dl, ImVec2(playX, p.y + 27.0f), transportActive ? color::Green : color::TextSoft, stepText, fonts.bodyMed);

                const ImVec2 barPos(playX, p.y + 52.0f);
                const ImVec2 barSize(std::min(playW, 220.0f), 4.0f);
                dl->AddRectFilled(barPos, ImVec2(barPos.x + barSize.x, barPos.y + barSize.y), color::Inset, 2.0f);
                float frac = 0.0f;
                if (seq.length > 0) {
                    if (playing && playSlot_ == slot) {
                        frac = (static_cast<float>(playStep_) + static_cast<float>(std::clamp(playPhase_ / std::max(1.0, stepDurationMs()), 0.0, 1.0))) /
                               static_cast<float>(seq.length);
                    } else if (paused && playSlot_ == slot) {
                        frac = (static_cast<float>(playStep_) + 0.999f) / static_cast<float>(seq.length);
                    } else {
                        frac = static_cast<float>(selectedStep_ + 1) / static_cast<float>(seq.length);
                    }
                    frac = std::clamp(frac, 0.0f, 1.0f);
                }
                if (frac > 0.0f) {
                    dl->AddRectFilled(barPos, ImVec2(barPos.x + barSize.x * frac, barPos.y + barSize.y),
                                      playing || paused ? color::Green : color::Accent, 2.0f);
                }
            }

            // Audio status.
            {
                const bool audioReady = preview_.available();
                const std::string label = audioReady ? "AUDIO READY" : "NO AUDIO";
                const ImU32 col = audioReady ? color::Green : color::Amber;
                const float tw = tinyWidth(label, fonts.monoSmall, 9.5f);
                const float sx = compactTransport ? audioX + audioW * 0.5f - 3.0f : audioX + audioW - tw - 8.0f;
                dl->AddCircleFilled(ImVec2(sx, cy), compactTransport ? 3.6f : 3.0f, withAlpha(col, 0.9f), 12);
                if (!compactTransport) {
                    drawTiny(dl, ImVec2(sx + 8.0f, cy - 5.0f), col, label, fonts.monoSmall, 9.5f);
                }
                if (hitBox("tr.audio", ImVec2(audioX, p.y + 20.0f), ImVec2(audioW, 30.0f))) {
                    if (!audioReady) {
                        toast("Audio preview is unavailable: " + preview_.error(), LogLevel::Info, 3600);
                    } else {
                        toast("Preview audio output is ready (sound card via SDL).", LogLevel::Info, 2400);
                    }
                }
                if (ImGui::IsItemHovered()) {
                    if (!audioReady) {
                        ImGui::SetTooltip("No audio device could be opened: %s\nPlayback still runs visually.",
                                          preview_.error().c_str());
                    } else {
                        ImGui::SetTooltip("Built-in preview synth is ready. Audio follows your preview playhead.");
                    }
                }
            }

            const bool synthMode = playbackOutput_ == PlaybackOutput::Synth;
            {
                ButtonOptions synth;
                synth.variant = ButtonVariant::Secondary;
                synth.icon = Icon::Usb;
                synth.iconSize = 15.0f;
                synth.font = fonts.smallMed;
                synth.enabled = synthOutputReady();
                synth.selected = synthMode;
                synth.tooltip = synthMode
                                    ? "Playing directly on the MicroBrute synth via USB/MIDI (not stored on the device). Click to switch back to preview audio."
                                    : (isDemoConnected() ? "Virtual demo device has no synth audio. Connect a MicroBrute to play directly over USB/MIDI."
                                                         : (connected_ ? "Play the current sequence directly on the MicroBrute synth via USB/MIDI without writing it to the device."
                                                                       : "Connect a MicroBrute to play this sequence on its synth via USB/MIDI."));
                ImGui::SetCursorScreenPos(ImVec2(synthX, p.y + 17.0f));
                if (button("tr.synth", "Synth", ImVec2(synthW, 36.0f), synth)) {
                    setPlaybackOutput(synthMode ? PlaybackOutput::Preview : PlaybackOutput::Synth);
                }
            }

            const bool auditionAvailable = canAuditionSelected();
            {
                ButtonOptions aud;
                aud.variant = ButtonVariant::Secondary;
                aud.icon = Icon::Speaker;
                aud.iconSize = 15.0f;
                aud.enabled = auditionAvailable;
                aud.tooltip = synthMode ? "Play the selected note on the MicroBrute synth (Enter)"
                                        : "Play the selected note (Enter)";
                ImGui::SetCursorScreenPos(ImVec2(audX, p.y + 17.0f));
                if (button("tr.audition", "Audition", ImVec2(audW, 36.0f), aud)) auditionSelectedNote();
            }
            endPanel(ps);
            }
        };

        float cursorY = y;
        bool firstVisible = true;
        for (const std::string& id : centerPanels_) {
            if (isPanelHidden(id.c_str())) continue;
            if (!firstVisible) cursorY += 12.0f;
            firstVisible = false;
            float panelH = 40.0f;
            if (id == "center.header") panelH = seqHeaderH;
            else if (id == "center.grid") panelH = gridH;
            else if (id == "center.pitch") panelH = pianoH;
            else if (id == "center.transport") panelH = transportH;
            ImGui::SetCursorScreenPos(ImVec2(x, cursorY));
            if (id == "center.header") drawSequenceHeader(panelH);
            else if (id == "center.grid") drawStepGrid(panelH);
            else if (id == "center.pitch") drawPitchLane(panelH);
            else if (id == "center.transport") drawTransport(panelH);
            cursorY += panelH;
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
}

}  // namespace mb
