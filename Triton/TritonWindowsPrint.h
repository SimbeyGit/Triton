#pragma once

class CTritonPrinterSettings;
class CTritonPaginatedDocument;
struct TritonPrintSheet;
struct TritonNativePackage;
struct TritonNativeContext;
struct TritonNativePrintControl;
struct IDXGIDevice;

HRESULT CreateTritonPrintTicket (const CTritonPrinterSettings& settings, IStream** result, TritonPrintSheet& sheet);

class CTritonPrintPackageWriter
{
	HMODULE m_d2d;
	TritonNativeContext* m_context;
	TritonNativePrintControl* m_control;

	CTritonPrintPackageWriter (const CTritonPrintPackageWriter&);
	CTritonPrintPackageWriter& operator= (const CTritonPrintPackageWriter&);

public:
	CTritonPrintPackageWriter ();
	~CTritonPrintPackageWriter ();

	HRESULT Open (IDXGIDevice* dxgi, TritonNativePackage* package);
	HRESULT AddPage (const CTritonPaginatedDocument& document, UINT page, IStream* ticket, HANDLE cancel = NULL);
	HRESULT Close ();
	VOID Reset ();
};
