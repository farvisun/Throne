#pragma once

#include <QList>
#include <QString>

namespace Configs
{
    enum class RouteRuleOriginKind {
        ProfileRule,
        RawRule,
        XrayBridge,
        ExtraCore,
        SystemDns,
        Sniff,
        Resolve,
        DnsHijack,
        DnsInboundReject,
        AdBlock,
        EndpointGate,
        L3Bridge,
        TunnelGate,
        BlockFinal,
        // A copy of a rule sending to "proxy", aimed at a listener's own target instead.
        ListenerCopy,
        // What a listener's traffic matching no rule takes in place of the route's final; name is the listener tag.
        ListenerFinal,
    };

    // profileRule indexes RouteProfile::Rules, or a raw profile's rules array; name is the rule's name, or the aux tag for EndpointGate.
    struct RouteRuleOrigin {
        RouteRuleOriginKind kind = RouteRuleOriginKind::ProfileRule;
        int profileRule = -1;
        QString name;
    };
}
