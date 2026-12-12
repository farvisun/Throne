#pragma once

class QWidget;

namespace UiSnapshot {
    // Development aid, off unless THRONE_UI_SNAPSHOT_DIR is set: saves the main window and its main dialogs as PNG files into
    // that directory with QWidget::grab() (no screen capture permission needed), then quits. THRONE_UI_SNAPSHOT_SCHEME picks
    // "light" or "dark"; THRONE_UI_SNAPSHOT_SIZE is "WIDTHxHEIGHT" for the main window.
    bool Enabled();

    // Before the main window exists: applies the requested colour scheme.
    void Prepare();

    // After the main window is shown: schedules the captures and the exit.
    void Schedule(QWidget *mainWindow);
} // namespace UiSnapshot
