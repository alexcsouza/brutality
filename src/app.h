// Brutality — application state, workflows and UI.
#pragma once

#include <array>
#include <cstdint>
#include <ctime>
#include <deque>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "audio_preview.h"
#include "midi_engine.h"
#include "midi_transport.h"
#include "sequence.h"

namespace mb {

class App {
public:
    enum class MidiBackend { Alsa, Pipewire };

    struct Options {
        std::string openFile;
        bool forceDemo = false;
        bool noAutoConnect = false;
        MidiBackend backend = MidiBackend::Alsa;
        bool backendSpecified = false;
    };

    explicit App(Options options);
    ~App();

    App(const App&) = delete;
    App& operator=(const App&) = delete;

    // Called once per frame between ImGui::NewFrame() and ImGui::Render().
    void renderFrame();
    // Called from the SDL event loop for SDL_DROPFILE.
    void onFileDropped(const std::string& path);
    // Called from the SDL event loop for SDL_QUIT / window close.
    void requestQuit();
    // Allows the top bar to toggle SDL window maximize/restore.
    void setWindow(SDL_Window* window) { window_ = window; }
    bool quitRequested() const { return quitRequested_; }
    bool hasUnsavedChanges() const;

private:
    // ---- device & asynchronous operations ----
    void refreshPorts();
    const MidiPortInfo* selectedPortInfo() const;
    const MidiPortInfo* connectedPortInfo() const;
    bool isDemoConnected() const;
    bool isBusy() const { return pendingOps_ > 0; }
    bool canEdit() const { return pendingOps_ == 0; }
    std::vector<int> modifiedSlots() const;
    int pendingToDeviceCount() const;
    uint64_t submit(Command command);
    void handleResult(OpResult& result);
    void appendLogs(const std::vector<LogLine>& lines, uint64_t timestampMs);
    void connectSelected(bool autoRead);
    void disconnectDevice();
    void cancelOperation();
    void requestReadAll();
    void enqueueReadAll();
    void requestWriteSlots(std::vector<int> slots);
    void requestSendModifiedOrSelected();
    void requestWriteAll();
    void requestWriteSelected();
    void requestSetting(uint8_t param, uint8_t value);
    void applySettingValue(uint8_t param, uint8_t value);
    void queueConnect(const std::string& portId, const std::string& label, bool autoRead);

    // ---- confirmation & toasts ----
    enum class ConfirmAction { None, ReadAll, OpenFile, OpenDialog, Quit, NewProject };
    struct ConfirmState {
        ConfirmAction action = ConfirmAction::None;
        std::string path;
        std::string title;
        std::string body;
        std::string confirmLabel;
        bool destructive = false;
    };
    void requestConfirm(ConfirmAction action, std::string title, std::string body, std::string confirmLabel,
                        std::string path = {}, bool destructive = false);
    void executeConfirm();
    void toast(const std::string& text, LogLevel style = LogLevel::Info, uint64_t durationMs = 3400);

    // ---- files ----
    void requestNewProject();
    void newProject();
    void requestOpenDialog();
    void requestOpenFromDrop(const std::string& path);
    void requestSave();
    void requestSaveAs();
    void prepareFileDialog(bool saveMode);
    void refreshFileEntries();
    void enterFileDir(const std::filesystem::path& dir);
    bool fileDialogConfirm();
    bool performLoadFile(const std::string& path);
    bool performSaveFile(const std::string& path, std::string& error);

