# Network and host exchange

## Get online

The standard VM uses a virtual Intel E1000 network adapter with NAT. VibeOS runs its own IPv4 stack. DHCP requests a guest address and the gateway and DNS server. DNS translates names into addresses. The Browser uses TCP for HTTP and HTTPS.

1. In Terminal run `net`. Look for an assigned IP address, gateway and DNS server. If the guest is still obtaining an address, wait briefly and run it again.
2. Open Browser, then press Ctrl+H in its window to try the built-in guide offline. Then press Ctrl+L and visit `https://example.com/`.
3. Run `net` again to check transmitted and received packets. The status can identify the last responding destination. A reply from the VM host tests a different path than a reply from an Internet site.

## Fixed addresses

Use `net auto` for automatic addressing. Supply a fixed address only when you know the settings assigned to your guest. The four values following `manual` are the guest address, subnet mask, gateway and DNS server in that order.

```
net manual 192.168.1.50 255.255.255.0 192.168.1.1 192.168.1.1
```

These are example addresses. Substitute your network's values. Reusing another device's address can disrupt connectivity. To return to DHCP, enter `net auto`. The choice is stored in `/etc/network.conf` when the disk is writable. If saving fails, the change lasts for this session.

## Reach a host service

In QEMU's standard user network, `10.0.2.2` leads to the host loopback interface. For a web service already running on host port 8000, enter `http://10.0.2.2:8000/` in Browser. Within VibeOS, `localhost` points to the guest itself.

In VMware Workstation, use the host's address on the NAT network, usually VMnet8. The service must listen on that interface and the host must permit the connection. A loopback-only service may be unreachable there. Check the VM's connected network adapter, NAT service and DHCP if the guest has no address.

To transfer a small document, make only the intended files available through a trusted host web service. Open the exact URL, save with Ctrl+S and press Alt+D in Files. Browser saves up to 64 KiB per file. Shared folders, general file uploads and drag-and-drop between host and guest are unavailable.

## Host clipboard

In the graphical VMware console, copy text on the host and enter `hostclip get` in guest Terminal. Switch to Editor and press Ctrl+V. To send text back, copy inside the guest with Ctrl+C or Terminal's Ctrl+Shift+C. Run `hostclip put` and paste on the host.

These are explicit transfers of clipboard text. The Workstation console and guest isolation settings must allow them. Check what you are about to share, especially after copying diagnostic output. A QEMU session without that VMware service still has the guest clipboard.

## HTTPS and cookies

HTTPS checks the requested hostname, certificate chain and validity dates using the bundled trust roots. This implementation requires TLS 1.2, a working guest UTC clock and processor support for RDRAND. A server requiring only TLS 1.3 cannot connect. If validation fails, check the host clock and the spelling of the host name. Avoid sending private information over plain HTTP.

The HTTP client accepts gzip and deflate content within its response limits. The in-memory cookie store holds up to 16 entries. It restricts cookies to the same scheme, host and port, with matching paths. Cookies do not persist through a restart. Site features that rely on sharing state across subdomains may fail.

While rendering, Browser can request up to 32 same-origin stylesheets, scripts and PNG or JPEG images. The resource budget is 16 MiB including decoded data, with up to eight seconds per request and 20 seconds for the batch. Third-party assets and slow requests can leave parts of a page missing. See [Browser limits](09-browser.md#what-this-browser-supports).
