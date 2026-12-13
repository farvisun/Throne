#include "include/stats/connections/ConnectionLog.hpp"

#include <QRegularExpression>

namespace Stats::ConnectionLog {
    namespace {
        // sing-box's prefix: optional timestamp, the level and counter, "[id duration]", then "component: ".
        const QRegularExpression &linePattern() {
            static const QRegularExpression re(QStringLiteral(
                R"re(^((?:[+-]\d{4} \S+ \S+ )?INFO(?:\[\d+\])? \[\d+ [^\]]*\] )([a-z][\w-]*(?:/[\w-]+)?(?:\[[^\]]*\])?): (.*)$)re"));
            return re;
        }

        const QRegularExpression &inboundMessage() {
            static const QRegularExpression re(QStringLiteral(R"re(^(?:\[[^\]]*\] )?inbound (?:packet )?connection (?:from|to) )re"));
            return re;
        }

        const QRegularExpression &outboundMessage() {
            static const QRegularExpression re(QStringLiteral(R"re(^outbound (?:packet )?connection to )re"));
            return re;
        }

        // routelog.Line: "connection [process ]source → destination[ network][ via outbound][ on inbound]".
        const QRegularExpression &routeMessage() {
            static const QRegularExpression re(QStringLiteral(
                R"re(^connection (?:(.+?) )?(\S+) → (\S+)(?: (tcp|udp))?(?: via (\S+))?(?: on (\S+))?$)re"));
            return re;
        }

        QString outboundLabel(const QString &tag, const Names &names) {
            if (const auto it = names.outbounds.constFind(tag); it != names.outbounds.cend() && !it->isEmpty()) return *it;
            if (tag == QLatin1String("direct")) return QStringLiteral("Direct");
            if (tag == QLatin1String("block")) return QStringLiteral("Block");
            return tag;
        }
    } // namespace

    bool IsCovered(const QString &line) {
        if (!line.contains(QLatin1String("connection")) && !line.contains(QLatin1String("process")) && !line.contains(QLatin1String("found user"))) {
            return false;
        }
        const auto match = linePattern().match(line);
        if (!match.hasMatch()) return false;
        const auto component = match.capturedView(2);
        const auto message = match.captured(3);
        if (component.startsWith(u"inbound/") || component.startsWith(u"endpoint/")) {
            if (inboundMessage().match(message).hasMatch()) return true;
        }
        if (component.startsWith(u"outbound/") || component.startsWith(u"endpoint/")) {
            if (outboundMessage().match(message).hasMatch()) return true;
        }
        if (component == u"router") {
            return message.startsWith(QLatin1String("failed to search process")) || message.startsWith(QLatin1String("found process path"))
                   || message.startsWith(QLatin1String("found user"));
        }
        return false;
    }

    bool Rewrite(QString &line, const Names &names) {
        if (!line.contains(QLatin1String("route: connection "))) return false;
        const auto match = linePattern().match(line);
        if (!match.hasMatch() || match.capturedView(2) != u"route") return false;
        const auto route = routeMessage().match(match.captured(3));
        if (!route.hasMatch()) return false;

        // The app says more than its loopback port; a LAN client is only known by its address.
        QString text = match.captured(1);
        text += route.capturedLength(1) > 0 ? route.captured(1) : route.captured(2);
        const auto inbound = route.captured(6);
        if (!inbound.isEmpty() && inbound != QLatin1String("mixed-in") && inbound != QLatin1String("tun-in")) {
            text += QStringLiteral(" [%1]").arg(names.inbounds.value(inbound, inbound));
        }
        text += QStringLiteral(" → ") + route.captured(3);
        if (route.captured(4) == QLatin1String("udp")) text += QStringLiteral(" (udp)");
        if (route.capturedLength(5) > 0) text += QStringLiteral(" via ") + outboundLabel(route.captured(5), names);
        line = text;
        return true;
    }
} // namespace Stats::ConnectionLog
