#include "include/ui/stats/UsagePanel.h"

#include <QButtonGroup>
#include <QComboBox>
#include <QDateTime>
#include <QEvent>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QIcon>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>
#include <QVariantAnimation>

#include <algorithm>

#include "include/database/DatabaseManager.h"
#include "include/database/SettingsRepo.h"
#include "include/global/Utils.hpp"
#include "include/ui/setting/ThemeManager.hpp"

namespace {
    constexpr int kUsageRows = 12;
    constexpr int kUsagePad = 8;
    constexpr int kUsageBarHeight = 6;
    constexpr int kUsageAnimationMs = 280;
    const QList<int> kUsageWindows{10, 30, 60, 300, 900, 3600, 0};

    // Keeps "↓ 1.2 MiB ↑ 3 KiB" in that order inside a right-to-left paragraph.
    QString isolateLtr(const QString &text) {
        return QChar(0x2066) + text + QChar(0x2069);
    }

    // Some styles (macOS) draw a checked tool button like any other, so the picked one also reads bold in the accent.
    void markChecked(QButtonGroup *group) {
        for (auto *button : group->buttons()) {
            QFont font = button->font();
            font.setBold(button->isChecked());
            button->setFont(font);
            // Only the one role is set, so the rest still follows the theme.
            QPalette palette;
            if (button->isChecked()) palette.setColor(QPalette::ButtonText, themeManager()->tokens.accent);
            button->setPalette(palette);
        }
    }

    QColor withAlpha(QColor color, qreal alpha) {
        color.setAlphaF(static_cast<float>(alpha));
        return color;
    }
} // namespace

QIcon UsageBarsIcon(const QColor &color) {
    QIcon icon;
    for (const qreal dpr : {1.0, 2.0, 3.0}) {
        QPixmap pixmap(QSize(16, 16) * dpr);
        pixmap.setDevicePixelRatio(dpr);
        pixmap.fill(Qt::transparent);
        QPainter p(&pixmap);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawRoundedRect(QRectF(2, 3, 12, 2.4), 1.2, 1.2);
        p.drawRoundedRect(QRectF(2, 6.8, 8.5, 2.4), 1.2, 1.2);
        p.drawRoundedRect(QRectF(2, 10.6, 5, 2.4), 1.2, 1.2);
        icon.addPixmap(pixmap);
    }
    return icon;
}

// ---------------------------------------------------------------------------------------------------------------------

UsageBarsView::UsageBarsView(QWidget *parent) : QWidget(parent) {
    setMouseTracking(true);
    setAttribute(Qt::WA_Hover);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    m_animation = new QVariantAnimation(this);
    m_animation->setStartValue(0.0);
    m_animation->setEndValue(1.0);
    m_animation->setDuration(kUsageAnimationMs);
    m_animation->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_animation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        m_progress = value.toReal();
        update();
    });
}

int UsageBarsView::rowHeight() const {
    return fontMetrics().height() + kUsageBarHeight + 16;
}

QSize UsageBarsView::sizeHint() const {
    const int rows = static_cast<int>(m_rows.size());
    return {320, rows == 0 ? rowHeight() * 3 : rows * rowHeight() + kUsagePad};
}

QSize UsageBarsView::minimumSizeHint() const {
    return {200, sizeHint().height()};
}

