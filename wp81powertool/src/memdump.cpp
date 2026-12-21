#include "stdafx.h"
#include "memdump.h"
#include "MemDumpIoctl.h"

extern "C" {
	WINBASEAPI HANDLE WINAPI CreateFileA(LPCSTR lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode, LPSECURITY_ATTRIBUTES lpSecurityAttributes, DWORD dwCreationDisposition, DWORD dwFlagsAndAttributes, HANDLE hTemplateFile);
	WINBASEAPI HANDLE WINAPI CreateFileW(LPCWSTR lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode, LPSECURITY_ATTRIBUTES lpSecurityAttributes, DWORD dwCreationDisposition, DWORD dwFlagsAndAttributes, HANDLE hTemplateFile);
	WINBASEAPI BOOL WINAPI DeviceIoControl(HANDLE hDevice, DWORD dwIoControlCode, LPVOID lpInBuffer, DWORD nInBufferSize, LPVOID lpOutBuffer, DWORD nOutBufferSize, LPDWORD lpBytesReturned, LPOVERLAPPED lpOverlapped);
	WINBASEAPI BOOL WINAPI CloseHandle(HANDLE hObject);
	WINBASEAPI HMODULE WINAPI GetModuleHandleW(LPCWSTR lpModuleName);
	WINBASEAPI FARPROC WINAPI GetProcAddress(HMODULE hModule, LPCSTR lpProcName);
}

// qcpil8930.sys, symbolic link \DosDevices\PIL
#define PIL_DEVICE_PATH "\\\\.\\PIL"

// IOCTL_PIL_UNLOAD_IMAGE: Device 0x9C41, Function 0x902, METHOD_BUFFERED, FILE_ANY_ACCESS.
// Input: 16-byte GUID of the RPE client. Output: none.
#define IOCTL_PIL_UNLOAD_IMAGE 0x9C412408

// One dumpable subsystem carve-out. The GUID is the on-the-wire byte order of
// the RPE client expected by qcpil8930.sys (the PIL unload needs only the GUID:
// the secured channel ID is held in the driver's saved context, keyed by it).
// Addresses and sizes come from Lumia520/content/memory/README.md and the GUIDs
// from Lumia520/content/drivers/qcpil8930.md.
typedef struct {
	const char *name;            // region selector on the command line
	unsigned char guid[16];      // RPE client GUID, wire order
	unsigned long long physAddr; // physical base of the carve-out
	unsigned long size;          // bytes to dump
	const wchar_t *ntPath;       // NT path given to the driver
	const char *displayPath;     // same path, Win32 form, for messages
	const char *subsystem;       // what the unload takes down, for the warning
} MEMDUMP_REGION;

static const MEMDUMP_REGION regions[] = {
	// Modem software image (Q6SW, AMSS), channel 4, {936dc601-5530-4b82-9d2a-72a488bec7c1}.
	{
		"amss-sw",
		{ 0x01, 0xC6, 0x6D, 0x93, 0x30, 0x55, 0x82, 0x4B, 0x9D, 0x2A, 0x72, 0xA4, 0x88, 0xBE, 0xC7, 0xC1 },
		0x89000000ULL, 0x04400000UL, // 68 MiB
		L"\\??\\C:\\Data\\Users\\Public\\amss-sw.bin",
		"C:\\Data\\Users\\Public\\amss-sw.bin",
		"the modem (cellular / mobile data)"
	},
	// Modem firmware image (Q6FW), channel 5, {ba58766d-abf2-4402-88d7-90ab243f6c77}.
	{
		"amss-fw",
		{ 0x6D, 0x76, 0x58, 0xBA, 0xF2, 0xAB, 0x02, 0x44, 0x88, 0xD7, 0x90, 0xAB, 0x24, 0x3F, 0x6C, 0x77 },
		0x8D400000ULL, 0x00600000UL, // 6 MiB
		L"\\??\\C:\\Data\\Users\\Public\\amss-fw.bin",
		"C:\\Data\\Users\\Public\\amss-fw.bin",
		"the modem (cellular / mobile data)"
	},
	// LPASS / ADSP (Q6) image, channel 1, {d58464d3-5b28-4ea6-a2e2-e8e57c5c69b8}.
	{
		"adsp",
		{ 0xD3, 0x64, 0x84, 0xD5, 0x28, 0x5B, 0xA6, 0x4E, 0xA2, 0xE2, 0xE8, 0xE5, 0x7C, 0x5C, 0x69, 0xB8 },
		0x8DA00000ULL, 0x01800000UL, // 24 MiB
		L"\\??\\C:\\Data\\Users\\Public\\adsp.bin",
		"C:\\Data\\Users\\Public\\adsp.bin",
		"audio (the LPASS DSP)"
	},
	// WCN (RIVA) image, channel 6, {93367d0f-35ce-4ec4-8e38-bb33030c58b2}.
	{
		"wcn",
		{ 0x0F, 0x7D, 0x36, 0x93, 0xCE, 0x35, 0xC4, 0x4E, 0x8E, 0x38, 0xBB, 0x33, 0x03, 0x0C, 0x58, 0xB2 },
		0x8F000000ULL, 0x00700000UL, // 7 MiB
		L"\\??\\C:\\Data\\Users\\Public\\wcn.bin",
		"C:\\Data\\Users\\Public\\wcn.bin",
		"Wi-Fi / Bluetooth / FM"
	},
};

