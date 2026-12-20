#include "stdafx.h"
#include "pil.h"

extern "C" {
	WINBASEAPI HANDLE WINAPI CreateFileA(LPCSTR lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode, LPSECURITY_ATTRIBUTES lpSecurityAttributes, DWORD dwCreationDisposition, DWORD dwFlagsAndAttributes, HANDLE hTemplateFile);
	WINBASEAPI BOOL WINAPI DeviceIoControl(HANDLE hDevice, DWORD dwIoControlCode, LPVOID lpInBuffer, DWORD nInBufferSize, LPVOID lpOutBuffer, DWORD nOutBufferSize, LPDWORD lpBytesReturned, LPOVERLAPPED lpOverlapped);
}

// qcpil8930.sys, symbolic link \DosDevices\PIL
#define PIL_DEVICE_PATH "\\\\.\\PIL"

// IOCTL_PIL_UNLOAD_IMAGE: Device 0x9C41, Function 0x902, METHOD_BUFFERED, FILE_ANY_ACCESS.
// Input: 16-byte GUID of the RPE client. Output: none.
#define IOCTL_PIL_UNLOAD_IMAGE 0x9C412408

int PilUnloadWcn()
{
	// WCN (RIVA) RPE client GUID {93367D0F-35CE-4EC4-8E38-BB33030C58B2},
	// in the on-the-wire byte order expected by the driver.
	unsigned char wcnGuid[16] = {
		0x0F, 0x7D, 0x36, 0x93, 0xCE, 0x35, 0xC4, 0x4E,
		0x8E, 0x38, 0xBB, 0x33, 0x03, 0x0C, 0x58, 0xB2
	};

	HANDLE hDevice = CreateFileA(PIL_DEVICE_PATH, GENERIC_READ | GENERIC_WRITE,
		FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
	if (hDevice == INVALID_HANDLE_VALUE && GetLastError() == ERROR_ACCESS_DENIED)
	{
		// The IOCTL is FILE_ANY_ACCESS, so a handle without read/write access is enough.
		hDevice = CreateFileA(PIL_DEVICE_PATH, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
	}
	if (hDevice == INVALID_HANDLE_VALUE)
	{
		printf("Failed to open device %s! 0x%08lX\n", PIL_DEVICE_PATH, GetLastError());
		return EXIT_FAILURE;
	}

	if (verbose) printf("Sending IOCTL_PIL_UNLOAD_IMAGE (0x%08X) for the WCN client...\n", IOCTL_PIL_UNLOAD_IMAGE);

	DWORD returned = 0;
	BOOL success = DeviceIoControl(hDevice, IOCTL_PIL_UNLOAD_IMAGE, wcnGuid, sizeof(wcnGuid), nullptr, 0, &returned, nullptr);
	DWORD err = GetLastError();
	CloseHandle(hDevice);

	if (!success)
	{
		// 0xE0008000 (as a Win32-mapped error) means no image is saved for the WCN
		// client, i.e. the WCNSS was not up (or was already unloaded).
		printf("IOCTL_PIL_UNLOAD_IMAGE (WCN) failed 0x%08lX\n", err);
		return EXIT_FAILURE;
	}

	printf("WCN image unloaded: TrustZone ran PAS Shutdown on channel 6.\n");
	printf("The xPU of 0x8F000000-0x8F700000 should now be unlocked.\n");
	printf("Bluetooth / Wi-Fi / FM are down until the phone is rebooted.\n");
	return EXIT_SUCCESS;
}