void UsageBarsView::setSnapshot(const Stats::UsageSnapshot &snapshot, Metric metric, const QString &emptyText) {
    // Where each bar is drawn right now, so a new poll grows or shrinks it from there.
    QHash<QString, qreal> shown;
    for (const auto &row : m_rows) shown.insert(row.entry.name, row.from + (row.to - row.from) * m_progress);

    const int oldCount = static_cast<int>(m_rows.size());
    m_snapshot = snapshot;
    m_metric = metric;
    m_emptyText = emptyText;
    m_rows.clear();
    qint64 widest = 0;
    for (const auto &entry : snapshot.entries) widest = std::max(widest, entry.up + entry.down);
    const auto share = [widest](const Stats::UsageEntry &e) {
        return widest <= 0 ? 0.0 : std::min(1.0, static_cast<qreal>(e.up + e.down) / static_cast<qreal>(widest));
    };
    for (const auto &entry : snapshot.entries) m_rows.append({entry, false, shown.value(entry.name, 0), share(entry)});
    if (!snapshot.rest.name.isEmpty() && snapshot.rest.up + snapshot.rest.down > 0) {
        m_rows.append({snapshot.rest, true, shown.value(snapshot.rest.name, 0), share(snapshot.rest)});
    }
    if (m_hovered >= m_rows.size()) m_hovered = -1;
    if (oldCount != m_rows.size()) updateGeometry();

    m_progress = 0;
    m_animation->stop();
    m_animation->start();
    update();
}

QString UsageBarsView::valueText(qint64 bytes) const {
    if (m_metric == Metric::Data) return ReadableSize(bytes);
    const qint64 span = std::max<qint64>(m_snapshot.spanMs, 1000);
    return ReadableSize(bytes * 1000 / span) + QStringLiteral("/s");
}

int UsageBarsView::rowAt(const QPoint &pos) const {
    if (pos.y() < kUsagePad / 2) return -1;
    const int row = (pos.y() - kUsagePad / 2) / rowHeight();
    return row >= 0 && row < m_rows.size() ? row : -1;
}

