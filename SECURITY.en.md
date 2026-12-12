# Security Policy

## Reporting Issues

Please report privately via GitHub Security Advisory. Do not paste the following into public issues:

- API keys, tokens, cookies
- Private service addresses or internal IPs
- User project content
- Local paths from full logs

## Key Handling

- The client encrypts local credentials using Windows DPAPI.
- Keys are never uploaded to FBW-X servers.
- Logs and export packages do not contain keys.
- Deleting a route also deletes the corresponding key.

## Updates

- The `fbwx-update/2` manifest carries no signature; it relies on HTTPS and SHA-256 verification.
- The legacy login version still uses a separate ECDSA signature channel — the two channels are independent.
- Do not trust update sources of unknown origin. If you run your own mirror, pin HTTPS and verify the SHA-256 checksum.

## Support Scope

Security fixes prioritize the current 0.13.x mainline and the legacy login version that remains in service. Vulnerabilities in third-party providers are handled by the respective vendors.