static const MEMDUMP_REGION *FindRegion(const char *name)
{
	for (size_t i = 0; i < sizeof(regions) / sizeof(regions[0]); i++)
	{
		if (_stricmp(name, regions[i].name) == 0)
		{
			return &regions[i];
		}
	}
	return nullptr;
}

void PrintRegions()
{
	printf("Valid regions:\n");
	for (size_t i = 0; i < sizeof(regions) / sizeof(regions[0]); i++)
	{
		const MEMDUMP_REGION *r = &regions[i];
		printf("\t%-8s 0x%08llX + 0x%lX bytes -> %s\n",
			r->name, r->physAddr, r->size, r->displayPath);
	}
}

// Sends IOCTL_PIL_UNLOAD_IMAGE to qcpil8930.sys for the given RPE client, which
// makes the TrustZone run PAS Shutdown on its channel, unlocking the xPU of its
// memory carve-out. The subsystem stops working until the next reboot.
static int PilUnload(const MEMDUMP_REGION *region)
{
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

	if (verbose) printf("Sending IOCTL_PIL_UNLOAD_IMAGE (0x%08X) for the %s client...\n", IOCTL_PIL_UNLOAD_IMAGE, region->name);

	DWORD returned = 0;
	BOOL success = DeviceIoControl(hDevice, IOCTL_PIL_UNLOAD_IMAGE, (LPVOID)region->guid, sizeof(region->guid), nullptr, 0, &returned, nullptr);
	DWORD err = GetLastError();
	CloseHandle(hDevice);

	if (!success)
	{
		// 0xE0008000 (as a Win32-mapped error) means no image is saved for this
		// client, i.e. the subsystem was not up (or was already unloaded).
		printf("IOCTL_PIL_UNLOAD_IMAGE (%s) failed 0x%08lX\n", region->name, err);
		return EXIT_FAILURE;
	}

	printf("%s image unloaded: TrustZone ran PAS Shutdown.\n", region->name);
	printf("The xPU of 0x%08llX-0x%08llX should now be unlocked.\n", region->physAddr, region->physAddr + region->size);
	printf("%s is down until the phone is rebooted.\n", region->subsystem);
	return EXIT_SUCCESS;
}

// Minimal native definitions (not in the phone kit headers).
typedef struct _NT_UNICODE_STRING {
	USHORT Length;
	USHORT MaximumLength;
	PWSTR  Buffer;
} NT_UNICODE_STRING;

typedef LONG(NTAPI *RtlAdjustPrivilegeFn)(ULONG Privilege, BOOLEAN Enable, BOOLEAN CurrentThread, PBOOLEAN Enabled);
typedef LONG(NTAPI *NtLoadDriverFn)(NT_UNICODE_STRING *DriverServiceName);

#define SE_LOAD_DRIVER_PRIVILEGE_VALUE 10
#define STATUS_IMAGE_ALREADY_LOADED_VALUE ((LONG)0xC000010EL)
#define SERVICE_REGISTRY_PATH L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\" MEMDUMP_SERVICE_NAME

