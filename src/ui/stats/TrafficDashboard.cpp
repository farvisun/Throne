#include "include/ui/stats/TrafficDashboard.h"

#include <QWidget>

#ifdef THRONE_HAS_QTCHARTS

#include <QBarCategoryAxis>
#include <QBarSet>
#include <QChart>
#include <QChartView>
#include <QCoreApplication>
#include <QCursor>
#include <QGraphicsLayout>
#include <QLegendMarker>
#include <QPieSeries>
#include <QPieSlice>
#include <QStackedBarSeries>
#include <QToolTip>
#include <QValueAxis>

#include <cmath>

#include "include/global/Utils.hpp"
#include "include/ui/setting/ThemeManager.hpp"

namespace TrafficDashboard {
    namespace {
        // Series colours: the theme's chart palette, then a muted tone for "Other".
        QColor colourAt(int index, int count, bool lastIsOther) {
            const auto &tokens = themeManager()->tokens;
            if (lastIsOther && index == count - 1) return tokens.muted;
            return tokens.chartSeries[static_cast<size_t>(index) % tokens.chartSeries.size()];
        }

        // The unit that keeps the tallest value between 1 and 1024.
        std::pair<double, QString> unitFor(long long maxBytes) {
            static const QStringList units = {QStringLiteral("B"), QStringLiteral("KiB"), QStringLiteral("MiB"),
                                              QStringLiteral("GiB"), QStringLiteral("TiB")};
            double divisor = 1;
            int unit = 0;
            while (maxBytes / divisor >= 1024 && unit < units.size() - 1) {
                divisor *= 1024;
                ++unit;
            }
            return {divisor, units[unit]};
        }

        QChartView *makeView(QWidget *parent) {
            auto *chart = new QChart();
            chart->setBackgroundVisible(false);
            chart->setPlotAreaBackgroundVisible(false);
            chart->setMargins(QMargins(0, 0, 0, 0));
            chart->layout()->setContentsMargins(0, 0, 0, 0);
            chart->setAnimationOptions(QChart::SeriesAnimations);
            chart->setAnimationDuration(250);
            auto *view = new QChartView(chart, parent);
            view->setRenderHint(QPainter::Antialiasing);
            view->setFrameShape(QFrame::NoFrame);
            view->setStyleSheet(QStringLiteral("background: transparent;"));
            return view;
        }

        void styleLegend(QChart *chart) {
            const auto &tokens = themeManager()->tokens;
            chart->legend()->setLabelColor(tokens.onSurface);
            chart->legend()->setBackgroundVisible(false);
            chart->legend()->setMarkerShape(QLegend::MarkerShapeCircle);
        }
    } // namespace

    bool Available() { return true; }

    QWidget *CreateTimeline(QWidget *parent) {
        auto *view = makeView(parent);
        view->setMinimumHeight(200);
        return view;
    }

