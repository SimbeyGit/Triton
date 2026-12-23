#pragma once

#include <objidl.h>

struct TritonPrintRange
{
	UINT first;
	UINT last;
};

enum TritonPrintFlags
{
	TritonPrintSelectionOnly = 1,
	TritonPrintExplicitMargins = 2
};

enum TritonPrintOrientation
{
	TritonPrintDefaultOrientation, TritonPrintPortrait, TritonPrintLandscape
};

struct TritonPrintOptions
{
	UINT cbSize;
	DWORD flags;
	BSTR printer;
	BSTR jobName;
	BSTR header;
	BSTR footer;
	IStream* mailHeader;
	UINT rangeCount;
	const TritonPrintRange* ranges;
	FLOAT paperWidth;
	FLOAT paperHeight;
	TritonPrintOrientation orientation;
	FLOAT margins[4]; // DIPs, top/right/bottom/left.
	BSTR outputPath; // Optional absolute path to a new file for file-output queues.
};

enum TritonPrintPreviewShow
{
	TritonPrintPreviewNormal, TritonPrintPreviewMaximized
};

struct TritonPrintPreviewOptions
{
	UINT cbSize;
	DWORD flags;
	const TritonPrintOptions* options;
	HWND owner;
	TritonPrintPreviewShow show;
};

enum TritonPrintJobState
{
	TritonPrintAccepted, TritonPrintPreparing, TritonPrintSubmitting, TritonPrintAwaitingCompletion,
	TritonPrintCompleted, TritonPrintCanceled, TritonPrintFailed
};

struct TritonPrintJobStatus
{
	UINT cbSize;
	TritonPrintJobState state;
	HRESULT result;
	DWORD nativeJobId;
	UINT pageCount;
	UINT submitted;
};

enum TritonPrintPreviewState
{
	TritonPrintPreviewInitializing, TritonPrintPreviewReady, TritonPrintPreviewRepaginating,
	TritonPrintPreviewFailed, TritonPrintPreviewClosed
};

struct TritonPrintPreviewStatus
{
	UINT cbSize;
	TritonPrintPreviewState state;
	HRESULT result;
	UINT generation;
	UINT pageCount;
	HWND window; // Borrowed while the preview is open.
};

interface __declspec(uuid("9C0B334F-2AFE-4451-A618-F1E77D789CD7")) ITritonPrintJob : IUnknown
{
	IFACEMETHOD(GetStatus)(TritonPrintJobStatus* status) = 0;
	IFACEMETHOD(Cancel)() = 0;
};

interface __declspec(uuid("63F03D15-A934-4C33-9E27-038BE9CC3008")) ITritonPrintPreview : IUnknown
{
	IFACEMETHOD(GetStatus)(TritonPrintPreviewStatus* status) = 0;
	IFACEMETHOD(Close)() = 0;
};

interface __declspec(uuid("1DC6267B-31D7-4781-AD58-6E5ED0B154CC")) ITritonPrint : IUnknown
{
	// Input pointers are borrowed for the call. On success, each output holds one caller reference.
	IFACEMETHOD(PrintDirect)(const TritonPrintOptions* options, ITritonPrintJob** job) = 0;
	IFACEMETHOD(ShowPrintPreview)(const TritonPrintPreviewOptions* options, ITritonPrintPreview** preview) = 0;
};

// Optional on the hosted control's IOleCommandTarget. Capture synchronously on
// its STA between turns. Options are borrowed and results own one reference.
// A host must explicitly choose this representation for each request.
interface __declspec(uuid("8261C062-7149-4BA5-8C4C-71B253C44795")) ITritonLivePrint : IUnknown
{
	IFACEMETHOD(PrintLive)(const TritonPrintOptions* options, ITritonPrintJob** job) = 0;
	IFACEMETHOD(PreviewLive)(const TritonPrintPreviewOptions* options, ITritonPrintPreview** preview) = 0;
};
