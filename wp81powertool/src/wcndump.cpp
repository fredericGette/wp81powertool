#include "stdafx.h"
#include "wcndump.h"
#include "pil.h"
#include "WcnDumpIoctl.h"

extern "C" {
	WINBASEAPI HANDLE WINAPI CreateFileW(LPCWSTR lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode, LPSECURITY_ATTRIBUTES lpSecurityAttributes, DWORD dwCreationDisposition, DWORD dwFlagsAndAttributes, HANDLE hTemplateFile);
	WINBASEAPI BOOL WINAPI DeviceIoControl(HANDLE hDevice, DWORD dwIoControlCode, LPVOID lpInBuffer, DWORD nInBufferSize, LPVOID lpOutBuffer, DWORD nOutBufferSize, LPDWORD lpBytesReturned, LPOVERLAPPED lpOverlapped);
	WINBASEAPI BOOL WINAPI CloseHandle(HANDLE hObject);
	WINBASEAPI HMODULE WINAPI GetModuleHandleW(LPCWSTR lpModuleName);
	WINBASEAPI FARPROC WINAPI GetProcAddress(HMODULE hModule, LPCSTR lpProcName);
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
#define SERVICE_REGISTRY_PATH L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\" WCNDUMP_SERVICE_NAME

static HANDLE OpenWcnDumpDriver()
{
	HANDLE h = CreateFileW(WCNDUMP_USER_PATH, GENERIC_READ | GENERIC_WRITE,
		FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
	if (h != INVALID_HANDLE_VALUE) {
		return h;
	}
	if (GetLastError() != ERROR_FILE_NOT_FOUND) {
		printf("Cannot open %ls: error %lu\n", WCNDUMP_USER_PATH, GetLastError());
		return INVALID_HANDLE_VALUE;
	}

	// Not loaded yet: load it with NtLoadDriver (the service must be registered).
	HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
	RtlAdjustPrivilegeFn RtlAdjustPrivilege = ntdll ? (RtlAdjustPrivilegeFn)GetProcAddress(ntdll, "RtlAdjustPrivilege") : nullptr;
	NtLoadDriverFn NtLoadDriver = ntdll ? (NtLoadDriverFn)GetProcAddress(ntdll, "NtLoadDriver") : nullptr;
	if (RtlAdjustPrivilege == nullptr || NtLoadDriver == nullptr) {
		printf("The %ls driver is not running and NtLoadDriver is not available.\n", WCNDUMP_SERVICE_NAME);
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

	h = CreateFileW(WCNDUMP_USER_PATH, GENERIC_READ | GENERIC_WRITE,
		FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
	if (h == INVALID_HANDLE_VALUE) {
		printf("Cannot open %ls after loading the driver: error %lu\n", WCNDUMP_USER_PATH, GetLastError());
	}
	return h;
}

int DumpWcn()
{
	// 1. Load and open the helper driver while networking is still alive.
	HANDLE hDriver = OpenWcnDumpDriver();
	if (hDriver == INVALID_HANDLE_VALUE) {
		return EXIT_FAILURE;
	}
	if (verbose) printf("wp81WcnDump driver opened.\n");

	// 2. Unlock the WCN xPU by unloading its image. This kills Wi-Fi/BT/FM, so
	//    any SSH session over Wi-Fi drops here; the rest runs locally.
	printf("Unlocking WCN xPU (unloading the image)...\n");
	if (PilUnloadWcn() != EXIT_SUCCESS) {
		printf("Unload failed; not reading the still-locked region (would fault). Aborting.\n");
		CloseHandle(hDriver);
		return EXIT_FAILURE;
	}

	// 3. One kernel IOCTL: map the carve-out and write it to local flash.
	WCNDUMP_RESULT result;
	memset(&result, 0, sizeof(result));
	DWORD returned = 0;
	BOOL ok = DeviceIoControl(hDriver, IOCTL_WCNDUMP_DUMP, nullptr, 0, &result, sizeof(result), &returned, nullptr);
	DWORD err = GetLastError();
	CloseHandle(hDriver);

	if (!ok || returned < sizeof(result)) {
		printf("IOCTL_WCNDUMP_DUMP failed: ok=%d err=0x%08lX returned=%lu\n", ok, err, returned);
		return EXIT_FAILURE;
	}

	printf("WCN dump: map=0x%08lX file=0x%08lX write=0x%08lX bytes=%lu\n",
		(unsigned long)result.MapStatus, (unsigned long)result.FileStatus,
		(unsigned long)result.WriteStatus, result.BytesWritten);

	if (result.MapStatus == 0 && result.FileStatus == 0 && result.WriteStatus == 0 &&
		result.BytesWritten == WCNDUMP_PHYS_SIZE) {
		printf("Wrote %lu bytes to C:\\Data\\Users\\Public\\wcn.bin\n", result.BytesWritten);
		return EXIT_SUCCESS;
	}
	printf("Dump incomplete (see status codes above).\n");
	return EXIT_FAILURE;
}
