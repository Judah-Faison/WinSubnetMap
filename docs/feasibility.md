# WinSubnetMap feasibility review

Research only. Backend and routing policy remain open. Target a native C++ service on Windows 10 Home x64, independent of VPN software.

## The decisive test

Put 192.168.1.42 on each of two isolated /24 LANs. Illustrative aliases 10.80.1.42 and 10.80.2.42 preserve the host bits. After translation both destinations are identical. A flow table can remember the intended adapter, but the transmission path must enforce that choice.

[WinDivert documentation, sections on WinDivertSend and known issues](https://reqrypt.org/windivert-doc.html) says outbound injection ignores IfIdx and SubIfIdx. It also warns against combining the forward layer with Windows NAT. WinDivert supports Windows 10 and requires privileged driver access. Home x64 behavior remains untested. Treat local traffic and routed transit as separate cases.

For transit, [WFP forward injection](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/fwpsk/nf-fwpsk-fwpsinjectforwardasync0) exposes a destination interface. A custom callout would add kernel code, signing and servicing costs. This API alone does not establish local application support. Investigate only with approval.

## Confirmed initial requirements

- Support connections from local applications and routed clients. Use IPv4 with equal-length physical and virtual prefixes and preserve host bits.
- Support identical Windows adapter addresses on isolated links, including simultaneous access to identical peer addresses. Adapt automatically to network changes.
- Always translate replies to permitted flows. Provide a toggle for new connections initiated by physical LAN hosts if feasible. Default, scope and treatment of existing sessions when disabled remain open.
- Keep mapped physical LANs isolated from each other. The service must never forward traffic from one mapped LAN to another, even with LAN initiation enabled. Test A to B and B to A using virtual destinations with the toggle both on and off. Verify no packet exits the opposite link.
- Prefer leaving physical devices and gateways unchanged. Allow routing configuration when necessary. This is a deployment preference, not a requirement for every topology.

## Remaining feasibility questions

Repeat the decisive test with both adapters assigned 192.168.1.10. First verify Windows accepts both addresses and each link resolves its own .42 neighbor. Test local and forwarded flows independently. A successful send or a route lookup alone cannot establish physical delivery. Microsoft recommends the interface index supplied at classification for WFP forward injection. Arbitrary redirection remains unproven.

For LAN initiation, consider .42 on LAN A contacting a routed client at 10.90.0.8. The first packet must reach the service via a gateway or route. The client should see 10.80.1.42 and return traffic via the service. If the LAN cannot route to the client, enabling a toggle alone cannot supply reachability. Check existing routes first. If traffic would go elsewhere, evaluate a route for the specific client prefix on the existing gateway or initiating device via the Windows host. Test that the resulting path preserves LAN isolation.

For routed client connections toward a LAN host, source translation to the Windows adapter address could bring replies back without LAN changes. The LAN host would see the adapter address and lose the original client IP. This tradeoff needs approval. Test with unchanged LAN settings first, then compare with a routed return path that preserves client identity.

Proposed policy for review: default off per mapping, permit only explicitly configured destination prefixes, and retain established sessions until normal expiry. Test both toggle states with simultaneous matching flows on separate links.

## Candidate safeguards and acceptance criteria

- Keep interface identity in the reverse lookup alongside protocol and translated endpoints. Test simultaneous identical ports and remote addresses on both LANs. Check for collisions with local sockets. Bound state and define expiry, exhaustion and restart behavior.
- Use [IP Helper address notifications](https://learn.microsoft.com/en-us/windows/win32/api/netioapi/nf-netioapi-notifyunicastipaddresschange) alongside route and interface changes to trigger a fresh snapshot. Reject conflicting aliases. Invalidate affected state before reusing a mapping. Verify adapter identity after reconnect.
- Capture on both physical links with distinguishable responders. Reverse route preference, unplug one adapter, renew DHCP, sleep/resume and stop the service. Require zero wrong-link packets, including during transitions. Verify firewall enforcement and that unrelated traffic remains unaffected. Test service failure separately because an inactive process cannot enforce policy.
- Before release, exercise TCP teardown, UDP expiry, ICMP errors with embedded headers, fragmentation, MTU limits and checksum offload for supported protocols. Measure throughput, latency, CPU, memory and drops under sustained load on the target edition.
