#include "include/ui/setting/route/RouteFlowMap.h"

#include <QEvent>
#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QStyle>
#include <QToolTip>

#include "include/database/DatabaseManager.h"
#include "include/database/ListenersRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/database/entities/Listener.h"
#include "include/ui/setting/ThemeManager.hpp"
#include "include/ui/setting/route/RouteQuickLists.h"

namespace {
    constexpr int kMargin = 12;
    constexpr int kGutter = 48;
    constexpr int kGap = 8;
    constexpr int kRadius = 7;
    // Rules past this many fold into one "+N more" node.
    constexpr int kMaxRules = 16;

    QFont smallFont(const QFont& base) {
        QFont font = base;
        font.setPointSizeF(base.pointSizeF() * 0.86);
        return font;
    }

    QString exitKey(RouteEditor::Then then, int outboundID) {
        switch (then) {
            case RouteEditor::Then::Profile: return QStringLiteral("profile:%1").arg(outboundID);
            default: return QStringLiteral("then:%1").arg(static_cast<int>(then));
        }
    }
} // namespace

RouteFlowMap::RouteFlowMap(std::shared_ptr<Configs::RouteProfile> routeProfile, QWidget* parent)
    : QWidget(parent), profile(std::move(routeProfile)) {
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    refresh();
}

void RouteFlowMap::setDefaultOutbound(int outboundID) {
    defaultOutbound = outboundID;
    refresh();
}

void RouteFlowMap::refresh() {
    entries.clear();
    rules.clear();
    exits.clear();
    hovered = -1;
    if (profile == nullptr) return;
    const auto& settings = Configs::dataManager->settingsRepo;

    Node mainPort;
    mainPort.title = tr("Main port");
    mainPort.detail = QStringLiteral(":%1").arg(settings->inbound_socks_port);
    mainPort.tip = tr("SOCKS and HTTP on port %1, and the system proxy when it is on.").arg(settings->inbound_socks_port);
    entries << mainPort;
    if (settings->spmode_vpn) {
        Node tun;
        tun.title = tr("TUN");
        tun.detail = tr("all apps");
        tun.tip = tr("Every app's traffic, caught by the TUN interface.");
        entries << tun;
    }
    bool anyListener = false;
    for (const auto& listener : Configs::dataManager->listenersRepo->GetEnabledListeners()) {
        Node node;
        node.title = listener->DisplayName();
        node.detail = QStringLiteral(":%1").arg(listener->port);
        const QString target = RouteEditor::ProfileName(listener->targetID);
        node.tip = tr("Listener on %1:%2. Rules that say Proxy send its traffic to %3 instead.").arg(listener->listen).arg(listener->port).arg(target);
        entries << node;
        anyListener = true;
    }

    QHash<QString, int> exitOf;
    const auto exitFor = [&](RouteEditor::Then then, int outboundID, const QString& label) -> int {
        if (!RouteEditor::IsFinal(then)) return -1;
        const QString key = exitKey(then, outboundID);
        if (const auto it = exitOf.constFind(key); it != exitOf.constEnd()) return it.value();
        Node node;
        node.title = label;
        node.tone = RouteEditor::ToneOf(then);
        if (then == RouteEditor::Then::Profile && !RouteEditor::ProfileExists(outboundID)) node.tone = RouteEditor::Tone::Missing;
        if (then == RouteEditor::Then::Proxy) {
            node.tip = anyListener ? tr("The started profile; a listener's traffic goes to the listener's own profile.")
                                   : tr("The started profile.");
        }
        exits << node;
        exitOf.insert(key, static_cast<int>(exits.size() - 1));
        return static_cast<int>(exits.size() - 1);
    };

    const auto rows = RouteEditor::BuildRows(*profile);
    const auto& all = profile->Rules;
    for (int r = 0; r < rows.size(); ++r) {
        if (rules.size() == kMaxRules - 1 && rows.size() > kMaxRules) {
            Node more;
            more.title = tr("+%1 more").arg(rows.size() - r);
            more.dimmed = true;
            rules << more;
            break;
        }
        const auto& row = rows[r];
        if (row.first < 0 || row.first + row.count > all.size()) continue;
        const auto& rule = all.at(row.first);
        bool anyOn = false;
        for (int i = row.first; i < row.first + row.count; ++i) anyOn = anyOn || !all.at(i)->disabled;
        Node node;
        node.row = r;
        RouteEditor::Then then;
        QString label;
        switch (row.kind) {
            case RouteEditor::RowKind::QuickList: {
                then = RouteEditor::ThenOfList(row.list);
                label = RouteEditor::ThenLabel(then);
                const auto listEntries = QuickLists::Entries(*profile, row.first, row.count);
                node.title = tr("%1 list").arg(label);
                node.detail = QString::number(listEntries.size());
                node.tip = QuickLists::Summary(listEntries);
                node.dimmed = listEntries.isEmpty() || !anyOn;
                break;
            }
            case RouteEditor::RowKind::Endpoint:
                then = RouteEditor::ThenOf(*rule);
                label = RouteEditor::ThenLabel(*rule);
                node.title = tr("Endpoint");
                node.tip = label;
                node.dimmed = !anyOn;
                break;
            case RouteEditor::RowKind::Rule:
            default: {
                then = RouteEditor::ThenOf(*rule);
                label = RouteEditor::ThenLabel(*rule);
                const QString summary = RouteEditor::RuleSummary(*rule);
                node.title = rule->name.trimmed().isEmpty() ? summary : rule->name;
                node.tip = summary;
                node.dimmed = !anyOn;
                break;
            }
        }
        node.tone = then == RouteEditor::Then::Profile && !RouteEditor::ProfileExists(rule->outboundID) ? RouteEditor::Tone::Missing
                                                                                                         : RouteEditor::ToneOf(then);
        node.exit = exitFor(then, rule->outboundID, label);
        if (node.exit < 0) node.detail = tr("%1, then on").arg(label);
        rules << node;
    }
    Node fallback;
    const auto finalThen = RouteEditor::ThenOfOutbound(defaultOutbound);
    fallback.title = tr("Everything else");
    fallback.tone = RouteEditor::ToneOf(finalThen);
    fallback.tip = tr("The default route, set as Final Exit above.");
    fallback.exit = exitFor(finalThen, defaultOutbound, RouteEditor::ThenLabel(finalThen));
    rules << fallback;

    QList<int> counts(exits.size(), 0);
    for (const auto& node : rules) {
        if (node.exit >= 0 && !node.dimmed) ++counts[node.exit];
    }
    for (int i = 0; i < exits.size(); ++i) exits[i].detail = counts[i] == 1 ? tr("1 rule") : tr("%1 rules").arg(counts[i]);

    layoutNodes();
    updateGeometry();
    update();
}

