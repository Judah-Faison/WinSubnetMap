# WinSubnetMap

Native C++17 Windows x64 service for researching interface-specific IPv4 subnet mapping. Target OS is Windows 10 Home x64. This first build is untested and monitor-only. It does not translate live packets, enforce isolation, add routes, install a driver or configure forwarding. Do not use it as a security boundary.

## Build

Run build.ps1 in PowerShell with w64devkit at C:\raylib\w64devkit. The default build produces build\WinSubnetMap.exe. For Observe.exe, pass -IncludeDir pointing to the folder containing the [pinned upstream header](https://raw.githubusercontent.com/basil00/WinDivert/v2.2.2/include/windivert.h). The script compiles and links only. No WinDivert components are needed for the service.

## Mapping monitor

Copy WinSubnetMap.conf.example to WinSubnetMap.conf beside the executable. Replace the example GUIDs with InterfaceGuid values from Get-NetAdapter and set nonoverlapping virtual networks. Use one row per adapter. Restart to reload edits. The last column is the proposed LAN initiation policy, currently used only by the in-memory model.

Run WinSubnetMap.exe --console for status on stderr. Ctrl+C stops the monitor. Without arguments the binary expects the Windows Service Control Manager under service name WinSubnetMap and emits debug output. No installer is included. Keep the executable and configuration in a trusted administrator-controlled directory if used as a service.

The monitor waits for all configured interfaces to be up, each with one preferred, source-eligible address matching its virtual prefix length. It discards the entire flow generation on address, route or interface notifications. This conservative behavior can interrupt unrelated flows once a live backend exists and needs review before deployment. Virtual overlap checks currently cover configured networks only.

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

The x64 MSI installs the service, observer, sample configuration, README and license under Program Files\WinSubnetMap. Administrator access is required. The service runs as Local Service with manual startup. Setup does not start it. Copy and edit the example as described above with administrator rights, then start WinSubnetMap from Services. No WinDivert driver or DLL is installed. Uninstall via Windows Apps. The installer leaves your custom WinSubnetMap.conf in place. Upgrades stop the service and require a manual restart.

To package, first build both binaries with build.ps1 -IncludeDir pointing to the header directory. Then run package.ps1 -WixBin pointing to the extracted [WiX 3.14.1 binaries](https://github.com/wixtoolset/wix3/releases/tag/wix3141rtm). The MSI is written to build. Increment Product Version in installer/Product.wxs for each release.
