#pragma once

// Windows SDK ABI prefixes for the VS2008 compiler. See PrintManagerInterop.h,
// windows.graphics.printing.h, windows.foundation.h, DocumentSource.idl and PrintPreview.idl.

typedef void* TritonPmHString;
typedef INT64 TritonPmEventToken;

struct __declspec(uuid("af86e2e0-b12d-4c6a-9c5a-d7aa65101e90")) ITritonPmInspectable : IUnknown
{
	STDMETHOD(GetIids)(ULONG*, IID**) PURE;
	STDMETHOD(GetRuntimeClassName)(TritonPmHString*) PURE;
	STDMETHOD(GetTrustLevel)(INT*) PURE;
};

struct __declspec(uuid("c5435a42-8d43-4e7b-a68a-ef311e392087")) ITritonPmPrintManagerInterop : ITritonPmInspectable
{
	STDMETHOD(GetForWindow)(HWND, REFIID, void**) PURE;
	STDMETHOD(ShowPrintUIForWindowAsync)(HWND, REFIID, void**) PURE;
};

struct ITritonPmAsyncBool;

struct __declspec(uuid("c1d3d1a2-ae17-5a5f-b5a2-bdcc8844889a")) ITritonPmAsyncCompleted : IUnknown
{
	STDMETHOD(Invoke)(ITritonPmAsyncBool*, INT) PURE;
};

struct __declspec(uuid("cdb5efb3-5788-509d-9be1-71ccb8a3362a")) ITritonPmAsyncBool : ITritonPmInspectable
{
	STDMETHOD(put_Completed)(ITritonPmAsyncCompleted*) PURE;
	STDMETHOD(get_Completed)(ITritonPmAsyncCompleted**) PURE;
	STDMETHOD(GetResults)(BYTE*) PURE;
};

struct __declspec(uuid("00000036-0000-0000-c000-000000000046")) ITritonPmAsyncInfo : ITritonPmInspectable
{
	STDMETHOD(get_Id)(UINT32*) PURE;
	STDMETHOD(get_Status)(INT*) PURE;
	STDMETHOD(get_ErrorCode)(HRESULT*) PURE;
	STDMETHOD(Cancel)() PURE;
	STDMETHOD(Close)() PURE;
};

struct __declspec(uuid("35a99955-e6ab-4139-9abd-b86a729b3598")) ITritonPmSupport : ITritonPmInspectable
{
	STDMETHOD(IsSupported)(BYTE*) PURE;
};
struct ITritonPmPrintManager;
struct ITritonPmPrintTask;

struct __declspec(uuid("dedc0c30-f1eb-47df-aae6-ed5427511f01")) ITritonPmPrintDocumentSource : ITritonPmInspectable
{
};

struct __declspec(uuid("f9f067be-f456-41f0-9c98-5ce73e851410")) ITritonPmPrintSourceArgs : ITritonPmInspectable
{
	STDMETHOD(get_Deadline)(INT64*) PURE;
	STDMETHOD(SetSource)(ITritonPmPrintDocumentSource*) PURE;
};

struct __declspec(uuid("6c109fa8-5cb6-4b3a-8663-f39cb02dc9b4")) ITritonPmPrintSourceHandler : IUnknown
{
	STDMETHOD(Invoke)(ITritonPmPrintSourceArgs*) PURE;
};

struct __declspec(uuid("6ff61e2e-2722-4240-a67c-f364849a17f3")) ITritonPmPrintRequest : ITritonPmInspectable
{
	STDMETHOD(get_Deadline)(INT64*) PURE;
	STDMETHOD(CreatePrintTask)(TritonPmHString, ITritonPmPrintSourceHandler*, ITritonPmPrintTask**) PURE;
};

struct __declspec(uuid("d0aff924-a31b-454c-a7b6-5d0cc522fc16")) ITritonPmPrintRequestedArgs : ITritonPmInspectable
{
	STDMETHOD(get_Request)(ITritonPmPrintRequest**) PURE;
};

struct __declspec(uuid("8a8cb877-70c5-54ce-8b42-d790e2914859")) ITritonPmPrintRequestedHandler : IUnknown
{
	STDMETHOD(Invoke)(ITritonPmPrintManager*, ITritonPmPrintRequestedArgs*) PURE;
};

struct __declspec(uuid("ff2a9694-8c99-44fd-ae4a-19d9aa9a0f0a")) ITritonPmPrintManager : ITritonPmInspectable
{
	STDMETHOD(add_PrintTaskRequested)(ITritonPmPrintRequestedHandler*, TritonPmEventToken*) PURE;
	STDMETHOD(remove_PrintTaskRequested)(TritonPmEventToken) PURE;
};

struct __declspec(uuid("5bcd34af-24e9-4c10-8d07-14c346ba3fce")) ITritonPmPrintCompletedArgs : ITritonPmInspectable
{
	STDMETHOD(get_Completion)(INT*) PURE;
};

