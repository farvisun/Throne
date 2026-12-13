#include "include/stats/connections/UsageTracker.hpp"

#include <QHostAddress>
#include <QMutexLocker>
#include <QObject>

#include <algorithm>

#include "include/stats/connections/connectionLister.hpp"

namespace Stats {
    UsageTracker *usage_tracker = new UsageTracker();

    namespace {
        // Second-level labels that sit under a country code, so example.co.uk keeps three labels.
        bool isSecondLevelOfCountry(QStringView label) {
            static const QStringList common{QStringLiteral("co"),  QStringLiteral("com"), QStringLiteral("net"), QStringLiteral("org"),
                                            QStringLiteral("gov"), QStringLiteral("edu"), QStringLiteral("ac"),  QStringLiteral("or"),
                                            QStringLiteral("ne"),  QStringLiteral("go"),  QStringLiteral("id")};
            return std::any_of(common.cbegin(), common.cend(), [label](const QString &s) { return label == s; });
        }

        QString appName(const ConnectionMetadata &c) {
            // Helpers live inside the app bundle: /Applications/Google Chrome.app/Contents/Frameworks/…
            const auto bundle = c.processPath.indexOf(QLatin1String(".app/"));
            if (bundle > 0) {
                const auto slash = c.processPath.lastIndexOf(QLatin1Char('/'), bundle);
                return c.processPath.mid(slash + 1, bundle - slash - 1);
            }
            return c.process.isEmpty() ? QObject::tr("System") : c.process;
        }
    } // namespace

    QString UsageSite(const QString &host) {
        if (host.isEmpty()) return host;
        if (!QHostAddress(host).isNull()) return host;
        const auto labels = host.split(QLatin1Char('.'), Qt::SkipEmptyParts);
        if (labels.size() <= 2) return host;
        int keep = 2;
        if (labels.last().size() == 2 && isSecondLevelOfCountry(labels.at(labels.size() - 2))) keep = 3;
        return labels.mid(labels.size() - keep).join(QLatin1Char('.'));
    }

    UsageKeys UsageKeysFor(const ConnectionMetadata &c) {
        const QString host = c.domain.isEmpty() ? EndpointHost(c.dest) : c.domain;
        return {appName(c), UsageSite(host), c.outboundName.isEmpty() ? c.outbound : c.outboundName, c.sourceDisplay};
    }

    void UsageTracker::Add(qint64 nowMs, const UsageKeys &keys, qint64 up, qint64 down) {
        if (up <= 0 && down <= 0) return;
        const qint64 sec = nowMs / 1000;
        QMutexLocker lk(&mu_);
        if (buckets_.empty() || buckets_.back().sec != sec) {
            buckets_.push_back(Bucket{sec, {}});
            while (!buckets_.empty() && buckets_.front().sec <= sec - kMaxWindowSecs) buckets_.pop_front();
        }
        auto &bucket = buckets_.back();
        for (int g = 0; g < kUsageGroupCount; ++g) {
            auto &cell = bucket.groups[g][keys[g]];
            cell.up += up;
            cell.down += down;
            auto &total = session_[g][keys[g]];
            total.up += up;
            total.down += down;
        }
    }

    void UsageTracker::SetLive(const QList<UsageKeys> &live) {
        std::array<QHash<QString, int>, kUsageGroupCount> counts;
        for (const auto &keys : live) {
            for (int g = 0; g < kUsageGroupCount; ++g) ++counts[g][keys[g]];
        }
        QMutexLocker lk(&mu_);
        live_ = std::move(counts);
    }

    UsageSnapshot UsageTracker::Top(UsageGroup group, int windowSecs, qint64 nowMs, int limit) const {
        const int g = static_cast<int>(group);
        UsageSnapshot snap;
        QHash<QString, Cell> sums;
        QHash<QString, int> live;
        {
            QMutexLocker lk(&mu_);
            live = live_[g];
            const qint64 sinceStart = startedAtMs_ > 0 ? std::max<qint64>(nowMs - startedAtMs_, 1000) : 1000;
            if (windowSecs <= 0) {
                sums = session_[g];
                snap.spanMs = sinceStart;
            } else {
                // The current second is still filling, so a 10 s window is the last 10 whole seconds plus this one.
                const qint64 firstSec = nowMs / 1000 - windowSecs;
                for (auto it = buckets_.crbegin(); it != buckets_.crend() && it->sec > firstSec; ++it) {
                    for (auto cell = it->groups[g].cbegin(); cell != it->groups[g].cend(); ++cell) {
                        auto &sum = sums[cell.key()];
                        sum.up += cell->up;
                        sum.down += cell->down;
                    }
                }
                snap.spanMs = std::min<qint64>(qint64(windowSecs) * 1000, sinceStart);
            }
        }

        QList<UsageEntry> all;
        all.reserve(sums.size());
        for (auto it = sums.cbegin(); it != sums.cend(); ++it) {
            all.append({it.key(), it->up, it->down, live.value(it.key())});
            snap.totalUp += it->up;
            snap.totalDown += it->down;
        }
        snap.groups = static_cast<int>(all.size());
        std::sort(all.begin(), all.end(), [](const UsageEntry &a, const UsageEntry &b) {
            const auto ta = a.up + a.down, tb = b.up + b.down;
            return ta != tb ? ta > tb : a.name < b.name;
        });
        if (limit > 0 && all.size() > limit) {
            snap.rest.name = QObject::tr("Other");
            for (qsizetype i = limit; i < all.size(); ++i) {
                snap.rest.up += all[i].up;
                snap.rest.down += all[i].down;
                snap.rest.live += all[i].live;
            }
            all.resize(limit);
        }
        snap.entries = std::move(all);
        return snap;
    }

    void UsageTracker::Reset(qint64 nowMs) {
        QMutexLocker lk(&mu_);
        buckets_.clear();
        for (auto &table : session_) table.clear();
        for (auto &table : live_) table.clear();
        startedAtMs_ = nowMs;
    }
} // namespace Stats