    // ---- editing & undo ----
    struct Snapshot {
        Project project{};
        std::array<bool, kNumSequences> unsaved{};
        bool docDirty = false;
    };
    void pushUndo();
    Snapshot currentSnapshot() const;
    void restoreSnapshot(const Snapshot& snapshot);
    void undo();
    void redo();
    void markEdited(int slot);
    void selectSlot(int slot);
    void selectStep(int step);
    bool writeStepNote(int slot, int step, uint8_t note, bool pushUndoFirst);
    bool writeStepRest(int slot, int step, bool pushUndoFirst);
    void toggleStepRest(int slot, int step);
    void adjustSelectedNote(int delta);
    void setSelectedLength(int length);
    void transposeSequence(int delta);
    void reverseSequence();
    void rotateSequence();
    void clearSequence();
    void copySelection();
    void cutSelection();
    void pasteClipboard();
    void moveSelectedStep(int delta);
    void panSequence(int delta);
    void insertStepAtSelection();
    void deleteStepAtSelection();
    uint8_t lastNoteForSlot(int slot) const;
    void beginRenameSequence(int slot);
    void commitRenameSequence();
    void cancelRenameSequence();
    void setMidiInputEnabled(bool enabled);
    void handleIncomingMidi(const std::vector<uint8_t>& message);
    void setKeyboardInputEnabled(bool enabled);
    void handleKeyboardInput();
    bool isPanelMinimized(const char* id) const;
    void togglePanelMinimized(const char* id);
    void panelDragHandle(const std::string& id, float x, float y);
    bool isPanelHidden(const char* id) const;
    void togglePanelHidden(const char* id);
    void resetLayout();
    void registerPanelSurface(const std::string& id, const char* column, float x, float y, float width, float height);
    void processPanelDragAndDrop();
    void dockPanel(const std::string& sourceId, const std::string& targetId, bool insertAfter);
    void renderSideContainer(const std::string& id, float width, const char* column);
    void renderInspectorContainer(const std::string& id, float width, const char* column);
    void loadLayoutConfig();
    void saveLayoutConfig();
    std::string layoutConfigPath() const;

    // ---- playback (preview audio or live MIDI to the connected synth) ----
    enum class PlayState { Stopped, Playing, Paused };
    enum class PlaybackOutput { Preview, Synth };
    bool canPlay() const;
    bool canAuditionSelected() const;
    bool synthOutputReady() const;
    int currentStepLength() const;
    double stepDurationMs() const;
    void setPlaybackOutput(PlaybackOutput output);
    void togglePlayPause();
    void pausePlayback();
    void resumePlayback();
    void stopPlayback();
    void triggerPlaybackStep();
    void updatePlayback();
    void serviceSynthNote();
    void startSynthNote(uint8_t note, double durationMs);
    void releaseSynthNote();
    void auditionSelectedNote();

    // ---- shared UI helpers (app_ui.cpp) ----
    void renderTopBar(float width, float height);
    void renderToolbars(float width, float top, float barH);
    void renderMainMenu(float width, float height);
    void renderSidebar(float x, float y, float width, float height);
    void renderCenter(float x, float y, float width, float height);
    void renderInspector(float x, float y, float width, float height);
    void renderFooter(float width, float height);
    void renderToasts();
    void renderModals();
    void renderConfirmModal();
    void renderFileDialog();
    void renderLogModal();
    void renderPreferencesModal();
    void renderHelpModal();
    void renderAboutModal();
    void handleShortcuts();
    bool modalOpen() const;

    // ---- state ----
    SDL_Window* window_ = nullptr;
    MidiEngine engine_;
    PreviewSynth preview_;

    MidiBackend backend_ = MidiBackend::Alsa;
    std::vector<MidiPortInfo> ports_;
    int selectedPort_ = 0;
    bool connected_ = false;
    bool connecting_ = false;
    bool disconnecting_ = false;
    std::string connectedPortId_;
    std::string connectedPortLabel_;
    std::string firmware_;
    DeviceSettings settings_{};
    bool settingsKnown_ = false;
    bool pendingAutoRead_ = false;
    std::string statusMessage_ = "Ready";
    bool statusIsError_ = false;
    std::string lastError_;
    bool quitRequested_ = false;
    bool startupError_ = false;

    Project project_{};
    std::array<bool, kNumSequences> unsavedToDevice_{};
    std::array<uint8_t, kNumSequences> lastNote_{};
    int selectedSlot_ = 0;
    int selectedStep_ = 0;
    std::string currentFile_;
    bool docDirty_ = false;
    std::string windowTitle_;

