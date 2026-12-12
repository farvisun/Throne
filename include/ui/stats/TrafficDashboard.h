#pragma once

#include <QList>
#include <QString>
#include <QStringList>

class QWidget;

// Charts for the traffic history dialog, drawn with Qt Charts when the build has it. Without it Available() is false and
// the Create functions return nullptr, so the dialog keeps its built-in bar chart.
namespace TrafficDashboard {
    struct Stack {
        QString name;
        QList<long long> bytes; // one per bucket
    };

    struct Slice {
        QString name;
        long long bytes = 0;
    };

    bool Available();

    // Stacked bars, one stack per name over the buckets. labels: one per bucket, shown every labelStride.
    QWidget *CreateTimeline(QWidget *parent);
    void SetTimeline(QWidget *view, const QStringList &labels, const QList<Stack> &stacks, int labelStride);

    // A ring of slices with the total in its hole; the last slice may be "Other".
    QWidget *CreateDonut(QWidget *parent);
    void SetDonut(QWidget *view, const QList<Slice> &slices);
} // namespace TrafficDashboard
