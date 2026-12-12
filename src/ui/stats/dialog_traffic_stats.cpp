#include "include/ui/stats/dialog_traffic_stats.h"

#include "include/ui/stats/TrafficChartWidget.h"
#include "include/ui/stats/TrafficDashboard.h"
#include "include/ui/setting/ThemeManager.hpp"

#include "include/database/DatabaseManager.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/TrafficStatsRepo.h"
#include "include/database/entities/Profile.h"
#include "include/stats/traffic/TrafficStatsManager.hpp"
#include "include/global/Utils.hpp"
#include "include/ui/utils/ItemViewFit.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QFrame>
#include <QHBoxLayout>
#include <QLocale>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTabWidget>
#include <QTableWidget>

#include <algorithm>

#include "include/configs/generate.h"

namespace {
    // Named rows per breakdown table; the rest is folded into one "Other" row.
    constexpr int kMaxBreakdownRows = 9;
    // Named series in the charts; the rest stack up as "Other".
    constexpr int kMaxChartSeries = 5;

    enum Tile { TileDown, TileUp, TileTotal, TileBusiest, TileTop, TileCount };

    QString profileDisplayName(int profileId, const QHash<int, Configs::ConfigMetaRow>& meta) {
        if (const auto it = meta.constFind(profileId); it != meta.constEnd() && !it->name.isEmpty()) return it->name;
        if (profileId == Stats::DIRECT_STAT_PROFILE_ID) return QCoreApplication::translate("DialogTrafficStats", "Direct");
        if (const auto prof = Configs::dataManager->profilesRepo->GetProfile(profileId)) return prof->name;
        if (const auto exit = Configs::ExitOfProfileID(profileId); exit != Configs::ExitThrough::Server)
            return QCoreApplication::translate("DialogTrafficStats", "%1 exit").arg(Configs::ExitName(exit));
        return QCoreApplication::translate("DialogTrafficStats", "Profile #%1 (deleted)").arg(profileId);
    }

    // The top keys by total, then one empty-named "Other" for the rest when there is a rest.
    template <typename Key>
    QList<Key> topKeys(const QHash<Key, long long>& totals, int keep, bool* hasOther) {
        QList<Key> keys = totals.keys();
        std::sort(keys.begin(), keys.end(), [&totals](const Key& a, const Key& b) { return totals.value(a) > totals.value(b); });
        *hasOther = keys.size() > keep;
        if (*hasOther) keys = keys.mid(0, keep - 1);
        return keys;
    }

    // Sorts on the raw byte value; the default compares the formatted text, ranking "900 MiB" above "1.00 GiB".
    class TrafficStatsSizeItem : public QTableWidgetItem {
    public:
        TrafficStatsSizeItem(const QString& text, long long value) : QTableWidgetItem(text) {
            QTableWidgetItem::setData(Qt::UserRole, QVariant::fromValue<qlonglong>(value));
            setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        }
        bool operator<(const QTableWidgetItem& other) const override {
            return data(Qt::UserRole).toLongLong() < other.data(Qt::UserRole).toLongLong();
        }
    };
}

DialogTrafficStats::DialogTrafficStats(QWidget* parent) : QDialog(parent), ui(new Ui::DialogTrafficStats) {
    ui->setupUi(this);

    // Box-layout stretch factors don't round-trip through uic, so they live here, not in the .ui.
    ui->verticalLayout->setStretch(1, 2); // chart
    ui->verticalLayout->setStretch(2, 3); // tabs

    for (auto *table : {ui->profileTable, ui->appTable}) table->setItemDelegate(new ItemViewFit::Delegate(table));
    ui->profileTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    ui->profileTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    for (int c = 2; c <= 4; ++c)
        ui->profileTable->horizontalHeader()->setSectionResizeMode(c, QHeaderView::ResizeToContents);

    ui->appTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c = 1; c <= 3; ++c)
        ui->appTable->horizontalHeader()->setSectionResizeMode(c, QHeaderView::ResizeToContents);

    buildDashboard();

    connect(ui->refreshBtn, &QPushButton::clicked, this, [this] { refresh(); });
    connect(ui->periodCombo, &QComboBox::currentIndexChanged, this, [this](int) { refresh(); });
    connect(ui->tabs, &QTabWidget::currentChanged, this, [this](int) { refresh(); });

    refresh();
}

