#pragma once

#include <QWidget>

#include <memory>

#include "include/ui/setting/route/RouteEditorCommon.h"

// The Rules tab's overview while no rule is selected: where traffic comes in (the main port, TUN, each listener), the
// rules it meets in order, and the exit each rule sends it to. Read-only; clicking a rule asks to edit it.
class RouteFlowMap : public QWidget {
    Q_OBJECT

public:
    explicit RouteFlowMap(std::shared_ptr<Configs::RouteProfile> profile, QWidget* parent = nullptr);

    // Re-reads the profile's rules, the listeners and the settings.
    void refresh();
    void setDefaultOutbound(int outboundID);

    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;

signals:
    // A row of RouteEditor::BuildRows(profile).
    void rowClicked(int row);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;
    bool event(QEvent* event) override;

private:
    struct Node {
        QString title;
        QString detail; // muted, after the title
        QString tip;
        RouteEditor::Tone tone = RouteEditor::Tone::Neutral;
        bool dimmed = false;
        int row = -1;  // rules: the list row; -1 for the "more" node
        int exit = -1; // rules: index into exits, -1 when matching goes on
        QRect rect;    // laid out left to right; mirrored when painted
    };

    void layoutNodes();
    [[nodiscard]] QRect visual(const QRect& rect) const;
    [[nodiscard]] QPointF visual(const QPointF& point) const;
    [[nodiscard]] int ruleAt(const QPoint& pos) const;
    [[nodiscard]] int nodeHeight() const;

    std::shared_ptr<Configs::RouteProfile> profile;
    int defaultOutbound = Configs::proxyID;
    QList<Node> entries;
    QList<Node> rules;
    QList<Node> exits;
    int hovered = -1;
};
