#include "include/engine/failover/FailoverController.h"

#include <QPointer>

#include "include/api/RPC.h"
#include "include/database/DatabaseManager.h"
#include "include/database/FailoverRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/engine/EngineHost.h"
#include "include/engine/EngineTr.h"
#include "include/engine/connection/ConnectionManager.h"
#include "include/engine/tests/TestRunner.h"
#include "include/engine/vpn/VpnAuthController.h"
#include "include/global/Notice.hpp"
#include "include/global/RunningProfiles.hpp"
#include "include/global/Utils.hpp"

namespace Engine {
    namespace {
        enum Verdict { Healthy, Failed, Unknown };

        constexpr int kTickMs = 5000;

        QString tr(const char *text) {
            // The context lupdate gives tr() calls in this namespace.
            return QCoreApplication::translate("Engine::FailoverController", text);
        }

        // Plain profiles only: an auto selector already switches members itself, and a chain holding one cannot be swapped.
        bool watchable(const std::shared_ptr<Configs::Profile> &profile) {
            return profile != nullptr && profile->outbound != nullptr && profile->type != QLatin1String("autoselector") &&
                   !profile->outbound->IsExtraCore();
        }
    } // namespace

    FailoverController::FailoverController(EngineHost *host, TestRunner *tests, QObject *parent)
        : QObject(parent), m_host(host), m_tests(tests) {
        m_timer.setInterval(kTickMs);
        connect(&m_timer, &QTimer::timeout, this, &FailoverController::tick);
        m_timer.start();
        connect(host->connection(), &ConnectionManager::startDispatching, this, &FailoverController::onStartDispatching,
                Qt::DirectConnection);
    }

    QHash<int, int> FailoverController::replacements() const {
        auto all = m_aux;
        if (m_primaryOriginal >= 0) all.insert(m_primaryOriginal, m_primaryBackup);
        return all;
    }

    void FailoverController::reset() {
        const bool had = !m_aux.isEmpty() || m_primaryOriginal >= 0;
        m_aux.clear();
        Configs::SetFailoverSubstitutes({});
        m_primaryOriginal = m_primaryBackup = -1;
        m_failures.clear();
        m_healthySinceMs.clear();
        if (had) emit replacementsChanged();
    }

    QString FailoverController::nameOf(int profileId) {
        const auto profile = Configs::dataManager->profilesRepo->GetProfile(profileId);
        return profile != nullptr && profile->outbound != nullptr ? profile->outbound->DisplayTypeAndName() : QString::number(profileId);
    }

    void FailoverController::onStartDispatching(quint64 serial, int profileId) {
        // A start the watchdog did not make, of another profile than the backup it put in: the user took over.
        if (serial == m_ownStartSerial || m_primaryOriginal < 0 || profileId == m_primaryBackup) return;
        m_primaryOriginal = m_primaryBackup = -1;
        m_healthySinceMs.clear();
        m_failures.clear();
        emit replacementsChanged();
    }

    QList<FailoverController::Watched> FailoverController::watchedNow() const {
        QList<Watched> watched;
        const auto &repo = Configs::dataManager->failoverRepo;
        if (const auto running = m_host->connection()->runningSnapshot(); watchable(running)) {
            const int original = m_primaryOriginal >= 0 && running->id == m_primaryBackup ? m_primaryOriginal : running->id;
            if (!repo->Backups(original).isEmpty()) watched << Watched{original, running->id, QStringLiteral("proxy"), true};
        }
        const auto liveTags = Configs::RunningLiveTags();
        for (auto it = liveTags.cbegin(); it != liveTags.cend(); ++it) {
            if (repo->Backups(it.key()).isEmpty()) continue;
            const int current = m_aux.value(it.key(), it.key());
            if (!watchable(Configs::dataManager->profilesRepo->GetProfile(current))) continue;
            watched << Watched{it.key(), current, it.value(), false};
        }
        return watched;
    }

