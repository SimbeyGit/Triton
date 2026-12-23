#pragma once

#include <objidl.h>
#include "Library\Core\MemoryStream.h"
#include "Library\Util\StackBSTR.h"

class CTritonTextContent;
class CTritonControl;
struct IWICBitmapSource;

struct TritonTransfer
{
	CStackBSTR text;
	CMemoryStream image;
	bool html;

	TritonTransfer () : html(false)
	{
	}
};

struct TritonBoundaryRange;
HRESULT CreateTritonSelectionData (const CTritonTextContent& content, UINT first, UINT last, IDataObject** object, const TritonBoundaryRange& range);
HRESULT SetTritonClipboard (IDataObject* object);
HRESULT CopyTritonClipboardText (BSTR text);
HRESULT ReadTritonClipboardText (BSTR* text);
HRESULT CopyTritonClipboardImage (IWICBitmapSource* image);
HRESULT CreateTritonObjectData (BSTR markup, IWICBitmapSource* image, IDataObject** object);
bool CanReadTritonTransfer (IDataObject* object);
bool HasTritonClipboardData ();
HRESULT ReadTritonTransfer (IDataObject* object, TritonTransfer& transfer);
HRESULT MakeTritonImageDataUrl (const CMemoryStream& png, BSTR* url);
HRESULT DecodeTritonTransferImage (BSTR url, CMemoryStream& png);
