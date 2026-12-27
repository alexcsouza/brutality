# Project Files Specification

## Purpose

Define the file-open, save, built-in file browser, drag-and-drop, and startup file
loading workflows for `.mbseq` projects.

## Requirements

### Requirement: Built-in file browser dialog
The system SHALL provide a modal file browser for both open and save-as modes. It SHALL
start in the current file's parent directory when a file is loaded, otherwise the user's
home directory. It SHALL display a path bar with Up, Home, and Refresh buttons and a list
of directories and `.mbseq` files (case-insensitive extension match), skipping hidden
entries, sorting directories before files and then by case-insensitive name. File rows
SHALL show size and modification time. Double-clicking a directory SHALL navigate into
it; double-clicking a file SHALL open it. Single click selects an entry; in save mode
clicking an existing file copies its name into the filename field. The dialog SHALL
support Enter/Open or Save actions and Cancel/Escape/Close dismissal.

#### Scenario: Only mbseq files and folders are listed
- **WHEN** the dialog displays a directory containing folders, `.mbseq` files, `.txt` files, and hidden files
- **THEN** only folders and `.mbseq` files are shown, with folders sorted first

#### Scenario: Double-click a folder navigates into it
- **WHEN** the user double-clicks a directory row
- **THEN** the dialog enters that directory and refreshes the listing

#### Scenario: Opening a file from the dialog
- **WHEN** the user selects a `.mbseq` file and presses Open or double-clicks it
- **THEN** the file is loaded and the dialog closes on success

### Requirement: Save-as filename validation and no-overwrite
In save-as mode the dialog SHALL default the filename to `brutality-project.mbseq`, or
to the current filename when a file is already open. On save it SHALL trim the entered
name, reject empty names, names containing `/` or `\`, and `.`/`..`, append `.mbseq`
when the name contains no dot, and reject targets that already exist with an error message
rather than overwriting. Save failures SHALL be shown in the dialog feedback line and
keep the dialog open.

#### Scenario: Missing extension is appended
- **WHEN** the user enters `live-set` and saves
- **THEN** the target filename becomes `live-set.mbseq`

#### Scenario: Existing file is protected
- **WHEN** the user enters the name of an existing file and saves
- **THEN** saving is refused with an error and the existing file is untouched

#### Scenario: Invalid filename is rejected
- **WHEN** the user enters an empty name or a name containing a slash
- **THEN** an error is shown and the dialog remains open

### Requirement: Open file workflow
The system SHALL open a `.mbseq` file when requested with no unsaved changes, or after
confirmation when the document is dirty. On successful parse it SHALL replace the project,
clear undo/redo history and unsent-to-device flags, set document dirty false, store the
absolute canonical path as the current file, reset selection to sequence 1 step 0, stop
playback, update status text, and show an opened toast. On parse or read failure it SHALL
leave the editor unchanged, show an error status and toast including line information
when available, and return false.

#### Scenario: Successful load replaces the project
- **WHEN** a valid file is opened
- **THEN** the project matches the file, history is cleared, the path is stored, and status shows the opened filename

#### Scenario: Invalid file leaves editor intact
- **WHEN** a malformed file is opened
- **THEN** the load fails, the current project is unchanged, and an error toast includes the parser message

### Requirement: Save and Save As workflows
The system SHALL save directly to the current file on Save, opening the Save As dialog
when no current file is set. Save As SHALL open the save-mode file dialog. A successful
save SHALL write the project through the `.mbseq` serializer, update the current file to
the absolute canonical path, clear the dirty flag, update status to `Saved <path>`, and
show a saved toast. Save failures SHALL set an error status and toast, keep the dirty
state, and return failure.

#### Scenario: First save opens Save As
- **WHEN** the user presses Save on an untitled project
- **THEN** the save-mode file dialog opens

#### Scenario: Subsequent save uses current path
- **WHEN** the user presses Save on a project with an existing current file
- **THEN** the project is written to that path without opening the dialog

### Requirement: Drag-and-drop file open
The system SHALL accept SDL dropped-file events, queue dropped paths, and process them
when the app is not busy and no modal is open. If the document is dirty, it SHALL ask for
confirmation naming the dropped file; otherwise it SHALL load the file immediately. If
busy when a drop arrives, processing SHALL wait until the current operation completes.

#### Scenario: Dropping a file on a clean document
- **WHEN** a valid `.mbseq` file is dropped while no modal is open and no operation is pending
- **THEN** the file is loaded and its contents replace the project

#### Scenario: Dropping over unsaved edits prompts
- **WHEN** a file is dropped while the document has unsaved changes
- **THEN** a confirmation dialog names the dropped file before replacing the project