void UsageBarsView::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setLayoutDirection(layoutDirection());
    const auto &tokens = themeManager()->tokens;
    const QColor text = palette().color(QPalette::WindowText);
    const QColor muted = tokens.muted.isValid() ? tokens.muted : withAlpha(text, 0.6);
    const QColor down = tokens.chartSeries[0];
    const QColor up = tokens.chartSeries[2];
    const auto dir = layoutDirection();
    const auto visual = [this, dir](const QRect &r) { return QStyle::visualRect(dir, rect(), r); };
    const auto visualF = [this, dir](const QRectF &r) {
        if (dir == Qt::LeftToRight) return r;
        return QRectF(width() - r.right(), r.top(), r.width(), r.height());
    };
    // Rects are mirrored by hand above, so the alignments must not be mirrored again by the painter.
    const auto lead = Qt::AlignAbsolute | (dir == Qt::LeftToRight ? Qt::AlignLeft : Qt::AlignRight);
    const auto trail = Qt::AlignAbsolute | (dir == Qt::LeftToRight ? Qt::AlignRight : Qt::AlignLeft);

    if (m_rows.isEmpty()) {
        p.setPen(muted);
        p.drawText(rect().adjusted(kUsagePad * 2, 0, -kUsagePad * 2, 0), Qt::AlignCenter | Qt::TextWordWrap, m_emptyText);
        return;
    }

    const QFontMetrics fm = fontMetrics();
    const int rh = rowHeight();
    const int inner = width() - kUsagePad * 2;
    for (int i = 0; i < m_rows.size(); ++i) {
        const auto &row = m_rows[i];
        const QRect r(0, kUsagePad / 2 + i * rh, width(), rh);
        if (i == m_hovered && !row.folded) {
            p.setPen(Qt::NoPen);
            p.setBrush(withAlpha(palette().color(QPalette::Highlight), 0.12));
            p.drawRoundedRect(QRectF(r).adjusted(2, 1, -2, -1), 6, 6);
        }

        const int top = r.top() + 6;
        const QRect line(kUsagePad, top, inner, fm.height());
        const qint64 total = row.entry.up + row.entry.down;
        const QString value = isolateLtr(valueText(total));
        const QString split = isolateLtr(QStringLiteral("↓ %1  ↑ %2").arg(valueText(row.entry.down), valueText(row.entry.up)));
        const int valueWidth = fm.horizontalAdvance(value);
        const int splitWidth = fm.horizontalAdvance(split);

        QString name = row.entry.name;
        QString count;
        if (row.folded) name = tr("Other (%1)").arg(m_snapshot.groups - m_snapshot.entries.size());
        else if (row.entry.live > 0) count = QStringLiteral("  ·  ") + tr("%1 open").arg(row.entry.live);
        const int countWidth = fm.horizontalAdvance(count);

        // Value at the trailing edge; the down/up split before it only while the whole name still fits.
        p.setPen(text);
        p.drawText(visual(line), trail | Qt::AlignVCenter, value);
        int nameRoom = inner - valueWidth - 12;
        if (nameRoom - splitWidth - 16 >= fm.horizontalAdvance(name) + countWidth) {
            p.setPen(muted);
            p.drawText(visual(line.adjusted(0, 0, -(valueWidth + 12), 0)), trail | Qt::AlignVCenter, split);
            nameRoom -= splitWidth + 16;
        }
        const QString shownName = fm.elidedText(name, Qt::ElideMiddle, std::max(0, nameRoom - countWidth));
        p.setPen(row.folded ? muted : text);
        const QRect nameRect(kUsagePad, top, fm.horizontalAdvance(shownName) + 1, fm.height());
        p.drawText(visual(nameRect), lead | Qt::AlignVCenter, shownName);
        if (!count.isEmpty()) {
            p.setPen(muted);
            p.drawText(visual(QRect(nameRect.right() + 1, top, countWidth + 1, fm.height())), lead | Qt::AlignVCenter, count);
        }

        // The track, then download from the leading edge and upload after it.
        const QRectF track(kUsagePad, top + fm.height() + 5, inner, kUsageBarHeight);
        p.setPen(Qt::NoPen);
        p.setBrush(withAlpha(text, 0.07));
        p.drawRoundedRect(visualF(track), kUsageBarHeight / 2.0, kUsageBarHeight / 2.0);
        const qreal fraction = row.from + (row.to - row.from) * m_progress;
        const qreal length = track.width() * fraction;
        if (length >= 0.5 && total > 0) {
            QPainterPath clip;
            clip.addRoundedRect(visualF(QRectF(track.left(), track.top(), std::max(length, qreal(kUsageBarHeight)), track.height())),
                                kUsageBarHeight / 2.0, kUsageBarHeight / 2.0);
            p.save();
            p.setClipPath(clip);
            const qreal downLength = length * static_cast<qreal>(row.entry.down) / static_cast<qreal>(total);
            p.fillRect(visualF(QRectF(track.left(), track.top(), downLength, track.height())), row.folded ? muted : down);
            p.fillRect(visualF(QRectF(track.left() + downLength, track.top(), length - downLength, track.height())),
                       row.folded ? withAlpha(muted, 0.6) : up);
            p.restore();
        }
    }
}

QString UsageBarsView::tooltipFor(const Row &row) const {
    const qint64 total = row.entry.up + row.entry.down;
    const qint64 all = m_snapshot.totalUp + m_snapshot.totalDown;
    const QString name = row.folded ? tr("Other (%1)").arg(m_snapshot.groups - m_snapshot.entries.size()) : row.entry.name;
    QStringList lines;
    lines << QStringLiteral("<b>%1</b>").arg(name.toHtmlEscaped());
    lines << tr("Download: %1").arg(isolateLtr(valueText(row.entry.down)));
    lines << tr("Upload: %1").arg(isolateLtr(valueText(row.entry.up)));
    if (all > 0) lines << tr("Share: %1%").arg(QString::number(100.0 * static_cast<double>(total) / static_cast<double>(all), 'f', 1));
    if (!row.folded) {
        lines << tr("Open connections: %1").arg(row.entry.live);
        lines << QStringLiteral("<i>%1</i>").arg(tr("Click to list its connections."));
    }
    return lines.join(QStringLiteral("<br>"));
}