struct __declspec(uuid("b0b02549-b9ad-5226-898a-7b563b46640c")) ITritonPmPrintCompletedHandler : IUnknown
{
	STDMETHOD(Invoke)(ITritonPmPrintTask*, ITritonPmPrintCompletedArgs*) PURE;
};

struct __declspec(uuid("61d80247-6cf6-4fad-84e2-a5e82e2d4ceb")) ITritonPmPrintTask : ITritonPmInspectable
{
	STDMETHOD(get_Properties)(ITritonPmInspectable**) PURE;
	STDMETHOD(get_Source)(ITritonPmPrintDocumentSource**) PURE;
	STDMETHOD(get_Options)(ITritonPmInspectable**) PURE;
	STDMETHOD(add_Previewing)(IUnknown*, TritonPmEventToken*) PURE;
	STDMETHOD(remove_Previewing)(TritonPmEventToken) PURE;
	STDMETHOD(add_Submitting)(IUnknown*, TritonPmEventToken*) PURE;
	STDMETHOD(remove_Submitting)(TritonPmEventToken) PURE;
	STDMETHOD(add_Progressing)(IUnknown*, TritonPmEventToken*) PURE;
	STDMETHOD(remove_Progressing)(TritonPmEventToken) PURE;
	STDMETHOD(add_Completed)(ITritonPmPrintCompletedHandler*, TritonPmEventToken*) PURE;
	STDMETHOD(remove_Completed)(TritonPmEventToken) PURE;
};

struct TritonPmPageDescription
{
	FLOAT width;
	FLOAT height;
	FLOAT imageableX;
	FLOAT imageableY;
	FLOAT imageableWidth;
	FLOAT imageableHeight;
	UINT32 dpiX;
	UINT32 dpiY;
};

struct __declspec(uuid("1bdbb474-4ed1-41eb-be3c-72d18ed67337")) ITritonPmPrintOptions : ITritonPmInspectable
{
	STDMETHOD(GetPageDescription)(UINT32, TritonPmPageDescription*) PURE;
};

struct __declspec(uuid("c1b71832-9e93-4e55-814b-3326a59efce1")) ITritonPmPrintStock : ITritonPmInspectable
{
	STDMETHOD(put_MediaSize)(INT) PURE;
	STDMETHOD(get_MediaSize)(INT*) PURE;
	STDMETHOD(put_MediaType)(INT) PURE;
	STDMETHOD(get_MediaType)(INT*) PURE;
	STDMETHOD(put_Orientation)(INT) PURE;
	STDMETHOD(get_Orientation)(INT*) PURE;
};

struct __declspec(uuid("dd4be9c9-a6a1-4ada-930e-da872a4f23d3")) ITritonPmPageInfo : ITritonPmInspectable
{
	STDMETHOD(put_MediaSize)(INT) PURE;
	STDMETHOD(get_MediaSize)(INT*) PURE;
	STDMETHOD(put_PageSize)(D2D1_SIZE_F) PURE;
	STDMETHOD(get_PageSize)(D2D1_SIZE_F*) PURE;
	STDMETHOD(put_DpiX)(UINT32) PURE;
	STDMETHOD(get_DpiX)(UINT32*) PURE;
	STDMETHOD(put_DpiY)(UINT32) PURE;
	STDMETHOD(get_DpiY)(UINT32*) PURE;
	STDMETHOD(put_Orientation)(INT) PURE;
};

struct __declspec(uuid("5a0a66bb-d289-41bb-96dd-57e28338ae3f")) ITritonPmPageTicket : ITritonPmInspectable
{
	STDMETHOD(put_Bordering)(INT) PURE;
	STDMETHOD(get_Bordering)(INT*) PURE;
	STDMETHOD(GetPagePrintTicket)(ITritonPmPageInfo*, IUnknown**) PURE;
};

struct __declspec(uuid("f8a06c54-6e7c-51c5-57fd-0660c2d71513")) ITritonPmPageRange : ITritonPmInspectable
{
	STDMETHOD(get_FirstPageNumber)(INT32*) PURE;
	STDMETHOD(get_LastPageNumber)(INT32*) PURE;
};

struct ITritonPmPageRanges : ITritonPmInspectable
{
	STDMETHOD(GetAt)(UINT32, ITritonPmPageRange**) PURE;
	STDMETHOD(get_Size)(UINT32*) PURE;
};

struct ITritonPmPageRangeOptions : ITritonPmInspectable
{
	STDMETHOD(put_AllowAllPages)(BYTE) PURE;
	STDMETHOD(get_AllowAllPages)(BYTE*) PURE;
	STDMETHOD(put_AllowCurrentPage)(BYTE) PURE;
	STDMETHOD(get_AllowCurrentPage)(BYTE*) PURE;
	STDMETHOD(put_AllowCustomSetOfPages)(BYTE) PURE;
};