DialogTrafficStats::~DialogTrafficStats() {
    delete ui;
}

void DialogTrafficStats::buildDashboard() {
    const auto& tokens = themeManager()->tokens;
    // The tiles say what the one summary line used to.
    ui->summaryLabel->hide();
    resize(qMax(width(), 980), qMax(height(), 720));

    auto* tiles = new QHBoxLayout();
    tiles->setSpacing(10);
    const QStringList titles = {tr("Downloaded"), tr("Uploaded"), tr("Total"), tr("Busiest"), tr("Top")};
    QColor border = tokens.muted;
    border.setAlpha(90);
    for (int i = 0; i < TileCount; ++i) {
        auto* tile = new QFrame(this);
        tile->setObjectName(QStringLiteral("statTile"));
        tile->setStyleSheet(QStringLiteral("#statTile { border: 1px solid %1; border-radius: 8px; }").arg(border.name(QColor::HexArgb)));
        auto* box = new QVBoxLayout(tile);
        box->setContentsMargins(12, 8, 12, 8);
        box->setSpacing(2);
        auto* title = new QLabel(titles[i], tile);
        auto titlePalette = title->palette();
        titlePalette.setColor(QPalette::WindowText, tokens.muted);
        title->setPalette(titlePalette);
        auto* value = new QLabel(QStringLiteral("\u2014"), tile);
        auto valueFont = value->font();
        valueFont.setBold(true);
        valueFont.setPointSizeF(valueFont.pointSizeF() * 1.35);
        value->setFont(valueFont);
        value->setTextFormat(Qt::PlainText);
        auto* hint = new QLabel(tile);
        hint->setPalette(titlePalette);
        hint->setTextFormat(Qt::PlainText);
        box->addWidget(title);
        box->addWidget(value);
        box->addWidget(hint);
        tiles->addWidget(tile, 1);
        m_tileValues << value;
        m_tileHints << hint;
    }
    ui->verticalLayout->insertLayout(1, tiles);

    if (!TrafficDashboard::Available()) return;
    m_timeline = TrafficDashboard::CreateTimeline(this);
    const int chartIndex = ui->verticalLayout->indexOf(ui->chart);
    ui->chart->hide();
    ui->verticalLayout->insertWidget(chartIndex, m_timeline, 2);

    // Each breakdown table gets its share ring beside it.
    const auto wrapWithDonut = [this](QWidget* table, QWidget** donut) {
        const int index = ui->tabs->indexOf(table);
        const QString title = ui->tabs->tabText(index);
        auto* page = new QWidget(ui->tabs);
        auto* row = new QHBoxLayout(page);
        row->setContentsMargins(0, 0, 0, 0);
        ui->tabs->removeTab(index);
        row->addWidget(table, 3);
        table->show(); // removeTab hid it
        *donut = TrafficDashboard::CreateDonut(page);
        row->addWidget(*donut, 2);
        ui->tabs->insertTab(index, page, title);
    };
    const QSignalBlocker blocker(ui->tabs);
    wrapWithDonut(ui->profileTable, &m_profileDonut);
    wrapWithDonut(ui->appTable, &m_appDonut);
    ui->tabs->setCurrentIndex(0);
}

void DialogTrafficStats::setTile(int index, const QString& value, const QString& hint) {
    if (index < 0 || index >= m_tileValues.size()) return;
    m_tileValues[index]->setText(value);
    m_tileHints[index]->setText(hint);
}

long long DialogTrafficStats::selectedWindowSecs() const {
    switch (ui->periodCombo->currentIndex()) {
        case 1: return 7LL * 86400LL;
        case 2: return 30LL * 86400LL;
        case 3: return 90LL * 86400LL;
        case 0:
        default: return 24LL * 3600LL;
    }
}

