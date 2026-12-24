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

	IHTMLInputElement* name;
	IHTMLSelectElement* greeting;
	IHTMLInputElement* excited;
	IHTMLElement* output;
	ITritonElementEvents* displayButton;
	ITritonElementEvents* resetButton;

	HRESULT BindDocument();
	HRESULT DisplayGreeting();
	HRESULT Reset();

public:
	explicit Host(HWND hwnd) : refs(1), window(hwnd), control(NULL), view(NULL),
		events(NULL), cookie(0), name(NULL), greeting(NULL), excited(NULL),
		output(NULL), displayButton(NULL), resetButton(NULL) {}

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
	if(id == DISPID_DOCUMENTCOMPLETE && !displayButton)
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

	hr = FindElement(doc, L"name", IID_PPV_ARGS(&name));
	if(SUCCEEDED(hr))
		hr = FindElement(doc, L"greeting", IID_PPV_ARGS(&greeting));
	if(SUCCEEDED(hr))
		hr = FindElement(doc, L"excited", IID_PPV_ARGS(&excited));
	if(SUCCEEDED(hr))
		hr = FindElement(doc, L"output", IID_PPV_ARGS(&output));
	if(SUCCEEDED(hr))
		hr = FindElement(doc, L"display", IID_PPV_ARGS(&displayButton));
	if(SUCCEEDED(hr))
		hr = FindElement(doc, L"reset", IID_PPV_ARGS(&resetButton));
	doc->Release();

	if(SUCCEEDED(hr))
		hr = displayButton->AddEventListener(TritonEventClick, this, 0);
	if(SUCCEEDED(hr))
		hr = resetButton->AddEventListener(TritonEventClick, this, 0);
	return hr;
}

STDMETHODIMP Host::OnElementEvent(const TritonElementEvent* event, DWORD* actions)
{
	if(!event || !actions || !event->currentTarget)
		return E_POINTER;
	*actions = 0;
	// Both buttons share this sink. currentTarget is the element we registered on.
	BSTR id = NULL;
	HRESULT hr = event->currentTarget->get_id(&id);
	if(SUCCEEDED(hr))
		hr = (id && lstrcmpW(id, L"reset") == 0) ? Reset() : DisplayGreeting();
	SysFreeString(id);
	if(FAILED(hr))
		PostMessage(window, WM_APP, 0, hr);
	return hr;
}

HRESULT Host::DisplayGreeting()
{
	BSTR person = NULL, phrase = NULL;
	VARIANT_BOOL exclamation = VARIANT_FALSE;
	HRESULT hr = name->get_value(&person);
	if(SUCCEEDED(hr))
		hr = greeting->get_value(&phrase);
	if(SUCCEEDED(hr))
		hr = excited->get_checked(&exclamation);

	// Write plain text, even when the name contains HTML metacharacters.
	WCHAR text[128];
	if(SUCCEEDED(hr))
		hr = StringCchPrintfW(text, ARRAYSIZE(text), L"%s, %s%s", phrase,
			SysStringLen(person) ? person : L"friend", exclamation ? L"!" : L".");
	SysFreeString(person);
	SysFreeString(phrase);
	if(FAILED(hr))
		return hr;
	BSTR message = SysAllocString(text);
	hr = message ? output->put_innerText(message) : E_OUTOFMEMORY;
	SysFreeString(message);
	return hr;
}

HRESULT Host::Reset()
{
	HRESULT hr = name->put_value(NULL);
	if(SUCCEEDED(hr))
		hr = greeting->put_selectedIndex(0);
	if(SUCCEEDED(hr))
		hr = excited->put_checked(VARIANT_TRUE);
	if(SUCCEEDED(hr))
		hr = output->put_innerText(NULL);
	return hr;
}

void Host::Stop()
{
	// Break both sets of COM connections while the window still owns a reference.
	if(displayButton)
	{
		displayButton->RemoveEventListener(TritonEventClick, this, 0);
		displayButton->Release();
	}
	if(resetButton)
	{
		resetButton->RemoveEventListener(TritonEventClick, this, 0);
		resetButton->Release();
	}
	if(output) output->Release();
	if(excited) excited->Release();
	if(greeting) greeting->Release();
	if(name) name->Release();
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
				MessageBoxW(hwnd, error, L"Standalone Host", MB_ICONERROR);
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
	wc.lpszClassName = L"TritonStandaloneHost";
	wc.hIcon = LoadIcon(instance, MAKEINTRESOURCE(1));
	wc.hIconSm = (HICON)LoadImage(instance, MAKEINTRESOURCE(1), IMAGE_ICON,
		GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED);
	wc.hCursor = LoadCursor(NULL, IDC_ARROW);
	wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
	if(!RegisterClassEx(&wc))
		return 1;

	DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
	RECT rect = {0, 0, 760, 415};
	AdjustWindowRect(&rect, style, FALSE);
	HWND hwnd = CreateWindow(wc.lpszClassName, L"Triton - Standalone Host", style,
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
		MessageBox(NULL, L"Could not load Triton.dll next to StandaloneHost.exe.", L"Standalone Host", MB_ICONERROR);
	OleUninitialize();
	return result;
}
