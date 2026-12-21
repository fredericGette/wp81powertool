#pragma once

// Unlocks and dumps the RAM carve-out of one MSM8930 subsystem to a file on the
// phone (C:\Data\Users\Public\<region>.bin):
//   1. loads/opens the wp81MemDump.sys helper driver,
//   2. unloads the subsystem image through qcpil8930.sys so the TrustZone runs
//      PAS Shutdown (SMC 0x806) and unlocks its xPU (this kills the subsystem:
//      Wi-Fi/BT/FM for WCN, the modem for AMSS, audio for ADSP),
//   3. asks the driver to map the carve-out and write it from kernel mode.
// The region holds decrypted code only while the subsystem has been running,
// so this must be run on a live phone, not after a reboot.
//
// region is one of: amss-sw, amss-fw, adsp, wcn (case-insensitive).
// Returns EXIT_SUCCESS / EXIT_FAILURE.
int DumpRegion(const char *region);

// Prints the list of valid region names (one per line, with their carve-out).
void PrintRegions();
