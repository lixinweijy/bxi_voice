# Extracted WebRTC audio processing

This directory contains the minimal source closure used by this project for
WebRTC AEC3, noise suppression, AGC2 and `AudioBuffer`. It is extracted from
the official WebRTC `main` branch; the exact revisions are recorded in
`WEBRTC_REVISION`.

The build selects AVX2/SSE files only on x86. AArch64 builds enable NEON and
are intended for RK3588 and other ARM64 Linux systems. ARMv7 defaults to scalar
code for broad compatibility; enable `WEBRTC_ENABLE_ARMV7_NEON` only when the
toolchain is configured for NEON.

Upstream licensing is retained in `LICENSE`, `PATENTS`, `AUTHORS`, and the
third-party dependency directories.