    void FailoverController::tick() {
        const auto &settings = Configs::dataManager->settingsRepo;
        if (!settings->failover_enabled) {
            if (!m_aux.isEmpty() || m_primaryOriginal >= 0) reset();
            return;
        }
        if (m_busy) return;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - m_lastRunMs < qint64(settings->failover_interval_s) * 1000) return;
        // Stopped: what was replaced starts fresh next time.
        if (m_host->connectionState() == ConnectionState::Idle) {
            if (!m_aux.isEmpty() || m_primaryOriginal >= 0 || !m_failures.isEmpty()) reset();
            return;
        }
        // A start or stop under way, a sign-in being retried, or a user test (whose results a probe here would steal).
        if (m_host->connectionState() != ConnectionState::Running || m_host->connection()->restartPending() || m_tests->isRunning()) return;
        if (const auto *vpn = m_host->vpnAuth(); vpn != nullptr && (vpn->authFailed() || !vpn->pendingChallenges().isEmpty())) return;

        const auto watched = watchedNow();
        if (watched.isEmpty() && m_aux.isEmpty() && m_primaryOriginal < 0) return;
        m_lastRunMs = now;
        m_busy = true;

        QStringList tags;
        for (const auto &w : watched) tags << w.tag;
        const auto url = settings->test_latency_url.toStdString();
        const int timeoutMs = settings->url_test_timeout_ms;
        QPointer<FailoverController> self(this);
        runOnNewThread([self, watched, tags, url, timeoutMs] {
            QHash<QString, int> verdicts;
            if (!tags.isEmpty()) {
                libcore::TestReq req;
                req.test_current = true;
                for (const auto &tag : tags) req.outbound_tags.push_back(tag.toStdString());
                req.url = url;
                req.test_timeout_ms = timeoutMs;
                bool ok = false;
                const auto res = API::defaultClient->Test(&ok, req);
                // Test also queues each result for QueryURLTest; drain them so a later test's poller never sees these tags.
                bool drained = false;
                API::defaultClient->QueryURLTest(&drained);
                if (ok) {
                    for (const auto &result : res.results) {
                        const auto tag = QString::fromStdString(result.outbound_tag.value());
                        const bool failed = !result.error.value().empty() || result.latency_ms.value() <= 0;
                        verdicts.insert(tag, !failed ? Healthy : result.inconclusive.value() ? Unknown : Failed);
                    }
                }
            }
            runOnUiThread([self, watched, verdicts] {
                if (self != nullptr) self->evaluate(watched, verdicts);
            });
        });
    }

    void FailoverController::evaluate(const QList<Watched> &watched, const QHash<QString, int> &verdicts) {
        const int limit = Configs::dataManager->settingsRepo->failover_fail_count;
        QList<Watched> failing;
        QList<int> probe;
        for (const auto &w : watched) {
            const int verdict = verdicts.value(w.tag, Unknown);
            if (verdict == Healthy) m_failures.remove(w.original);
            if (verdict != Failed) continue;
            const int count = m_failures.value(w.original) + 1;
            m_failures.insert(w.original, count);
            MW_show_log(tr("[Failover] %1 failed its check (%2/%3).").arg(nameOf(w.current)).arg(count).arg(limit));
            if (count < limit) continue;
            failing << w;
            // Every backup after the one that just failed, in order.
            const auto backups = Configs::dataManager->failoverRepo->Backups(w.original);
            const qsizetype from = w.current == w.original ? 0 : backups.indexOf(w.current) + 1;
            for (qsizetype i = from; i < backups.size(); ++i) {
                if (!probe.contains(backups[i])) probe << backups[i];
            }
        }
        // The replaced originals, for failback.
        QList<int> originals = m_aux.keys();
        if (m_primaryOriginal >= 0) originals << m_primaryOriginal;
        for (const int id : originals) {
            if (!probe.contains(id)) probe << id;
        }
        if (probe.isEmpty()) {
            m_busy = false;
            return;
        }

        // Each on its own, off the live config: a backup or a replaced original is not live, so this opens no second session.
        auto latencies = std::make_shared<QHash<int, int>>();
        // Set once runUrlTests returns: a refused session calls onFinished before that, and must decide nothing.
        auto started = std::make_shared<bool>(false);
        QPointer<FailoverController> self(this);
        *started = m_tests->runUrlTests(
            probe,
            [self, failing, originals, latencies, started] {
                // Queued on the controller's thread, so it runs after the assignment above even for a refusal.
                if (self == nullptr) return;
                QMetaObject::invokeMethod(self.data(), [self, failing, originals, latencies, started] {
                    if (self == nullptr) return;
                    if (*started) self->decide(failing, originals, *latencies);
                    else self->m_busy = false;
                }, Qt::QueuedConnection);
            },
            false, [latencies](const std::shared_ptr<Configs::Profile> &profile) { latencies->insert(profile->id, profile->latency); });
    }

    void FailoverController::decide(const QList<Watched> &failing, const QList<int> &originals, const QHash<int, int> &latencies) {
        m_busy = false;
        const auto works = [&latencies](int id) {
            const int latency = latencies.value(id, -1);
            return latency > 0 || latency == Configs::kLatencyConnectOnly;
        };
        int primarySwitchTo = -1;
        bool auxChanged = false;

        for (const auto &w : failing) {
            const auto backups = Configs::dataManager->failoverRepo->Backups(w.original);
            const qsizetype from = w.current == w.original ? 0 : backups.indexOf(w.current) + 1;
            int chosen = -1;
            for (qsizetype i = from; i < backups.size() && chosen < 0; ++i) {
                if (works(backups[i])) chosen = backups[i];
            }
            if (chosen < 0) {
                MW_show_log(tr("[Failover] %1 is down and no backup of %2 works; keeping it.").arg(nameOf(w.current), nameOf(w.original)));
                continue;
            }
            m_failures.remove(w.original);
            m_healthySinceMs.remove(w.original);
            const auto text = tr("%1 is down, using %2.").arg(nameOf(w.current), nameOf(chosen));
            MW_show_log(tr("[Failover] %1").arg(text));
            PostNotice({NoticeLevel::Warning, tr("Failover"), text});
            if (w.primary) {
                m_primaryOriginal = w.original;
                m_primaryBackup = chosen;
                primarySwitchTo = chosen;
            } else {
                m_aux.insert(w.original, chosen);
                auxChanged = true;
            }
        }

        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const qint64 recoverMs = qint64(Configs::dataManager->settingsRepo->failover_recover_s) * 1000;
        for (const int original : originals) {
            if (!works(original)) {
                m_healthySinceMs.remove(original);
                continue;
            }
            const qint64 since = m_healthySinceMs.value(original, now);
            m_healthySinceMs.insert(original, since);
            if (now - since < recoverMs) continue;
            m_healthySinceMs.remove(original);
            const auto text = tr("%1 works again; switching back to it.").arg(nameOf(original));
            MW_show_log(tr("[Failover] %1").arg(text));
            PostNotice({NoticeLevel::Info, tr("Failover"), text});
            if (original == m_primaryOriginal && primarySwitchTo < 0) {
                primarySwitchTo = original;
                m_primaryOriginal = m_primaryBackup = -1;
            } else if (m_aux.remove(original) > 0) {
                auxChanged = true;
            }
        }
        apply(primarySwitchTo, auxChanged);
    }

    void FailoverController::apply(int primarySwitchTo, bool auxChanged) {
        if (primarySwitchTo < 0 && !auxChanged) return;
        Configs::SetFailoverSubstitutes(m_aux);
        emit replacementsChanged();
        if (m_host->connectionState() == ConnectionState::Idle) return;
        if (primarySwitchTo >= 0) {
            // A switch rebuilds everything, the listener and rule replacements included.
            m_ownStartSerial = m_host->nextStartSerial();
            m_host->start(StartRequest{primarySwitchTo, false, m_ownStartSerial});
            return;
        }
        m_host->noteRestartNeeded(RestartReason::Settings);
        if (m_host->connectionState() == ConnectionState::Running) m_host->connection()->applyPendingRestart();
    }
} // namespace Engine
