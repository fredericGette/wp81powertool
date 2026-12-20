#pragma once

// Dumps the WCN (RIVA) firmware carve-out (physical 0x8F000000, 7 MiB) to
// C:\Data\Users\Public\wcn.bin on the phone:
//   1. loads/opens the wp81WcnDump.sys helper driver,
//   2. unloads the WCN image so the TrustZone unlocks its xPU (kills Wi-Fi/BT),
//   3. asks the driver to map the region and write it from kernel mode.
// The region holds decrypted code only while the subsystem has been running,
// so this must be run on a live phone, not after a reboot.
int DumpWcn();
