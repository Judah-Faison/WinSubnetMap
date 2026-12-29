# WinSubnetMap 0.1.3

Local Windows x64 gateway candidate. Untested. Use an isolated lab with console access. This release supports **one selected LAN** and local applications, optionally with a client network on a separate adapter. The MSI starts a LocalSystem service. NAT is disabled on a clean installation. Enabling it loads WinDivert and creates temporary routing and filtering state. The service never enables Windows IP forwarding or changes firewall profiles.

## Portable local test

From the build directory beside WinDivert.dll and WinDivert64.sys, run WinSubnetMap.exe run Wi-Fi 10.32.4.0/24 in an elevated console. This uses no application installer, configuration file or saved service policy. WinDivert still loads its driver. Keep the console open. Ctrl+C ends the session and requests route cleanup. Do not run alongside another gateway session.

## Administrator Command Prompt

    cd /d "%ProgramFiles%\WinSubnetMap"
    WinSubnetMap version
    WinSubnetMap map Wi-Fi 10.12.0.0/16
    WinSubnetMap map Ethernet 10.13.0.0/16
    WinSubnetMap enable Wi-Fi
    WinSubnetMap status
    WinSubnetMap stats
    WinSubnetMap disable

Map saves a GUID and a virtual reservation in WinSubnetMap.conf next to the executable. Quote adapter names containing spaces. Use unmap followed by the adapter name to remove a rule. Disable before removing an enabled rule. CLI edits rewrite the file without comments. The trailing on/off field is reserved and does not authorize LAN-initiated connections. The --console command watches mapping discovery only.

For 192.168.12.229/24 on Wi-Fi, the active slice is 10.12.12.0/24. A larger physical network than the reservation, link-local addressing, ambiguity or a disconnected link leaves a rule waiting. Inactive slices are outside interception. Use dedicated reservations disjoint from other networks, including aggregate routes. Only unicast host ranges through /30 are eligible for NAT.

Enable and disable update the machine policy in HKLM\SOFTWARE\WinSubnetMap. The service reconciles it within about two seconds and after network notifications. Check status for actual activation. Closing the shell does not disable NAT. Policy survives reboot. Uninstallation removes policy and leaves the mapping file. Session counters reset on reactivation. The volatile Runtime subkey contains the last service report.

## Routed mode

    WinSubnetMap enable Wi-Fi campground 10.11.11.2
    WinSubnetMap enable Wi-Fi campground 10.11.11.0/24

These are alternatives. A single IP selects one client. A CIDR allows multiple clients on the designated interface. Each enable replaces the previous policy. Routed mode includes local access. Windows IPv4 forwarding on the client adapter must already be configured separately. Clients need a route to the virtual slice through the Windows gateway, and Windows needs a return route for each client through the named interface. Use authenticated, trusted client links. Source address checks cannot distinguish spoofing on that link.

The gateway installs a dynamic Windows Filtering Platform inbound block for unexpected alias arrivals, opens WinDivert filters, then creates a temporary alias route via the IPv4 gateway of the selected LAN. It refuses existing competing exact or more-specific routes and ambiguous LANs. Route lifetime is requested as 90 seconds with 30-second renewals. Normal shutdown attempts to remove only the matching route. A changed mapping, failed worker or lost dependency triggers reevaluation and discards affected state. Changes can interrupt connections.

## Limits

Only IPv4 TCP, UDP and echo requests with matching replies. The gateway uses the LAN address, exclusive port reservations and translated echo identifiers. Maximum 4096 entries. Timeouts and TCP flag tracking are not a full TCP state machine. No fragment translation, ICMP error translation, unsolicited LAN initiation, simultaneous mapped LAN forwarding or identical physical network support. Windows routing outside active aliases is not controlled. Route checks cannot guarantee physical delivery. Filter ordering, conflict handling, crash cleanup and isolation require lab verification. Do not rely on this candidate as a firewall.

See [Windows 11 lab checklist](docs/windows-11-lab.md). Observe.exe prints matching packet metadata with an already loaded driver.

## Build and licensing


Use the official [WinDivert 2.2.2-A archive](https://github.com/basil00/WinDivert/releases/download/v2.2.2/WinDivert-2.2.2-A.zip) with SHA-256 63CB41763BB4B20F600B6DE04E991A9C2BE73279E317D4D82F237B150C5F3F15. Extract it. Run build.ps1 -WinDivert pointing at the extracted folder containing x64 and include. Uses C:\raylib\w64devkit. Run package.ps1 -WixBin pointing at WiX 3.14.1 binaries. Output is under build.

WinSubnetMap is [MIT licensed](LICENSE). The unmodified WinDivert DLL and driver are distributed under LGPLv3 with WinDivert-LICENSE.txt. [Corresponding WinDivert source and build instructions](https://github.com/basil00/WinDivert/tree/v2.2.2). The library is dynamically linked and replaceable with a compatible version. Windows driver signing requirements apply.
