#include <windows.h>
#include <new>
#include <ole2.h>
#include <ocidl.h>
#include <exdisp.h>
#include <exdispid.h>
#include <mshtml.h>
#include <shlwapi.h>
#include <strsafe.h>
#include "../../Triton/TritonFactory.h"
#include "../../Published/TritonAPI.h"
#include "../../Published/TritonHost.h"

// LoadHtml copies UTF-16 text. The HTML resource is a UTF-8 file.
static HRESULT LoadPage(ITritonDocumentLoader* loader)
{
	HRSRC resource = FindResource(NULL, MAKEINTRESOURCE(1), RT_HTML);
	if(!resource)
		return HRESULT_FROM_WIN32(GetLastError());

	int bytes = SizeofResource(NULL, resource);
	LPCSTR data = static_cast<LPCSTR>(LockResource(LoadResource(NULL, resource)));
	if(!data || !bytes)
		return E_FAIL;

	int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, data, bytes, NULL, 0);
	if(!length)
		return HRESULT_FROM_WIN32(GetLastError());

	BSTR html = SysAllocStringLen(NULL, length);
	if(!html)
		return E_OUTOFMEMORY;
	HRESULT hr = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, data, bytes, html, length)
		? loader->LoadHtml(html, length, L"about:blank") : HRESULT_FROM_WIN32(GetLastError());
	SysFreeString(html);
	return hr;
}

static HRESULT FindElement(IHTMLDocument3* doc, PCWSTR id, REFIID iid, void** result)
{
	BSTR key = SysAllocString(id);
	if(!key)
		return E_OUTOFMEMORY;
	IHTMLElement* element = NULL;
	HRESULT hr = doc->getElementById(key, &element);
	SysFreeString(key);
	if(!element)
		return FAILED(hr) ? hr : HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
	hr = element->QueryInterface(iid, result);
	element->Release();
	return hr;
}

static const UINT_PTR ClockTimer = 1;

static HRESULT SetText(IHTMLElement* element, PCWSTR value)
{
	BSTR text = SysAllocString(value);
	HRESULT hr = text ? element->put_innerText(text) : E_OUTOFMEMORY;
	SysFreeString(text);
	return hr;
}

static HRESULT SetTime(IHTMLElement* element, const SYSTEMTIME& time)
{
	WCHAR value[9];
	HRESULT hr = StringCchPrintfW(value, ARRAYSIZE(value), L"%02u:%02u:%02u",
		time.wHour, time.wMinute, time.wSecond);
	return SUCCEEDED(hr) ? SetText(element, value) : hr;
}