    void SetTimeline(QWidget *widget, const QStringList &labels, const QList<Stack> &stacks, int labelStride) {
        auto *view = qobject_cast<QChartView *>(widget);
        if (view == nullptr) return;
        auto *chart = view->chart();
        chart->removeAllSeries();
        for (auto *axis : chart->axes()) {
            chart->removeAxis(axis);
            delete axis;
        }
        const auto &tokens = themeManager()->tokens;

        long long tallest = 0;
        for (int bucket = 0; bucket < labels.size(); ++bucket) {
            long long sum = 0;
            for (const auto &stack : stacks) sum += stack.bytes.value(bucket);
            tallest = std::max(tallest, sum);
        }
        const auto [divisor, unit] = unitFor(tallest);

        auto *series = new QStackedBarSeries();
        series->setBarWidth(0.72);
        const bool lastIsOther = stacks.size() > 1 && stacks.last().name.isEmpty();
        for (int i = 0; i < stacks.size(); ++i) {
            const auto &stack = stacks[i];
            auto *set = new QBarSet(stack.name.isEmpty() ? QCoreApplication::translate("TrafficDashboard", "Other") : stack.name);
            const QColor colour = colourAt(i, static_cast<int>(stacks.size()), lastIsOther);
            set->setColor(colour);
            set->setBorderColor(colour);
            for (const long long bytes : stack.bytes) set->append(bytes / divisor);
            const QList<long long> raw = stack.bytes;
            const QString name = set->label();
            QObject::connect(set, &QBarSet::hovered, set, [labels, raw, name](bool on, int index) {
                if (!on) {
                    QToolTip::hideText();
                    return;
                }
                QToolTip::showText(QCursor::pos(), QStringLiteral("%1\n%2: %3").arg(labels.value(index), name, ReadableSize(raw.value(index))));
            });
            series->append(set);
        }
        chart->addSeries(series);

        // Categories must be unique, so the skipped ones are distinct runs of zero-width spaces.
        QStringList categories;
        for (int i = 0; i < labels.size(); ++i) {
            categories << (i % qMax(1, labelStride) == 0 ? labels[i] : QString(i + 1, QChar(0x200B)));
        }
        auto *x = new QBarCategoryAxis();
        x->append(categories);
        x->setGridLineVisible(false);
        x->setTruncateLabels(false);
        x->setLabelsColor(tokens.muted);
        x->setLinePenColor(tokens.muted);
        auto *y = new QValueAxis();
        // A 1/2/2.5/5 step giving at most five intervals; whole-number labels unless the step is fractional.
        const double top = std::max(tallest / divisor, 1.0);
        const double magnitude = std::pow(10.0, std::floor(std::log10(top / 5)));
        double step = magnitude;
        for (const double f : {1.0, 2.0, 2.5, 5.0, 10.0}) {
            step = f * magnitude;
            if (top / step <= 5) break;
        }
        const int intervals = static_cast<int>(std::ceil(top / step - 1e-9));
        y->setRange(0, intervals * step);
        y->setTickCount(intervals + 1);
        y->setLabelFormat((std::abs(step - std::round(step)) < 1e-9 ? QStringLiteral("%.0f ") : QStringLiteral("%.1f ")) + unit);
        y->setLabelsColor(tokens.muted);
        y->setLineVisible(false);
        QColor grid = tokens.muted;
        grid.setAlpha(60);
        y->setGridLineColor(grid);
        chart->addAxis(x, Qt::AlignBottom);
        chart->addAxis(y, Qt::AlignLeft);
        series->attachAxis(x);
        series->attachAxis(y);

        chart->legend()->setVisible(stacks.size() > 1);
        chart->legend()->setAlignment(Qt::AlignBottom);
        styleLegend(chart);
    }

    QWidget *CreateDonut(QWidget *parent) {
        auto *view = makeView(parent);
        view->setMinimumSize(260, 220);
        return view;
    }

    void SetDonut(QWidget *widget, const QList<Slice> &slices) {
        auto *view = qobject_cast<QChartView *>(widget);
        if (view == nullptr) return;
        auto *chart = view->chart();
        chart->removeAllSeries();
        const auto &tokens = themeManager()->tokens;

        long long total = 0;
        for (const auto &slice : slices) total += slice.bytes;

        auto *series = new QPieSeries();
        series->setHoleSize(0.58);
        series->setPieSize(0.9);
        const bool lastIsOther = slices.size() > 1 && slices.last().name.isEmpty();
        for (int i = 0; i < slices.size(); ++i) {
            const auto &slice = slices[i];
            if (slice.bytes <= 0) continue;
            const QString name = slice.name.isEmpty() ? QCoreApplication::translate("TrafficDashboard", "Other") : slice.name;
            auto *pie = series->append(name, static_cast<double>(slice.bytes));
            const QColor colour = colourAt(i, static_cast<int>(slices.size()), lastIsOther);
            pie->setColor(colour);
            pie->setBorderColor(tokens.surface);
            pie->setBorderWidth(2);
            const double share = total > 0 ? 100.0 * slice.bytes / total : 0;
            const QString tip = QStringLiteral("%1\n%2 (%3%)").arg(name, ReadableSize(slice.bytes)).arg(share, 0, 'f', 1);
            QObject::connect(pie, &QPieSlice::hovered, pie, [pie, tip](bool on) {
                pie->setExploded(on);
                pie->setExplodeDistanceFactor(0.06);
                if (on) QToolTip::showText(QCursor::pos(), tip);
                else QToolTip::hideText();
            });
        }
        chart->addSeries(series);
        chart->setTitle(total > 0 ? ReadableSize(total) : QString());
        chart->setTitleBrush(tokens.onSurface);
        auto titleFont = chart->titleFont();
        titleFont.setBold(true);
        chart->setTitleFont(titleFont);
        chart->legend()->setVisible(true);
        chart->legend()->setAlignment(Qt::AlignRight);
        styleLegend(chart);
    }
} // namespace TrafficDashboard

#else

namespace TrafficDashboard {
    bool Available() { return false; }
    QWidget *CreateTimeline(QWidget *) { return nullptr; }
    void SetTimeline(QWidget *, const QStringList &, const QList<Stack> &, int) {}
    QWidget *CreateDonut(QWidget *) { return nullptr; }
    void SetDonut(QWidget *, const QList<Slice> &) {}
} // namespace TrafficDashboard

#endif
