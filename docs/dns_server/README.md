<!--
Copyright (c) 2025 HIGH CODE LLC

TentacleOS is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

TentacleOS is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.
-->

# DNS Server Service Component

This component implements a lightweight DNS server optimized for "Evil Twin" and Captive Portal applications. It intercepts DNS queries and, like a real captive portal, hijacks them to the device's own IP address so all traffic funnels to the local web server. The Android HTTPS probe hosts `www.google.com` and `play.googleapis.com` are answered with `NXDOMAIN` on purpose (see [Captive-portal detection strategy](#captive-portal-detection-strategy)); the cleartext probe host remains resolvable so its HTTP request can expose the portal.

## Overview

- **Location:** `components/Service/dns_server/`
- **Main Header:** `include/dns_server.h`
- **Socket Type:** UDP Port 53
- **Response Strategy:** Authoritative (AA=1), Recursive (RA=0). `NOERROR` with an A record pointing at the AP for every name, except the HTTPS-probe hosts which get `NXDOMAIN` (RCODE 3).
- **Dependencies:** `lwip/sockets`, `esp_netif`

## Key Features

- **Dynamic IP Resolution:** Automatically detects the current Access Point IP address using `esp_netif_get_ip_info`, ensuring correct redirection even if the network configuration changes.
- **Robust Parsing:** Implements a safe DNS name parser (`parse_dns_name`) to validate queries and prevent buffer overflows.
- **Evil Twin Optimization:** Uses specific DNS flags (`0x8500`) to mark responses as "Authoritative". This forces client devices (especially modern Android/iOS) to accept the redirection faster, improving Captive Portal detection.
- **HTTPS-probe carve-out:** `www.google.com` and `play.googleapis.com` (Android/Samsung HTTPS connectivity probes) are answered with `NXDOMAIN` instead of the AP IP. Hijacking them would make the phone's TLS connect to the AP on `:443` get an instant RST. Failing these DNS lookups lets the cleartext probe and DHCP portal signal remain usable. Matched case-insensitively via `dns_is_https_probe_host`.
- **IPv4 Focus:** Optimized for stability and simplicity, handling standard A-record queries.
- **Task Management:** Runs in a dedicated FreeRTOS task with an increased stack size (4096 bytes) to handle high loads and logging without overflow.

## API Reference

### `start_dns_server`
```c
void start_dns_server(void);
```
Starts the DNS server task.
- Creates a UDP socket bound to port 53.
- Listens for incoming queries.
- Checks task creation; uses a 4 KB PSRAM stack with an internal TCB and a boot-retained static completion semaphore. No internal stack fallback.

### `stop_dns_server`
```c
void stop_dns_server(void);
```
Stops the DNS server and frees resources.
- Requests cooperative stop; the worker closes its own socket before acknowledging completion.
- Waits up to three seconds, then deletes the completed task and releases its PSRAM stack/internal TCB.
- A timeout retains ownership and blocks another start until cleanup completes. Socket creation, timeout setup and bind failures use the same cleanup path.

## Internal Implementation Details

### Packet Handling
1.  **Validation:** Incoming packets are checked for minimum size (header length) and valid query flags.
2.  **Parsing:** The domain name is extracted using `parse_dns_name` for logging and validation purposes.
3.  **Response Construction:**
    -   Copies the transaction ID from the request.
    -   For the HTTPS-probe host: sets Flags to `0x8503` (Response + Authoritative + `NXDOMAIN`), `ancount = 0`, and returns the header + echoed question with no answer.
    -   Otherwise: sets Flags to `0x8500` (Response + Authoritative), appends the original Question section, and appends an Answer section pointing to the AP's IP address (TTL 60s).

### Configuration
- **Stack Size:** 4096 bytes (Safe for logging and network operations).
- **Socket Timeout:** 1 second (allows graceful shutdown checks).

## Captive-portal detection strategy

Getting an OS to pop the sign-in sheet needs three cooperating pieces (this mirrors both methods of the official ESP-IDF `examples/protocols/http_server/captive_portal`, which we run together):

1. **DNS hijack (this component).** Every name resolves to the AP so all traffic reaches the local server, except the known Android HTTPS probe hosts in [HTTPS-probe carve-out](#key-features). The OS's cleartext probes and bogus DNS-manipulation probes resolve to the AP.
2. **HTTP funnelling (`http_server` + `captive_portal`).** The portal is served at `/`. Other GET paths, including `/generate_204` and `/hotspot-detect.html`, receive a 200 HTML response containing a meta-refresh and link to the absolute AP portal URL. This 200-with-content path is important for Samsung One UI builds that do not reliably launch the sign-in UI for a plain 302. Unmatched non-GET requests still receive an absolute 302 response with a body.
3. **DHCP Option 114 / RFC 7710 (`captive_portal`).** The AP DHCP server advertises `http://<AP_IP>/.well-known/captive-portal` via `ESP_NETIF_CAPTIVEPORTAL_URI`. That endpoint returns the captive portal JSON (`captive: true` and `user-portal-url`) while the HTML page remains at `http://<AP_IP>/`. Android versions that support the API can use the explicit signal; older versions retain the cleartext probe fallback.

Samsung firmware versions still differ in whether they automatically open the sign-in surface. The service now covers the documented Android/Samsung probe hosts, a 200 HTML redirect workaround, and DHCP Option 114. Automatic UI launch remains device-dependent and must be confirmed on the target handset; opening `http://<AP_IP>/` is the deterministic fallback.
