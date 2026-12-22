#include "app.h"

#include <SDL.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <system_error>

#include "paths.h"
#include "protocol.h"

namespace mb {

namespace {

using Clock = std::chrono::steady_clock;

uint64_t nowMs() {
    return SDL_GetTicks64();
}

std::string lowerCopy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string absolutePath(const std::string& path) {
    std::error_code ec;
    auto abs = std::filesystem::absolute(std::filesystem::path(path), ec);
    if (ec) return path;
    auto canonical = std::filesystem::weakly_canonical(abs, ec);
    return ec ? abs.string() : canonical.string();
}

std::string trimmed(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

bool endsWithNoCase(const std::string& text, const std::string& suffix) {
    if (text.size() < suffix.size()) return false;
    return lowerCopy(text.substr(text.size() - suffix.size())) == lowerCopy(suffix);
}

}  // namespace

App::App(Options options) {
    refreshPorts();
    preview_.init();
    lastNote_.fill(0);
    unsavedToDevice_.fill(false);

    project_ = makeDemoProject();
    selectedSlot_ = 0;
    selectedStep_ = 0;

    bool openedFile = false;
    if (!options.openFile.empty()) {
        openedFile = performLoadFile(options.openFile);
        if (!openedFile) startupError_ = true;
    }
    if (!openedFile) {
        currentFile_.clear();
        docDirty_ = false;
        if (!startupError_) {
            statusIsError_ = false;
            statusMessage_ = "Ready";
        }
    }

    const bool autoRead = !openedFile;
    if (options.forceDemo) {
        int demoIndex = -1;
        for (size_t i = 0; i < ports_.size(); ++i) {
            if (ports_[i].isDemo) demoIndex = static_cast<int>(i);
        }
        if (demoIndex >= 0 && !options.noAutoConnect) {
            selectedPort_ = demoIndex;
            queueConnect(ports_[static_cast<size_t>(demoIndex)].id, portLabel(ports_[static_cast<size_t>(demoIndex)]),
                         autoRead);
        }
    } else if (!options.noAutoConnect) {
        int index = -1;
        for (size_t i = 0; i < ports_.size(); ++i) {
            if (ports_[i].isMicroBrute) {
                index = static_cast<int>(i);
                break;
            }
        }
        bool realHardware = index >= 0;
        if (!realHardware) {
            for (size_t i = 0; i < ports_.size(); ++i) {
                if (ports_[i].isDemo) {
                    index = static_cast<int>(i);
                    break;
                }
            }
        }
        if (index >= 0) {
            selectedPort_ = index;
            queueConnect(ports_[static_cast<size_t>(index)].id, portLabel(ports_[static_cast<size_t>(index)]), autoRead);
        }
    }
}

App::~App() {
    engine_.shutdown();
    preview_.shutdown();
}

void App::onFileDropped(const std::string& path) {
    if (!path.empty()) droppedFiles_.push_back(path);
}

void App::requestQuit() {
    if (hasUnsavedChanges()) {
        requestConfirm(ConfirmAction::Quit, "Quit BruteSeq?",
                       "You have unsaved edits in this project. If you quit now, those edits will be lost.",
                       "Quit without saving", {}, true);
    } else {
        quitRequested_ = true;
    }
}

bool App::hasUnsavedChanges() const {
    return docDirty_;
}

// ---------------------------------------------------------------------------
// Ports & connection
// ---------------------------------------------------------------------------

void App::refreshPorts() {
    std::string previousId;
    if (selectedPort_ >= 0 && selectedPort_ < static_cast<int>(ports_.size())) {
        previousId = ports_[static_cast<size_t>(selectedPort_)].id;
    }

    ports_ = listAlsaMidiPorts();
    MidiPortInfo demo;
    demo.id = kDemoPortId;
    demo.clientName = "BruteSeq";
    demo.portName = "Virtual MicroBrute";
    demo.isDemo = true;
    ports_.push_back(demo);

    int chosen = -1;
    if (!previousId.empty()) {
        for (size_t i = 0; i < ports_.size(); ++i) {
            if (ports_[i].id == previousId) chosen = static_cast<int>(i);
        }
    }
    if (chosen < 0 && connected_) {
        for (size_t i = 0; i < ports_.size(); ++i) {
            if (ports_[i].id == connectedPortId_) chosen = static_cast<int>(i);
        }
    }
    if (chosen < 0) {
        for (size_t i = 0; i < ports_.size(); ++i) {
            if (ports_[i].isMicroBrute) {
                chosen = static_cast<int>(i);
                break;
            }
        }
    }
    if (chosen < 0 && !ports_.empty()) chosen = 0;
    selectedPort_ = std::max(0, chosen);
}

const MidiPortInfo* App::selectedPortInfo() const {
    if (selectedPort_ < 0 || selectedPort_ >= static_cast<int>(ports_.size())) return nullptr;
    return &ports_[static_cast<size_t>(selectedPort_)];
}

const MidiPortInfo* App::connectedPortInfo() const {
    for (const auto& port : ports_) {
        if (port.id == connectedPortId_) return &port;
    }
    return nullptr;
}

bool App::isDemoConnected() const {
    return connected_ && connectedPortId_.rfind("demo:", 0) == 0;
}

std::vector<int> App::modifiedSlots() const {
    std::vector<int> out;
    for (int i = 0; i < kNumSequences; ++i) {
        if (unsavedToDevice_[static_cast<size_t>(i)]) out.push_back(i);
    }
    return out;
}

int App::pendingToDeviceCount() const {
    return static_cast<int>(modifiedSlots().size());
}

uint64_t App::submit(Command command) {
    const OpKind kind = command.kind;
    const uint64_t id = engine_.enqueue(std::move(command));
    queuedKinds_.push_back(kind);
    ++pendingOps_;
    return id;
}

void App::queueConnect(const std::string& portId, const std::string& label, bool autoRead) {
    if (isBusy() || connected_) return;
    Command cmd;
    cmd.kind = OpKind::Connect;
    cmd.portId = portId;
    cmd.portLabel = label;
    connecting_ = true;
    pendingAutoRead_ = autoRead && !hasUnsavedChanges();
    statusIsError_ = false;
    lastError_.clear();
    statusMessage_ = "Connecting to " + label + "...";
    submit(std::move(cmd));
}

void App::connectSelected(bool autoRead) {
    if (isBusy() || connected_) return;
    const MidiPortInfo* port = selectedPortInfo();
    if (port == nullptr) {
        toast("No MIDI port selected.", LogLevel::Error);
        return;
    }
    queueConnect(port->id, portLabel(*port), autoRead);
}

void App::disconnectDevice() {
    if (isBusy() || !connected_) return;
    disconnecting_ = true;
    Command cmd;
    cmd.kind = OpKind::Disconnect;
    submit(std::move(cmd));
    statusIsError_ = false;
    statusMessage_ = "Disconnecting...";
    stopPlayback();
}

void App::cancelOperation() {
    if (pendingOps_ == 0) return;
    engine_.cancelCurrent();
    statusIsError_ = false;
    statusMessage_ = "Cancelling...";
}

void App::requestReadAll() {
    if (isBusy()) return;
    if (!connected_) {
        toast("Connect a MicroBrute before reading its sequences.", LogLevel::Error);
        return;
    }
    if (docDirty_ || !modifiedSlots().empty()) {
        requestConfirm(ConfirmAction::ReadAll, "Replace editor contents?",
                       "Reading from the MicroBrute replaces all 8 sequences in the editor. Unsaved edits and "
                       "unsent changes in this window will be lost.",
                       "Read from device", {}, true);
    } else {
        enqueueReadAll();
    }
}

void App::enqueueReadAll() {
    if (isBusy() || !connected_) return;
    Command cmd;
    cmd.kind = OpKind::ReadAll;
    stopPlayback();
    statusIsError_ = false;
    lastError_.clear();
    statusMessage_ = "Reading sequences from the MicroBrute...";
    submit(std::move(cmd));
}

void App::requestWriteSlots(std::vector<int> slots) {
    if (isBusy()) return;
    if (!connected_) {
        toast("Connect a MicroBrute before sending sequences.", LogLevel::Error);
        return;
    }
    if (slots.empty()) {
        toast("Nothing to send.", LogLevel::Info);
        return;
    }
    Command cmd;
    cmd.kind = OpKind::WriteSequences;
    cmd.slots = std::move(slots);
    cmd.project = project_;
    statusIsError_ = false;
    lastError_.clear();
    statusMessage_ = "Sending " + std::to_string(cmd.slots.size()) +
                     (cmd.slots.size() == 1 ? " sequence to the MicroBrute..." : " sequences to the MicroBrute...");
    submit(std::move(cmd));
}

void App::requestSendModifiedOrSelected() {
    const auto mods = modifiedSlots();
    if (mods.empty()) {
        requestWriteSlots({selectedSlot_});
    } else {
        requestWriteSlots(mods);
    }
}

void App::requestWriteAll() {
    if (isBusy() || !connected_) return;
    requestWriteSlots({0, 1, 2, 3, 4, 5, 6, 7});
}

void App::requestWriteSelected() {
    if (isBusy() || !connected_) return;
    requestWriteSlots({selectedSlot_});
}

void App::applySettingValue(uint8_t param, uint8_t value) {
    switch (param) {
        case sysex::kParamStepLength:
            if (value == 4 || value == 8 || value == 16 || value == 32) settings_.stepLength = value;
            break;
        case sysex::kParamGateLength:
            if (value >= 1 && value <= 3) settings_.gateLength = value;
            break;
        case sysex::kParamSync:
            if (value <= 2) settings_.sync = value;
            break;
        default:
            break;
    }
    settings_.known = true;
    settingsKnown_ = true;
}

void App::requestSetting(uint8_t param, uint8_t value) {
    if (isBusy()) return;
    if (!connected_) {
        toast("Connect a MicroBrute to change its clock settings.", LogLevel::Info);
        return;
    }
    uint8_t current = 0;
    switch (param) {
        case sysex::kParamStepLength:
            current = settings_.stepLength;
            break;
        case sysex::kParamGateLength:
            current = settings_.gateLength;
            break;
        case sysex::kParamSync:
            current = settings_.sync;
            break;
        default:
            return;
    }
    if (current == value) return;

    settingUndoValue_ = settings_;
    settingUndoParam_ = param;
    hasSettingUndo_ = true;
    applySettingValue(param, value);

    Command cmd;
    cmd.kind = OpKind::WriteSetting;
    cmd.param = param;
    cmd.value = value;
    statusIsError_ = false;
    statusMessage_ = "Updating clock setting...";
    submit(std::move(cmd));
}

void App::handleResult(OpResult& result) {
    OpKind kind = result.kind;
    if (!queuedKinds_.empty()) {
        kind = queuedKinds_.front();
        queuedKinds_.pop_front();
    }
    appendLogs(result.logs, nowMs());
    if (pendingOps_ > 0) --pendingOps_;

    switch (kind) {
        case OpKind::Connect: {
            connecting_ = false;
            if (result.ok) {
                connected_ = true;
                connectedPortId_ = result.connectedPortId;
                connectedPortLabel_ = result.connectedPortLabel;
                firmware_ = result.firmware;
                lastError_.clear();
                statusIsError_ = false;
                statusMessage_ = "Connected to " + connectedPortLabel_;
                const bool demo = isDemoConnected();
                toast(std::string("Connected to ") + connectedPortLabel_ + " · firmware " + firmware_, LogLevel::Info);
                if (pendingAutoRead_) {
                    pendingAutoRead_ = false;
                    enqueueReadAll();
                } else if (demo) {
                    // Fresh demo device: settings default until read.
                    settings_ = DeviceSettings{};
                }
            } else {
                pendingAutoRead_ = false;
                connected_ = false;
                firmware_.clear();
                lastError_ = result.message;
                statusIsError_ = true;
                statusMessage_ = "Connection failed";
                toast(result.message, LogLevel::Error, 5600);
            }
            break;
        }
        case OpKind::Disconnect: {
            disconnecting_ = false;
            pendingAutoRead_ = false;
            connected_ = false;
            connectedPortId_.clear();
            connectedPortLabel_.clear();
            firmware_.clear();
            settingsKnown_ = false;
            statusIsError_ = false;
            statusMessage_ = "Disconnected";
            toast("Disconnected from the MicroBrute.", LogLevel::Info, 2400);
            break;
        }
        case OpKind::ReadAll: {
            if (result.ok) {
                stopPlayback();
                project_ = result.project;
                unsavedToDevice_.fill(false);
                undoStack_.clear();
                redoStack_.clear();
                docDirty_ = false;
                currentFile_.clear();
                hasSettingUndo_ = false;
                if (result.settingsKnown) {
                    settings_ = result.settings;
                    settingsKnown_ = true;
                } else {
                    settingsKnown_ = false;
                }
                selectStep(selectedStep_);
                lastError_.clear();
                statusIsError_ = false;
                statusMessage_ = "Read 8 sequences from " + (connectedPortLabel_.empty() ? std::string("the device")
                                                                                        : connectedPortLabel_);
                toast(result.message, LogLevel::Info, 3200);
            } else {
                lastError_ = result.message;
                statusIsError_ = true;
                statusMessage_ = "Reading failed";
                const bool cancelled = result.message.find("cancelled") != std::string::npos;
                toast(result.message, cancelled ? LogLevel::Info : LogLevel::Error, cancelled ? 2400 : 5600);
            }
            break;
        }
        case OpKind::ReadSettings: {
            if (result.ok) {
                settings_ = result.settings;
                settingsKnown_ = true;
                lastError_.clear();
                statusIsError_ = false;
                statusMessage_ = "Clock settings read from the MicroBrute";
            } else {
                lastError_ = result.message;
                statusIsError_ = true;
                statusMessage_ = "Could not read clock settings";
                toast(result.message, LogLevel::Error, 4200);
            }
            break;
        }
        case OpKind::WriteSequences: {
            for (int slot : result.writtenSlots) {
                if (slot >= 0 && slot < kNumSequences) unsavedToDevice_[static_cast<size_t>(slot)] = false;
            }
            if (result.ok) {
                lastError_.clear();
                statusIsError_ = false;
                statusMessage_ = result.message;
                toast(result.message, LogLevel::Info, 2800);
            } else {
                lastError_ = result.message;
                statusIsError_ = true;
                statusMessage_ = "Sending failed";
                const bool cancelled = result.message.find("cancelled") != std::string::npos;
                toast(result.message, cancelled ? LogLevel::Info : LogLevel::Error, cancelled ? 2600 : 5600);
            }
            break;
        }
        case OpKind::WriteSetting: {
            if (result.ok) {
                hasSettingUndo_ = false;
                lastError_.clear();
                statusIsError_ = false;
                statusMessage_ = "Clock setting written to the MicroBrute";
            } else {
                if (hasSettingUndo_ && settingUndoParam_ == result.param) {
                    settings_ = settingUndoValue_;
                }
                hasSettingUndo_ = false;
                lastError_ = result.message;
                statusIsError_ = true;
                statusMessage_ = "Could not update clock setting";
                toast(result.message, LogLevel::Error, 4600);
            }
            break;
        }
    }
}

void App::appendLogs(const std::vector<LogLine>& lines, uint64_t timestampMs) {
    for (const auto& line : lines) {
        logs_.push_back(LogEntry{timestampMs, line.level, line.text});
    }
    constexpr size_t kMaxLogs = 4000;
    if (logs_.size() > kMaxLogs) logs_.erase(logs_.begin(), logs_.begin() + static_cast<long>(logs_.size() - kMaxLogs));
    logAutoScroll_ = true;
}

// ---------------------------------------------------------------------------
// Confirmation & toasts
// ---------------------------------------------------------------------------

void App::requestConfirm(ConfirmAction action, std::string title, std::string body, std::string confirmLabel,
                         std::string path, bool destructive) {
    confirm_.action = action;
    confirm_.path = std::move(path);
    confirm_.title = std::move(title);
    confirm_.body = std::move(body);
    confirm_.confirmLabel = std::move(confirmLabel);
    confirm_.destructive = destructive;
    confirmPopupRequested_ = true;
}

void App::executeConfirm() {
    if (confirm_.action == ConfirmAction::None) return;
    const ConfirmState state = confirm_;
    confirm_ = ConfirmState{};
    switch (state.action) {
        case ConfirmAction::ReadAll:
            enqueueReadAll();
            break;
        case ConfirmAction::OpenFile:
            performLoadFile(state.path);
            break;
        case ConfirmAction::OpenDialog:
            prepareFileDialog(false);
            break;
        case ConfirmAction::Quit:
            quitRequested_ = true;
            break;
        case ConfirmAction::None:
            break;
    }
}

void App::toast(const std::string& text, LogLevel style, uint64_t durationMs) {
    ToastItem item;
    item.text = text;
    item.style = style;
    item.durationMs = durationMs;
    item.expiresAtMs = nowMs() + durationMs;
    toasts_.push_back(std::move(item));
    ++toastSerial_;
    if (toasts_.size() > 5) toasts_.erase(toasts_.begin());
}

// ---------------------------------------------------------------------------
// Files
// ---------------------------------------------------------------------------

void App::requestOpenDialog() {
    if (isBusy()) {
        toast("Please wait for the current operation to finish.", LogLevel::Info, 2200);
        return;
    }
    if (hasUnsavedChanges()) {
        requestConfirm(ConfirmAction::OpenDialog, "Open a file?",
                       "Opening a .mbseq file replaces all 8 sequences in the editor. Unsaved edits in this window "
                       "will be lost.",
                       "Choose file", {}, true);
    } else {
        prepareFileDialog(false);
    }
}

void App::requestOpenFromDrop(const std::string& path) {
    if (isBusy()) {
        toast("Please wait for the current operation to finish.", LogLevel::Info, 2200);
        return;
    }
    if (hasUnsavedChanges()) {
        const std::string name = std::filesystem::path(path).filename().string();
        requestConfirm(ConfirmAction::OpenFile, "Open dropped file?",
                       "Opening " + name +
                           " replaces all 8 sequences in the editor. Unsaved edits in this window will be lost.",
                       "Open file", path, true);
    } else {
        performLoadFile(path);
    }
}

void App::requestSave() {
    if (isBusy()) return;
    if (currentFile_.empty()) {
        requestSaveAs();
        return;
    }
    std::string error;
    performSaveFile(currentFile_, error);
}

void App::requestSaveAs() {
    if (isBusy()) return;
    prepareFileDialog(true);
}

void App::prepareFileDialog(bool saveMode) {
    fileDialog_ = FileDialogState{};
    fileDialog_.saveMode = saveMode;
    fileDialog_.popupRequested = true;

    std::filesystem::path startDir;
    if (!currentFile_.empty()) {
        startDir = std::filesystem::path(currentFile_).parent_path();
    }
    if (startDir.empty()) startDir = std::filesystem::path(homeDirectory());

    std::string defaultName = "bruteseq-project.mbseq";
    if (saveMode && !currentFile_.empty()) {
        defaultName = std::filesystem::path(currentFile_).filename().string();
    }
    std::snprintf(fileDialog_.filenameBuffer, sizeof(fileDialog_.filenameBuffer), "%s", defaultName.c_str());
    if (!saveMode) fileDialog_.filenameBuffer[0] = '\0';

    enterFileDir(startDir);
}

void App::enterFileDir(const std::filesystem::path& dir) {
    std::error_code ec;
    auto absolute = std::filesystem::absolute(dir, ec);
    if (ec) absolute = dir;
    auto canonical = std::filesystem::weakly_canonical(absolute, ec);
    fileDialog_.dir = ec ? absolute : canonical;
    fileDialog_.dirDirty = true;
    fileDialog_.selected = -1;
    fileDialog_.error.clear();
}

void App::refreshFileEntries() {
    fileDialog_.entries.clear();
    fileDialog_.dirDirty = false;
    fileDialog_.selected = -1;
    std::error_code ec;
    std::filesystem::directory_iterator it(fileDialog_.dir, std::filesystem::directory_options::skip_permission_denied, ec);
    if (ec) {
        fileDialog_.error = "Cannot open folder: " + ec.message();
        return;
    }
    for (const auto& entry : it) {
        std::error_code entryEc;
        const std::string name = entry.path().filename().string();
        if (name.empty() || name[0] == '.') continue;
        const bool isDir = entry.is_directory(entryEc);
        if (entryEc) continue;
        if (!isDir) {
            if (!endsWithNoCase(name, ".mbseq")) continue;
            std::error_code sizeEc;
            const auto size = entry.file_size(sizeEc);
            std::error_code timeEc;
            const auto ftime = entry.last_write_time(timeEc);
            FileEntry fe;
            fe.name = name;
            fe.isDir = false;
            fe.size = sizeEc ? 0 : static_cast<std::uintmax_t>(size);
            if (!timeEc) {
                const auto sctp = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
                    ftime - std::filesystem::file_time_type::clock::now() + std::chrono::system_clock::now());
                fe.modified = std::chrono::system_clock::to_time_t(sctp);
            }
            fileDialog_.entries.push_back(std::move(fe));
        } else {
            FileEntry fe;
            fe.name = name;
            fe.isDir = true;
            fileDialog_.entries.push_back(std::move(fe));
        }
    }
    std::sort(fileDialog_.entries.begin(), fileDialog_.entries.end(), [](const FileEntry& a, const FileEntry& b) {
        if (a.isDir != b.isDir) return a.isDir;
        const std::string la = lowerCopy(a.name);
        const std::string lb = lowerCopy(b.name);
        if (la != lb) return la < lb;
        return a.name < b.name;
    });
}

bool App::fileDialogConfirm() {
    if (fileDialog_.saveMode) {
        std::string name = trimmed(fileDialog_.filenameBuffer);
        if (name.empty()) {
            fileDialog_.error = "Enter a file name.";
            return false;
        }
        if (name.find('/') != std::string::npos || name.find('\\') != std::string::npos) {
            fileDialog_.error = "The file name cannot contain slashes.";
            return false;
        }
        if (name == "." || name == "..") {
            fileDialog_.error = "Enter a valid file name.";
            return false;
        }
        if (name.find('.') == std::string::npos) name += ".mbseq";
        const std::filesystem::path target = fileDialog_.dir / name;
        std::error_code ec;
        if (std::filesystem::exists(target, ec) && !ec) {
            fileDialog_.error = "A file named \"" + name + "\" already exists here. Choose another name.";
            return false;
        }
        std::string error;
        if (!performSaveFile(target.string(), error)) {
            fileDialog_.error = error.empty() ? "Could not save the file." : error;
            return false;
        }
        return true;
    }

    if (fileDialog_.selected < 0 || fileDialog_.selected >= static_cast<int>(fileDialog_.entries.size())) {
        fileDialog_.error = "Select a file to open.";
        return false;
    }
    const FileEntry entry = fileDialog_.entries[static_cast<size_t>(fileDialog_.selected)];
    if (entry.isDir) {
        enterFileDir(fileDialog_.dir / entry.name);
        return false;
    }
    if (!performLoadFile((fileDialog_.dir / entry.name).string())) {
        fileDialog_.error = "Could not load that file. See the notification for details.";
        return false;
    }
    return true;
}

bool App::performLoadFile(const std::string& path) {
    const ParseResult parsed = loadProjectFile(path);
    if (!parsed.ok) {
        std::string message = parsed.error;
        if (parsed.line > 0 && message.find("line") == std::string::npos) {
            message += " (line " + std::to_string(parsed.line) + ")";
        }
        lastError_ = message;
        statusIsError_ = true;
        statusMessage_ = "Could not open file";
        toast("Could not open file: " + message, LogLevel::Error, 5600);
        return false;
    }
    stopPlayback();
    project_ = parsed.project;
    undoStack_.clear();
    redoStack_.clear();
    unsavedToDevice_.fill(false);
    docDirty_ = false;
    currentFile_ = absolutePath(path);
    selectedSlot_ = 0;
    selectedStep_ = 0;
    selectStep(0);
    lastError_.clear();
    statusIsError_ = false;
    const std::string name = std::filesystem::path(currentFile_).filename().string();
    statusMessage_ = "Opened " + name;
    toast("Opened " + name, LogLevel::Info, 2600);
    startupError_ = false;
    return true;
}

bool App::performSaveFile(const std::string& path, std::string& error) {
    if (!saveProjectFile(path, project_, error)) {
        lastError_ = error;
        statusIsError_ = true;
        statusMessage_ = "Could not save file";
        toast("Could not save file: " + error, LogLevel::Error, 5200);
        return false;
    }
    currentFile_ = absolutePath(path);
    docDirty_ = false;
    lastError_.clear();
    statusIsError_ = false;
    const std::string name = std::filesystem::path(currentFile_).filename().string();
    statusMessage_ = "Saved " + currentFile_;
    toast("Saved " + name, LogLevel::Info, 2600);
    return true;
}

// ---------------------------------------------------------------------------
// Editing & undo
// ---------------------------------------------------------------------------

App::Snapshot App::currentSnapshot() const {
    Snapshot s;
    s.project = project_;
    s.unsaved = unsavedToDevice_;
    s.docDirty = docDirty_;
    return s;
}

void App::pushUndo() {
    undoStack_.push_back(currentSnapshot());
    constexpr size_t kMaxUndo = 80;
    if (undoStack_.size() > kMaxUndo) undoStack_.erase(undoStack_.begin());
    redoStack_.clear();
}

void App::restoreSnapshot(const Snapshot& snapshot) {
    project_ = snapshot.project;
    unsavedToDevice_ = snapshot.unsaved;
    docDirty_ = snapshot.docDirty;
    if (selectedSlot_ < 0 || selectedSlot_ >= kNumSequences) selectedSlot_ = 0;
    const int length = project_[static_cast<size_t>(selectedSlot_)].length;
    if (length <= 0) {
        selectedStep_ = 0;
    } else if (selectedStep_ >= length) {
        selectedStep_ = length - 1;
    }
    if (playState_ != PlayState::Stopped) stopPlayback();
}

void App::undo() {
    if (!canEdit() || undoStack_.empty()) return;
    redoStack_.push_back(currentSnapshot());
    const Snapshot snapshot = undoStack_.back();
    undoStack_.pop_back();
    restoreSnapshot(snapshot);
    lastError_.clear();
    statusIsError_ = false;
    statusMessage_ = "Undo";
}

void App::redo() {
    if (!canEdit() || redoStack_.empty()) return;
    undoStack_.push_back(currentSnapshot());
    const Snapshot snapshot = redoStack_.back();
    redoStack_.pop_back();
    restoreSnapshot(snapshot);
    lastError_.clear();
    statusIsError_ = false;
    statusMessage_ = "Redo";
}

void App::markEdited(int slot) {
    if (slot < 0 || slot >= kNumSequences) return;
    unsavedToDevice_[static_cast<size_t>(slot)] = true;
    docDirty_ = true;
    const int slotIndex = slot + 1;
    char buf[64];
    std::snprintf(buf, sizeof(buf), "Edited Sequence %02d", slotIndex);
    statusMessage_ = buf;
    statusIsError_ = false;
}

void App::selectSlot(int slot) {
    if (slot < 0 || slot >= kNumSequences) return;
    if (slot != selectedSlot_) {
        if (playState_ != PlayState::Stopped) stopPlayback();
        selectedSlot_ = slot;
    }
    const int length = project_[static_cast<size_t>(slot)].length;
    if (length <= 0) {
        selectedStep_ = 0;
    } else if (selectedStep_ >= length) {
        selectedStep_ = length - 1;
    }
}

void App::selectStep(int step) {
    const int length = project_[static_cast<size_t>(selectedSlot_)].length;
    if (length <= 0) {
        selectedStep_ = 0;
        return;
    }
    selectedStep_ = std::clamp(step, 0, length - 1);
}

uint8_t App::lastNoteForSlot(int slot) const {
    if (slot < 0 || slot >= kNumSequences) return 60;
    const uint8_t last = lastNote_[static_cast<size_t>(slot)];
    if (last >= kMinNote && last <= kMaxNote) return last;
    const Sequence& seq = project_[static_cast<size_t>(slot)];
    for (int i = 0; i < seq.length; ++i) {
        if (seq.isNoteAt(i)) return seq.at(i);
    }
    return 60;
}

bool App::writeStepNote(int slot, int step, uint8_t note, bool pushUndoFirst) {
    if (!canEdit() || slot < 0 || slot >= kNumSequences || step < 0 || step >= kMaxSteps) return false;
    if (note < kMinNote || note > kMaxNote) return false;
    selectSlot(slot);
    Sequence& seq = project_[static_cast<size_t>(slot)];
    if (step < seq.length && seq.at(step) == note) {
        selectStep(step);
        lastNote_[static_cast<size_t>(slot)] = note;
        return false;
    }
    if (pushUndoFirst) pushUndo();
    seq.setNote(step, note);
    // Select after the write: writing past the old end extends the sequence.
    selectStep(step);
    lastNote_[static_cast<size_t>(slot)] = note;
    markEdited(slot);
    return true;
}

bool App::writeStepRest(int slot, int step, bool pushUndoFirst) {
    if (!canEdit() || slot < 0 || slot >= kNumSequences || step < 0 || step >= kMaxSteps) return false;
    selectSlot(slot);
    Sequence& seq = project_[static_cast<size_t>(slot)];
    if (step < seq.length && seq.isRestAt(step)) {
        selectStep(step);
        return false;
    }
    if (pushUndoFirst) pushUndo();
    seq.setRest(step);
    // Select after the write: writing past the old end extends the sequence.
    selectStep(step);
    markEdited(slot);
    return true;
}

void App::toggleStepRest(int slot, int step) {
    if (!canEdit() || slot < 0 || slot >= kNumSequences || step < 0 || step >= kMaxSteps) return;
    const Sequence& seq = project_[static_cast<size_t>(slot)];
    if (step >= seq.length) {
        writeStepRest(slot, step, true);
        return;
    }
    if (seq.isRestAt(step)) {
        writeStepNote(slot, step, lastNoteForSlot(slot), true);
    } else {
        writeStepRest(slot, step, true);
    }
}

void App::adjustSelectedNote(int delta) {
    if (!canEdit()) return;
    const Sequence& seq = project_[static_cast<size_t>(selectedSlot_)];
    const int step = selectedStep_;
    if (step < 0 || step >= seq.length) return;
    if (seq.isRestAt(step)) {
        writeStepNote(selectedSlot_, step, lastNoteForSlot(selectedSlot_), true);
        return;
    }
    const int target = std::clamp(static_cast<int>(seq.at(step)) + delta, static_cast<int>(kMinNote),
                                  static_cast<int>(kMaxNote));
    if (target == seq.at(step)) return;
    writeStepNote(selectedSlot_, step, static_cast<uint8_t>(target), true);
}

void App::setSelectedLength(int length) {
    if (!canEdit()) return;
    length = std::clamp(length, 0, kMaxSteps);
    Sequence& seq = project_[static_cast<size_t>(selectedSlot_)];
    if (length == seq.length) return;
    pushUndo();
    seq.setLength(length);
    markEdited(selectedSlot_);
    if (length <= 0) {
        selectedStep_ = 0;
    } else if (selectedStep_ >= length) {
        selectedStep_ = length - 1;
    }
    if (playSlot_ == selectedSlot_ && playStep_ >= length) {
        if (playState_ != PlayState::Stopped) stopPlayback();
    }
}

void App::transposeSequence(int delta) {
    if (!canEdit()) return;
    Sequence copy = project_[static_cast<size_t>(selectedSlot_)];
    if (copy.empty()) return;
    if (!copy.transpose(delta)) {
        toast("Cannot transpose: a note would move outside the 1-126 MIDI range.", LogLevel::Info, 3200);
        return;
    }
    pushUndo();
    project_[static_cast<size_t>(selectedSlot_)] = copy;
    const uint8_t last = lastNote_[static_cast<size_t>(selectedSlot_)];
    if (last >= kMinNote && last <= kMaxNote) {
        lastNote_[static_cast<size_t>(selectedSlot_)] =
            static_cast<uint8_t>(std::clamp(static_cast<int>(last) + delta, 1, 126));
    }
    markEdited(selectedSlot_);
}

void App::reverseSequence() {
    if (!canEdit()) return;
    Sequence& seq = project_[static_cast<size_t>(selectedSlot_)];
    if (seq.length <= 1) return;
    pushUndo();
    seq.reverse();
    markEdited(selectedSlot_);
}

void App::rotateSequence() {
    if (!canEdit()) return;
    Sequence& seq = project_[static_cast<size_t>(selectedSlot_)];
    if (seq.length <= 1) return;
    pushUndo();
    seq.rotateLeft();
    markEdited(selectedSlot_);
}

void App::clearSequence() {
    if (!canEdit()) return;
    Sequence& seq = project_[static_cast<size_t>(selectedSlot_)];
    if (seq.empty()) return;
    pushUndo();
    seq.clear();
    selectedStep_ = 0;
    if (playSlot_ == selectedSlot_ && playState_ != PlayState::Stopped) stopPlayback();
    markEdited(selectedSlot_);
    toast("Sequence cleared. Press Ctrl+Z to undo.", LogLevel::Info, 2600);
}

// ---------------------------------------------------------------------------
// Preview playback
// ---------------------------------------------------------------------------

bool App::canPlay() const {
    return project_[static_cast<size_t>(selectedSlot_)].length > 0;
}

int App::currentStepLength() const {
    if (settingsKnown_ || settings_.known) {
        const uint8_t value = settings_.stepLength;
        if (value == 4 || value == 8 || value == 16 || value == 32) return value;
    }
    return 16;
}

double App::stepDurationMs() const {
    const double stepsPerBeat = static_cast<double>(currentStepLength()) / 4.0;
    return (60000.0 / static_cast<double>(std::clamp(bpm_, 40, 220))) / std::max(0.25, stepsPerBeat);
}

void App::triggerPlaybackStep() {
    if (playSlot_ < 0 || playSlot_ >= kNumSequences) return;
    const Sequence& seq = project_[static_cast<size_t>(playSlot_)];
    if (playStep_ < 0 || playStep_ >= seq.length) return;
    if (!seq.isNoteAt(playStep_)) return;
    const double gateFactor = settings_.gateLength == 1 ? 0.35 : (settings_.gateLength == 3 ? 0.9 : 0.6);
    const float gateMs = static_cast<float>(std::clamp(stepDurationMs() * gateFactor, 35.0, 1400.0));
    preview_.noteOn(seq.at(playStep_), gateMs);
}

void App::togglePlayPause() {
    if (playState_ == PlayState::Playing) {
        pausePlayback();
        return;
    }
    if (playState_ == PlayState::Paused) {
        resumePlayback();
        return;
    }
    if (!canPlay()) {
        toast("Add a step to this sequence before playing.", LogLevel::Info, 2400);
        return;
    }
    playSlot_ = selectedSlot_;
    const int length = project_[static_cast<size_t>(playSlot_)].length;
    playStep_ = selectedStep_ >= 0 && selectedStep_ < length ? selectedStep_ : 0;
    playState_ = PlayState::Playing;
    playPhase_ = 0.0;
    playLastTickMs_ = nowMs();
    statusIsError_ = false;
    statusMessage_ = "Playing preview";
    triggerPlaybackStep();
}

void App::pausePlayback() {
    if (playState_ != PlayState::Playing) return;
    playState_ = PlayState::Paused;
    preview_.silence();
    statusIsError_ = false;
    statusMessage_ = "Preview paused";
}

void App::resumePlayback() {
    if (playState_ != PlayState::Paused) return;
    playState_ = PlayState::Playing;
    playPhase_ = 0.0;
    playLastTickMs_ = nowMs();
    statusIsError_ = false;
    statusMessage_ = "Playing preview";
    triggerPlaybackStep();
}

void App::stopPlayback() {
    if (playState_ == PlayState::Stopped) return;
    playState_ = PlayState::Stopped;
    playSlot_ = -1;
    playStep_ = 0;
    playPhase_ = 0.0;
    preview_.silence();
}

void App::auditionSelectedNote() {
    const Sequence& seq = project_[static_cast<size_t>(selectedSlot_)];
    if (selectedStep_ < 0 || selectedStep_ >= seq.length || !seq.isNoteAt(selectedStep_)) {
        toast("Select a note to audition. Rests are silent.", LogLevel::Info, 2400);
        return;
    }
    if (!preview_.available()) {
        toast("Audio preview is unavailable: " + preview_.error(), LogLevel::Info, 3600);
        return;
    }
    const float durationMs = static_cast<float>(std::clamp(stepDurationMs() * 1.3, 130.0, 520.0));
    preview_.noteOn(seq.at(selectedStep_), durationMs);
}

void App::updatePlayback() {
    if (playState_ != PlayState::Playing) return;
    if (playSlot_ != selectedSlot_ || playSlot_ < 0 || playSlot_ >= kNumSequences) {
        stopPlayback();
        return;
    }
    const Sequence& seq = project_[static_cast<size_t>(playSlot_)];
    if (seq.empty()) {
        stopPlayback();
        return;
    }
    if (playStep_ >= seq.length) playStep_ = 0;

    const uint64_t now = nowMs();
    const uint64_t delta = now >= playLastTickMs_ ? now - playLastTickMs_ : 0;
    playLastTickMs_ = now;
    const double duration = stepDurationMs();
    if (duration <= 1.0) return;
    playPhase_ += static_cast<double>(delta);
    bool advanced = false;
    int guard = 0;
    while (playPhase_ >= duration && guard++ < 16) {
        playPhase_ -= duration;
        ++playStep_;
        advanced = true;
        if (playStep_ >= seq.length) {
            if (loop_) {
                playStep_ = 0;
            } else {
                playState_ = PlayState::Stopped;
                playSlot_ = -1;
                playStep_ = 0;
                playPhase_ = 0.0;
                preview_.silence();
                statusMessage_ = "Preview finished";
                return;
            }
        }
    }
    if (playPhase_ >= duration) playPhase_ = 0.0;
    if (advanced) triggerPlaybackStep();
}

}  // namespace mb
