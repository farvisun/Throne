#pragma once

#include <QDialog>

#include "ui_dialog_traffic_stats.h"

QT_BEGIN_NAMESPACE
namespace Ui {
    class DialogTrafficStats;
}
QT_END_NAMESPACE

class QLabel;

class DialogTrafficStats : public QDialog {
    Q_OBJECT

public:
    explicit DialogTrafficStats(QWidget* parent = nullptr);
    ~DialogTrafficStats() override;

private:
    void refresh();
    void populateProfileTable(long long fromSecs, long long toSecs);
    void populateAppTable(long long fromSecs, long long toSecs);

    long long selectedWindowSecs() const;
    long long selectedBucketSecs() const;

    // Summary tiles over the charts, and the Qt Charts views when the build has Qt Charts (else null).
    void buildDashboard();
    void setTile(int index, const QString& value, const QString& hint);
    QList<QLabel*> m_tileValues;
    QList<QLabel*> m_tileHints;
    QWidget* m_timeline = nullptr;
    QWidget* m_profileDonut = nullptr;
    QWidget* m_appDonut = nullptr;

    Ui::DialogTrafficStats* ui;
};
