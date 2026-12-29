# Security Policy

## Pre-Alpha Notice

`bpip` is built on pre-alpha [Blood](https://github.com/anomalyco/blood), pinned in [`package.blood`](package.blood). Upstream Blood's `pkg/tls` and `std.crypto` implementations are explicitly marked **unaudited**. Treat `bpip` as experimental software and avoid using it in security-critical or untrusted production environments until upstream cryptographic dependencies are audited.

## Reporting a Vulnerability

Please **do not** open public GitHub issues for security vulnerabilities (such as path traversal during wheel/sdist extraction, hash verification bypasses, or credential leakage).

Instead, report vulnerabilities privately via GitHub Security Advisories on `tryalan-ai/bpip` (or email `security@tryalan.ai` with steps to reproduce). We will acknowledge receipt within 72 hours and coordinate a fix before public disclosure.