int RouteFlowMap::nodeHeight() const {
    return fontMetrics().height() + 14;
}

QSize RouteFlowMap::sizeHint() const {
    const int most = static_cast<int>(std::max({entries.size(), rules.size(), exits.size()}));
    const int header = QFontMetrics(smallFont(font())).height() + 12;
    return {640, 2 * kMargin + header + most * (nodeHeight() + kGap)};
}

QSize RouteFlowMap::minimumSizeHint() const {
    return {420, sizeHint().height()};
}

void RouteFlowMap::layoutNodes() {
    const int avail = qMax(300, width() - 2 * kMargin - 2 * kGutter);
    const int entriesW = avail * 28 / 100;
    const int rulesW = avail * 40 / 100;
    const int exitsW = avail - entriesW - rulesW;
    const int x0 = kMargin;
    const int x1 = x0 + entriesW + kGutter;
    const int x2 = x1 + rulesW + kGutter;
    const int header = QFontMetrics(smallFont(font())).height() + 12;
    const int top = kMargin + header;
    const int step = nodeHeight() + kGap;
    const int tallest = static_cast<int>(std::max({entries.size(), rules.size(), exits.size()}));
    const auto place = [&](QList<Node>& column, int x, int w) {
        const int offset = (tallest - static_cast<int>(column.size())) * step / 2;
        for (int i = 0; i < column.size(); ++i) column[i].rect = QRect(x, top + offset + i * step, w, nodeHeight());
    };
    place(entries, x0, entriesW);
    // Rules start at the top: the fall-through line reads downwards from the first one.
    for (int i = 0; i < rules.size(); ++i) rules[i].rect = QRect(x1, top + i * step, rulesW, nodeHeight());
    place(exits, x2, exitsW);
}

QRect RouteFlowMap::visual(const QRect& rect) const {
    return QStyle::visualRect(layoutDirection(), this->rect(), rect);
}

QPointF RouteFlowMap::visual(const QPointF& point) const {
    return layoutDirection() == Qt::RightToLeft ? QPointF(width() - point.x(), point.y()) : point;
}

