/*
*  Screen capture saved as a PNG file.
*
*  CompClient.dll!CaptureScreen(flags, IWICBitmap **, captureEventName) sends the ALPC request 3 "CaptureScreen"
*  to the compositor (CompServer.dll in MobileUI.exe, port <MobileUI BNO directory>\CompositorAlpcPort).
*  The compositor writes the screen into a file mapping created by CompClient, which returns a copy of it as a WIC bitmap
*  (DXGI_FORMAT_B8G8R8A8_UNORM -> 32bppPBGRA, DXGI_FORMAT_B5G6R5_UNORM -> 16bppBGR565).
*  See https://github.com/fredericGette/Lumia520/blob/main/content/libraries/compclient.md
*  and https://github.com/fredericGette/Lumia520/blob/main/content/libraries/compserver.md
*
*  The bitmap is then encoded as PNG with WIC.
*/

#include "stdafx.h"
#include "capture.h"
#include <objbase.h>
#include <wincodec.h>
#include <wrl/client.h>   // Microsoft::WRL::ComPtr

using Microsoft::WRL::ComPtr;

extern "C" {
	WINBASEAPI int WINAPI MultiByteToWideChar(UINT CodePage, DWORD dwFlags, LPCSTR lpMultiByteStr, int cbMultiByte, LPWSTR lpWideCharStr, int cchWideChar);
}

typedef HRESULT(WINAPI *CaptureScreenFn)(DWORD flags, IWICBitmap **bitmap, PCWSTR captureEventName);
typedef HRESULT(WINAPI *WICCreateImagingFactoryProxyFn)(UINT sdkVersion, IWICImagingFactory **factory);

static Win32Api win32ApiCapture;

static const char *PixelFormatName(const WICPixelFormatGUID &format)
{
	if (IsEqualGUID(format, GUID_WICPixelFormat32bppPBGRA)) return "32bppPBGRA";
	if (IsEqualGUID(format, GUID_WICPixelFormat32bppBGRA)) return "32bppBGRA";
	if (IsEqualGUID(format, GUID_WICPixelFormat16bppBGR565)) return "16bppBGR565";
	if (IsEqualGUID(format, GUID_WICPixelFormat24bppBGR)) return "24bppBGR";
	return "other";
}

static int SaveBitmapAsPng(IWICImagingFactory *factory, IWICBitmap *bitmap, const wchar_t *path)
{
	ComPtr<IWICStream> stream;
	ComPtr<IWICBitmapEncoder> encoder;
	ComPtr<IWICBitmapFrameEncode> frame;
	UINT width, height;
	WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;

	HRESULT hr = bitmap->GetSize(&width, &height);
	if (FAILED(hr)) { printf("IWICBitmap::GetSize failed 0x%lX\n", hr); return EXIT_FAILURE; }

	hr = factory->CreateStream(&stream);
	if (FAILED(hr)) { printf("CreateStream failed 0x%lX\n", hr); return EXIT_FAILURE; }
	hr = stream->InitializeFromFilename(path, GENERIC_WRITE);
	if (FAILED(hr)) { printf("Cannot create the file [%S] 0x%lX\n", path, hr); return EXIT_FAILURE; }
	hr = factory->CreateEncoder(GUID_ContainerFormatPng, NULL, &encoder);
	if (FAILED(hr)) { printf("CreateEncoder(PNG) failed 0x%lX\n", hr); return EXIT_FAILURE; }
	hr = encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache);
	if (FAILED(hr)) { printf("IWICBitmapEncoder::Initialize failed 0x%lX\n", hr); return EXIT_FAILURE; }
	hr = encoder->CreateNewFrame(&frame, NULL);
	if (FAILED(hr)) { printf("CreateNewFrame failed 0x%lX\n", hr); return EXIT_FAILURE; }
	hr = frame->Initialize(NULL);
	if (FAILED(hr)) { printf("IWICBitmapFrameEncode::Initialize failed 0x%lX\n", hr); return EXIT_FAILURE; }
	hr = frame->SetSize(width, height);
	if (FAILED(hr)) { printf("SetSize failed 0x%lX\n", hr); return EXIT_FAILURE; }
	hr = frame->SetPixelFormat(&format);
	if (FAILED(hr)) { printf("SetPixelFormat failed 0x%lX\n", hr); return EXIT_FAILURE; }
	if (verbose) printf("PNG pixel format: %s\n", PixelFormatName(format));
	// WriteSource converts the pixels of the bitmap into the format of the frame.
	hr = frame->WriteSource(bitmap, NULL);
	if (FAILED(hr)) { printf("WriteSource failed 0x%lX\n", hr); return EXIT_FAILURE; }
	hr = frame->Commit();
	if (FAILED(hr)) { printf("IWICBitmapFrameEncode::Commit failed 0x%lX\n", hr); return EXIT_FAILURE; }
	hr = encoder->Commit();
	if (FAILED(hr)) { printf("IWICBitmapEncoder::Commit failed 0x%lX\n", hr); return EXIT_FAILURE; }

	printf("Screen captured: %ux%u -> %S\n", width, height, path);
	return EXIT_SUCCESS;
}