// One site, one document, all on the window's OLE thread.
class Host : public IOleClientSite, public IOleInPlaceSite,
	public IDispatch, public ITritonElementEventSink
{
	LONG refs;
	HWND window;
	IOleObject* control;
	IOleInPlaceObject* view;
	IConnectionPoint* events;
	DWORD cookie;

	IHTMLElement* localTime;
	IHTMLElement* localDate;
	IHTMLElement* utcTime;
	ITritonHtmlDialogElement* dialog;
	ITritonElementEvents* openButton;
	ITritonElementEvents* closeButton;
	SYSTEMTIME lastDate;

	HRESULT BindDocument();

public:
	explicit Host(HWND hwnd) : refs(1), window(hwnd), control(NULL), view(NULL),
		events(NULL), cookie(0), localTime(NULL), localDate(NULL), utcTime(NULL),
		dialog(NULL), openButton(NULL), closeButton(NULL), lastDate() {}

	HRESULT UpdateClock();
	HRESULT Start(HMODULE triton);
	void Stop();

	void Resize()
	{
		RECT rect;
		if(view && GetClientRect(window, &rect))
			view->SetObjectRects(&rect, &rect);
	}

	void Focus()
	{
		HWND child;
		if(view && SUCCEEDED(view->GetWindow(&child)) && child)
			SetFocus(child);
	}

	// IUnknown. All four interfaces share one identity and reference count.
	STDMETHODIMP QueryInterface(REFIID iid, void** result)
	{
		if(!result)
			return E_POINTER;
		*result = NULL;
		if(iid == IID_IUnknown || iid == IID_IOleClientSite)
			*result = static_cast<IOleClientSite*>(this);
		else if(iid == IID_IOleWindow || iid == IID_IOleInPlaceSite)
			*result = static_cast<IOleInPlaceSite*>(this);
		else if(iid == IID_IDispatch || iid == DIID_DWebBrowserEvents2)
			*result = static_cast<IDispatch*>(this);
		else if(iid == IID_ITritonElementEventSink)
			*result = static_cast<ITritonElementEventSink*>(this);
		else
			return E_NOINTERFACE;
		AddRef();
		return S_OK;
	}

	STDMETHODIMP_(ULONG) AddRef() { return InterlockedIncrement(&refs); }
	STDMETHODIMP_(ULONG) Release()
	{
		ULONG count = InterlockedDecrement(&refs);
		if(!count)
			delete this;
		return count;
	}

	// IOleClientSite
	STDMETHODIMP SaveObject() { return E_NOTIMPL; }
	STDMETHODIMP GetMoniker(DWORD, DWORD, IMoniker**) { return E_NOTIMPL; }
	STDMETHODIMP GetContainer(IOleContainer** container) { *container = NULL; return E_NOINTERFACE; }
	STDMETHODIMP ShowObject() { return S_OK; }
	STDMETHODIMP OnShowWindow(BOOL) { return S_OK; }
	STDMETHODIMP RequestNewObjectLayout() { return E_NOTIMPL; }

	// IOleWindow and IOleInPlaceSite. No shared menus or document frame.
	STDMETHODIMP GetWindow(HWND* hwnd) { *hwnd = window; return S_OK; }
	STDMETHODIMP ContextSensitiveHelp(BOOL) { return E_NOTIMPL; }
	STDMETHODIMP CanInPlaceActivate() { return S_OK; }
	STDMETHODIMP OnInPlaceActivate() { return S_OK; }
	STDMETHODIMP OnUIActivate() { return S_OK; }
	STDMETHODIMP GetWindowContext(IOleInPlaceFrame** frame, IOleInPlaceUIWindow** document,
		RECT* position, RECT* clip, OLEINPLACEFRAMEINFO* info)
	{
		*frame = NULL;
		*document = NULL;
		GetClientRect(window, position);
		*clip = *position;
		ZeroMemory(info, sizeof(*info));
		info->cb = sizeof(*info);
		info->hwndFrame = window;
		return S_OK;
	}
	STDMETHODIMP Scroll(SIZE) { return E_NOTIMPL; }
	STDMETHODIMP OnUIDeactivate(BOOL) { return S_OK; }
	STDMETHODIMP OnInPlaceDeactivate() { return S_OK; }
	STDMETHODIMP DiscardUndoState() { return E_NOTIMPL; }
	STDMETHODIMP DeactivateAndUndo() { return E_NOTIMPL; }
	STDMETHODIMP OnPosRectChange(LPCRECT) { return E_NOTIMPL; }

	// IDispatch for the browser's DocumentComplete notification.
	STDMETHODIMP GetTypeInfoCount(UINT* count) { *count = 0; return S_OK; }
	STDMETHODIMP GetTypeInfo(UINT, LCID, ITypeInfo**) { return E_NOTIMPL; }
	STDMETHODIMP GetIDsOfNames(REFIID, LPOLESTR*, UINT, LCID, DISPID*) { return E_NOTIMPL; }
	STDMETHODIMP Invoke(DISPID id, REFIID, LCID, WORD, DISPPARAMS*, VARIANT*, EXCEPINFO*, UINT*);

	// ITritonElementEventSink for native DOM events.
	STDMETHODIMP OnElementEvent(const TritonElementEvent* event, DWORD* actions);
};

HRESULT Host::Start(HMODULE triton)
{
	PFNGETTRITONCONTROLFACTORY getFactory = reinterpret_cast<PFNGETTRITONCONTROLFACTORY>(
		GetProcAddress(triton, "GetTritonControlFactory"));
	if(!getFactory)
		return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);

	IClassFactory* factory = NULL;
	HRESULT hr = getFactory(TRITON_CONTROL_ABI_V3, &factory);
	if(FAILED(hr))
		return hr;
	hr = factory->CreateInstance(NULL, IID_PPV_ARGS(&control));
	factory->Release();
	if(SUCCEEDED(hr))
		hr = control->SetClientSite(this);
	if(SUCCEEDED(hr))
		hr = control->QueryInterface(IID_PPV_ARGS(&view));
	if(SUCCEEDED(hr))
		hr = control->DoVerb(OLEIVERB_UIACTIVATE, NULL, this, 0, window, NULL);

	// Subscribe before queuing the asynchronous load.
	if(SUCCEEDED(hr))
		hr = ConnectToConnectionPoint(static_cast<IDispatch*>(this), DIID_DWebBrowserEvents2,
			TRUE, control, &cookie, &events);
	ITritonDocumentLoader* loader = NULL;
	if(SUCCEEDED(hr))
		hr = control->QueryInterface(IID_PPV_ARGS(&loader));
	if(SUCCEEDED(hr))
	{
		hr = LoadPage(loader);
		loader->Release();
	}
	return hr;
}