void RouteFlowMap::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const auto& tokens = themeManager()->tokens;
    const QFont base = font();
    const QFont small = smallFont(base);
    const QFontMetrics fm(base);
    const QFontMetrics sm(small);
    const QColor nodeFill = RouteEditor::Mix(tokens.onSurface, tokens.surface, 0.06);
    const QColor nodeBorder = RouteEditor::Mix(tokens.onSurface, tokens.surface, 0.16);
    const QColor wire = RouteEditor::Mix(tokens.onSurface, tokens.surface, 0.3);
    const Qt::Alignment leading = QStyle::visualAlignment(layoutDirection(), Qt::AlignLeft | Qt::AlignVCenter);
    const Qt::Alignment trailing = QStyle::visualAlignment(layoutDirection(), Qt::AlignRight | Qt::AlignVCenter);

    // Column headers.
    p.setFont(small);
    p.setPen(tokens.muted);
    const int headerY = kMargin;
    const auto header = [&](const QList<Node>& column, const QString& text) {
        if (column.isEmpty()) return;
        const QRect r(column.first().rect.left(), headerY, column.first().rect.width(), sm.height());
        p.drawText(visual(r), leading, sm.elidedText(text, Qt::ElideRight, r.width()));
    };
    header(entries, tr("Comes in"));
    header(rules, tr("Rules, first match wins"));
    header(exits, tr("Goes out"));

    if (rules.isEmpty()) return;
    const qreal busX = rules.first().rect.left() - 18;
    const qreal busTop = rules.first().rect.center().y();
    const qreal busBottom = rules.last().rect.center().y();

    // Entries into the top of the rules.
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(wire, 1.6));
    for (const auto& node : entries) {
        const QPointF from(node.rect.right() + 1, node.rect.center().y());
        const QPointF to(busX, busTop);
        QPainterPath path(visual(from));
        path.cubicTo(visual(QPointF((from.x() + to.x()) / 2, from.y())), visual(QPointF((from.x() + to.x()) / 2, to.y())), visual(to));
        p.drawPath(path);
    }
    // The fall-through line: a rule that does not match passes the traffic down to the next.
    p.drawLine(visual(QPointF(busX, busTop)), visual(QPointF(busX, busBottom)));
    for (const auto& node : rules) {
        const qreal y = node.rect.center().y();
        p.drawLine(visual(QPointF(busX, y)), visual(QPointF(node.rect.left() - 2, y)));
    }

    // Rules out to their exits; the hovered one stands out.
    for (int i = 0; i < rules.size(); ++i) {
        const auto& node = rules[i];
        if (node.exit < 0) continue;
        const auto& exit = exits[node.exit];
        QColor colour = RouteEditor::ColorsOf(node.tone).text;
        const bool focus = hovered == i;
        colour.setAlpha(hovered >= 0 && !focus ? 50 : (node.dimmed ? 70 : 190));
        QPen pen(colour, focus ? 2.6 : 1.6);
        if (node.dimmed) pen.setStyle(Qt::DashLine);
        p.setPen(pen);
        const QPointF from(node.rect.right() + 1, node.rect.center().y());
        const QPointF to(exit.rect.left() - 1, exit.rect.center().y());
        const qreal mid = (from.x() + to.x()) / 2;
        QPainterPath path(visual(from));
        path.cubicTo(visual(QPointF(mid, from.y())), visual(QPointF(mid, to.y())), visual(to));
        p.drawPath(path);
    }

    const auto drawBox = [&](const QRect& r, const QColor& fill, const QColor& border) {
        p.setPen(QPen(border, 1));
        p.setBrush(fill);
        p.drawRoundedRect(QRectF(visual(r)).adjusted(0.5, 0.5, -0.5, -0.5), kRadius, kRadius);
    };
    const auto drawText = [&](const QRect& r, const QString& title, const QString& detail, const QColor& titleColour, bool bold) {
        QFont titleFont = base;
        titleFont.setBold(bold);
        const QFontMetrics tm(titleFont);
        // Details are short (a port, a count): they keep their width and the title elides.
        const int detailW = detail.isEmpty() ? 0 : qMin(RouteEditor::TextWidth(sm, detail), r.width() / 2);
        const QRect titleRect = r.adjusted(0, 0, -(detailW > 0 ? detailW + 8 : 0), 0);
        p.setFont(titleFont);
        p.setPen(titleColour);
        p.drawText(visual(titleRect), leading, tm.elidedText(title, Qt::ElideRight, titleRect.width()));
        if (detailW > 0) {
            p.setFont(small);
            p.setPen(tokens.muted);
            p.drawText(visual(QRect(r.right() - detailW + 1, r.top(), detailW, r.height())), trailing, sm.elidedText(detail, Qt::ElideRight, detailW));
        }
    };

    for (const auto& node : entries) {
        drawBox(node.rect, nodeFill, nodeBorder);
        drawText(node.rect.adjusted(10, 0, -10, 0), node.title, node.detail, tokens.onSurface, false);
    }
    for (int i = 0; i < rules.size(); ++i) {
        const auto& node = rules[i];
        p.setOpacity(node.dimmed ? 0.55 : 1.0);
        const bool focus = hovered == i;
        drawBox(node.rect, focus ? RouteEditor::Mix(tokens.accent, tokens.surface, 0.14) : nodeFill, focus ? tokens.accent : nodeBorder);
        p.setPen(Qt::NoPen);
        p.setBrush(RouteEditor::ColorsOf(node.tone).text);
        p.drawRoundedRect(QRectF(visual(QRect(node.rect.left() + 4, node.rect.top() + 6, 3, node.rect.height() - 12))), 1.5, 1.5);
        int x = node.rect.left() + 14;
        if (node.row >= 0) {
            const QString number = QString::number(node.row + 1);
            const int w = sm.horizontalAdvance(QStringLiteral("00"));
            p.setFont(small);
            p.setPen(tokens.muted);
            p.drawText(visual(QRect(x, node.rect.top(), w, node.rect.height())), trailing, number);
            x += w + 8;
        }
        drawText(QRect(x, node.rect.top(), node.rect.right() - 10 - x, node.rect.height()), node.title, node.detail, tokens.onSurface,
                 node.row < 0 && !node.dimmed);
        p.setOpacity(1.0);
    }
    for (int i = 0; i < exits.size(); ++i) {
        const auto& node = exits[i];
        const auto colours = RouteEditor::ColorsOf(node.tone);
        const bool focus = hovered >= 0 && rules[hovered].exit == i;
        drawBox(node.rect, colours.fill, focus ? colours.text : colours.border);
        drawText(node.rect.adjusted(10, 0, -10, 0), node.title, node.detail, colours.text, true);
    }
}

