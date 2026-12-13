#pragma once

#include <QHash>
#include <QList>
#include <QMutex>
#include <QString>

#include <array>
#include <deque>

namespace Stats {
    class ConnectionMetadata;

    // The integer values are persisted in settings: append only.
    enum class UsageGroup { App = 0, Host = 1, Profile = 2, Source = 3 };
    constexpr int kUsageGroupCount = 4;

    // What one connection's bytes are counted under, one key per group.
    using UsageKeys = std::array<QString, kUsageGroupCount>;

    // App: the .app bundle or executable name; Host: the site (example.co.uk for a.b.example.co.uk) or the IP;
    // Profile: the outbound's profile name; Source: "Local" or the LAN client's address.
    UsageKeys UsageKeysFor(const ConnectionMetadata &c);
    // "a.b.example.co.uk" -> "example.co.uk"; an IP stays as it is.
    QString UsageSite(const QString &host);

    struct UsageEntry {
        QString name;
        qint64 up = 0;   // bytes within the window
        qint64 down = 0;
        int live = 0;    // open connections now
    };

    struct UsageSnapshot {
        QList<UsageEntry> entries; // largest first, at most the asked limit
        UsageEntry rest;           // everything past the limit folded together; name empty when nothing was folded
        qint64 totalUp = 0;
        qint64 totalDown = 0;
        // The span the bytes cover: the window, or less while the run is younger than it. Speeds divide by this.
        qint64 spanMs = 0;
        int groups = 0;            // distinct names with traffic in the window
    };

    // Bytes per app, site, profile and source over a sliding window, fed by the connection poll whether or not the
    // Connections tab is open. One-second buckets, kept only for seconds that carried traffic.
    class UsageTracker {
    public:
        static constexpr int kMaxWindowSecs = 3600;

        void Add(qint64 nowMs, const UsageKeys &keys, qint64 up, qint64 down);
        // The open connections of the latest poll, counted per key.
        void SetLive(const QList<UsageKeys> &live);
        // windowSecs 0 means since the run began.
        UsageSnapshot Top(UsageGroup group, int windowSecs, qint64 nowMs, int limit) const;
        // A new run starts from nothing.
        void Reset(qint64 nowMs);

    private:
        struct Cell {
            qint64 up = 0;
            qint64 down = 0;
        };
        using Table = QHash<QString, Cell>;
        struct Bucket {
            qint64 sec = 0;
            std::array<Table, kUsageGroupCount> groups;
        };

        mutable QMutex mu_;
        std::deque<Bucket> buckets_; // oldest first
        std::array<Table, kUsageGroupCount> session_;
        std::array<QHash<QString, int>, kUsageGroupCount> live_;
        qint64 startedAtMs_ = 0;
    };

    extern UsageTracker *usage_tracker;
} // namespace Stats