STDMETHODIMP Host::Invoke(DISPID id, REFIID, LCID, WORD, DISPPARAMS*, VARIANT*, EXCEPINFO*, UINT*)
{
	if(id == DISPID_TRITON_ALLOWSCRIPTS)
		return S_FALSE; // Leave the default permission (VARIANT_FALSE) unchanged.

	HRESULT hr = S_OK;
	if(id == DISPID_DOCUMENTCOMPLETE && !localTime)
		hr = BindDocument();
	else if(id == DISPID_NAVIGATEERROR)
		hr = E_FAIL;
	if(FAILED(hr))
		PostMessage(window, WM_APP, 0, hr);
	return hr;
}

HRESULT Host::BindDocument()
{
	IWebBrowser2* browser = NULL;
	HRESULT hr = control->QueryInterface(IID_PPV_ARGS(&browser));
	if(FAILED(hr))
		return hr;
	IDispatch* dispatch = NULL;
	hr = browser->get_Document(&dispatch);
	browser->Release();
	if(!dispatch)
		return FAILED(hr) ? hr : E_UNEXPECTED;
	IHTMLDocument3* doc = NULL;
	hr = dispatch->QueryInterface(IID_PPV_ARGS(&doc));
	dispatch->Release();
	if(FAILED(hr))
		return hr;

	hr = FindElement(doc, L"local", IID_PPV_ARGS(&localTime));
	if(SUCCEEDED(hr))
		hr = FindElement(doc, L"date", IID_PPV_ARGS(&localDate));
	if(SUCCEEDED(hr))
		hr = FindElement(doc, L"utc", IID_PPV_ARGS(&utcTime));
	if(SUCCEEDED(hr))
		hr = FindElement(doc, L"world", IID_PPV_ARGS(&dialog));
	if(SUCCEEDED(hr))
		hr = FindElement(doc, L"open", IID_PPV_ARGS(&openButton));
	if(SUCCEEDED(hr))
		hr = FindElement(doc, L"close", IID_PPV_ARGS(&closeButton));
	doc->Release();

	if(SUCCEEDED(hr))
		hr = openButton->AddEventListener(TritonEventClick, this, 0);
	if(SUCCEEDED(hr))
		hr = closeButton->AddEventListener(TritonEventClick, this, 0);
	if(SUCCEEDED(hr))
		hr = UpdateClock();
	if(SUCCEEDED(hr) && !SetTimer(window, ClockTimer, 1000, NULL))
		hr = E_FAIL;
	return hr;
}

// WM_TIMER runs on the same OLE thread as DocumentComplete. Read the current
// time each tick so a delayed message never makes the clock run slow.
HRESULT Host::UpdateClock()
{
	SYSTEMTIME utc, local;
	GetSystemTime(&utc);
	if(!SystemTimeToTzSpecificLocalTime(NULL, &utc, &local))
		return HRESULT_FROM_WIN32(GetLastError());

	HRESULT hr = SetTime(localTime, local);
	if(SUCCEEDED(hr) && (local.wDay != lastDate.wDay || local.wMonth != lastDate.wMonth ||
		local.wYear != lastDate.wYear))
	{
		WCHAR date[128];
		if(!GetDateFormatW(LOCALE_USER_DEFAULT, DATE_LONGDATE, &local, NULL, date, ARRAYSIZE(date)))
			return HRESULT_FROM_WIN32(GetLastError());
		hr = SetText(localDate, date);
		lastDate = local;
	}

	// ShowModal does not start a nested message loop. Both clocks keep ticking.
	VARIANT_BOOL open = VARIANT_FALSE;
	if(SUCCEEDED(hr))
		hr = dialog->get_open(&open);
	if(SUCCEEDED(hr) && open)
		hr = SetTime(utcTime, utc);
	return hr;
}

STDMETHODIMP Host::OnElementEvent(const TritonElementEvent* event, DWORD* actions)
{
	if(!event || !actions || !event->currentTarget)
		return E_POINTER;
	*actions = 0;
	BSTR id = NULL;
	HRESULT hr = event->currentTarget->get_id(&id);
	if(SUCCEEDED(hr) && id && lstrcmpW(id, L"open") == 0)
	{
		hr = dialog->ShowModal();
		if(hr == S_OK)
			hr = UpdateClock();
	}
	else if(SUCCEEDED(hr))
		hr = dialog->Close(NULL);
	SysFreeString(id);
	if(FAILED(hr))
		PostMessage(window, WM_APP, 0, hr);
	return hr;
}

