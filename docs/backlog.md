# Implementation backlog

- [ ] Map explicitly selected IPv4 routes on adapters with a /32 address or no default gateway. Preserve host addresses and track route changes. Keep selection independent of VPN software. Evaluate WinDivert first and document any specific blocker before considering a custom driver.
  - Verify independent mappings for multiple routes on one adapter.
  - Verify translated ICMP echo and cleanup when a selected route disappears.
