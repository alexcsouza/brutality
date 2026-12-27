#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <string>

#include "app.h"
#include "protocol.h"
#include "ui_shared.h"

namespace mb {

void App::renderInspector(float x, float y, float width, float height) {
    using namespace ui;
    using namespace uid;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::SetCursorScreenPos(ImVec2(x, y));
    ImGui::BeginChild("inspector_pane", ImVec2(width, height), false,
                      ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollWithMouse);
    {
        const float w = ImGui::GetContentRegionAvail().x;
        bool first = true;
        for (const std::string& id : rightPanels_) {
            if (isPanelHidden(id.c_str())) continue;
            if (!first) gapY(12.0f);
            first = false;
            renderSideContainer(id, w, "right");
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
}

void App::renderInspectorContainer(const std::string& id, float width, const char* column) {
    using namespace ui;
    using namespace uid;
    const int slot = selectedSlot_;
    Sequence& seq = project_[static_cast<size_t>(slot)];
    const float w = width;
    const bool stepValid = selectedStep_ >= 0 && selectedStep_ < seq.length;
    const bool isNote = stepValid && seq.isNoteAt(selectedStep_);
    const bool isRest = stepValid && seq.isRestAt(selectedStep_);
    const uint8_t value = stepValid ? seq.at(selectedStep_) : kRest;

    if (id == "inspector.step") {
        {
            const bool minimized = isPanelMinimized("inspector.step");
            const float panelH = minimized ? 40.0f : 328.0f;
            PanelScope ps = beginPanel(ImVec2(w, panelH));
            ImDrawList* dl = ps.dl;
            const ImVec2 p = ps.p;
            registerPanelSurface(id, column, p.x, p.y, ps.s.x, ps.s.y);

            drawSpaced(dl, ImVec2(p.x + 14.0f, p.y + 14.0f), color::TextDim, "INSPECTOR", fonts.smallMed, 1.4f);
            std::string rightText =
                seq.empty() ? "NO STEPS"
                            : (selectedStep_ >= seq.length
                                   ? "NEXT STEP " + pad2(selectedStep_ + 1)
                                   : "STEP " + pad2(selectedStep_ + 1) + " OF " + pad2(seq.length));
            drawTextRight(dl, p.x + w - 70.0f, p.y + 15.0f, color::TextMuted, rightText, fonts.monoSmall);
            panelDragHandle(id, p.x + w - 64.0f, p.y + 8.0f);
            if (panelMinimizeButton("inspector.step.min", ImVec2(p.x + w - 36.0f, p.y + 8.0f), minimized)) {
                togglePanelMinimized("inspector.step");
            }

            if (!minimized) {
            // Big value card.
            const ImVec2 boxPos(p.x + 14.0f, p.y + 38.0f);
            const ImVec2 boxSize(w - 28.0f, 72.0f);
            ImU32 boxBg = color::Inset;
            ImU32 boxBorder = color::BorderSoft;
            ImU32 noteCol = color::Text;
            if (isNote) {
                noteCol = noteColor(value);
                boxBg = mixColor(color::Panel, noteCol, 0.13f);
                boxBorder = withAlpha(noteCol, 0.36f);
            }
            dl->AddRectFilled(boxPos, ImVec2(boxPos.x + boxSize.x, boxPos.y + boxSize.y), boxBg, 12.0f);
            dl->AddRect(ImVec2(boxPos.x + 0.5f, boxPos.y + 0.5f), ImVec2(boxPos.x + boxSize.x - 0.5f, boxPos.y + boxSize.y - 0.5f),
                        boxBorder, 12.0f, 0, 1.0f);
            const ImVec2 dotC(boxPos.x + boxSize.x - 36.0f, boxPos.y + 36.0f);
            if (isNote) {
                drawText(dl, ImVec2(boxPos.x + 14.0f, boxPos.y + 8.0f), mixColor(noteCol, color::Text, 0.55f), noteName(value),
                         fonts.displayBig);
                drawText(dl, ImVec2(boxPos.x + 15.0f, boxPos.y + 47.0f), color::TextDim,
                         "MIDI " + std::to_string(static_cast<int>(value)), fonts.monoSmall);
                // Pitch dot.
                dl->AddCircleFilled(dotC, 17.0f, withAlpha(noteCol, 0.20f), 28);
                dl->AddCircleFilled(dotC, 10.0f, noteCol, 24);
                dl->AddCircle(dotC, 3.0f, withAlpha(color::Inset, 0.85f), 14, 1.6f);
            } else if (isRest) {
                drawText(dl, ImVec2(boxPos.x + 14.0f, boxPos.y + 8.0f), color::TextSoft, "Rest", fonts.displayBig);
                drawText(dl, ImVec2(boxPos.x + 15.0f, boxPos.y + 47.0f), color::TextDim, "Silent step  ·  no pitch", fonts.small);
                dl->AddCircleFilled(dotC, 17.0f, withAlpha(color::Border, 0.5f), 28);
                drawIcon(dl, Icon::Rest, dotC, 16.0f, color::TextDim, 2.2f);
            } else {
                drawText(dl, ImVec2(boxPos.x + 14.0f, boxPos.y + 8.0f), color::TextMuted, "Empty", fonts.displayBig);
                drawText(dl, ImVec2(boxPos.x + 15.0f, boxPos.y + 47.0f), color::TextMuted,
                         "Add steps in the grid or pitch lane", fonts.small);
            }

            // Pitch steppers (act on the selected step).
            {
                const int deltas[4] = {-12, -1, 1, 12};
                const char* labels[4] = {"-12", "-1", "+1", "+12"};
                const char* tips[4] = {"Down one octave", "Down one semitone", "Up one semitone", "Up one octave"};
                const float gap = 6.0f;
                const float bw = std::floor((w - 28.0f - gap * 3.0f) / 4.0f);
                const float by = p.y + 120.0f;
                for (int i = 0; i < 4; ++i) {
                    ButtonOptions opts;
                    opts.variant = ButtonVariant::Secondary;
                    opts.font = fonts.monoMed;
                    opts.enabled = canEdit() && stepValid;
                    opts.tooltip = tips[i];
                    ImGui::SetCursorScreenPos(ImVec2(p.x + 14.0f + static_cast<float>(i) * (bw + gap), by));
                    if (button(("insp.dec" + std::to_string(i)).c_str(), labels[i], ImVec2(bw, 32.0f), opts)) {
                        adjustSelectedNote(deltas[i]);
                    }
                }
            }

            // Note / rest switch.
            {
                const char* labels[2] = {"NOTE", "REST"};
                int selected = isNote ? 0 : (isRest ? 1 : -1);
                ImGui::SetCursorScreenPos(ImVec2(p.x + 14.0f, p.y + 160.0f));
                int clicked = -1;
                if (segmented("insp.kind", labels, 2, selected, ImVec2(w - 28.0f, 32.0f), clicked,
                              canEdit() && stepValid, fonts.smallMed)) {
                    if (clicked == 1) {
                        writeStepRest(slot, selectedStep_, true);
                    } else if (clicked == 0 && isRest) {
                        writeStepNote(slot, selectedStep_, lastNoteForSlot(slot), true);
                    }
                }
            }

            // Audition.
            {
                ButtonOptions opts;
                opts.variant = ButtonVariant::Secondary;
                opts.icon = Icon::Speaker;
                opts.iconSize = 15.0f;
                opts.enabled = canAuditionSelected();
                opts.tooltip = playbackOutput_ == PlaybackOutput::Synth ? "Play the selected note on the MicroBrute synth (Enter)"
                                                                        : "Hear the selected note (Enter)";
                ImGui::SetCursorScreenPos(ImVec2(p.x + 14.0f, p.y + 200.0f));
                if (button("insp.audition", "Audition note", ImVec2(w - 28.0f, 32.0f), opts)) auditionSelectedNote();
            }

            // MIDI input from the MicroBrute keyboard updates the selected step.
            {
                const bool midiInAvailable = connected_ && !isDemoConnected() && canEdit();
                ButtonOptions midiIn;
                midiIn.variant = ButtonVariant::Secondary;
                midiIn.icon = Icon::Note;
                midiIn.iconSize = 15.0f;
                midiIn.enabled = midiInputEnabled_ || midiInAvailable;
                midiIn.selected = midiInputEnabled_;
                midiIn.tooltip =
                    midiInputEnabled_
                        ? "MIDI input armed: notes played on the MicroBrute set the selected step and advance. Click to disarm."
                        : (connected_ && !isDemoConnected()
                               ? "Arm MIDI input: play notes on the MicroBrute to set the selected step and advance."
                               : (isDemoConnected()
                                      ? "The virtual demo device cannot send MIDI input. Connect a real MicroBrute."
                                      : "Connect a MicroBrute to use its MIDI notes for step input."));
                ImGui::SetCursorScreenPos(ImVec2(p.x + 14.0f, p.y + 238.0f));
                if (button("insp.midi_in", midiInputEnabled_ ? "MIDI In: ON" : "MIDI In: OFF",
                           ImVec2(w - 28.0f, 32.0f), midiIn)) {
                    setMidiInputEnabled(!midiInputEnabled_);
                }
            }

            // QWERTY keyboard step entry.
            {
                ButtonOptions keyIn;
                keyIn.variant = ButtonVariant::Secondary;
                keyIn.icon = Icon::Edit;
                keyIn.iconSize = 15.0f;
                keyIn.enabled = keyboardInputEnabled_ || canEdit();
                keyIn.selected = keyboardInputEnabled_;
                keyIn.tooltip =
                    keyboardInputEnabled_
                        ? "Keyboard input armed: A W S E D F T G Y H U J K O L P ; write notes to steps. [ / ] shift octave. Click to disarm."
                        : "Arm keyboard input: A W S E D F T G Y H U J K O L P ; write notes to the selected step and advance. [ / ] shift octave.";
                ImGui::SetCursorScreenPos(ImVec2(p.x + 14.0f, p.y + 276.0f));
                if (button("insp.keyboard_in", keyboardInputEnabled_ ? "Keys In: ON" : "Keys In: OFF",
                           ImVec2(w - 28.0f, 32.0f), keyIn)) {
                    setKeyboardInputEnabled(!keyboardInputEnabled_);
                }
            }
            }
            endPanel(ps);
        }
    } else if (id == "inspector.tools") {
        {
            const bool minimized = isPanelMinimized("inspector.tools");
            const float panelH = minimized ? 40.0f : 252.0f;
            PanelScope ps = beginPanel(ImVec2(w, panelH));
            ImDrawList* dl = ps.dl;
            const ImVec2 p = ps.p;
            registerPanelSurface(id, column, p.x, p.y, ps.s.x, ps.s.y);

            drawSpaced(dl, ImVec2(p.x + 14.0f, p.y + 14.0f), color::TextDim, "SEQUENCE TOOLS", fonts.smallMed, 1.4f);
            const std::string rightText = std::to_string(seq.length) + (seq.length == 1 ? " STEP" : " STEPS");
            drawTextRight(dl, p.x + w - 70.0f, p.y + 15.0f, color::TextMuted, rightText, fonts.monoSmall);
            panelDragHandle(id, p.x + w - 64.0f, p.y + 8.0f);
            if (panelMinimizeButton("inspector.tools.min", ImVec2(p.x + w - 36.0f, p.y + 8.0f), minimized)) {
                togglePanelMinimized("inspector.tools");
            }

            if (!minimized) {
            drawSpaced(dl, ImVec2(p.x + 15.0f, p.y + 38.0f), color::TextMuted, "LENGTH", fonts.smallMed, 1.1f);
            {
                const char* labels[4] = {"8", "16", "32", "64"};
                const int values[4] = {8, 16, 32, 64};
                int selected = -1;
                for (int i = 0; i < 4; ++i) {
                    if (seq.length == values[i]) selected = i;
                }
                ImGui::SetCursorScreenPos(ImVec2(p.x + 14.0f, p.y + 56.0f));
                int clicked = -1;
                if (segmented("tools.length", labels, 4, selected, ImVec2(w - 28.0f, 30.0f), clicked, canEdit(),
                              fonts.monoMed)) {
                    setSelectedLength(values[clicked]);
                }
            }

            drawSpaced(dl, ImVec2(p.x + 15.0f, p.y + 96.0f), color::TextMuted, "TRANSPOSE ALL", fonts.smallMed, 1.1f);
            {
                const int deltas[4] = {-12, -1, 1, 12};
                const char* labels[4] = {"-12", "-1", "+1", "+12"};
                const float gap = 6.0f;
                const float bw = std::floor((w - 28.0f - gap * 3.0f) / 4.0f);
                for (int i = 0; i < 4; ++i) {
                    ButtonOptions opts;
                    opts.variant = ButtonVariant::Secondary;
                    opts.font = fonts.monoMed;
                    opts.enabled = canEdit() && !seq.empty();
                    opts.tooltip = "Shift every note in this sequence";
                    ImGui::SetCursorScreenPos(ImVec2(p.x + 14.0f + static_cast<float>(i) * (bw + gap), p.y + 114.0f));
                    if (button(("tools.tr" + std::to_string(i)).c_str(), labels[i], ImVec2(bw, 32.0f), opts)) {
                        transposeSequence(deltas[i]);
                    }
                }
            }

            {
                const float gap = 8.0f;
                const float bw = std::floor((w - 28.0f - gap) * 0.5f);
                const bool enabled = canEdit() && seq.length > 1;
                ButtonOptions rev;
                rev.variant = ButtonVariant::Secondary;
                rev.icon = Icon::Reverse;
                rev.iconSize = 15.0f;
                rev.enabled = enabled;
                rev.tooltip = "Reverse the order of steps in this sequence";
                ImGui::SetCursorScreenPos(ImVec2(p.x + 14.0f, p.y + 156.0f));
                if (button("tools.reverse", "Reverse", ImVec2(bw, 34.0f), rev)) reverseSequence();

                ButtonOptions rot;
                rot.variant = ButtonVariant::Secondary;
                rot.icon = Icon::Refresh;
                rot.iconSize = 15.0f;
                rot.enabled = enabled;
                rot.tooltip = "Rotate left: move the first step to the end";
                ImGui::SetCursorScreenPos(ImVec2(p.x + 14.0f + bw + gap, p.y + 156.0f));
                if (button("tools.rotate", "Rotate", ImVec2(w - 28.0f - bw - gap, 34.0f), rot)) rotateSequence();
            }

            {
                ButtonOptions clr;
                clr.variant = ButtonVariant::Danger;
                clr.icon = Icon::Trash;
                clr.iconSize = 15.0f;
                clr.enabled = canEdit() && !seq.empty();
                clr.tooltip = "Remove every step from this sequence (undo with Ctrl+Z)";
                ImGui::SetCursorScreenPos(ImVec2(p.x + 14.0f, p.y + 200.0f));
                if (button("tools.clear", "Clear sequence", ImVec2(w - 28.0f, 32.0f), clr)) clearSequence();
            }
            }
            endPanel(ps);
        }
    } else if (id == "inspector.clock") {
        {
            const bool minimized = isPanelMinimized("inspector.clock");
            const ImU32 noteCol = color::TextMuted;
            const std::string noteText =
                connected_
                    ? (settingsKnown_ ? "Synced with the MicroBrute. Changes are written immediately."
                                      : "Showing preview defaults. Press Read to fetch the device clock settings.")
                    : "Preview defaults. Connect a MicroBrute to read and change its clock settings.";
            const float noteMaxW = w - 28.0f - 12.0f;
            const float noteH = wrappedHeight(noteMaxW, 2.0f, noteText, fonts.small);
            const float panelH = minimized ? 40.0f : 214.0f + noteH + 14.0f;

            PanelScope ps = beginPanel(ImVec2(w, panelH));
            ImDrawList* dl = ps.dl;
            const ImVec2 p = ps.p;
            registerPanelSurface(id, column, p.x, p.y, ps.s.x, ps.s.y);

            drawSpaced(dl, ImVec2(p.x + 14.0f, p.y + 14.0f), color::TextDim, "CLOCK SETTINGS", fonts.smallMed, 1.4f);
            panelDragHandle(id, p.x + w - 64.0f, p.y + 8.0f);
            if (panelMinimizeButton("inspector.clock.min", ImVec2(p.x + w - 36.0f, p.y + 8.0f), minimized)) {
                togglePanelMinimized("inspector.clock");
            }
            if (!minimized) {
            {
                const bool live = connected_;
                const std::string tag = live ? "DEVICE" : "PREVIEW";
                const ImU32 col = live ? color::Green : color::TextMuted;
                const float tw = tinyWidth(tag, fonts.monoSmall, 10.0f);
                const float rx = p.x + w - 70.0f;
                drawTiny(dl, ImVec2(rx - tw, p.y + 16.0f), col, tag, fonts.monoSmall, 10.0f);
                dl->AddCircleFilled(ImVec2(rx - tw - 8.0f, p.y + 21.5f), 3.0f, col, 12);
            }

            const bool clockEnabled = canEdit() && connected_;

            auto clockRow = [&](int row, const char* caption, const char* const* labels, int count, int selected,
                                float segW, float xOffset) -> int {
                drawSpaced(dl, ImVec2(p.x + 15.0f, p.y + static_cast<float>(row) * 58.0f + 40.0f), color::TextMuted, caption,
                           fonts.smallMed, 1.1f);
                ImGui::SetCursorScreenPos(ImVec2(p.x + 14.0f + xOffset, p.y + static_cast<float>(row) * 58.0f + 58.0f));
                int clicked = -1;
                segmented(("clock." + std::string(caption)).c_str(), labels, count, selected,
                          ImVec2(segW, 30.0f), clicked, clockEnabled, fonts.smallMed);
                return clicked;
            };

            // Step length.
            {
                const int values[4] = {4, 8, 16, 32};
                int selected = -1;
                for (int i = 0; i < 4; ++i) {
                    if (settings_.stepLength == values[i]) selected = i;
                }
                static const char* const labels[4] = {"1/4", "1/8", "1/16", "1/32"};
                const int clicked = clockRow(0, "STEP LENGTH", labels, 4, selected, w - 28.0f, 0.0f);
                if (clicked >= 0) requestSetting(sysex::kParamStepLength, static_cast<uint8_t>(values[clicked]));
            }
            // Gate length.
            {
                const int gate = static_cast<int>(settings_.gateLength);
                const int selected = (gate >= 1 && gate <= 3) ? gate - 1 : 1;
                static const char* const labels[3] = {"SHORT", "MEDIUM", "LONG"};
                const int clicked = clockRow(1, "GATE LENGTH", labels, 3, selected, w - 28.0f, 0.0f);
                if (clicked >= 0) requestSetting(sysex::kParamGateLength, static_cast<uint8_t>(clicked + 1));
            }
            // Sync.
            {
                const int sync = static_cast<int>(settings_.sync);
                const int selected = (sync >= 0 && sync <= 2) ? sync : 0;
                static const char* const labels[3] = {"AUTO", "INTERNAL", "EXTERNAL"};
                const int clicked = clockRow(2, "CLOCK SYNC", labels, 3, selected, w - 28.0f, 0.0f);
                if (clicked >= 0) requestSetting(sysex::kParamSync, static_cast<uint8_t>(clicked));
            }

            // Footer note.
            {
                const ImVec2 notePos(p.x + 14.0f, p.y + 214.0f);
                dl->AddCircleFilled(ImVec2(notePos.x + 5.0f, notePos.y + 8.0f), 3.0f, withAlpha(noteCol, 0.9f), 12);
                drawWrapped(dl, ImVec2(notePos.x + 14.0f, notePos.y), noteMaxW, 2.0f, noteCol, noteText, fonts.small);
            }
            }
            endPanel(ps);
        }
    }
}

}  // namespace mb
