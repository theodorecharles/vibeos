# VibeOS TLS client dependency

The source and public headers come from [BearSSL](https://bearssl.org/),
commit `7bea48e5e850ab4cafbe68d3765cdaba13a86d6f` of its official Git
repository. See [LICENSE.txt](LICENSE.txt). VibeOS links the TLS 1.2 client,
X.509 validator and cryptographic routines for ECDHE with AES-GCM and
ChaCha20-Poly1305.

The trust anchors in `kernel/net/anchors.h` were generated with this revision's
`brssl ta cacert.pem` from the [Mozilla CA bundle distributed by curl](https://curl.se/docs/caextract.html),
dated December 3, 2026, SHA-256
`e356a5219f234da64b8589947e3a6f1ed9fc0906358c8d354d804bf3c0ff2f12`.
Updating the trust store requires replacing the generated header and rebuilding
the guest. Mozilla's source certificate list is distributed under MPL 2.0.