long long DialogTrafficStats::selectedBucketSecs() const {
    return ui->periodCombo->currentIndex() == 0 ? 3600LL : 86400LL;
}

void DialogTrafficStats::refresh() {
    auto* repo = Configs::dataManager ? Configs::dataManager->trafficStatsRepo.get() : nullptr;
    if (!repo) return;

    // The in-progress minute lives in memory until flushed.
    Stats::trafficStatsManager->Flush();

    const long long now = QDateTime::currentSecsSinceEpoch();
    const long long window = selectedWindowSecs();
    const long long bucket = selectedBucketSecs();
    const long long from = now - window;
    // Buckets are stored on UTC boundaries; this shifts them onto the viewer's local calendar.
    const long long tzOffset = QDateTime::currentDateTime().offsetFromUtc();

    populateProfileTable(from, now);
    populateAppTable(from, now);

    const bool byApp = ui->tabs->currentIndex() == 1;
    const auto series = byApp ? repo->QueryAppSeries(from, now, bucket, tzOffset)
                              : repo->QueryConfigSeries(from, now, bucket, tzOffset);

    QHash<long long, Configs::TrafficSeriesPoint> byBucket;
    byBucket.reserve(series.size());
    long long totalUp = 0, totalDown = 0;
    for (const auto& pt : series) {
        byBucket.insert(pt.bucket_start, pt);
        totalUp += pt.up;
        totalDown += pt.down;
    }

    // Must align with the same offset the query used, or a bar's key won't match a series point.
    const long long alignedFrom = ((from + tzOffset) / bucket) * bucket - tzOffset;
    QList<TrafficChartWidget::Bar> bars;
    for (long long b = alignedFrom; b < now; b += bucket) {
        TrafficChartWidget::Bar bar;
        bar.bucketStart = b;
        if (const auto it = byBucket.constFind(b); it != byBucket.constEnd()) {
            bar.down = it->down;
            bar.up = it->up;
        }
        bar.label = bucket >= 86400LL ? QDateTime::fromSecsSinceEpoch(b).toString("MM/dd")
                                      : QDateTime::fromSecsSinceEpoch(b).toString("HH:mm");
        bars.append(bar);
    }
    const int stride = qMax(1, (static_cast<int>(bars.size()) + 7) / 8);
    ui->chart->setData(bars, stride, bucket);

    ui->summaryLabel->setText(tr("Download: %1     Upload: %2     Total: %3")
                               .arg(ReadableSize(totalDown), ReadableSize(totalUp),
                                    ReadableSize(totalDown + totalUp)));

    setTile(TileDown, ReadableSize(totalDown), QString());
    setTile(TileUp, ReadableSize(totalUp), QString());
    setTile(TileTotal, ReadableSize(totalDown + totalUp), ui->periodCombo->currentText());
    const auto busiest = std::max_element(bars.cbegin(), bars.cend(), [](const auto& a, const auto& b) { return a.down + a.up < b.down + b.up; });
    if (busiest != bars.cend() && busiest->down + busiest->up > 0) {
        const auto start = QDateTime::fromSecsSinceEpoch(busiest->bucketStart);
        setTile(TileBusiest, ReadableSize(busiest->down + busiest->up),
                bucket >= 86400LL ? QLocale().toString(start.date(), QLocale::ShortFormat)
                                  : QLocale().toString(start, QLocale::ShortFormat));
    } else {
        setTile(TileBusiest, QStringLiteral("\u2014"), QString());
    }

    // Per-key totals and per-bucket bytes, for the top tile, the stacked timeline and the rings.
    QHash<QString, long long> keyTotals;
    QHash<QString, QHash<long long, long long>> keyBuckets;
    QHash<int, Configs::ConfigMetaRow> meta;
    for (const auto& m : repo->GetAllConfigMeta()) meta.insert(m.profile_id, m);
    if (byApp) {
        for (const auto& pt : repo->QueryAppSeriesByName(from, now, bucket, tzOffset)) {
            const QString key = pt.process_name.isEmpty() ? tr("Unknown") : pt.process_name;
            keyTotals[key] += pt.down + pt.up;
            keyBuckets[key][pt.bucket_start] += pt.down + pt.up;
        }
    } else {
        for (const auto& pt : repo->QueryConfigSeriesByProfile(from, now, bucket, tzOffset)) {
            const QString key = profileDisplayName(pt.profile_id, meta);
            keyTotals[key] += pt.down + pt.up;
            keyBuckets[key][pt.bucket_start] += pt.down + pt.up;
        }
    }
    bool hasOther = false;
    const auto keys = topKeys(keyTotals, kMaxChartSeries, &hasOther);
    if (!keys.isEmpty() && totalDown + totalUp > 0) {
        const double share = 100.0 * keyTotals.value(keys.first()) / double(totalDown + totalUp);
        setTile(TileTop, keys.first(), tr("%1% of the traffic").arg(share, 0, 'f', 0));
    } else {
        setTile(TileTop, QStringLiteral("\u2014"), QString());
    }

    if (m_timeline == nullptr) return;
    QStringList labels;
    for (const auto& bar : bars) labels << bar.label;
    QList<TrafficDashboard::Stack> stacks;
    for (const auto& key : keys) {
        TrafficDashboard::Stack stack{key, {}};
        const auto& perBucket = keyBuckets.value(key);
        for (const auto& bar : bars) stack.bytes << perBucket.value(bar.bucketStart);
        stacks << stack;
    }
    if (hasOther) {
        TrafficDashboard::Stack other{QString(), {}};
        for (const auto& bar : bars) {
            long long rest = 0;
            for (auto it = keyBuckets.cbegin(); it != keyBuckets.cend(); ++it) {
                if (!keys.contains(it.key())) rest += it.value().value(bar.bucketStart);
            }
            other.bytes << rest;
        }
        stacks << other;
    }
    TrafficDashboard::SetTimeline(m_timeline, labels, stacks, stride);

    const auto ring = [](const QHash<QString, long long>& totals) {
        bool rest = false;
        const auto named = topKeys(totals, kMaxChartSeries, &rest);
        QList<TrafficDashboard::Slice> slices;
        long long shown = 0;
        for (const auto& key : named) {
            slices << TrafficDashboard::Slice{key, totals.value(key)};
            shown += totals.value(key);
        }
        if (rest) {
            long long all = 0;
            for (const auto value : totals) all += value;
            slices << TrafficDashboard::Slice{QString(), all - shown};
        }
        return slices;
    };
    QHash<QString, long long> profileTotals;
    for (const auto& u : repo->QueryConfigUsage(from, now)) profileTotals[profileDisplayName(u.profile_id, meta)] += u.down + u.up;
    QHash<QString, long long> appTotals;
    for (const auto& u : repo->QueryAppUsage(from, now)) appTotals[u.process_name.isEmpty() ? tr("Unknown") : u.process_name] += u.down + u.up;
    TrafficDashboard::SetDonut(m_profileDonut, ring(profileTotals));
    TrafficDashboard::SetDonut(m_appDonut, ring(appTotals));
}

