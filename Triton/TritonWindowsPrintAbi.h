#pragma once

// Windows 8 print ABI prefixes for the VS2008 SDK. Uncalled slots preserve
// the SDK vtable order. The display list has no dependency on these interfaces.
struct TritonNativePackage;
struct TritonNativeContext;
struct IDXGIDevice;

struct TritonNativeImage : ID2D1Resource
{
};

struct TritonNativeCommandList : TritonNativeImage
{
	STDMETHOD(Stream)(IUnknown*) PURE;
	STDMETHOD(Close)() PURE;
};

struct TritonNativePrintProperties
{
	UINT32 fontSubset;
	FLOAT rasterDpi;
	UINT32 colorSpace;
};

struct TritonNativePrintControl : IUnknown
{
	STDMETHOD(AddPage)(TritonNativeCommandList*, D2D1_SIZE_F, IStream*, D2D1_TAG*, D2D1_TAG*) PURE;
	STDMETHOD(Close)() PURE;
};

struct TritonNativeDevice : ID2D1Resource
{
	STDMETHOD(CreateDeviceContext)(UINT32, TritonNativeContext**) PURE;
	STDMETHOD(CreatePrintControl)(IWICImagingFactory*, TritonNativePackage*, const TritonNativePrintProperties*,
		TritonNativePrintControl**) PURE;
};

struct TritonNativeContext : ID2D1RenderTarget
{
	STDMETHOD(CreateBitmap1)() PURE;
	STDMETHOD(CreateBitmapFromWicBitmap1)() PURE;
	STDMETHOD(CreateColorContext)() PURE;
	STDMETHOD(CreateColorContextFromFilename)() PURE;
	STDMETHOD(CreateColorContextFromWicColorContext)() PURE;
	STDMETHOD(CreateBitmapFromDxgiSurface)() PURE;
	STDMETHOD(CreateEffect)() PURE;
	STDMETHOD(CreateGradientStopCollection1)() PURE;
	STDMETHOD(CreateImageBrush)() PURE;
	STDMETHOD(CreateBitmapBrush1)() PURE;
	STDMETHOD(CreateCommandList)(TritonNativeCommandList**) PURE;
	STDMETHOD_(BOOL, IsDxgiFormatSupported)(DXGI_FORMAT) CONST PURE;
	STDMETHOD_(BOOL, IsBufferPrecisionSupported)(UINT32) CONST PURE;
	STDMETHOD(GetImageLocalBounds)() CONST PURE;
	STDMETHOD(GetImageWorldBounds)() CONST PURE;
	STDMETHOD(GetGlyphRunWorldBounds)() CONST PURE;
	STDMETHOD_(VOID, GetDevice)(TritonNativeDevice**) CONST PURE;
	STDMETHOD_(VOID, SetTarget)(TritonNativeImage*) PURE;
	STDMETHOD_(VOID, GetTarget)(TritonNativeImage**) CONST PURE;
	STDMETHOD_(VOID, SetRenderingControls)() PURE;
	STDMETHOD_(VOID, GetRenderingControls)() CONST PURE;
	STDMETHOD_(VOID, SetPrimitiveBlend)() PURE;
	STDMETHOD_(UINT32, GetPrimitiveBlend)() CONST PURE;
	STDMETHOD_(VOID, SetUnitMode)() PURE;
	STDMETHOD_(UINT32, GetUnitMode)() CONST PURE;
	STDMETHOD_(VOID, DrawGlyphRun)(D2D1_POINT_2F, const DWRITE_GLYPH_RUN*, const DWRITE_GLYPH_RUN_DESCRIPTION*,
		ID2D1Brush*, DWRITE_MEASURING_MODE) PURE;
};

enum TritonNativeCompletion
{
	NativePrintInProgress, NativePrintCompleted, NativePrintCanceled, NativePrintFailed
};

struct TritonNativeStatus
{
	UINT32 jobId;
	INT32 document;
	INT32 page;
	INT32 pageTotal;
	TritonNativeCompletion completion;
	HRESULT result;
};

struct __declspec(uuid("ED90C8AD-5C34-4D05-A1EC-0E8A9B3AD7AF")) ITritonNativePrintStatus : IDispatch
{
	STDMETHOD(PackageStatusUpdated)(TritonNativeStatus*) PURE;
};

struct TritonNativePackage : IUnknown
{
	STDMETHOD(GetPackageTargetTypes)(UINT32*, GUID**) PURE;
	STDMETHOD(GetPackageTarget)(REFGUID, REFIID, PVOID*) PURE;
	STDMETHOD(Cancel)() PURE;
};

struct __declspec(uuid("D2959BF7-B31B-4A3D-9600-712EB1335BA4")) ITritonNativePrintFactory : IUnknown
{
	STDMETHOD(CreateDocumentPackageTargetForPrintJob)(PCWSTR, PCWSTR, IStream*, IStream*, TritonNativePackage**) PURE;
};
