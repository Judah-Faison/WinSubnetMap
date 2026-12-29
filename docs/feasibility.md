# WinSubnetMap feasibility review

Research only. No backend, protocol scope or routing policy has been approved. Target a native C++ service on Windows 10 Home x64, independent of VPN software.

## The decisive test

Put 192.168.1.42 on each of two isolated /24 LANs. Illustrative aliases 10.80.1.42 and 10.80.2.42 preserve the host bits. After translation both destinations are identical. A flow table can remember the intended adapter, but the transmission path must enforce that choice.

[WinDivert documentation, sections on WinDivertSend and known issues](https://reqrypt.org/windivert-doc.html) says outbound injection ignores IfIdx and SubIfIdx. It also warns against combining the forward layer with Windows NAT. WinDivert supports Windows 10 and requires privileged driver access. Home x64 behavior remains untested. Treat local traffic and routed transit as separate cases.

For transit, [WFP forward injection](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/fwpsk/nf-fwpsk-fwpsinjectforwardasync0) exposes a destination interface. A custom callout would add kernel code, signing and servicing costs. This API alone does not establish local application support. Investigate only with approval.

## Questions that change the design

- Which clients need access, Windows applications, routed peers, or both? How do peers route the aliases to this service?
- Can LAN hosts initiate new flows? If so, define allowed destinations and a return route. Without a route back to remote clients, source translation may be needed and would hide client identities.
- Can the Windows adapters themselves hold identical addresses? Are equal-length IPv4 prefixes sufficient? A smaller virtual address space cannot represent every physical host uniquely.

## Candidate safeguards and acceptance criteria

- Keep interface identity in the reverse lookup alongside protocol and translated endpoints. Test simultaneous identical ports and remote addresses on both LANs. Check for collisions with local sockets. Bound state and define expiry, exhaustion and restart behavior.
- Use [IP Helper address notifications](https://learn.microsoft.com/en-us/windows/win32/api/netioapi/nf-netioapi-notifyunicastipaddresschange) alongside route and interface changes to trigger a fresh snapshot. Reject conflicting aliases. Invalidate affected state before reusing a mapping. Verify adapter identity after reconnect.
- Capture on both physical links with distinguishable responders. Reverse route preference, unplug one adapter, renew DHCP, sleep/resume and stop the service. Require zero wrong-link packets, including during transitions. Verify firewall enforcement and that unrelated traffic remains unaffected. Test service failure separately because an inactive process cannot enforce policy.
- Before release, exercise TCP teardown, UDP expiry, ICMP errors with embedded headers, fragmentation, MTU limits and checksum offload for supported protocols. Measure throughput, latency, CPU, memory and drops under sustained load on the target edition.
