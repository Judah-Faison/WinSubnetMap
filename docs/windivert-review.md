# WinDivert 2.2.2 source review

Status: source inspection only. No backend selection or Windows test results.

| Path | Observation | Implication |
| --- | --- | --- |
| Local outbound | [Driver send branch](https://github.com/basil00/WinDivert/blob/v2.2.2/sys/windivert.c#L4984-L4990) passes no interface index to network send. | Changing IfIdx cannot pin local transmission. |
| Forward capture | [IPv4 classification](https://github.com/basil00/WinDivert/blob/v2.2.2/sys/windivert.c#L3546-L3560) reports the destination interface and skips fragment groups. | A client-bound packet from either LAN may have the same reported interface. Do not infer ingress from this field. Test fragments separately. |
| Forward injection | [Driver forward branch](https://github.com/basil00/WinDivert/blob/v2.2.2/sys/windivert.c#L4975-L4983) supplies IfIdx to [WFP](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/fwpsk/nf-fwpsk-fwpsinjectforwardasync0). | An explicit destination interface is possible here. Actual delivery to the selected neighbor after translation remains unverified. |

Microsoft documents that forward-injected traffic receives no further WFP filtering. Do not rely on a later firewall pass. Require evidence that policy covers translated destinations and LAN isolation before injection. Moving local packets into the forward path is not an approved substitute for local send.

## Proposed evaluation order

1. On isolated Windows 10 Home x64 hardware confirm both adapters can use the same address with distinct neighbors at the same peer IP. Capture independently on both links.
2. For transit, verify egress when the selected link conflicts with route preference. Then send simultaneous identical UDP tuples from both LANs toward the same client. Require evidence of ingress identity before translation. Distinct translated ports might distinguish established replies but cannot classify identical new LAN-originated flows.
3. For local apps, require correct delivery and socket replies without modifying the app. Test route changes and loss of the intended adapter. Fail if a packet reaches the other LAN.
4. Verify denied traffic, fragments and service failure never cross LANs. Test with LAN initiation off and on. Treat any ambiguous packet as unsafe to forward.

If the necessary identity or policy enforcement is unavailable, investigate a narrowly scoped WFP callout before committing to an implementation. No assumption that a custom driver solves every case.

## Decision criteria before considering a custom driver

Prefer stock WinDivert plus built-in Windows facilities. A failed test rejects that particular path. It does not authorize a driver or a reduced feature set.

### First experiment: routed clients, LAN initiation off

Use isolated LANs A and B with adapters both .10 and peers both .42 on 192.168.1.0/24. A separate client routes 10.80.1.0/24 and 10.80.2.0/24 via the service. Configure test routes for each virtual prefix toward the corresponding adapter before translation. Verify actual forward capture IfIdx for each alias. Preserve the selected index while rewriting .42. Compare against a control with reversed physical route metrics. Never change shared physical routes per flow.

The [public API](https://reqrypt.org/windivert-doc.html) does not promise outbound index selection. The pinned forward branch is evidence for a test, not a supported guarantee. Verify neighbor resolution on both wires including cold caches. A result dependent on driver internals requires version pinning and regression testing before release.

Test source translation to .10 with distinct allocated source ports for otherwise identical TCP and UDP flows. Check whether replies addressed to .10 appear as local inbound with the correct arrival index. Require both the expected link and live translation state. Test return delivery to the routed client separately because these replies now enter the local path. Avoid collisions with host sockets. This option hides client addresses and needs approval. Ports cannot distinguish noninitial fragments or unsolicited first packets.

### Second experiment: unmodified local applications

Test simultaneous connections to both aliases with the same local source address. A virtual route can influence initial selection. [GetBestRoute2](https://learn.microsoft.com/en-us/windows/win32/api/netioapi/nf-netioapi-getbestroute2) reports a route but cannot force a subsequent send. Check ordinary network injection after translation first. If it follows the preferred physical route, evaluate a separate forward injection handle in isolation. Require correct local socket delivery, firewall behavior, TTL, ICMP errors and no packet escape on service failure. Do not infer success from a send completion.

[IP_UNICAST_IF](https://learn.microsoft.com/en-us/windows/win32/winsock/ipproto-ip-socket-options) can steer sockets owned by a relay. It cannot steer arbitrary intercepted packets. A TCP/UDP relay changes transport semantics and is only a fallback for an explicitly narrowed scope.

### Third experiment: LAN initiation on

Send identical first datagrams from both .42 peers to the same routed client. If both appear with only the same destination index, the forward record cannot distinguish them. Timing, MAC cache guesses and per-interface handles filtering that same field add no information. Check for an earlier supported observation carrying authoritative ingress identity. Do not assume NETWORK captures transit packets. Test routed and local destinations separately.

Possible concessions for review: allow initiation on only one LAN with independently enforced ingress restrictions, or use distinct per-LAN destination aliases for clients with ingress validation. Both change policy or routing. Neither is approved. Disabling LAN initiation alone does not resolve local egress or isolation.

### Independent isolation checks

Evaluate built-in [WFP filtering conditions](https://learn.microsoft.com/en-us/windows/win32/fwp/filtering-conditions-available-at-each-filtering-layer) for blocking LAN-to-LAN forwarding before translation and while the service is stopped. Filters can deny traffic but do not add metadata to WinDivert records. Test ordering with WinDivert active. Never assume a later filter sees forward injection. Reject LAN-originated requests to every mapped alias before translation. Test both directions, normal routing and service crashes. Verify behavior with other installed networking components because [the maintainer reports path changes](https://github.com/basil00/WinDivert/issues/281).

### Escalation gate

Only reconsider kernel work for a retained requirement with a demonstrated gap. Record OS build, driver version, route table, synchronized captures on each link, observed layer and indexes, expected versus actual delivery, and the least disruptive concession. Repeat after DHCP renewal, metric reversal, adapter replacement and service restart. One misdelivery fails isolation. Missing evidence means unresolved.

- If only ingress identity fails, [WFP exposes both indexes](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/fwpsk/ne-fwpsk-fwps_fields_ipforward_v4_). Investigate an upstream WinDivert enhancement before maintaining a driver fork. A private fork still incurs driver signing and maintenance.
- If physical egress fails, compare unique adapter addresses while keeping duplicate peer addresses. If that fails too, dropping identical adapter addresses is insufficient. A wrapper around the same WFP injection call is not an answer without independent evidence.
- If only fail-closed isolation fails, assess persistent OS filters and route ownership before proposing a kernel enforcement component.
- If Windows cannot maintain the duplicate local addresses even without translation, investigate address configuration first. A packet driver alone cannot guarantee host address ownership.
