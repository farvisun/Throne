#pragma once

#include <QHash>
#include <QString>

// The core writes one "route: connection …" line per routed connection (core/internal/routelog). With compact
// connection logs the view keeps only that line, reworded, and drops the lines sing-box spreads the same
// connection over.
namespace Stats::ConnectionLog {
    struct Names {
        QHash<QString, QString> outbounds; // outbound tag -> profile name
        QHash<QString, QString> inbounds;  // listener inbound tag -> listener name
    };

    // An info line the route line already covers: inbound from/to, the process lookup, the outbound dial.
    bool IsCovered(const QString &line);

    // Rewrites a route line in place to "<app or source> [listener] → <destination> via <profile>"; false for any other line.
    bool Rewrite(QString &line, const Names &names);
} // namespace Stats::ConnectionLog
