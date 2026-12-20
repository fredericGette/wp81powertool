#pragma once

// Sends IOCTL_PIL_UNLOAD_IMAGE to qcpil8930.sys for the WCN (RIVA) client,
// which makes the TrustZone run PAS Shutdown on the WCNSS channel (6),
// unlocking the xPU protection of its memory carve-out (0x8F000000-0x8F700000).
// Bluetooth / Wi-Fi / FM stop working until the next reboot.
int PilUnloadWcn();