void Host::Stop()
{
	KillTimer(window, ClockTimer);
	if(openButton)
	{
		openButton->RemoveEventListener(TritonEventClick, this, 0);
		openButton->Release();
	}
	if(closeButton)
	{
		closeButton->RemoveEventListener(TritonEventClick, this, 0);
		closeButton->Release();
	}
	if(dialog) dialog->Release();
	if(utcTime) utcTime->Release();
	if(localDate) localDate->Release();
	if(localTime) localTime->Release();
	if(events)
	{
		events->Unadvise(cookie);
		events->Release();
	}
	if(view)
	{
		view->InPlaceDeactivate();
		view->Release();
	}
	if(control)
	{
		control->Close(OLECLOSE_NOSAVE);
		control->SetClientSite(NULL);
		control->Release();
	}
}

static LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	Host* host = reinterpret_cast<Host*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
	if(host)
	{
		switch(msg)
		{
		case WM_TIMER:
			if(wParam == ClockTimer)
			{
				HRESULT hr = host->UpdateClock();
				if(FAILED(hr))
				{
					KillTimer(hwnd, ClockTimer);
					PostMessage(hwnd, WM_APP, 0, hr);
				}
			}
			return 0;
		case WM_SIZE:
			if(wParam != SIZE_MINIMIZED)
				host->Resize();
			return 0;
		case WM_SETFOCUS:
			host->Focus();
			return 0;
		case WM_APP:
			{
				WCHAR error[100];
				StringCchPrintfW(error, ARRAYSIZE(error), L"Triton failed (0x%08X).", (UINT)lParam);
				MessageBoxW(hwnd, error, L"Live Clock", MB_ICONERROR);
				PostQuitMessage(1);
			}
			return 0;
		case WM_DESTROY:
			SetWindowLongPtr(hwnd, GWLP_USERDATA, 0);
			host->Stop();
			host->Release();
			PostQuitMessage(0);
			return 0;
		}
	}
	return DefWindowProc(hwnd, msg, wParam, lParam);
}

static int Run(HINSTANCE instance, int show, HMODULE triton)
{
	WNDCLASSEX wc = {sizeof(wc)};
	wc.hInstance = instance;
	wc.lpfnWndProc = WindowProc;
	wc.lpszClassName = L"TritonLiveClock";
	wc.hIcon = LoadIcon(instance, MAKEINTRESOURCE(1));
	wc.hIconSm = (HICON)LoadImage(instance, MAKEINTRESOURCE(1), IMAGE_ICON,
		GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED);
	wc.hCursor = LoadCursor(NULL, IDC_ARROW);
	wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
	if(!RegisterClassEx(&wc))
		return 1;

	DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
	RECT rect = {0, 0, 520, 380};
	AdjustWindowRect(&rect, style, FALSE);
	HWND hwnd = CreateWindow(wc.lpszClassName, L"Triton - Live Clock", style,
		CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left, rect.bottom - rect.top,
		NULL, NULL, instance, NULL);
	if(!hwnd)
		return 1;

	Host* host = new(std::nothrow) Host(hwnd);
	if(!host)
	{
		DestroyWindow(hwnd);
		return 1;
	}
	SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(host));
	HRESULT hr = host->Start(triton);
	if(FAILED(hr))
		PostMessage(hwnd, WM_APP, 0, hr);
	ShowWindow(hwnd, show);

	MSG msg;
	BOOL status;
	while((status = GetMessage(&msg, NULL, 0, 0)) > 0)
	{
		TranslateMessage(&msg);
		DispatchMessage(&msg);
	}
	if(IsWindow(hwnd))
		DestroyWindow(hwnd);
	return status == -1 ? 1 : (int)msg.wParam;
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show)
{
	if(FAILED(OleInitialize(NULL)))
		return 1;

	// Resolve the DLL next to this EXE, independently of the working directory.
	WCHAR path[MAX_PATH];
	DWORD length = GetModuleFileName(NULL, path, ARRAYSIZE(path));
	HMODULE triton = NULL;
	if(length && length < ARRAYSIZE(path) && PathRemoveFileSpec(path) && PathAppend(path, L"Triton.dll"))
		triton = LoadLibrary(path);

	int result = 1;
	if(triton)
	{
		result = Run(instance, show, triton);
		FreeLibrary(triton);
	}
	else
		MessageBox(NULL, L"Could not load Triton.dll next to LiveClock.exe.", L"Live Clock", MB_ICONERROR);
	OleUninitialize();
	return result;
}