int RouteFlowMap::ruleAt(const QPoint& pos) const {
    for (int i = 0; i < rules.size(); ++i) {
        if (visual(rules[i].rect).contains(pos)) return i;
    }
    return -1;
}

void RouteFlowMap::mouseMoveEvent(QMouseEvent* event) {
    const int at = ruleAt(event->position().toPoint());
    if (at != hovered) {
        hovered = at;
        setCursor(at >= 0 && rules[at].row >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
    QWidget::mouseMoveEvent(event);
}

void RouteFlowMap::mousePressEvent(QMouseEvent* event) {
    const int at = ruleAt(event->position().toPoint());
    if (event->button() == Qt::LeftButton && at >= 0 && rules[at].row >= 0) emit rowClicked(rules[at].row);
    QWidget::mousePressEvent(event);
}

void RouteFlowMap::leaveEvent(QEvent* event) {
    if (hovered != -1) {
        hovered = -1;
        update();
    }
    QWidget::leaveEvent(event);
}

void RouteFlowMap::resizeEvent(QResizeEvent* event) {
    layoutNodes();
    QWidget::resizeEvent(event);
}

void RouteFlowMap::changeEvent(QEvent* event) {
    if (event->type() == QEvent::FontChange || event->type() == QEvent::LayoutDirectionChange) {
        layoutNodes();
        updateGeometry();
    }
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange) update();
    QWidget::changeEvent(event);
}

bool RouteFlowMap::event(QEvent* event) {
    if (event->type() == QEvent::ToolTip) {
        auto* help = static_cast<QHelpEvent*>(event);
        const QPoint pos = help->pos();
        const auto find = [&](const QList<Node>& column) -> const Node* {
            for (const auto& node : column) {
                if (visual(node.rect).contains(pos)) return &node;
            }
            return nullptr;
        };
        const Node* node = find(entries);
        if (node == nullptr) node = find(rules);
        if (node == nullptr) node = find(exits);
        if (node != nullptr && !node->tip.isEmpty()) QToolTip::showText(help->globalPos(), node->tip, this);
        else QToolTip::hideText();
        return true;
    }
    return QWidget::event(event);
}
