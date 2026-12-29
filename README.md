# WinSubnetMap 0.1.2

Experimental Windows x64 IPv4 subnet monitor and opt-in NAT. Unsigned, untested lab build. Do not rely on it for isolation. Close console processes before upgrading. Setup starts the Local Service monitor and preserves WinSubnetMap.conf. It does not configure routes, firewall rules or Windows forwarding.

## Administrator Command Prompt

    cd /d "%ProgramFiles%\WinSubnetMap"
    WinSubnetMap version
    WinSubnetMap map Wi-Fi 10.12.0.0/16
    WinSubnetMap map Ethernet 10.13.0.0/16
    WinSubnetMap status

Each reservation must be disjoint from other reservations and existing networks. For 192.168.12.229/24 on Wi-Fi the effective alias is 10.12.12.0/24. Only this slice is active. A physical network larger than the reservation, link-local addressing, ambiguity or an offline adapter leaves that rule waiting. Use unmap followed by the adapter name to remove a rule. Edits rewrite the configuration without comments. The monitor reloads on changes. Status calculates current matches independently. Use --console to observe updates.

## Experimental live session

    WinSubnetMap enable Wi-Fi

Requires administrator privileges. Loads the bundled WinDivert driver. Keep the console open. Ctrl+C disables the session. Counters print every five seconds. Stop before editing configuration. Network change notifications end the session and require manual re-enabling. Only one foreground session should run. The service itself never enables NAT.

Use only on isolated test links. Local applications need an existing route to the alias. Only the selected active slice is intercepted. Traffic to inactive aliases is outside the filter. Choose a known reachable physical peer other than the Windows machine. For example, compare ping to 192.168.12.50 and 10.12.12.50 if .50 is a known peer. Verify both wires independently. A route lookup is not a delivery guarantee.

Optional transit syntax is enable LAN-adapter client-adapter client-IPv4. It requires existing Windows forwarding and routes toward the alias via the selected LAN and back to the client via the specified client adapter. No VPN integration is required. Only use with a trusted isolated client link. Forward capture exposes the destination index, not authenticated ingress. The client address and return route checks cannot prevent spoofing. Do not enable on untrusted networks. See docs/windivert-review.md for filtering limitations.

Live translation uses the LAN adapter address, exclusive TCP/UDP port binds and a 2048-entry table. Echo IDs are preserved. Conflicts, fragments and unsupported request protocols are dropped for intercepted aliases. State is tuple and timeout based, not full TCP tracking. No ICMP error translation, unsolicited LAN initiation, broadcast or multicast support. Active overlapping mapped links are refused. Direct physical traffic matching the same echo tuple may be ambiguous. Stopping loses state. The optional Observe.exe prints packet metadata and requires a loaded driver.

## Build and licensing

Use the official [WinDivert 2.2.2-A archive](https://github.com/basil00/WinDivert/releases/download/v2.2.2/WinDivert-2.2.2-A.zip) with SHA-256 63CB41763BB4B20F600B6DE04E991A9C2BE73279E317D4D82F237B150C5F3F15. Extract it. Run build.ps1 -WinDivert pointing at the extracted folder containing x64 and include. Uses C:\raylib\w64devkit. Run package.ps1 -WixBin pointing at WiX 3.14.1 binaries. Output is under build.

WinSubnetMap is [MIT licensed](LICENSE). The unmodified WinDivert DLL and driver are distributed under LGPLv3 with WinDivert-LICENSE.txt. [Corresponding WinDivert source and build instructions](https://github.com/basil00/WinDivert/tree/v2.2.2). The library is dynamically linked and replaceable with a compatible version. Windows driver signing requirements apply.
