#pragma once

#include <QList>
#include <QString>

#include "include/global/ProxyEndpoints.hpp"

// Points developer tools' own proxy settings at a Throne endpoint, and puts back what was there. Every call can
// block on a child process: run it off the GUI thread.
namespace DevToolProxy {
    enum class Tool { Git, Npm, Pip, Docker };

    QList<Tool> AllTools();
    QString ToolName(Tool tool);
    // What the setting covers, shown beside the tool.
    QString ToolNote(Tool tool);

    struct Status {
        bool available = false; // the tool (or, for Docker, its config) was found
        QString proxy;          // the HTTP proxy the tool uses now; empty when none
        bool backedUp = false;  // Apply saved earlier values that Undo can restore
    };

    Status Probe(Tool tool);

    // The URL Apply writes for endpoint: Docker reaches the host as host.docker.internal.
    QString ProxyFor(Tool tool, const ProxyEndpoints::Endpoint &endpoint);

    // Saves the current values first (once: a second Apply keeps the first backup), then writes the endpoint.
    bool Apply(Tool tool, const ProxyEndpoints::Endpoint &endpoint, QString *error);

    // Restores the saved values, unsetting keys that were not set; false with error when there is nothing to restore.
    bool Undo(Tool tool, QString *error);

    // user:pass in a proxy URL shown as ***.
    QString MaskCredentials(const QString &url);
} // namespace DevToolProxy
