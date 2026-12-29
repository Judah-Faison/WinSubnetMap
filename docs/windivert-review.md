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