bool UsageBarsView::event(QEvent *event) {
    if (event->type() == QEvent::ToolTip) {
        auto *help = static_cast<QHelpEvent *>(event);
        const int row = rowAt(help->pos());
        if (row < 0) {
            QToolTip::hideText();
            event->ignore();
        } else {
            QToolTip::showText(help->globalPos(), tooltipFor(m_rows[row]), this);
        }
        return true;
    }
    return QWidget::event(event);
}

void UsageBarsView::mouseMoveEvent(QMouseEvent *event) {
    const int row = rowAt(event->position().toPoint());
    if (row != m_hovered) {
        m_hovered = row;
        setCursor(row >= 0 && !m_rows[row].folded ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
}

void UsageBarsView::mousePressEvent(QMouseEvent *event) {
    const int row = rowAt(event->position().toPoint());
    if (event->button() == Qt::LeftButton && row >= 0 && !m_rows[row].folded) emit entryActivated(m_rows[row].entry.name);
}

void UsageBarsView::leaveEvent(QEvent *) {
    if (m_hovered < 0) return;
    m_hovered = -1;
    unsetCursor();
    update();
}

void UsageBarsView::changeEvent(QEvent *event) {
    if (event->type() == QEvent::FontChange) updateGeometry();
    QWidget::changeEvent(event);
}

// ---------------------------------------------------------------------------------------------------------------------

UsagePanel::UsagePanel(QWidget *parent) : QWidget(parent) {
    const auto *settings = Configs::dataManager->settingsRepo.get();

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(kUsagePad, 6, kUsagePad, 0);
    layout->setSpacing(4);

    const auto chip = [this](const QString &text, const QString &tip) {
        auto *button = new QToolButton(this);
        button->setText(text);
        button->setToolTip(tip);
        button->setCheckable(true);
        button->setAutoRaise(true);
        return button;
    };

    auto *groupRow = new QHBoxLayout;
    groupRow->setSpacing(2);
    m_groups = new QButtonGroup(this);
    m_groups->setExclusive(true);
    const QList<QPair<QString, QString>> groups{
        {tr("Apps"), tr("Traffic per app on this machine")},
        {tr("Hosts"), tr("Traffic per site, subdomains counted together")},
        {tr("Profiles"), tr("Traffic per profile it went through")},
        {tr("Sources"), tr("Traffic per device: this machine or a LAN client")},
    };
    for (int i = 0; i < groups.size(); ++i) {
        auto *button = chip(groups[i].first, groups[i].second);
        m_groups->addButton(button, i);
        groupRow->addWidget(button);
    }
    groupRow->addStretch();
    m_groups->button(std::clamp(settings->connection_usage_group, 0, Stats::kUsageGroupCount - 1))->setChecked(true);
    layout->addLayout(groupRow);

    auto *measureRow = new QHBoxLayout;
    measureRow->setSpacing(2);
    m_metrics = new QButtonGroup(this);
    m_metrics->setExclusive(true);
    auto *speed = chip(tr("Speed"), tr("Average speed over the period"));
    auto *data = chip(tr("Data"), tr("Data moved during the period"));
    m_metrics->addButton(speed, static_cast<int>(UsageBarsView::Metric::Speed));
    m_metrics->addButton(data, static_cast<int>(UsageBarsView::Metric::Data));
    (settings->connection_usage_metric == 1 ? data : speed)->setChecked(true);
    measureRow->addWidget(speed);
    measureRow->addWidget(data);
    measureRow->addSpacing(6);
    m_window = new QComboBox(this);
    m_window->setToolTip(tr("Period the bars cover"));
    for (const int secs : kUsageWindows) m_window->addItem(windowText(secs), secs);
    const int stored = m_window->findData(settings->connection_usage_window);
    m_window->setCurrentIndex(stored >= 0 ? stored : m_window->findData(60));
    m_window->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    measureRow->addWidget(m_window);
    measureRow->addStretch();
    layout->addLayout(measureRow);

    m_summary = new QLabel(this);
    m_summary->setTextFormat(Qt::PlainText);
    m_summary->setForegroundRole(QPalette::PlaceholderText);
    layout->addWidget(m_summary);

    m_view = new UsageBarsView(this);
    m_scroll = new QScrollArea(this);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setWidgetResizable(true);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->setWidget(m_view);
    m_scroll->viewport()->setAutoFillBackground(false);
    m_view->setAutoFillBackground(false);
    layout->addWidget(m_scroll, 1);

    connect(m_view, &UsageBarsView::entryActivated, this, [this](const QString &name) { emit filterRequested(group(), name); });
    connect(m_groups, &QButtonGroup::idClicked, this, [this] { markChecked(m_groups); persist(); refresh(); });
    connect(m_metrics, &QButtonGroup::idClicked, this, [this] { markChecked(m_metrics); persist(); refresh(); });
    markChecked(m_groups);
    markChecked(m_metrics);
    connect(m_window, &QComboBox::currentIndexChanged, this, [this] { persist(); refresh(); });

    m_timer = new QTimer(this);
    m_timer->setInterval(1000);
    connect(m_timer, &QTimer::timeout, this, &UsagePanel::refresh);
}

Stats::UsageGroup UsagePanel::group() const {
    return static_cast<Stats::UsageGroup>(std::max(0, m_groups->checkedId()));
}

QString UsagePanel::windowText(int secs) const {
    if (secs <= 0) return tr("Since connected");
    if (secs < 60) return tr("%1 s").arg(secs);
    if (secs < 3600) return tr("%1 min").arg(secs / 60);
    return tr("%1 h").arg(secs / 3600);
}

void UsagePanel::setRunning(bool running) {
    if (m_running == running) return;
    m_running = running;
    if (isVisible()) refresh();
}

void UsagePanel::changeEvent(QEvent *event) {
    QWidget::changeEvent(event);
    // A theme switch changes the accent.
    if (event->type() == QEvent::PaletteChange && m_groups != nullptr) {
        markChecked(m_groups);
        markChecked(m_metrics);
    }
}

void UsagePanel::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    refresh();
    m_timer->start();
}

void UsagePanel::hideEvent(QHideEvent *event) {
    QWidget::hideEvent(event);
    m_timer->stop();
}

void UsagePanel::persist() {
    auto *settings = Configs::dataManager->settingsRepo.get();
    settings->connection_usage_group = m_groups->checkedId();
    settings->connection_usage_metric = m_metrics->checkedId();
    settings->connection_usage_window = m_window->currentData().toInt();
    settings->Save();
}

void UsagePanel::refresh() {
    const int secs = m_window->currentData().toInt();
    const auto metric = static_cast<UsageBarsView::Metric>(std::max(0, m_metrics->checkedId()));
    const auto snap = Stats::usage_tracker->Top(group(), secs, QDateTime::currentMSecsSinceEpoch(), kUsageRows);

    const auto amount = [&](qint64 bytes) {
        if (metric == UsageBarsView::Metric::Data) return ReadableSize(bytes);
        return ReadableSize(bytes * 1000 / std::max<qint64>(snap.spanMs, 1000)) + QStringLiteral("/s");
    };
    const QString totals = QChar(0x2066) + QStringLiteral("↓ %1  ↑ %2").arg(amount(snap.totalDown), amount(snap.totalUp)) + QChar(0x2069);
    const QString period = secs <= 0 ? tr("since connected") : tr("over %1").arg(windowText(secs));
    m_summary->setText(snap.groups == 0 ? QString() : QStringLiteral("%1  ·  %2").arg(totals, period));
    m_summary->setVisible(snap.groups > 0);

    QString empty;
    if (!m_running) empty = tr("Connect a profile to see what uses the network.");
    else if (secs <= 0) empty = tr("No traffic since connecting.");
    else empty = tr("No traffic in the last %1.").arg(windowText(secs));
    m_view->setSnapshot(snap, metric, empty);
}
