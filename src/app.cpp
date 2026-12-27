#include "app.h"

#include <SDL.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <system_error>

#include "paths.h"
#include "protocol.h"
#include "ui_kit.h"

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
    backend_ = options.backend;
    loadLayoutConfig();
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
    stopPlayback();
    engine_.shutdown();
    preview_.shutdown();
}

void App::onFileDropped(const std::string& path) {
    if (!path.empty()) droppedFiles_.push_back(path);
}

void App::requestQuit() {
    if (hasUnsavedChanges()) {
        requestConfirm(ConfirmAction::Quit, "Quit Brutality?",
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

    ports_ = backend_ == MidiBackend::Pipewire ? listPipewireMidiPorts() : listAlsaMidiPorts();
    MidiPortInfo demo;
    demo.id = kDemoPortId;
    demo.clientName = "Brutality";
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
    stopPlayback();
    disconnecting_ = true;
    Command cmd;
    cmd.kind = OpKind::Disconnect;
    submit(std::move(cmd));
    statusIsError_ = false;
    statusMessage_ = "Disconnecting...";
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
    stopPlayback();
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

    stopPlayback();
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
            playbackOutput_ = PlaybackOutput::Preview;
            midiInputEnabled_ = false;
            statusIsError_ = false;
            statusMessage_ = "Disconnected";
            toast("Disconnected from the MicroBrute.", LogLevel::Info, 2400);
            break;
        }
        case OpKind::ReadAll: {
            if (result.ok) {
                stopPlayback();
                const Project previous = project_;
                project_ = result.project;
                // Names are editor labels, not stored on the device; keep them
                // when refreshing sequence data from the MicroBrute.
                for (int i = 0; i < kNumSequences; ++i) {
                    if (!previous[static_cast<size_t>(i)].name.empty()) {
                        project_[static_cast<size_t>(i)].name = previous[static_cast<size_t>(i)].name;
                    }
                }
                renamingSlot_ = -1;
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
        case ConfirmAction::NewProject:
            newProject();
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

void App::requestNewProject() {
    if (isBusy()) {
        toast("Please wait for the current operation to finish.", LogLevel::Info, 2200);
        return;
    }
    if (hasUnsavedChanges()) {
        requestConfirm(ConfirmAction::NewProject, "Create a new project?",
                       "Creating a new project clears all 8 sequences in the editor. Unsaved edits in this window "
                       "will be lost.",
                       "New project", {}, true);
    } else {
        newProject();
    }
}

void App::newProject() {
    stopPlayback();
    project_ = Project{};
    renamingSlot_ = -1;
    undoStack_.clear();
    redoStack_.clear();
    unsavedToDevice_.fill(false);
    lastNote_.fill(0);
    docDirty_ = false;
    currentFile_.clear();
    selectedSlot_ = 0;
    selectedStep_ = 0;
    lastError_.clear();
    statusIsError_ = false;
    statusMessage_ = "New project";
    toast("Created a new project", LogLevel::Info, 2600);
}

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

    std::string defaultName = "brutality-project.mbseq";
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
    renamingSlot_ = -1;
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

void App::copySelection() {
    if (!canEdit()) return;
    const Sequence& seq = project_[static_cast<size_t>(selectedSlot_)];
    if (seq.empty() || selectedStep_ < 0 || selectedStep_ >= seq.length) {
        toast("Select a step to copy.", LogLevel::Info, 2200);
        return;
    }
    stepClipboard_ = seq.at(selectedStep_);
    hasStepClipboard_ = true;
    lastError_.clear();
    statusIsError_ = false;
    statusMessage_ = "Copied step " + std::to_string(selectedStep_ + 1);
    toast("Copied step " + std::to_string(selectedStep_ + 1), LogLevel::Info, 2000);
}

void App::cutSelection() {
    if (!canEdit()) return;
    const Sequence& seq = project_[static_cast<size_t>(selectedSlot_)];
    if (seq.empty() || selectedStep_ < 0 || selectedStep_ >= seq.length) {
        toast("Select a step to cut.", LogLevel::Info, 2200);
        return;
    }
    stepClipboard_ = seq.at(selectedStep_);
    hasStepClipboard_ = true;
    const int cutStep = selectedStep_;
    deleteStepAtSelection();
    lastError_.clear();
    statusIsError_ = false;
    statusMessage_ = "Cut step " + std::to_string(cutStep + 1);
}

void App::pasteClipboard() {
    if (!canEdit() || !hasStepClipboard_) return;
    const int slot = selectedSlot_;
    const int step = selectedStep_;
    const bool ok = stepClipboard_ == kRest ? writeStepRest(slot, step, true)
                                            : writeStepNote(slot, step, stepClipboard_, true);
    if (!ok) return;
    lastError_.clear();
    statusIsError_ = false;
    statusMessage_ = "Pasted into step " + std::to_string(selectedStep_ + 1);
}

void App::moveSelectedStep(int delta) {
    if (!canEdit()) return;
    Sequence& seq = project_[static_cast<size_t>(selectedSlot_)];
    if (seq.empty() || selectedStep_ < 0 || selectedStep_ >= seq.length) return;
    const int target = selectedStep_ + delta;
    if (target < 0 || target >= seq.length) return;
    pushUndo();
    std::swap(seq.steps[static_cast<size_t>(selectedStep_)], seq.steps[static_cast<size_t>(target)]);
    markEdited(selectedSlot_);
    selectedStep_ = target;
    statusMessage_ = delta < 0 ? "Moved step left" : "Moved step right";
}

void App::panSequence(int delta) {
    if (!canEdit()) return;
    Sequence& seq = project_[static_cast<size_t>(selectedSlot_)];
    if (seq.length <= 1) return;
    pushUndo();
    if (delta < 0) {
        seq.rotateLeft();
    } else {
        const uint8_t last = seq.steps[static_cast<size_t>(seq.length - 1)];
        for (int i = seq.length - 1; i > 0; --i) {
            seq.steps[static_cast<size_t>(i)] = seq.steps[static_cast<size_t>(i - 1)];
        }
        seq.steps[0] = last;
    }
    markEdited(selectedSlot_);
    statusMessage_ = delta < 0 ? "Panned sequence left" : "Panned sequence right";
}

void App::insertStepAtSelection() {
    if (!canEdit()) return;
    Sequence& seq = project_[static_cast<size_t>(selectedSlot_)];
    const int pos = std::clamp(selectedStep_, 0, seq.length);
    pushUndo();
    if (seq.length < kMaxSteps) ++seq.length;
    for (int i = seq.length - 1; i > pos; --i) {
        seq.steps[static_cast<size_t>(i)] = seq.steps[static_cast<size_t>(i - 1)];
    }
    seq.steps[static_cast<size_t>(pos)] = kRest;
    selectedStep_ = pos;
    markEdited(selectedSlot_);
    statusMessage_ = "Inserted rest at step " + std::to_string(pos + 1);
}

void App::deleteStepAtSelection() {
    if (!canEdit()) return;
    Sequence& seq = project_[static_cast<size_t>(selectedSlot_)];
    if (seq.empty()) return;
    const int pos = std::clamp(selectedStep_, 0, seq.length - 1);
    pushUndo();
    for (int i = pos; i + 1 < seq.length; ++i) {
        seq.steps[static_cast<size_t>(i)] = seq.steps[static_cast<size_t>(i + 1)];
    }
    --seq.length;
    seq.steps[static_cast<size_t>(seq.length)] = kRest;
    if (seq.length == 0) {
        selectedStep_ = 0;
    } else {
        selectedStep_ = std::min(pos, seq.length - 1);
    }
    if (playSlot_ == selectedSlot_ && playStep_ >= seq.length && playState_ != PlayState::Stopped) {
        stopPlayback();
    }
    markEdited(selectedSlot_);
    statusMessage_ = "Deleted step " + std::to_string(pos + 1);
}

void App::beginRenameSequence(int slot) {
    if (slot < 0 || slot >= kNumSequences) return;
    if (renamingSlot_ >= 0 && renamingSlot_ != slot) commitRenameSequence();
    minimizedPanels_["sidebar.sequences"] = false;
    renamingSlot_ = slot;
    const std::string current = sequenceDisplayName(project_[static_cast<size_t>(slot)], slot);
    std::snprintf(renameBuffer_, sizeof(renameBuffer_), "%s", current.c_str());
    renameFocusRequested_ = true;
}

void App::commitRenameSequence() {
    if (renamingSlot_ < 0 || renamingSlot_ >= kNumSequences) {
        renamingSlot_ = -1;
        return;
    }
    const int slot = renamingSlot_;
    renamingSlot_ = -1;
    std::string value = trimmed(renameBuffer_);
    if (value.size() > 48) value.resize(48);
    if (value == defaultSequenceName(slot)) value.clear();
    Sequence& seq = project_[static_cast<size_t>(slot)];
    if (value == seq.name) return;
    pushUndo();
    seq.name = value;
    docDirty_ = true;
    statusIsError_ = false;
    statusMessage_ = "Renamed sequence to " + sequenceDisplayName(seq, slot);
}

void App::cancelRenameSequence() {
    renamingSlot_ = -1;
    renameFocusRequested_ = false;
}

void App::setMidiInputEnabled(bool enabled) {
    if (enabled) {
        if (!connected_) {
            toast("Connect a MicroBrute to use its MIDI notes for step input.", LogLevel::Error, 3200);
            return;
        }
        if (isDemoConnected()) {
            toast("The virtual demo device cannot send MIDI input. Connect a real MicroBrute.", LogLevel::Info, 3600);
            return;
        }
        if (!canEdit()) {
            toast("Please wait for the current MIDI operation to finish.", LogLevel::Info, 2400);
            return;
        }
    }
    if (midiInputEnabled_ == enabled) return;
    midiInputEnabled_ = enabled;
    statusIsError_ = false;
    if (enabled) {
        statusMessage_ = "MIDI input armed: play notes on the MicroBrute to fill steps";
        toast("MIDI input armed. Play notes on the MicroBrute to set each step and advance.", LogLevel::Info, 3400);
    } else {
        statusMessage_ = "MIDI input off";
    }
}

void App::handleIncomingMidi(const std::vector<uint8_t>& message) {
    if (!midiInputEnabled_ || !connected_ || isDemoConnected()) return;
    if (!canEdit() || modalOpen()) return;
    if (message.size() < 3) return;
    const uint8_t kind = message[0] & 0xF0;
    if (kind != 0x90) return;  // Note On only
    const uint8_t velocity = message[2] & 0x7F;
    if (velocity == 0) return;  // Note On with velocity 0 is a Note Off
    const int rawNote = static_cast<int>(message[1] & 0x7F);
    const uint8_t note = static_cast<uint8_t>(
        std::clamp(rawNote, static_cast<int>(kMinNote), static_cast<int>(kMaxNote)));
    const int slot = selectedSlot_;
    const int step = std::clamp(selectedStep_, 0, kMaxSteps - 1);
    const int nextStep = std::min(kMaxSteps - 1, step + 1);
    writeStepNote(slot, step, note, true);
    selectedStep_ = nextStep;
}

void App::setKeyboardInputEnabled(bool enabled) {
    if (enabled && !canEdit()) {
        toast("Please wait for the current MIDI operation to finish.", LogLevel::Info, 2400);
        return;
    }
    if (keyboardInputEnabled_ == enabled) return;
    keyboardInputEnabled_ = enabled;
    statusIsError_ = false;
    if (enabled) {
        statusMessage_ = "Keyboard input armed: A W S E D F T G Y H U J K O L P ;  ([] octave)";
        toast("Keyboard input armed. Play A W S E D F T G Y H U J K O L P ; — press [ / ] to shift octave.",
              LogLevel::Info, 4200);
    } else {
        statusMessage_ = "Keyboard input off";
    }
}

void App::handleKeyboardInput() {
    if (!keyboardInputEnabled_) return;
    if (modalOpen()) return;
    ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput || io.KeyCtrl || io.KeyAlt || io.KeySuper) return;
    if (!canEdit() || renamingSlot_ >= 0) return;

    const int baseMidi = 60 + keyboardOctaveOffset_ * 12;
    struct KeyNote {
        ImGuiKey key;
        int semitone;
    };
    static const KeyNote kLayout[] = {
        {ImGuiKey_A, 0},  {ImGuiKey_W, 1},  {ImGuiKey_S, 2},  {ImGuiKey_E, 3},  {ImGuiKey_D, 4},
        {ImGuiKey_F, 5},  {ImGuiKey_T, 6},  {ImGuiKey_G, 7},  {ImGuiKey_Y, 8},  {ImGuiKey_H, 9},
        {ImGuiKey_U, 10}, {ImGuiKey_J, 11}, {ImGuiKey_K, 12}, {ImGuiKey_O, 13}, {ImGuiKey_L, 14},
        {ImGuiKey_P, 15}, {ImGuiKey_Semicolon, 16},
    };
    if (ImGui::IsKeyPressed(ImGuiKey_LeftBracket, false) && keyboardOctaveOffset_ > -3) {
        --keyboardOctaveOffset_;
        statusMessage_ = "Keyboard octave: " + noteName(60 + keyboardOctaveOffset_ * 12);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_RightBracket, false) && keyboardOctaveOffset_ < 3) {
        ++keyboardOctaveOffset_;
        statusMessage_ = "Keyboard octave: " + noteName(60 + keyboardOctaveOffset_ * 12);
    }

    for (const KeyNote& entry : kLayout) {
        if (!ImGui::IsKeyPressed(entry.key, false)) continue;
        const uint8_t note = static_cast<uint8_t>(
            std::clamp(baseMidi + entry.semitone, static_cast<int>(kMinNote), static_cast<int>(kMaxNote)));
        const int slot = selectedSlot_;
        const int step = std::clamp(selectedStep_, 0, kMaxSteps - 1);
        const int nextStep = std::min(kMaxSteps - 1, step + 1);
        writeStepNote(slot, step, note, true);
        selectedStep_ = nextStep;
    }
}

bool App::isPanelMinimized(const char* id) const {
    auto it = minimizedPanels_.find(id != nullptr ? id : "");
    return it != minimizedPanels_.end() && it->second;
}

void App::togglePanelMinimized(const char* id) {
    if (id == nullptr) return;
    minimizedPanels_[id] = !isPanelMinimized(id);
    layoutConfigDirty_ = true;
}

bool App::isPanelHidden(const char* id) const {
    auto it = hiddenPanels_.find(id != nullptr ? id : "");
    return it != hiddenPanels_.end() && it->second;
}

void App::togglePanelHidden(const char* id) {
    if (id == nullptr) return;
    hiddenPanels_[id] = !isPanelHidden(id);
    layoutConfigDirty_ = true;
}

void App::resetLayout() {
    leftPanels_ = {"sidebar.sequences", "sidebar.shortcuts"};
    rightPanels_ = {"inspector.step", "inspector.tools", "inspector.clock"};
    centerPanels_ = {"center.header", "center.grid", "center.pitch", "center.transport"};
    toolbarOrder_ = {"file", "edit", "device", "info"};
    dragToolbarId_.clear();
    minimizedPanels_.clear();
    hiddenPanels_.clear();
    leftPaneWidth_ = 0.0f;
    rightPaneWidth_ = 0.0f;
    toolbarsVisible_ = true;
    layoutConfigDirty_ = true;
    toast("Workspace layout reset to defaults", LogLevel::Info, 2400);
}

void App::registerPanelSurface(const std::string& id, const char* column, float x, float y, float width,
                               float height) {
    PanelDropTarget target;
    target.column = column != nullptr ? column : "";
    target.x = x;
    target.y = y;
    target.w = width;
    target.h = height;
    panelDropRects_[id] = target;
}

void App::panelDragHandle(const std::string& id, float x, float y) {
    using namespace ui;
    ImGui::SetCursorScreenPos(ImVec2(x, y));
    ImGui::PushID(id.c_str());
    ImGui::InvisibleButton("##panel_drag", ImVec2(24.0f, 24.0f));
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    if (hovered || active) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (active && ImGui::IsMouseDragging(0, 4.0f)) dragPanelId_ = id;
    if (hovered && dragPanelId_.empty()) {
        ImGui::SetTooltip("Drag to dock this container%s",
                          id.rfind("center.", 0) == 0 ? " vertically" : " vertically or between the left and right columns");
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const bool dragging = dragPanelId_ == id;
    const ImU32 dotCol = dragging ? color::Accent : (hovered ? color::TextSoft : color::TextMuted);
    for (int row = -1; row <= 1; ++row) {
        for (int col = 0; col < 2; ++col) {
            dl->AddCircleFilled(ImVec2(x + 9.0f + static_cast<float>(col) * 6.0f,
                                       y + 12.0f + static_cast<float>(row) * 5.0f),
                                1.3f, dotCol, 8);
        }
    }
    ImGui::PopID();
}

void App::dockPanel(const std::string& sourceId, const std::string& targetId, bool insertAfter) {
    if (sourceId == targetId) return;
    auto locate = [&](const std::string& id, std::vector<std::string>*& vec, size_t& index) -> bool {
        for (std::vector<std::string>* candidate : {&leftPanels_, &rightPanels_, &centerPanels_}) {
            auto it = std::find(candidate->begin(), candidate->end(), id);
            if (it != candidate->end()) {
                vec = candidate;
                index = static_cast<size_t>(it - candidate->begin());
                return true;
            }
        }
        return false;
    };
    std::vector<std::string>* sourceVec = nullptr;
    std::vector<std::string>* targetVec = nullptr;
    size_t sourceIndex = 0;
    size_t targetIndex = 0;
    if (!locate(sourceId, sourceVec, sourceIndex) || !locate(targetId, targetVec, targetIndex)) return;

    if (sourceVec == targetVec) {
        const std::vector<std::string> before = *sourceVec;
        const size_t targetAfterErase = targetIndex - (sourceIndex < targetIndex ? 1 : 0);
        const size_t insertIndex = targetAfterErase + (insertAfter ? 1 : 0);
        sourceVec->erase(sourceVec->begin() + static_cast<long>(sourceIndex));
        sourceVec->insert(sourceVec->begin() + static_cast<long>(insertIndex), sourceId);
        if (*sourceVec != before) layoutConfigDirty_ = true;
        return;
    }

    // Keep both side columns populated.
    if (sourceVec != &centerPanels_ && targetVec != &centerPanels_ && sourceVec->size() <= 1) return;
    sourceVec->erase(sourceVec->begin() + static_cast<long>(sourceIndex));
    const size_t targetAfterErase = targetIndex;
    const size_t insertIndex = targetAfterErase + (insertAfter ? 1 : 0);
    targetVec->insert(targetVec->begin() + static_cast<long>(insertIndex), sourceId);
    layoutConfigDirty_ = true;
}

void App::processPanelDragAndDrop() {
    using namespace ui;
    if (dragPanelId_.empty()) return;
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const auto sourceIt = panelDropRects_.find(dragPanelId_);
    if (sourceIt == panelDropRects_.end()) {
        if (!ImGui::IsMouseDown(0)) dragPanelId_.clear();
        return;
    }
    const bool sourceIsCenter = sourceIt->second.column == "center";
    const std::string sourceColumn = sourceIt->second.column;
    int sourceColumnCount = 0;
    for (const auto& [id, rect] : panelDropRects_) {
        (void)id;
        if (rect.column == sourceColumn) ++sourceColumnCount;
    }

    std::string targetId;
    bool insertAfter = false;
    for (const auto& [id, rect] : panelDropRects_) {
        if (id == dragPanelId_) continue;
        const bool targetIsCenter = rect.column == "center";
        if (sourceIsCenter != targetIsCenter) continue;
        if (!sourceIsCenter && rect.column != sourceColumn && sourceColumnCount <= 1) continue;
        if (mouse.x >= rect.x && mouse.x <= rect.x + rect.w && mouse.y >= rect.y && mouse.y <= rect.y + rect.h) {
            targetId = id;
            insertAfter = mouse.y >= rect.y + rect.h * 0.5f;
            break;
        }
    }

    ImDrawList* fg = ImGui::GetForegroundDrawList();
    if (!targetId.empty()) {
        const PanelDropTarget& target = panelDropRects_[targetId];
        const float lineY = insertAfter ? target.y + target.h + 4.0f : target.y - 4.0f;
        fg->AddRectFilled(ImVec2(target.x + 6.0f, lineY - 2.0f), ImVec2(target.x + target.w - 6.0f, lineY + 2.0f),
                          withAlpha(color::Accent, 0.32f), 2.0f);
        fg->AddRectFilled(ImVec2(target.x + 10.0f, lineY - 1.0f), ImVec2(target.x + target.w - 10.0f, lineY + 1.0f),
                          color::Accent, 1.0f);
        fg->AddCircleFilled(ImVec2(target.x + 10.0f, lineY), 3.0f, color::Accent, 12);
        fg->AddCircleFilled(ImVec2(target.x + target.w - 10.0f, lineY), 3.0f, color::Accent, 12);
        fg->AddRect(ImVec2(target.x - 1.0f, target.y - 1.0f), ImVec2(target.x + target.w + 1.0f, target.y + target.h + 1.0f),
                    withAlpha(color::Accent, 0.55f), 15.0f, 0, 1.5f);
    }

    static const std::pair<const char*, const char*> kTitles[] = {
        {"sidebar.sequences", "SEQUENCES"}, {"sidebar.shortcuts", "SHORTCUTS"}, {"inspector.step", "INSPECTOR"},
        {"inspector.tools", "SEQUENCE TOOLS"}, {"inspector.clock", "CLOCK SETTINGS"},
        {"center.header", "SEQUENCE HEADER"}, {"center.grid", "STEP GRID"},
        {"center.pitch", "PITCH LANE"}, {"center.transport", "TRANSPORT"},
    };
    std::string title = dragPanelId_;
    for (const auto& entry : kTitles) {
        if (dragPanelId_ == entry.first) {
            title = entry.second;
            break;
        }
    }
    const std::string label = std::string("Dock ") + title + (targetId.empty() ? "" : (insertAfter ? " below" : " above"));
    const ImVec2 labelSize = ui::measure(label, ui::fonts.smallMed);
    const ImVec2 pillPos(mouse.x + 14.0f, mouse.y + 14.0f);
    fg->AddRectFilled(pillPos, ImVec2(pillPos.x + labelSize.x + 20.0f, pillPos.y + 26.0f),
                      ui::color::PanelRaised, 8.0f);
    fg->AddRect(pillPos, ImVec2(pillPos.x + labelSize.x + 20.0f, pillPos.y + 26.0f), ui::color::AccentBorder, 8.0f, 0,
                1.0f);
    ui::drawText(fg, ImVec2(pillPos.x + 10.0f, pillPos.y + 6.0f), ui::color::Text, label, ui::fonts.smallMed);

    if (!ImGui::IsMouseDown(0)) {
        if (!targetId.empty()) dockPanel(dragPanelId_, targetId, insertAfter);
        dragPanelId_.clear();
    }
}

std::string App::layoutConfigPath() const {
    return homeDirectory() + "/.brutality-layout";
}

void App::loadLayoutConfig() {
    std::ifstream in(layoutConfigPath());
    if (!in) return;

    const std::vector<std::string> sideDefaultsLeft = leftPanels_;
    const std::vector<std::string> sideDefaultsRight = rightPanels_;
    const std::vector<std::string> centerDefaults = centerPanels_;
    const std::vector<std::string> allSide = {"sidebar.sequences", "sidebar.shortcuts",
                                              "inspector.step", "inspector.tools", "inspector.clock"};
    const std::vector<std::string> allCenter = {"center.header", "center.grid", "center.pitch", "center.transport"};
    const std::vector<std::string> allIds = {"sidebar.sequences", "sidebar.shortcuts",
                                             "inspector.step", "inspector.tools", "inspector.clock",
                                             "center.header", "center.grid", "center.pitch", "center.transport"};
    (void)sideDefaultsLeft;
    (void)sideDefaultsRight;

    auto parseList = [](const std::string& text) {
        std::vector<std::string> out;
        std::istringstream stream(text);
        std::string item;
        while (std::getline(stream, item, ',')) {
            // Trim whitespace.
            size_t a = 0;
            while (a < item.size() && std::isspace(static_cast<unsigned char>(item[a]))) ++a;
            size_t b = item.size();
            while (b > a && std::isspace(static_cast<unsigned char>(item[b - 1]))) --b;
            const std::string trimmed = item.substr(a, b - a);
            if (!trimmed.empty()) out.push_back(trimmed);
        }
        return out;
    };
    auto validOrder = [](const std::vector<std::string>& list, const std::vector<std::string>& universe) {
        if (list.empty() || list.size() != universe.size()) return false;
        std::vector<std::string> sorted = list;
        std::sort(sorted.begin(), sorted.end());
        std::vector<std::string> expected = universe;
        std::sort(expected.begin(), expected.end());
        return sorted == expected && std::adjacent_find(sorted.begin(), sorted.end()) == sorted.end();
    };

    std::vector<std::string> loadedLeft = sideDefaultsLeft;
    std::vector<std::string> loadedRight = sideDefaultsRight;
    std::vector<std::string> loadedCenter = centerDefaults;
    std::string minimizedText;
    std::string hiddenText;
    std::string toolbarsText;
    float loadedLeftWidth = leftPaneWidth_;
    float loadedRightWidth = rightPaneWidth_;

    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = line.substr(0, eq);
        const std::string value = line.substr(eq + 1);
        if (key == "left" || key == "right") {
            const std::vector<std::string> list = parseList(value);
            bool validSide = !list.empty();
            for (const auto& id : list) {
                if (std::find(allSide.begin(), allSide.end(), id) == allSide.end()) {
                    validSide = false;
                    break;
                }
            }
            if (validSide) {
                if (key == "left") loadedLeft = list;
                else loadedRight = list;
            }
        } else if (key == "center") {
            const std::vector<std::string> list = parseList(value);
            if (validOrder(list, allCenter)) loadedCenter = list;
        } else if (key == "minimized") {
            minimizedText = value;
        } else if (key == "hidden") {
            hiddenText = value;
        } else if (key == "toolbars") {
            toolbarsText = value;
        } else if (key == "left_width") {
            try {
                const float v = std::stof(value);
                if (v >= 0.0f) loadedLeftWidth = v;
            } catch (...) {
            }
        } else if (key == "right_width") {
            try {
                const float v = std::stof(value);
                if (v >= 0.0f) loadedRightWidth = v;
            } catch (...) {
            }
        }
    }

    std::vector<std::string> combined = loadedLeft;
    combined.insert(combined.end(), loadedRight.begin(), loadedRight.end());
    if (validOrder(combined, allSide) && !loadedLeft.empty() && !loadedRight.empty()) {
        // Both columns must be valid, non-empty partitions of the side containers.
        bool partitionOk = true;
        for (const auto& id : loadedLeft) {
            if (std::find(loadedRight.begin(), loadedRight.end(), id) != loadedRight.end()) partitionOk = false;
        }
        if (partitionOk) {
            leftPanels_ = loadedLeft;
            rightPanels_ = loadedRight;
        }
    }
    centerPanels_ = loadedCenter;
    leftPaneWidth_ = loadedLeftWidth;
    rightPaneWidth_ = loadedRightWidth;

    minimizedPanels_.clear();
    for (const std::string& id : parseList(minimizedText)) {
        if (std::find(allIds.begin(), allIds.end(), id) != allIds.end()) minimizedPanels_[id] = true;
    }
    hiddenPanels_.clear();
    for (const std::string& id : parseList(hiddenText)) {
        if (std::find(allIds.begin(), allIds.end(), id) != allIds.end()) hiddenPanels_[id] = true;
    }
    const std::vector<std::string> toolbarUniverse = {"file", "edit", "device", "info"};
    const std::vector<std::string> loadedToolbars = parseList(toolbarsText);
    if (validOrder(loadedToolbars, toolbarUniverse)) toolbarOrder_ = loadedToolbars;
}

void App::saveLayoutConfig() {
    std::ofstream out(layoutConfigPath(), std::ios::binary | std::ios::trunc);
    if (!out) return;
    auto joinList = [](const std::vector<std::string>& list) {
        std::string out;
        for (size_t i = 0; i < list.size(); ++i) {
            if (i > 0) out += ',';
            out += list[i];
        }
        return out;
    };
    out << "# Brutality workspace layout\n";
    out << "left=" << joinList(leftPanels_) << "\n";
    out << "right=" << joinList(rightPanels_) << "\n";
    out << "center=" << joinList(centerPanels_) << "\n";
    std::vector<std::string> minimized;
    for (const auto& [id, state] : minimizedPanels_) {
        if (state) minimized.push_back(id);
    }
    out << "minimized=" << joinList(minimized) << "\n";
    std::vector<std::string> hidden;
    for (const auto& [id, state] : hiddenPanels_) {
        if (state) hidden.push_back(id);
    }
    out << "hidden=" << joinList(hidden) << "\n";
    out << "toolbars=" << joinList(toolbarOrder_) << "\n";
    out << "left_width=" << leftPaneWidth_ << "\n";
    out << "right_width=" << rightPaneWidth_ << "\n";
    out.flush();
}

// ---------------------------------------------------------------------------
// Playback (preview audio or live MIDI to the connected synth)
// ---------------------------------------------------------------------------

bool App::synthOutputReady() const {
    return connected_ && !isDemoConnected() && canEdit();
}

bool App::canPlay() const {
    const Sequence& seq = project_[static_cast<size_t>(selectedSlot_)];
    if (seq.length <= 0) return false;
    if (playbackOutput_ == PlaybackOutput::Synth) return synthOutputReady();
    return true;
}

bool App::canAuditionSelected() const {
    const Sequence& seq = project_[static_cast<size_t>(selectedSlot_)];
    if (selectedStep_ < 0 || selectedStep_ >= seq.length || !seq.isNoteAt(selectedStep_)) return false;
    return playbackOutput_ == PlaybackOutput::Synth ? synthOutputReady() : preview_.available();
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

void App::setPlaybackOutput(PlaybackOutput output) {
    if (output == playbackOutput_) return;
    if (output == PlaybackOutput::Synth && !synthOutputReady()) {
        if (isDemoConnected()) {
            toast("The virtual demo device has no synth audio. Connect a MicroBrute to play directly via USB/MIDI.",
                  LogLevel::Info, 3600);
        } else if (connected_) {
            toast("Please wait for the current MIDI operation to finish.", LogLevel::Info, 2400);
        } else {
            toast("Connect a MicroBrute to play sequences on its synth via USB/MIDI.", LogLevel::Info, 3200);
        }
        return;
    }
    if (playState_ != PlayState::Stopped) stopPlayback();
    playbackOutput_ = output;
    statusIsError_ = false;
    statusMessage_ = output == PlaybackOutput::Synth ? "Playback output: MicroBrute synth via USB/MIDI"
                                                     : "Playback output: built-in preview audio";
}

void App::startSynthNote(uint8_t note, double durationMs) {
    if (note < kMinNote || note > kMaxNote) return;
    releaseSynthNote();
    engine_.sendMidiMessage({0x90, note, 100});
    synthNoteActive_ = true;
    synthActiveNote_ = note;
    const uint64_t holdMs = static_cast<uint64_t>(std::max(1.0, durationMs) + 0.5);
    synthNoteOffAtMs_ = nowMs() + holdMs;
}

void App::releaseSynthNote() {
    if (!synthNoteActive_) return;
    const uint8_t note = synthActiveNote_;
    synthNoteActive_ = false;
    if (connected_) engine_.sendMidiMessage({0x80, note, 0});
}

void App::serviceSynthNote() {
    if (synthNoteActive_ && nowMs() >= synthNoteOffAtMs_) releaseSynthNote();
}

void App::triggerPlaybackStep() {
    if (playSlot_ < 0 || playSlot_ >= kNumSequences) return;
    const Sequence& seq = project_[static_cast<size_t>(playSlot_)];
    if (playStep_ < 0 || playStep_ >= seq.length) return;
    if (!seq.isNoteAt(playStep_)) return;
    const double gateFactor = settings_.gateLength == 1 ? 0.35 : (settings_.gateLength == 3 ? 0.9 : 0.6);
    const double gateMs = std::clamp(stepDurationMs() * gateFactor, 35.0, 1400.0);
    if (playbackOutput_ == PlaybackOutput::Synth) {
        startSynthNote(seq.at(playStep_), gateMs);
    } else {
        preview_.noteOn(seq.at(playStep_), static_cast<float>(gateMs));
    }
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
    const Sequence& seq = project_[static_cast<size_t>(selectedSlot_)];
    if (seq.empty()) {
        toast("Add a step to this sequence before playing.", LogLevel::Info, 2400);
        return;
    }
    if (playbackOutput_ == PlaybackOutput::Synth) {
        if (!connected_) {
            toast("Connect a MicroBrute to play sequences on its synth via USB/MIDI.", LogLevel::Error, 3200);
            return;
        }
        if (isDemoConnected()) {
            toast("The virtual demo device has no synth audio. Connect a MicroBrute to play directly via USB/MIDI.",
                  LogLevel::Error, 3600);
            return;
        }
        if (!canEdit()) {
            toast("Please wait for the current MIDI operation to finish.", LogLevel::Info, 2400);
            return;
        }
    }
    playSlot_ = selectedSlot_;
    const int length = seq.length;
    playStep_ = selectedStep_ >= 0 && selectedStep_ < length ? selectedStep_ : 0;
    playState_ = PlayState::Playing;
    playPhase_ = 0.0;
    playLastTickMs_ = nowMs();
    statusIsError_ = false;
    statusMessage_ = playbackOutput_ == PlaybackOutput::Synth ? "Playing on the MicroBrute synth (USB/MIDI)"
                                                             : "Playing preview";
    triggerPlaybackStep();
}

void App::pausePlayback() {
    if (playState_ != PlayState::Playing) return;
    playState_ = PlayState::Paused;
    releaseSynthNote();
    preview_.silence();
    statusIsError_ = false;
    statusMessage_ = playbackOutput_ == PlaybackOutput::Synth ? "Synth playback paused" : "Preview paused";
}

void App::resumePlayback() {
    if (playState_ != PlayState::Paused) return;
    playState_ = PlayState::Playing;
    playPhase_ = 0.0;
    playLastTickMs_ = nowMs();
    statusIsError_ = false;
    statusMessage_ = playbackOutput_ == PlaybackOutput::Synth ? "Playing on the MicroBrute synth (USB/MIDI)"
                                                             : "Playing preview";
    triggerPlaybackStep();
}

void App::stopPlayback() {
    releaseSynthNote();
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
    if (playbackOutput_ == PlaybackOutput::Synth) {
        if (!connected_) {
            toast("Connect a MicroBrute to play notes on its synth via USB/MIDI.", LogLevel::Error, 3200);
            return;
        }
        if (isDemoConnected()) {
            toast("The virtual demo device has no synth audio. Connect a MicroBrute to play directly via USB/MIDI.",
                  LogLevel::Error, 3600);
            return;
        }
        if (!canEdit()) {
            toast("Please wait for the current MIDI operation to finish.", LogLevel::Info, 2400);
            return;
        }
        const double durationMs = std::clamp(stepDurationMs() * 1.3, 130.0, 520.0);
        startSynthNote(seq.at(selectedStep_), durationMs);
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
    if (playbackOutput_ == PlaybackOutput::Synth && !synthOutputReady()) {
        stopPlayback();
        statusIsError_ = false;
        statusMessage_ = "Synth playback stopped";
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
                releaseSynthNote();
                playState_ = PlayState::Stopped;
                playSlot_ = -1;
                playStep_ = 0;
                playPhase_ = 0.0;
                preview_.silence();
                statusMessage_ = playbackOutput_ == PlaybackOutput::Synth ? "Synth playback finished" : "Preview finished";
                return;
            }
        }
    }
    if (playPhase_ >= duration) playPhase_ = 0.0;
    if (advanced) triggerPlaybackStep();
}

}  // namespace mb
