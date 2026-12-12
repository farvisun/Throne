#pragma once

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QTimer>

namespace Engine {
    class EngineHost;
    class TestRunner;

    // The failover watchdog. While connected and enabled, it tests the live outbounds of profiles that have backups: the
    // started profile through "proxy", listener and routing-rule targets through their own tags. After failover_fail_count
    // failures in a row (a local outage does not count) the first backup that passes its own test takes over: the started
    // profile is switched, a listener or rule target is rebuilt from the backup. Each replaced profile is tested on its own
    // and put back once it stayed healthy for failover_recover_s.
    class FailoverController : public QObject {
        Q_OBJECT

    public:
        FailoverController(EngineHost *host, TestRunner *tests, QObject *parent = nullptr);

        // Main thread. original -> the backup standing in for it, the started profile included.
        [[nodiscard]] QHash<int, int> replacements() const;

        // Main thread. Drops every replacement without a restart (the watchdog was turned off, or the run stopped).
        void reset();

    signals:
        void replacementsChanged();

    private:
        struct Watched {
            int original = -1; // the profile whose backups apply
            int current = -1;  // what runs in its place now (original when not replaced)
            QString tag;       // its live outbound tag
            bool primary = false;
        };

        void tick();
        void evaluate(const QList<Watched> &watched, const QHash<QString, int> &verdicts);
        void decide(const QList<Watched> &failing, const QList<int> &originalsToProbe, const QHash<int, int> &latencies);
        void apply(int primarySwitchTo, bool auxChanged);
        [[nodiscard]] QList<Watched> watchedNow() const;
        void onStartDispatching(quint64 serial, int profileId);
        static QString nameOf(int profileId);

        EngineHost *m_host;
        TestRunner *m_tests;
        QTimer m_timer;
        qint64 m_lastRunMs = 0;
        bool m_busy = false;
        // Consecutive failures, by original.
        QHash<int, int> m_failures;
        // Since when a replaced original has passed every probe, by original.
        QHash<int, qint64> m_healthySinceMs;
        // Listener and rule targets: original -> backup, mirrored in Configs::SetFailoverSubstitutes.
        QHash<int, int> m_aux;
        // The started profile: the one it replaced, and the backup now running.
        int m_primaryOriginal = -1;
        int m_primaryBackup = -1;
        quint64 m_ownStartSerial = 0;
    };
} // namespace Engine
