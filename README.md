# WinSubnetMap 0.1.4

Experimental build for Windows 10/11 x64. Single active LAN, for trusted lab networks. Windows IP forwarding is never changed by the program.

## Install and set up a gateway

Download **WinSubnetMap-0.1.4-x64.msi** from the [v0.1.4 release](https://github.com/Judah-Faison/WinSubnetMap/releases/tag/v0.1.4) on the gateway PC. Check its SHA-256 against the release checksum, then run the installer as an administrator. No build tools are required. The service runs as LocalSystem. A fresh installation starts with NAT disabled. Upgrades retain the previous gateway policy and may resume forwarding. Back up WinSubnetMap.conf and record the current policy before upgrading.

For a single remote client, first connect the tunnel. In an elevated Windows PowerShell window on the gateway, check the interface names, addresses and existing forwarding state.

    Set-Location "$env:ProgramFiles\WinSubnetMap"
    .\WinSubnetMap.exe version
    Get-NetIPAddress -AddressFamily IPv4 | Format-Table InterfaceAlias,IPAddress,PrefixLength
    Get-NetIPInterface -AddressFamily IPv4 | Format-Table InterfaceAlias,Forwarding

Example for a Wi-Fi LAN of 192.168.1.0/24, a client interface named campground and one authorized tunnel client at 10.11.11.2. Substitute your own values and choose an unused virtual subnet. Enabling IPv4 forwarding affects other traffic on that interface. Review the firewall and use only trusted client links.

    Set-NetIPInterface -InterfaceAlias "campground" -AddressFamily IPv4 -Forwarding Enabled
    .\WinSubnetMap.exe map Wi-Fi 10.10.13.0/24
    .\WinSubnetMap.exe enable Wi-Fi campground 10.11.11.2
    Start-Sleep -Seconds 3
    .\WinSubnetMap.exe status

Check for an active mapping and the intended client. On the client, route 10.10.13.0/24 through the tunnel toward this gateway. For WireGuard, include the virtual subnet in the appropriate peer's AllowedIPs while retaining existing entries. A hub must also route the virtual subnet to the gateway peer. Confirm the gateway has a return route to the client. Test from the client with ping 10.10.13.1 if the LAN router answers ping. Check counters on the gateway with .\WinSubnetMap.exe stats.

To stop the mapping, run .\WinSubnetMap.exe disable and then .\WinSubnetMap.exe unmap Wi-Fi. Remove the client route you added. If you enabled forwarding solely for this test and it was previously disabled, restore it with Set-NetIPInterface -InterfaceAlias "campground" -AddressFamily IPv4 -Forwarding Disabled.

Windows 11 local-client TCP, UDP and ICMP echo tests passed during development. Windows 10 and remote tunnel forwarding still need end-to-end validation.

## Split development mode

Build the service and installer once on the development PC. From a normal PowerShell terminal in the repo, adjust the WinDivert and WiX paths if necessary.

    .\build.ps1 -WinDivert ..\wd\WinDivert-2.2.2-A -OutDir "$PWD\build\devhost"
    .\package.ps1 -WixBin ..\wix -BuildDir build\devhost
    .\install-dev.ps1 -Adapter Wi-Fi -Prefix 10.10.13.0/24

Approve the Windows Installer prompt locally. The development installer command provisions the local account SID, LAN GUID and private test reservation. A fresh MSI install without these properties leaves the engine channel disabled. Use a trusted admin-controlled installation folder. In-place upgrades preserve the saved gateway policy and existing development authorization. Explicit development installer arguments override the corresponding saved settings. An enabled policy may resume as soon as the service starts. Uninstalling before reinstalling removes the saved registry settings. Host, driver or authorization changes require administrator approval. No Windows app is launched remotely at login.

Routine engine builds and runs use a normal terminal:

    .\build-engine.ps1
    .\build\engine\WinSubnetMap.exe run Wi-Fi 10.10.13.0/24

Use Ctrl+C to stop. In a second terminal use:

    .\build\engine\WinSubnetMap.exe status
    .\build\engine\WinSubnetMap.exe stats

The run command selects the effective slice of the approved reservation. The LocalSystem service waits for the engine, validates the active adapter, installs the temporary route and filtering rules, and loads WinDivert. Status must show active before tests. Disconnecting tears down the mapping and resets flows. A lost link or host error can require relaunching the engine. Windows may keep a local broadcast /32. A terminated host can leave its temporary route for up to 90 seconds.

The host never loads code from the build directory. A local-only named pipe grants data access to the configured Windows user and SYSTEM. Any program running as that user can request the approved mapping, inspect its flow metadata or deny translations. The host passes fixed-size packet metadata, never payloads. The engine tracks flow state, computes translated tuples and chooses lifetimes. The host validates both directions against independently held socket reservations, recomputes checksums and injects the packet. The channel cannot carry commands, file paths or arbitrary packets. Exchanges are serialized with timeouts. Throughput and isolation need further testing.

To exercise two non-elevated restarts with the host idle, run tests\restart.ps1. Add -DnsTarget 10.10.13.1 only on a lab network where the mapped gateway answers DNS. The test terminates only the engines it starts. Run .\tests\offline.ps1 to build and check the engine and a dedicated local pipe without network access or elevation.

## Legacy administrator mode

The full build keeps the original WinSubnetMap command line. Administrative commands and --console start the adjacent WinSubnetMapHost.exe with the current privileges. The run, status and stats commands use the host on standard installations and when an administrator policy is active. Otherwise a development installation uses the unprivileged engine. A saved administrator policy takes precedence over development sessions. Disable it before using the unprivileged engine. The following examples use an administrator Command Prompt.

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

See the [implementation backlog](docs/backlog.md) and [Windows 11 lab checklist](docs/windows-11-lab.md). Observe.exe prints matching packet metadata with an already loaded driver.

## Build and licensing


Use the official [WinDivert 2.2.2-A archive](https://github.com/basil00/WinDivert/releases/download/v2.2.2/WinDivert-2.2.2-A.zip) with SHA-256 63CB41763BB4B20F600B6DE04E991A9C2BE73279E317D4D82F237B150C5F3F15. Extract it. Run build.ps1 -WinDivert pointing at the extracted folder containing x64 and include. Uses C:\raylib\w64devkit. Run package.ps1 -WixBin pointing at WiX 3.14.1 binaries. Output is under build.

WinSubnetMap is [MIT licensed](LICENSE). The unmodified WinDivert DLL and driver are distributed under LGPLv3 with WinDivert-LICENSE.txt. [Corresponding WinDivert source and build instructions](https://github.com/basil00/WinDivert/tree/v2.2.2). The library is dynamically linked and replaceable with a compatible version. Windows driver signing requirements apply.