    std::vector<Snapshot> undoStack_;
    std::vector<Snapshot> redoStack_;

    int renamingSlot_ = -1;
    char renameBuffer_[64] = {0};
    bool renameFocusRequested_ = false;
    std::map<std::string, bool> minimizedPanels_;
    std::map<std::string, bool> hiddenPanels_;
    bool toolbarsVisible_ = true;
    bool hasStepClipboard_ = false;
    uint8_t stepClipboard_ = kRest;

    struct PanelDropTarget {
        std::string column;
        float x = 0.0f;
        float y = 0.0f;
        float w = 0.0f;
        float h = 0.0f;
    };
    std::vector<std::string> leftPanels_{"sidebar.sequences", "sidebar.shortcuts"};
    std::vector<std::string> rightPanels_{"inspector.step", "inspector.tools", "inspector.clock"};
    std::vector<std::string> centerPanels_{"center.header", "center.grid", "center.pitch", "center.transport"};
    std::vector<std::string> toolbarOrder_{"file", "edit", "device", "info"};
    std::string dragToolbarId_;
    std::map<std::string, PanelDropTarget> panelDropRects_;
    std::string dragPanelId_;
    bool layoutConfigDirty_ = false;

    std::deque<OpKind> queuedKinds_;
    int pendingOps_ = 0;
    bool hasSettingUndo_ = false;
    uint8_t settingUndoParam_ = 0;
    DeviceSettings settingUndoValue_{};

    struct LogEntry {
        uint64_t timestampMs = 0;
        LogLevel level = LogLevel::Info;
        std::string text;
    };
    std::vector<LogEntry> logs_;
    bool logAutoScroll_ = true;
    bool logPopupRequested_ = false;
    bool preferencesPopupRequested_ = false;
    bool helpPopupRequested_ = false;
    bool aboutPopupRequested_ = false;
    size_t logScrolledTo_ = 0;
    bool logHideSysEx_ = false;

    struct ToastItem {
        std::string text;
        LogLevel style = LogLevel::Info;
        uint64_t expiresAtMs = 0;
        uint64_t durationMs = 3400;
    };
    std::vector<ToastItem> toasts_;
    uint64_t toastSerial_ = 0;

    ConfirmState confirm_;
    bool confirmPopupRequested_ = false;

    struct FileEntry {
        std::string name;
        bool isDir = false;
        std::uintmax_t size = 0;
        std::time_t modified = 0;
    };
    struct FileDialogState {
        bool popupRequested = false;
        bool saveMode = false;
        bool dirDirty = true;
        std::filesystem::path dir;
        std::vector<FileEntry> entries;
        int selected = -1;
        std::string error;
        char filenameBuffer[512] = {0};
    };
    FileDialogState fileDialog_;

    std::vector<std::string> droppedFiles_;
    bool logPopupOpen_ = false;

    // Piano-roll / slider drag tracking (for one undo entry per drag).
    int rollDragStep_ = -1;
    bool rollDragUndoPushed_ = false;

    // User-resizable sidebar/inspector widths (0 = automatic responsive width).
    float leftPaneWidth_ = 0.0f;
    float rightPaneWidth_ = 0.0f;

    // Playback transport (preview synth or live MIDI to the connected device).
    PlayState playState_ = PlayState::Stopped;
    PlaybackOutput playbackOutput_ = PlaybackOutput::Preview;
    int playSlot_ = -1;
    int playStep_ = 0;
    double playPhase_ = 0.0;
    uint64_t playLastTickMs_ = 0;
    bool synthNoteActive_ = false;
    uint8_t synthActiveNote_ = 0;
    uint64_t synthNoteOffAtMs_ = 0;
    bool midiInputEnabled_ = false;
    bool keyboardInputEnabled_ = false;
    int keyboardOctaveOffset_ = 0;
    int bpm_ = 110;
    bool loop_ = true;
};

}  // namespace mb
