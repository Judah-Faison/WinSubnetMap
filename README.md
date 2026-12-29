# WinSubnetMap

Native C++17 Windows x64 service for researching interface-specific IPv4 subnet mapping. Target OS is Windows 10 Home x64. This first build is untested and monitor-only. It does not translate live packets, enforce isolation, add routes, install a driver or configure forwarding. Do not use it as a security boundary.

## Build

Run build.ps1 in PowerShell with w64devkit at C:\raylib\w64devkit. The default build produces build\WinSubnetMap.exe. For Observe.exe, pass -IncludeDir pointing to the folder containing the [pinned upstream header](https://raw.githubusercontent.com/basil00/WinDivert/v2.2.2/include/windivert.h). The script compiles and links only. No WinDivert components are needed for the service.

## Mapping monitor

Setup starts the monitor automatically under Local Service. With no configuration it waits. Open an administrator Command Prompt in the installation folder. For example, for two /16 physical networks:

    cd /d "%ProgramFiles%\WinSubnetMap"
    WinSubnetMap map Wi-Fi 10.12.0.0/16
    WinSubnetMap map Ethernet 10.13.0.0/16
    WinSubnetMap status

Choose virtual ranges that do not overlap physical or routed networks. Use quotes around names with spaces. Each map replaces the rule for that adapter and preserves its LAN initiation setting (default off). Use WinSubnetMap unmap Ethernet to remove one rule. A braced adapter GUID also works. CLI edits rewrite WinSubnetMap.conf beside the binary, removing comments. The monitor watches the directory and reloads changes without a restart. WinSubnetMap --console prints updates until Ctrl+C.

Status reports the Windows service state plus an independent snapshot of current matches. Each adapter waits independently while absent, offline, link-local only, ambiguous or missing a preferred source address of the requested prefix length. A /24 physical network does not match a /16 rule. The monitor rebuilds its empty flow table on changes. It does not configure forwarding or change network settings. Overlap validation currently covers configured active networks only.

## Optional observation

Observe.exe requires an already loaded WinDivert 2.2.2 driver, its matching trusted x64 WinDivert.dll beside the executable and administrator rights. Neither dependency is bundled. The observer uses sniff, receive-only and no-install flags. It prints IPv4 metadata to stdout until interrupted. Use a narrow filter on an authorized lab network. CSV output contains addresses. Example commands for later use in separate consoles:

    Observe.exe network "ip and ip.DstAddr == 10.80.1.42"
    Observe.exe forward "ip and ip.DstAddr == 10.80.1.42"

Forward IfIdx is the destination interface at capture. It cannot establish physical delivery or ingress identity. These commands do not create traffic or routes.

## Implementation status

src/nat.hpp models host-preserving translation for routed IPv4 TCP/UDP tuples, reverse lookup, bounded capacity, absolute deadlines, and rejection of mapped-to-mapped forwarding. It expects trusted, classified inputs. The service creates an empty table per snapshot. No live packet path feeds it yet. This is not a TCP state machine. Packet validation, checksums, fragmentation, ICMP, source address and port allocation, route policy and safe reinjection remain open.

See docs/feasibility.md and docs/windivert-review.md in the repository for design constraints and planned validation.

## License

[MIT](LICENSE)

## Windows installer

The x64 MSI installs the service, observer, sample configuration, README and license under Program Files\WinSubnetMap. Administrator access is required. The monitor starts at installation and at boot. Existing WinSubnetMap.conf files are preserved. No WinDivert driver or DLL is installed. Uninstall via Windows Apps. The installer leaves your custom WinSubnetMap.conf in place. Close any running console instances before upgrading.

To package, first build both binaries with build.ps1 -IncludeDir pointing to the header directory. Then run package.ps1 -WixBin pointing to the extracted [WiX 3.14.1 binaries](https://github.com/wixtoolset/wix3/releases/tag/wix3141rtm). The MSI is written to build. Increment Product Version in installer/Product.wxs for each release.

