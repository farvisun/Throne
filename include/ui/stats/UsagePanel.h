#pragma once

#include <QHash>
#include <QList>
#include <QRect>
#include <QWidget>

#include "include/stats/connections/UsageTracker.hpp"

class QButtonGroup;
class QIcon;
class QComboBox;
class QLabel;
class QScrollArea;
class QTimer;
class QVariantAnimation;

// Three bars of falling length, for the button that shows and hides the panel.
QIcon UsageBarsIcon(const QColor &color);

// Horizontal bars, one per app / site / profile / source, split into download and upload, longest first.
class UsageBarsView : public QWidget {
    Q_OBJECT

public:
    enum class Metric { Speed = 0, Data = 1 };

    explicit UsageBarsView(QWidget *parent = nullptr);

    void setSnapshot(const Stats::UsageSnapshot &snapshot, Metric metric, const QString &emptyText);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    // A row was clicked; never emitted for the folded "Other" row.
    void entryActivated(const QString &name);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    bool event(QEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    struct Row {
        Stats::UsageEntry entry;
        bool folded = false;
        qreal from = 0; // bar length at the start of the animation, as a share of the widest
        qreal to = 0;
    };

    int rowHeight() const;
    int rowAt(const QPoint &pos) const;
    QString valueText(qint64 bytes) const;
    QString tooltipFor(const Row &row) const;

    QList<Row> m_rows;
    Stats::UsageSnapshot m_snapshot;
    Metric m_metric = Metric::Speed;
    QString m_emptyText;
    qreal m_progress = 1;
    QVariantAnimation *m_animation = nullptr;
    int m_hovered = -1;
};

// The Connections tab's side panel: what uses the network, grouped and measured as picked.
class UsagePanel : public QWidget {
    Q_OBJECT

public:
    explicit UsagePanel(QWidget *parent = nullptr);

    // Polls only while shown and the core runs; the tracker itself keeps counting either way.
    void setRunning(bool running);
    Stats::UsageGroup group() const;

signals:
    // The user clicked a row: filter the connection list to it.
    void filterRequested(Stats::UsageGroup group, const QString &name);

protected:
    void changeEvent(QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void refresh();
    void persist();
    QString windowText(int secs) const;

    QButtonGroup *m_groups = nullptr;
    QButtonGroup *m_metrics = nullptr;
    QComboBox *m_window = nullptr;
    QLabel *m_summary = nullptr;
    QScrollArea *m_scroll = nullptr;
    UsageBarsView *m_view = nullptr;
    QTimer *m_timer = nullptr;
    bool m_running = false;
};