int CaptureScreenToFile(const char *path)
{
	wchar_t widePath[MAX_PATH];
	if (MultiByteToWideChar(CP_ACP, 0, path, -1, widePath, MAX_PATH) == 0)
	{
		printf("Invalid file name [%s] 0x%lX\n", path, GetLastError());
		return EXIT_FAILURE;
	}

	HMODULE hCompClient = win32ApiCapture.LoadLibraryA("C:\\windows\\system32\\CompClient.dll");
	if (hCompClient == NULL)
	{
		printf("LoadLibraryA CompClient.dll failed 0x%lX\n", GetLastError());
		return EXIT_FAILURE;
	}
	CaptureScreenFn pCaptureScreen = (CaptureScreenFn)GetProcAddress(hCompClient, "CaptureScreen");
	if (pCaptureScreen == NULL)
	{
		printf("GetProcAddress CaptureScreen failed 0x%lX\n", GetLastError());
		return EXIT_FAILURE;
	}

	HMODULE hCodecs = win32ApiCapture.LoadLibraryA("C:\\windows\\system32\\WindowsCodecs.dll");
	if (hCodecs == NULL)
	{
		printf("LoadLibraryA WindowsCodecs.dll failed 0x%lX\n", GetLastError());
		return EXIT_FAILURE;
	}
	WICCreateImagingFactoryProxyFn pCreateFactory = (WICCreateImagingFactoryProxyFn)GetProcAddress(hCodecs, "WICCreateImagingFactory_Proxy");
	if (pCreateFactory == NULL)
	{
		printf("GetProcAddress WICCreateImagingFactory_Proxy failed 0x%lX\n", GetLastError());
		return EXIT_FAILURE;
	}

	HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
	if (FAILED(hr))
	{
		printf("CoInitializeEx failed 0x%lX\n", hr);
		return EXIT_FAILURE;
	}

	// Nested scope: all ComPtrs are released here, before CoUninitialize
	int exit_status = EXIT_FAILURE;
	{
		ComPtr<IWICImagingFactory> factory;
		ComPtr<IWICBitmap> bitmap;

		hr = pCreateFactory(WINCODEC_SDK_VERSION, &factory);
		if (FAILED(hr))
		{
			printf("WICCreateImagingFactory_Proxy failed 0x%lX\n", hr);
			goto cleanup;
		}

		// The meaning of the flags (0x01, 0x10) is unknown: try 0x01, then 0.
		static const DWORD flagsToTry[] = { 0x01, 0x00 };
		for (int i = 0; i < 2; i++)
		{
			hr = pCaptureScreen(flagsToTry[i], &bitmap, NULL);
			if (verbose) printf("CaptureScreen(flags=0x%02lX) returned 0x%lX\n", flagsToTry[i], hr);
			if (SUCCEEDED(hr)) break;
		}
		if (FAILED(hr))
		{
			printf("CaptureScreen failed 0x%lX\n", hr);
			goto cleanup;
		}

		if (verbose)
		{
			UINT width = 0, height = 0;
			WICPixelFormatGUID format;
			bitmap->GetSize(&width, &height);
			if (SUCCEEDED(bitmap->GetPixelFormat(&format)))
			{
				printf("Captured bitmap: %ux%u %s\n", width, height, PixelFormatName(format));
			}
		}

		exit_status = SaveBitmapAsPng(factory.Get(), bitmap.Get(), widePath);

	cleanup:;
	}

	CoUninitialize();
	return exit_status;
}