struct __declspec(uuid("eb9b1606-9a36-4b59-8617-b217849262e1")) ITritonPmPrintOptions2 : ITritonPmInspectable
{
	STDMETHOD(get_PageRangeOptions)(ITritonPmPageRangeOptions**) PURE;
	STDMETHOD(get_CustomPageRanges)(ITritonPmPageRanges**) PURE;
};

struct ITritonPmStringVector : ITritonPmInspectable
{
	STDMETHOD(GetAt)(UINT32, TritonPmHString*) PURE;
	STDMETHOD(get_Size)(UINT32*) PURE;
	STDMETHOD(GetView)(ITritonPmInspectable**) PURE;
	STDMETHOD(IndexOf)(TritonPmHString, UINT32*, BYTE*) PURE;
	STDMETHOD(SetAt)(UINT32, TritonPmHString) PURE;
	STDMETHOD(InsertAt)(UINT32, TritonPmHString) PURE;
	STDMETHOD(RemoveAt)(UINT32) PURE;
	STDMETHOD(Append)(TritonPmHString) PURE;
};

struct __declspec(uuid("62e69e23-9a1e-4336-b74f-3cc7f4cff709")) ITritonPmPrintUIOptions : ITritonPmInspectable
{
	STDMETHOD(get_DisplayedOptions)(ITritonPmStringVector**) PURE;
};

struct __declspec(uuid("bbf68e86-3858-41b3-a799-55dd9888d475")) ITritonPmStandardOptions3 : ITritonPmInspectable
{
	STDMETHOD(get_CustomPageRanges)(TritonPmHString*) PURE;
};

struct ITritonPmTaskDetails;
struct ITritonPmOptionChangedArgs;

struct __declspec(uuid("1b1f456b-8821-592e-b4a7-9b4c3712518e")) ITritonPmOptionChanged : IUnknown
{
	STDMETHOD(Invoke)(ITritonPmTaskDetails*, ITritonPmOptionChangedArgs*) PURE;
};

struct __declspec(uuid("5c88455c-5b59-557c-8064-5e4f3d59a8ec")) ITritonPmBeginValidation : IUnknown
{
	STDMETHOD(Invoke)(ITritonPmTaskDetails*, ITritonPmInspectable*) PURE;
};

struct ITritonPmOptionDetails : ITritonPmInspectable
{
	STDMETHOD(get_OptionId)(TritonPmHString*) PURE;
	STDMETHOD(get_OptionType)(INT*) PURE;
	STDMETHOD(put_ErrorText)(TritonPmHString) PURE;
};

struct ITritonPmOptionMap : ITritonPmInspectable
{
	STDMETHOD(Lookup)(TritonPmHString, ITritonPmOptionDetails**) PURE;
};

struct ITritonPmTaskDetails : ITritonPmInspectable
{
	STDMETHOD(get_Options)(ITritonPmOptionMap**) PURE;
	STDMETHOD(CreateItemListOption)(TritonPmHString, TritonPmHString, ITritonPmOptionDetails**) PURE;
	STDMETHOD(CreateTextOption)(TritonPmHString, TritonPmHString, ITritonPmOptionDetails**) PURE;
	STDMETHOD(add_OptionChanged)(ITritonPmOptionChanged*, TritonPmEventToken*) PURE;
	STDMETHOD(remove_OptionChanged)(TritonPmEventToken) PURE;
	STDMETHOD(add_BeginValidation)(ITritonPmBeginValidation*, TritonPmEventToken*) PURE;
	STDMETHOD(remove_BeginValidation)(TritonPmEventToken) PURE;
};

struct __declspec(uuid("135da193-0961-4b6e-8766-f13b7fbccd58")) ITritonPmTaskDetailsFactory : ITritonPmInspectable
{
	STDMETHOD(GetFromPrintTaskOptions)(ITritonPmPrintOptions*, ITritonPmTaskDetails**) PURE;
};

struct __declspec(uuid("1a6dd0ad-1e2a-4e99-a5ba-91f17818290e")) ITritonPmDxgiPreviewTarget : IUnknown
{
	STDMETHOD(SetJobPageCount)(INT, UINT32) PURE;
	STDMETHOD(DrawPage)(UINT32, IDXGISurface*, FLOAT, FLOAT) PURE;
	STDMETHOD(InvalidatePreview)() PURE;
};

struct __declspec(uuid("0b31cc62-d7ec-4747-9d6e-f2537d870f2b")) ITritonPmPreviewPages : IUnknown
{
	STDMETHOD(Paginate)(UINT32, ITritonPmInspectable*) PURE;
	STDMETHOD(MakePage)(UINT32, FLOAT, FLOAT) PURE;
};

struct __declspec(uuid("a96bb1db-172e-4667-82b5-ad97a252318f")) ITritonPmDocumentPages : IUnknown
{
	STDMETHOD(GetPreviewPageCollection)(TritonNativePackage*, ITritonPmPreviewPages**) PURE;
	STDMETHOD(MakeDocument)(ITritonPmInspectable*, TritonNativePackage*) PURE;
};