void DialogTrafficStats::populateProfileTable(long long fromSecs, long long toSecs) {
    auto* repo = Configs::dataManager->trafficStatsRepo.get();
    auto usage = repo->QueryConfigUsage(fromSecs, toSecs);
    QHash<int, Configs::ConfigMetaRow> meta;
    for (const auto& m : repo->GetAllConfigMeta()) meta.insert(m.profile_id, m);

    // Sorted here, not by the table, so the top-N cut is by total even after the user re-sorts.
    std::sort(usage.begin(), usage.end(), [](const Configs::ConfigUsage& a, const Configs::ConfigUsage& b) {
        return (a.down + a.up) > (b.down + b.up);
    });
    const int count = static_cast<int>(usage.size());
    const int shown = qMin(count, kMaxBreakdownRows);
    const bool hasOther = count > kMaxBreakdownRows;
    long long otherDown = 0, otherUp = 0;
    for (int i = shown; i < count; ++i) {
        otherDown += usage[i].down;
        otherUp += usage[i].up;
    }

    ui->profileTable->setSortingEnabled(false);
    ui->profileTable->setRowCount(shown + (hasOther ? 1 : 0));
    for (int i = 0; i < shown; ++i) {
        const auto& u = usage[i];
        const QString name = profileDisplayName(u.profile_id, meta);
        QString group;
        if (const auto it = meta.constFind(u.profile_id); it != meta.constEnd()) group = it->group_name;
        ui->profileTable->setItem(i, 0, new QTableWidgetItem(name));
        ui->profileTable->setItem(i, 1, new QTableWidgetItem(group));
        ui->profileTable->setItem(i, 2, new TrafficStatsSizeItem(ReadableSize(u.down), u.down));
        ui->profileTable->setItem(i, 3, new TrafficStatsSizeItem(ReadableSize(u.up), u.up));
        ui->profileTable->setItem(i, 4, new TrafficStatsSizeItem(ReadableSize(u.down + u.up), u.down + u.up));
    }
    if (hasOther) {
        ui->profileTable->setItem(shown, 0, new QTableWidgetItem(tr("Other")));
        ui->profileTable->setItem(shown, 1, new QTableWidgetItem(QString()));
        ui->profileTable->setItem(shown, 2, new TrafficStatsSizeItem(ReadableSize(otherDown), otherDown));
        ui->profileTable->setItem(shown, 3, new TrafficStatsSizeItem(ReadableSize(otherUp), otherUp));
        ui->profileTable->setItem(shown, 4, new TrafficStatsSizeItem(ReadableSize(otherDown + otherUp), otherDown + otherUp));
    }
    ui->profileTable->setSortingEnabled(true);
    ui->profileTable->sortItems(4, Qt::DescendingOrder);
}

