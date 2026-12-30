# WinSubnetMap 0.1.3 Windows 11 lab checklist

This checklist covers the legacy administrator path. For split mode use tests\restart.ps1. Use a disposable isolated network, an elevated PowerShell window and local console access. Keep unrelated adapters disconnected and avoid production routes.

1. Record the existing service account, IPv4 routes, interface forwarding state and mapping file before upgrading. Stop any previous foreground gateway. Install the local MSI. Check the version, account and initial disabled state.

       cd "$env:ProgramFiles\WinSubnetMap"
       .\WinSubnetMapHost version
       Get-CimInstance Win32_Service -Filter "Name='WinSubnetMap'" | Select-Object StartName,State,PathName
       .\WinSubnetMapHost status
       Get-NetIPInterface -AddressFamily IPv4 | Select-Object InterfaceAlias,Forwarding

2. Example LAN is Wi-Fi 192.168.12.0/24 with a separate test peer .50. Substitute real lab addresses. Verify the physical peer responds before testing its alias. Use an existing known TCP service and UDP responder. Never use the gateway's own address as the peer.

       .\WinSubnetMapHost map Wi-Fi 10.12.0.0/16
       .\WinSubnetMapHost enable Wi-Fi
       .\WinSubnetMapHost status
       Get-NetRoute -DestinationPrefix 10.12.12.0/24
       ping 10.12.12.50
       .\WinSubnetMapHost stats

   Wait for active state before generating traffic. Compare request and reply counts, packet captures on each physical link and application responses. Confirm translated traffic uses the LAN address. Check after two minutes that the route remains and the session did not restart.

3. Routed test requires separately configured forwarding and client routes. With forwarding off, expect waiting and no change to the Windows setting. With prerequisites already met, use the actual test client adapter and authorized prefix.

       .\WinSubnetMapHost enable Wi-Fi campground 10.11.11.0/24
       .\WinSubnetMapHost status

   From two permitted clients test simultaneous echo, TCP and UDP to the same known peer. Confirm replies go to the right client and an unauthorized interface or source cannot reach the peer through the alias. Verify an existing unrelated session remains unaffected. Reject any wrong-link traffic.

4. Disconnect and reconnect the LAN, then switch its subnet. Check old routes disappear, new aliases become active, and stale flows do not cross networks. Repeat after reboot and with a preexisting conflicting route. Conflicting routes must survive unchanged. Check the disabled state after cleanup.

       .\WinSubnetMapHost disable
       .\WinSubnetMapHost status
       Get-NetRoute -AddressFamily IPv4
       Get-NetIPInterface -AddressFamily IPv4 | Select-Object InterfaceAlias,Forwarding

   Wait for disabled status. Compare with baseline. If service cleanup fails, stop the service and inspect route ownership before any manual changes. Record the version, status, stats, observed routes, error codes and first failing step. Do not publish packet captures or private network details.