static HANDLE OpenMemDumpDriver()
{
	HANDLE h = CreateFileW(MEMDUMP_USER_PATH, GENERIC_READ | GENERIC_WRITE,
		FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
	if (h != INVALID_HANDLE_VALUE) {
		return h;
	}
	if (GetLastError() != ERROR_FILE_NOT_FOUND) {
		printf("Cannot open %ls: error %lu\n", MEMDUMP_USER_PATH, GetLastError());
		return INVALID_HANDLE_VALUE;
	}

	// Not loaded yet: load it with NtLoadDriver (the service must be registered).
	HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
	RtlAdjustPrivilegeFn RtlAdjustPrivilege = ntdll ? (RtlAdjustPrivilegeFn)GetProcAddress(ntdll, "RtlAdjustPrivilege") : nullptr;
	NtLoadDriverFn NtLoadDriver = ntdll ? (NtLoadDriverFn)GetProcAddress(ntdll, "NtLoadDriver") : nullptr;
	if (RtlAdjustPrivilege == nullptr || NtLoadDriver == nullptr) {
		printf("The %ls driver is not running and NtLoadDriver is not available.\n", MEMDUMP_SERVICE_NAME);
		return INVALID_HANDLE_VALUE;
	}

	BOOLEAN wasEnabled;
	RtlAdjustPrivilege(SE_LOAD_DRIVER_PRIVILEGE_VALUE, TRUE, FALSE, &wasEnabled);

	wchar_t path[] = SERVICE_REGISTRY_PATH;
	NT_UNICODE_STRING name;
	name.Buffer = path;
	name.Length = (USHORT)(wcslen(path) * sizeof(wchar_t));
	name.MaximumLength = (USHORT)(name.Length + sizeof(wchar_t));
	LONG status = NtLoadDriver(&name);
	if (status < 0 && status != STATUS_IMAGE_ALREADY_LOADED_VALUE) {
		printf("NtLoadDriver(%ls) failed: 0x%08lX\n", path, status);
		if ((DWORD)status == 0xC0000034) {
			printf("The service is not registered (see the README Install step).\n");
		}
		return INVALID_HANDLE_VALUE;
	}

	h = CreateFileW(MEMDUMP_USER_PATH, GENERIC_READ | GENERIC_WRITE,
		FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
	if (h == INVALID_HANDLE_VALUE) {
		printf("Cannot open %ls after loading the driver: error %lu\n", MEMDUMP_USER_PATH, GetLastError());
	}
	return h;
}

int DumpRegion(const char *regionName)
{
	const MEMDUMP_REGION *region = FindRegion(regionName);
	if (region == nullptr) {
		printf("Unknown region [%s].\n", regionName);
		PrintRegions();
		return EXIT_FAILURE;
	}

	// 1. Load and open the helper driver while the subsystem is still alive.
	HANDLE hDriver = OpenMemDumpDriver();
	if (hDriver == INVALID_HANDLE_VALUE) {
		return EXIT_FAILURE;
	}
	if (verbose) printf("wp81MemDump driver opened.\n");

	// 2. Unlock the xPU by unloading the subsystem image. This kills the
	//    subsystem, so an SSH session over Wi-Fi drops here when dumping WCN (or
	//    the modem for AMSS); the rest runs locally.
	printf("Unlocking %s xPU (unloading the image)...\n", region->name);
	if (PilUnload(region) != EXIT_SUCCESS) {
		printf("Unload failed; not reading the still-locked region (would fault). Aborting.\n");
		CloseHandle(hDriver);
		return EXIT_FAILURE;
	}

	// 3. One kernel IOCTL: map the carve-out and write it to local flash.
	MEMDUMP_REQUEST request;
	memset(&request, 0, sizeof(request));
	request.PhysicalAddress = region->physAddr;
	request.Size = region->size;
	// Copy the NT path into the fixed request field (region paths are compile-time
	// constants well within MEMDUMP_MAX_PATH); always NUL-terminated.
	size_t i;
	for (i = 0; i < MEMDUMP_MAX_PATH - 1 && region->ntPath[i] != L'\0'; i++)
	{
		request.OutputPath[i] = region->ntPath[i];
	}
	request.OutputPath[i] = L'\0';

	MEMDUMP_RESULT result;
	memset(&result, 0, sizeof(result));
	DWORD returned = 0;
	BOOL ok = DeviceIoControl(hDriver, IOCTL_MEMDUMP_DUMP, &request, sizeof(request), &result, sizeof(result), &returned, nullptr);
	DWORD err = GetLastError();
	CloseHandle(hDriver);

	if (!ok || returned < sizeof(result)) {
		printf("IOCTL_MEMDUMP_DUMP failed: ok=%d err=0x%08lX returned=%lu\n", ok, err, returned);
		return EXIT_FAILURE;
	}

	printf("%s dump: map=0x%08lX file=0x%08lX write=0x%08lX bytes=%lu\n",
		region->name,
		(unsigned long)result.MapStatus, (unsigned long)result.FileStatus,
		(unsigned long)result.WriteStatus, result.BytesWritten);

	if (result.MapStatus == 0 && result.FileStatus == 0 && result.WriteStatus == 0 &&
		result.BytesWritten == region->size) {
		printf("Wrote %lu bytes to %s\n", result.BytesWritten, region->displayPath);
		return EXIT_SUCCESS;
	}
	printf("Dump incomplete (see status codes above).\n");
	return EXIT_FAILURE;
}