void DialogTrafficStats::populateAppTable(long long fromSecs, long long toSecs) {
    auto* repo = Configs::dataManager->trafficStatsRepo.get();
    auto usage = repo->QueryAppUsage(fromSecs, toSecs);

    std::sort(usage.begin(), usage.end(), [](const Configs::AppUsage& a, const Configs::AppUsage& b) {
        return (a.down + a.up) > (b.down + b.up);
    });
    const int count = static_cast<int>(usage.size());
    const int shown = qMin(count, kMaxBreakdownRows);
    const bool hasOther = count > kMaxBreakdownRows;
    long long otherDown = 0, otherUp = 0;
    for (int i = shown; i < count; ++i) {
        otherDown += usage[i].down;
        otherUp += usage[i].up;
    }

    ui->appTable->setSortingEnabled(false);
    ui->appTable->setRowCount(shown + (hasOther ? 1 : 0));
    for (int i = 0; i < shown; ++i) {
        const auto& u = usage[i];
        QString name = u.process_name.isEmpty() ? tr("Unknown") : u.process_name;
        ui->appTable->setItem(i, 0, new QTableWidgetItem(name));
        ui->appTable->setItem(i, 1, new TrafficStatsSizeItem(ReadableSize(u.down), u.down));
        ui->appTable->setItem(i, 2, new TrafficStatsSizeItem(ReadableSize(u.up), u.up));
        ui->appTable->setItem(i, 3, new TrafficStatsSizeItem(ReadableSize(u.down + u.up), u.down + u.up));
    }
    if (hasOther) {
        ui->appTable->setItem(shown, 0, new QTableWidgetItem(tr("Other")));
        ui->appTable->setItem(shown, 1, new TrafficStatsSizeItem(ReadableSize(otherDown), otherDown));
        ui->appTable->setItem(shown, 2, new TrafficStatsSizeItem(ReadableSize(otherUp), otherUp));
        ui->appTable->setItem(shown, 3, new TrafficStatsSizeItem(ReadableSize(otherDown + otherUp), otherDown + otherUp));
    }
    ui->appTable->setSortingEnabled(true);
    ui->appTable->sortItems(3, Qt::DescendingOrder);
}
