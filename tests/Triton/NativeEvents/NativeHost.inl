// Run the native DOM cases with the OLE shell test site and an in-memory stream.
namespace NativeEvents
{
static void Require (bool value, int line, PCSTR expression)
{
	if(!value)
	{
		wprintf(L"FAIL NativeEvents line %d %hs\n", line, expression);
		ExitProcess(1);
	}
}

#define REQUIRE(test) Require(!!(test), __LINE__, #test)

static void Pump ()
{
	MSG message;
	for(UINT i = 0; i < 128 && PeekMessageW(&message, NULL, 0, 0, PM_REMOVE); ++i)
	{
		TranslateMessage(&message);
		DispatchMessageW(&message);
	}
}

struct Element
{
	TStackRef<IHTMLElement> html;
	TStackRef<ITritonElementEvents> events;

	Element (IHTMLDocument3* dom, PCWSTR id)
	{
		CStackBSTR name(id);
		TStackRef<IUnknown> first;
		TStackRef<IUnknown> second;
		REQUIRE(S_OK == dom->getElementById(name, &html) && html);
		REQUIRE(S_OK == html->QueryInterface(IID_ITritonElementEvents, reinterpret_cast<void**>(&events)));
		REQUIRE(S_OK == html.QueryInterface(&first) && S_OK == events.QueryInterface(&second));
		REQUIRE(first == static_cast<IUnknown*>(second));
	}

	void Focus ()
	{
		TStackRef<IHTMLElement2> element;
		REQUIRE(S_OK == html.QueryInterface(&element));
		REQUIRE(S_OK == element->focus());
	}

	void Add (DWORD kind, ITritonElementEventSink* sink, DWORD flags = 0)
	{
		REQUIRE(S_OK == events->AddEventListener(kind, sink, flags));
	}

	void Remove (DWORD kind, ITritonElementEventSink* sink, DWORD flags = 0)
	{
		REQUIRE(S_OK == events->RemoveEventListener(kind, sink, flags));
	}
};

// Stream persistence lets the tests exercise both default denial and the
// opt-in interoperability case, using the exact in-memory fixture as input.
class CSite : public CTestSite, public IDispatch, public ITritonContentBootstrap
{
public:
	TStackRef<IStream> input;
	bool bootstrap;
	bool grant;
	UINT requests;
	UINT completed;

	explicit CSite (HWND window) : CTestSite(window), bootstrap(false), grant(false), requests(0), completed(0) {}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(IDispatch)
		UNK_INTERFACE(ITritonContentBootstrap)
		UNK_CHAIN_TO(CTestSite)
	END_UNK_MAP

	IFACEMETHODIMP_(BOOL) IsContentBootstrap () { return bootstrap; }
	IFACEMETHODIMP GetTypeInfoCount (UINT* count) { *count = 0; return S_OK; }
	IFACEMETHODIMP GetTypeInfo (UINT, LCID, ITypeInfo**) { return E_NOTIMPL; }
	IFACEMETHODIMP GetIDsOfNames (REFIID, LPOLESTR*, UINT, LCID, DISPID*) { return E_NOTIMPL; }

	IFACEMETHODIMP Invoke (DISPID id, REFIID, LCID, WORD, DISPPARAMS* params, VARIANT*, EXCEPINFO*, UINT*)
	{
		REQUIRE(id != DISPID_NAVIGATEERROR);
		if(DISPID_DOCUMENTCOMPLETE == id && bootstrap)
		{
			bootstrap = false;
			TStackRef<IWebBrowser2> browser;
			TStackRef<IDispatch> document;
			TStackRef<IPersistStreamInit> persist;
			REQUIRE(S_OK == params->rgvarg[1].pdispVal->QueryInterface(IID_PPV_ARGS(&browser)));
			REQUIRE(S_OK == browser->get_Document(&document) && document);
			REQUIRE(S_OK == document.QueryInterface(&persist));
			REQUIRE(S_OK == persist->Load(input));
		}
		else if(DISPID_DOCUMENTCOMPLETE == id)
		{
			++completed;
		}
		else if(DISPID_TRITON_ALLOWSCRIPTS == id)
		{
			REQUIRE(params->cArgs == 5 && input && !requests);
			REQUIRE(params->rgvarg[3].punkVal == static_cast<IStream*>(input));
			REQUIRE(params->rgvarg[0].vt == (VT_BOOL | VT_BYREF) && !*params->rgvarg[0].pboolVal);
			++requests;
			if(grant)
			{
				*params->rgvarg[0].pboolVal = VARIANT_TRUE;
				grant = false;
			}
		}
		return S_OK;
	}

	void Wait ()
	{
		DWORD start = GetTickCount();
		while(!completed && GetTickCount() - start < 5000)
			Pump();
		REQUIRE(completed == 1 && !bootstrap && !grant);
		completed = 0;
	}
};

struct View
{
	HWND parent;
	TStackRef<CSite> site;
	TStackRef<IConnectionPoint> point;
	DWORD cookie;
	TStackRef<IOleObject> object;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<IHTMLInputElement> text;
	TStackRef<ITritonScriptSession> session;

	explicit View (IClassFactory* factory)
	{
		parent = CreateWindowExW(0, L"STATIC", NULL, WS_POPUP, 0, 0, 640, 400, NULL, NULL, GetModuleHandleW(NULL), NULL);
		REQUIRE(parent);
		site.Attach(__new CSite(parent));
		REQUIRE(site);
		REQUIRE(S_OK == factory->CreateInstance(NULL, IID_IOleObject, reinterpret_cast<void**>(&object)));
		REQUIRE(S_OK == object->SetClientSite(site.StaticCast<IOleClientSite>()));
		REQUIRE(S_OK == object->DoVerb(OLEIVERB_UIACTIVATE, NULL, NULL, 0, NULL, NULL));
		TStackRef<IConnectionPointContainer> events;
		REQUIRE(S_OK == object.QueryInterface(&events));
		REQUIRE(S_OK == events->FindConnectionPoint(DIID_DWebBrowserEvents2, &point));
		REQUIRE(S_OK == point->Advise(site.StaticCast<IDispatch>(), &cookie));

		// Publish the initial blank document before the persistence load.
		TStackRef<ITritonDocumentLoader> loader;
		REQUIRE(S_OK == object.QueryInterface(&loader));
		REQUIRE(S_OK == loader->LoadHtml(SLP(L"<!doctype html>"), L"about:blank"));
		site->Wait();
	}

	~View ()
	{
		Close();
	}

	void Close ()
	{
		if(parent)
		{
			point->Unadvise(cookie);
			object->Close(OLECLOSE_NOSAVE);
			object->SetClientSite(NULL);
			DestroyWindow(parent);
			parent = NULL;
		}
	}

	HWND Control ()
	{
		TStackRef<IOleWindow> window;
		HWND control;
		REQUIRE(S_OK == object.QueryInterface(&window));
		REQUIRE(S_OK == window->GetWindow(&control) && control);
		return control;
	}

	void Key (Element& element, WPARAM key = VK_RETURN)
	{
		element.Focus();
		HWND control = Control();
		LPARAM flags = VK_RETURN == key ? 0x001c0001 : 0x00390001;
		SendMessageW(control, WM_KEYDOWN, key, flags);
		if(parent && IsWindow(control))
		{
			SendMessageW(control, WM_KEYUP, key, flags | 0xc0000000);
		}
	}

	void Load (PCSTR html, UINT length, bool grant = false)
	{
		TStackRef<IWebBrowser2> browser;
		VARIANT flags = {VT_I4};
		flags.lVal = navNoHistory;
		LARGE_INTEGER start = {0};
		REQUIRE(S_OK == CreateStreamOnHGlobal(NULL, TRUE, &site->input));
		REQUIRE(S_OK == site->input->Write(html, length, NULL));
		REQUIRE(S_OK == site->input->Seek(start, STREAM_SEEK_SET, NULL));
		site->grant = grant;
		site->requests = 0;
		site->bootstrap = true;
		REQUIRE(S_OK == object.QueryInterface(&browser));
		REQUIRE(S_OK == browser->Navigate(CStackBSTR(L"about:blank"), &flags, NULL, NULL, NULL));
		WaitAndBind();
		site->input.Release();
	}

	void WaitAndBind ()
	{
		site->Wait();
		text.Release();
		session.Release();
		dom.Release();
		TStackRef<IWebBrowser2> browser;
		TStackRef<IDispatch> document;
		REQUIRE(S_OK == object.QueryInterface(&browser));
		REQUIRE(S_OK == browser->get_Document(&document) && document);
		REQUIRE(S_OK == document.QueryInterface(&dom));
		REQUIRE(S_OK == document.QueryInterface(&session));
		Element field(dom, L"text");
		REQUIRE(S_OK == field.html.QueryInterface(&text));
	}

	HRESULT Source (BSTR* result)
	{
		TStackRef<ITritonAuthoredMarkup> authored;
		CStackBSTR root;
		REQUIRE(S_OK == dom.QueryInterface(&authored));
		return authored->CopyAuthoredMarkup(&root, result);
	}

	void CheckValue (PCWSTR expected)
	{
		CStackBSTR value;
		REQUIRE(S_OK == text->get_value(&value));
		REQUIRE(!lstrcmpW(expected, value));
	}

	void CheckDenied (UINT requests)
	{
		TritonScriptStatus status;
		REQUIRE(S_OK == session->ReadScriptStatus(&status));
		REQUIRE(!status.load && !status.scripts && requests == site->requests);
		REQUIRE(!GetModuleHandleW(L"chakra.dll") && !GetModuleHandleW(L"jscript9.dll") && !GetModuleHandleW(L"jscript.dll"));
	}
};

static UINT liveSinks;
static UINT sequence;

class CSink : public CBaseUnknown, public ITritonElementEventSink
{
public:
	UINT count;
	UINT order;
	DWORD kind;
	DWORD phase;
	DWORD origin;
	DWORD state;
	DWORD actions;
	HRESULT result;
	IHTMLElement* target;
	IHTMLElement* current;
	IHTMLElement* submitter;
	void* context;
	void (*during)(CSink*, const TritonElementEvent*);

	CSink (DWORD response = 0) : count(0), order(0), kind(0), phase(0), origin(0), state(0),
		actions(response), result(S_OK), target(NULL), current(NULL), submitter(NULL), context(NULL), during(NULL)
	{
		++liveSinks;
	}

	~CSink ()
	{
		--liveSinks;
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(ITritonElementEventSink)
	END_UNK_MAP

	IFACEMETHODIMP OnElementEvent (const TritonElementEvent* info, DWORD* response)
	{
		REQUIRE(sizeof(*info) == info->cbSize && response && !*response);
		REQUIRE(info->target && info->currentTarget);
		REQUIRE(!target || target == info->target);
		REQUIRE(!current || current == info->currentTarget);
		REQUIRE(submitter == info->submitter);
		++count;
		order = ++sequence;
		kind = info->kind;
		phase = info->phase;
		origin = info->origin;
		state = info->state;
		if(during)
		{
			during(this, info);
		}
		*response = actions;
		return result;
	}
};

#define FORM "<!doctype html><div id='outer'><form id='form'><input id='text' value='initial'>" \
	"<input id='box' type='checkbox'><button id='reset' type='reset'>Reset</button>" \
	"<button id='submit' type='submit'>Send</button></form></div><div id='other'></div>"

static const char page[] = FORM
	"<script>var field=document.getElementById('text'),button=document.getElementById('reset');"
	"field.value='admitted';button.addEventListener('click',function(e){"
	"field.value=e.defaultPrevented?'prevented':'script';e.preventDefault();});"
	"function tritonCommand(x){button.click();}</script>";

static void Denied (IClassFactory* factory)
{
	View view(factory);
	view.Load(SLP(page));
	view.CheckDenied(1);
	view.CheckValue(L"initial");
	Element outer(view.dom, L"outer");
	Element reset(view.dom, L"reset");
	Element box(view.dom, L"box");
	Element form(view.dom, L"form");
	Element submit(view.dom, L"submit");
	TStackRef<CSink> capture;
	TStackRef<CSink> cancel;
	TStackRef<CSink> bubble;
	capture.Attach(__new CSink);
	cancel.Attach(__new CSink(TritonPreventDefault));
	bubble.Attach(__new CSink);
	capture->current = outer.html;
	bubble->current = outer.html;
	cancel->current = reset.html;
	cancel->target = reset.html;
	outer.Add(TritonEventClick, capture, TritonCapture);
	reset.Add(TritonEventClick, cancel);
	outer.Add(TritonEventClick, bubble);
	REQUIRE(S_FALSE == reset.events->AddEventListener(TritonEventClick, cancel, TritonOnce | TritonPassive));
	REQUIRE(S_FALSE == reset.events->RemoveEventListener(TritonEventClick, cancel, TritonCapture));
	REQUIRE(E_POINTER == reset.events->AddEventListener(TritonEventClick, NULL, 0));
	REQUIRE(E_INVALIDARG == reset.events->AddEventListener(0xffff, cancel, 0));
	REQUIRE(E_INVALIDARG == reset.events->AddEventListener(TritonEventClick, cancel, 0x100));
	CStackBSTR modified(L"edited");
	REQUIRE(S_OK == view.text->put_value(modified));
	view.Key(box, VK_SPACE);
	REQUIRE(!cancel->count);
	capture->target = reset.html;
	bubble->target = reset.html;
	view.Key(reset);
	view.CheckValue(L"edited");
	REQUIRE(cancel->count == 1 && cancel->kind == TritonEventClick && cancel->phase == TritonPhaseTarget);
	REQUIRE(capture->phase == TritonPhaseCapture && bubble->phase == TritonPhaseBubble);
	REQUIRE(capture->order < cancel->order && cancel->order < bubble->order);
	REQUIRE(cancel->origin == TritonOriginKeyboard && cancel->state == (TritonTrusted | TritonCancelable | TritonBubbles));
	REQUIRE(bubble->state & TritonDefaultPrevented);
	REQUIRE(S_OK == view.session->RevokeScript());
	view.Key(reset, VK_SPACE);
	REQUIRE(cancel->count == 2);
	view.CheckValue(L"edited");
	reset.Remove(TritonEventClick, cancel, TritonOnce);
	REQUIRE(S_FALSE == reset.events->RemoveEventListener(TritonEventClick, cancel, 0));
	view.Key(reset);
	view.CheckValue(L"initial");
	REQUIRE(cancel->count == 2 && !(bubble->state & TritonDefaultPrevented));
	outer.Remove(TritonEventClick, capture, TritonCapture);
	outer.Remove(TritonEventClick, bubble);
	cancel->current = form.html;
	cancel->target = form.html;
	cancel->submitter = submit.html;
	form.Add(TritonEventSubmit, cancel);
	view.Key(submit);
	REQUIRE(cancel->count == 3 && cancel->kind == TritonEventSubmit);
	view.CheckDenied(1);
	wprintf(L"PASS denied script, one request, zero admitted scripts, no Chakra, ancestor order, reset default, submitter\n");
}

static void Command (View& view, PCWSTR input)
{
	TStackRef<IDispatch> script;
	TStackRef<IHTMLDocument2> document;
	REQUIRE(S_OK == view.dom.QueryInterface(&document));
	REQUIRE(S_OK == document->get_Script(&script));
	OLECHAR name[] = L"tritonCommand";
	LPOLESTR names[] = {name};
	DISPID id = DISPID_UNKNOWN;
	REQUIRE(S_OK == script->GetIDsOfNames(IID_NULL, names, 1, LOCALE_USER_DEFAULT, &id));
	CStackBSTR argument(input);
	VARIANT value = {VT_BSTR};
	value.bstrVal = argument;
	DISPPARAMS params = {&value, NULL, 1, 0};
	REQUIRE(S_OK == script->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD, &params, NULL, NULL, NULL));
}

static void SyntheticText (CSink* sink, const TritonElementEvent* info)
{
	REQUIRE(TritonOriginSynthetic == info->origin);
	// Both clicks are synthetic. Only the first reenters from running script.
	HRESULT hr = static_cast<IHTMLElement*>(sink->context)->put_innerText(NULL);
	REQUIRE(hr == (1 == sink->count ? E_ACCESSDENIED : S_OK));
}

static void Mixed (IClassFactory* factory)
{
	View view(factory);
	view.Load(SLP(page), true);
	TritonScriptStatus status;
	REQUIRE(S_OK == view.session->ReadScriptStatus(&status));
	REQUIRE(status.load && status.scripts == 1 && !status.exceptions && GetModuleHandleW(L"chakra.dll"));
	view.CheckValue(L"admitted");
	Element reset(view.dom, L"reset");
	TStackRef<CSink> first;
	TStackRef<CSink> last;
	TStackRef<CSink> synthetic;
	first.Attach(__new CSink(TritonPreventDefault));
	last.Attach(__new CSink);
	synthetic.Attach(__new CSink);
	Element output(view.dom, L"other");
	synthetic->context = static_cast<IHTMLElement*>(output.html);
	synthetic->during = SyntheticText;
	CStackBSTR nativeText(L"Native");
	CStackBSTR read;
	REQUIRE(S_OK == output.html->put_innerText(nativeText));
	reset.Add(TritonEventClick, first, TritonOnce | TritonCapture);
	reset.Add(TritonEventClick, last);
	reset.Add(TritonEventClick, synthetic, TritonOnce | TritonIncludeSynthetic);
	Command(view, L"activate");
	REQUIRE(!first->count && !last->count && synthetic->count == 1);
	REQUIRE(synthetic->origin == TritonOriginSynthetic && !(synthetic->state & TritonTrusted));
	REQUIRE(S_OK == output.html->get_innerText(&read) && !lstrcmpW(read, nativeText));
	view.CheckValue(L"script");
	view.Key(reset);
	view.CheckValue(L"prevented");
	REQUIRE(first->count == 1 && last->count == 1 && synthetic->count == 1);
	REQUIRE(first->order < last->order && !(first->state & TritonDefaultPrevented));
	view.Key(reset);
	view.CheckValue(L"script");
	REQUIRE(first->count == 1 && last->count == 2 && (last->state & TritonDefaultPrevented));
	reset.Add(TritonEventClick, synthetic, TritonOnce | TritonIncludeSynthetic);
	// The script listener prevents the reset default on both click paths.
	REQUIRE(S_FALSE == reset.html->click());
	REQUIRE(2 == synthetic->count && 2 == last->count);
	read.Clear();
	REQUIRE(S_OK == output.html->get_innerText(&read) && !SysStringLen(read));
	wprintf(L"PASS native text with an idle script runtime, reentrant script denial and native synthetic click\n");
	REQUIRE(S_OK == view.session->RevokeScript());
	REQUIRE(S_OK == view.session->ReadScriptStatus(&status) && status.disposed);
	REQUIRE(S_OK == output.html->put_innerText(nativeText));
	view.Key(reset);
	REQUIRE(last->count == 3 && !(last->state & TritonDefaultPrevented));
	view.CheckValue(L"initial");
	wprintf(L"PASS admitted script, synthetic opt-in, filtered once, shared cancellation both ways, native after runtime disposal\n");
}

static void Edits (IClassFactory* factory)
{
	static const char edits[] = FORM
		"<script>var b=document.getElementById('reset'),d=document.getElementById('other');"
		"function tritonCommand(x){if(x==='rename')b.setAttribute('id','renamed');"
		"else if(x==='detach')d.removeChild(b);else d.appendChild(b);}</script>";
	View view(factory);
	view.Load(SLP(edits), true);
	Element reset(view.dom, L"reset");
	TStackRef<CSink> sink;
	sink.Attach(__new CSink);
	reset.Add(TritonEventClick, sink);
	Command(view, L"rename");
	Element renamed(view.dom, L"renamed");
	REQUIRE(renamed.html == static_cast<IHTMLElement*>(reset.html));
	view.Key(renamed);
	REQUIRE(sink->count == 1);
	Command(view, L"move");
	view.Key(reset);
	REQUIRE(sink->count == 2);
	Command(view, L"detach");
	REQUIRE(S_FALSE == reset.events->RemoveEventListener(TritonEventClick, sink, 0));
	REQUIRE(CO_E_OBJNOTCONNECTED == reset.events->AddEventListener(TritonEventClick, sink, 0));
	Command(view, L"move");
	view.Key(reset);
	REQUIRE(sink->count == 2);
	reset.Add(TritonEventClick, sink);
	view.Key(reset);
	REQUIRE(sink->count == 3);
	wprintf(L"PASS rename, connected move, committed detach, reinsert and explicit rebind\n");
}

static void Lifetime (IClassFactory* factory)
{
	View view(factory);
	view.Load(SLP(FORM));
	view.CheckDenied(0);
	Element reset(view.dom, L"reset");
	TStackRef<CSink> sink;
	sink.Attach(__new CSink);
	reset.Add(TritonEventClick, sink);
	view.Load(SLP(FORM));
	Element replacement(view.dom, L"reset");
	view.Key(replacement);
	REQUIRE(!sink->count);
	REQUIRE(CO_E_OBJNOTCONNECTED == reset.events->AddEventListener(TritonEventClick, sink, 0));
	REQUIRE(S_FALSE == reset.events->RemoveEventListener(TritonEventClick, sink, 0));
	replacement.Add(TritonEventClick, sink);
	TStackRef<IHTMLDocument2> document;
	REQUIRE(S_OK == view.dom.QueryInterface(&document));
	REQUIRE(S_OK == document->put_designMode(CStackBSTR(L"On")));
	REQUIRE(S_FALSE == replacement.events->RemoveEventListener(TritonEventClick, sink, 0));
	Element editing(view.dom, L"reset");
	REQUIRE(E_ACCESSDENIED == editing.events->AddEventListener(TritonEventClick, sink, 0));
	view.CheckDenied(0);
	wprintf(L"PASS no script, replacement and Design mode\n");
}

static void Actions (IClassFactory* factory)
{
	View view(factory);
	view.Load(SLP(FORM));
	Element outer(view.dom, L"outer");
	Element box(view.dom, L"box");
	TStackRef<IHTMLInputElement> field;
	REQUIRE(S_OK == box.html.QueryInterface(&field));
	TStackRef<CSink> first;
	TStackRef<CSink> second;
	TStackRef<CSink> parent;
	TStackRef<CSink> input;
	TStackRef<CSink> change;
	first.Attach(__new CSink(TritonPreventDefault));
	second.Attach(__new CSink);
	parent.Attach(__new CSink);
	input.Attach(__new CSink(TritonPreventDefault));
	change.Attach(__new CSink);
	box.Add(TritonEventClick, first);
	box.Add(TritonEventClick, second);
	outer.Add(TritonEventClick, parent);
	box.Add(TritonEventInput, input);
	box.Add(TritonEventChange, change);
	VARIANT_BOOL checked;
	view.Key(box, VK_SPACE);
	REQUIRE(S_OK == field->get_checked(&checked) && VARIANT_FALSE == checked);
	REQUIRE(!input->count && !change->count && (second->state & TritonDefaultPrevented));
	first->actions = TritonStopPropagation;
	view.Key(box, VK_SPACE);
	REQUIRE(2 == second->count && 1 == parent->count);
	REQUIRE(1 == input->count && 1 == change->count && !(input->state & TritonCancelable));
	REQUIRE(S_OK == field->get_checked(&checked) && VARIANT_TRUE == checked);
	first->actions = TritonStopImmediate;
	view.Key(box, VK_SPACE);
	REQUIRE(2 == second->count && 1 == parent->count && 2 == change->count);
	first->actions = TritonPreventDefault | 0x8000;
	view.Key(box, VK_SPACE);
	first->actions = TritonPreventDefault;
	first->result = E_FAIL;
	view.Key(box, VK_SPACE);
	first->result = S_FALSE;
	view.Key(box, VK_SPACE);
	REQUIRE(5 == change->count && 5 == second->count && 4 == parent->count);
	first->result = S_OK;
	box.Remove(TritonEventClick, first);
	box.Add(TritonEventClick, first, TritonPassive);
	view.Key(box, VK_SPACE);
	REQUIRE(6 == change->count && !(parent->state & TritonDefaultPrevented));
	view.CheckDenied(0);
	wprintf(L"PASS checkbox rollback, input/change, both stops, invalid masks, failure, S_FALSE and passive\n");
}

struct ThreadCall
{
	ITritonElementEvents* events;
	ITritonElementEventSink* sink;
};

static DWORD WINAPI OtherThread (void* data)
{
	ThreadCall* call = static_cast<ThreadCall*>(data);
	return call->events->AddEventListener(TritonEventClick, call->sink, 0);
}

static void Capacity (IClassFactory* factory)
{
	View view(factory);
	view.Load(SLP(FORM));
	Element outer(view.dom, L"outer");
	TStackRef<CSink> sink;
	sink.Attach(__new CSink);
	ThreadCall call = {outer.events, sink};
	HANDLE thread = CreateThread(NULL, 0, OtherThread, &call, 0, NULL);
	DWORD result = 0;
	REQUIRE(thread && WAIT_OBJECT_0 == WaitForSingleObject(thread, 5000));
	REQUIRE(GetExitCodeThread(thread, &result) && RPC_E_WRONG_THREAD == static_cast<HRESULT>(result));
	CloseHandle(thread);
	for(UINT i = 0; i < 4096; ++i)
	{
		TStackRef<CSink> item;
		item.Attach(__new CSink);
		outer.Add(TritonEventClick, item);
		if(!i)
		{
			sink.Set(item);
		}
	}
	REQUIRE(4096 == liveSinks);
	REQUIRE(S_FALSE == outer.events->AddEventListener(TritonEventClick, sink, TritonPassive));
	REQUIRE(HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA) == outer.events->AddEventListener(TritonEventClick, sink, TritonCapture));
	outer.Remove(TritonEventClick, sink);
	outer.Add(TritonEventClick, sink, TritonCapture);
	view.Close();
	REQUIRE(1 == liveSinks);
	wprintf(L"PASS owner thread, 4096 shared slots, duplicate at capacity, quota recovery, balanced release on close\n");
}

static void NativeInput (IClassFactory* factory)
{
	View view(factory);
	view.Load(SLP(FORM "<details><summary id='head'>Open</summary>Contents</details>"));
	Element box(view.dom, L"box");
	Element head(view.dom, L"head");
	TStackRef<CSink> click;
	TStackRef<CSink> down;
	TStackRef<CSink> up;
	TStackRef<CSink> focus;
	click.Attach(__new CSink);
	down.Attach(__new CSink);
	up.Attach(__new CSink);
	focus.Attach(__new CSink);
	box.Add(TritonEventPointerDown, down);
	box.Add(TritonEventPointerUp, up);
	box.Add(TritonEventClick, click);
	box.Add(TritonEventFocus, focus);
	HWND control = view.Control();
	TStackRef<IHTMLElement2> geometry;
	TStackRef<IHTMLRect> rect;
	POINT point;
	REQUIRE(S_OK == box.html.QueryInterface(&geometry));
	REQUIRE(S_OK == geometry->getBoundingClientRect(&rect));
	REQUIRE(S_OK == rect->get_left(&point.x));
	REQUIRE(S_OK == rect->get_top(&point.y));
	point.x += 6;
	point.y += 6;
	LPARAM at = MAKELPARAM(point.x, point.y);
	SendMessageW(control, WM_LBUTTONDOWN, MK_LBUTTON, at);
	SendMessageW(control, WM_LBUTTONUP, 0, at);
	REQUIRE(1 == down->count && 1 == up->count && 1 == click->count && 1 == focus->count);
	REQUIRE(down->order < up->order && up->order < click->order && TritonOriginPointer == click->origin);
	TStackRef<IAccessible> root;
	TStackRef<IAccessible> checkbox;
	VARIANT hit = {VT_EMPTY};
	VARIANT self = {VT_I4};
	self.lVal = CHILDID_SELF;
	REQUIRE(ClientToScreen(control, &point));
	REQUIRE(S_OK == AccessibleObjectFromWindow(control, static_cast<DWORD>(OBJID_CLIENT), IID_IAccessible,
		reinterpret_cast<void**>(&root)));
	REQUIRE(S_OK == root->accHitTest(point.x, point.y, &hit) && VT_DISPATCH == hit.vt);
	REQUIRE(S_OK == hit.pdispVal->QueryInterface(IID_IAccessible, reinterpret_cast<void**>(&checkbox)));
	VariantClear(&hit);
	REQUIRE(SUCCEEDED(checkbox->accDoDefaultAction(self)));
	REQUIRE(2 == click->count && TritonOriginAccessibility == click->origin);
	head.Add(TritonEventKeyDown, down);
	head.Add(TritonEventKeyUp, up);
	head.Add(TritonEventClick, click);
	head.Add(TritonEventFocusIn, focus);
	view.Key(head, VK_SPACE);
	REQUIRE(2 == down->count && 2 == up->count && 3 == click->count && 2 == focus->count);
	REQUIRE(TritonEventKeyDown == down->kind && TritonEventKeyUp == up->kind && TritonOriginKeyboard == click->origin);
	view.CheckDenied(0);
	wprintf(L"PASS pointer, focus, accessibility and keyboard activation of ordinary summary element\n");
}

static void Dialog (IClassFactory* factory)
{
	View view(factory);
	view.Load(SLP(FORM "<button id='show' type='button' commandfor='dialog' command='show-modal'>Open</button>"
		"<dialog id='dialog' closedby='any'><button id='request' type='button' commandfor='dialog' command='request-close'>Dismiss</button></dialog>"));
	Element show(view.dom, L"show");
	Element request(view.dom, L"request");
	Element dialog(view.dom, L"dialog");
	TStackRef<CSink> cancel;
	TStackRef<CSink> close;
	TStackRef<CSink> command;
	cancel.Attach(__new CSink(TritonPreventDefault));
	close.Attach(__new CSink);
	command.Attach(__new CSink);
	dialog.Add(TritonEventCommand, command);
	dialog.Add(TritonEventCancel, cancel, TritonOnce);
	dialog.Add(TritonEventClose, close);
	view.Key(show);
	view.Key(request);
	Pump();
	REQUIRE(command->count == 2 && cancel->count == 1 && !close->count);
	REQUIRE(TritonCancelable & cancel->state);
	view.Key(request);
	Pump();
	REQUIRE(command->count == 3 && cancel->count == 1 && close->count == 1);
	REQUIRE(!(close->state & (TritonBubbles | TritonCancelable)));
	view.CheckDenied(0);
	wprintf(L"PASS dialog command, canceled request, once and deferred close without scripts\n");
}

struct Change
{
	View* view;
	Element* button;
	CSink* pending;
	CSink* added;
};

static void ChangeDuringEvent (CSink* sink, const TritonElementEvent*)
{
	Change* change = static_cast<Change*>(sink->context);
	change->button->Remove(TritonEventClick, sink);
	change->button->Remove(TritonEventClick, change->pending);
	change->button->Add(TritonEventClick, change->added);
}

static void Nested (CSink* sink, const TritonElementEvent*)
{
	Change* change = static_cast<Change*>(sink->context);
	REQUIRE(S_FALSE == change->button->events->RemoveEventListener(TritonEventClick, sink, TritonCapture));
	if(1 == sink->count)
	{
		Element box(change->view->dom, L"box");
		change->view->Key(box, VK_SPACE);
	}
}

static void CloseDuringEvent (CSink* sink, const TritonElementEvent*)
{
	static_cast<View*>(sink->context)->Close();
}

struct TextCall
{
	IHTMLElement* local;
	IHTMLElement* foreign;
	View* nested;
};

static void WriteText (CSink* sink, const TritonElementEvent*)
{
	TextCall* call = static_cast<TextCall*>(sink->context);
	CStackBSTR value(L"First\r\nSecond");
	REQUIRE(S_OK == call->foreign->put_innerText(value));
	if(call->nested)
	{
		Element button(call->nested->dom, L"reset");
		call->nested->Key(button);
		REQUIRE(S_OK == call->foreign->put_innerText(NULL));
	}
	REQUIRE(S_OK == call->local->put_innerText(value));
	CStackBSTR markup;
	REQUIRE(S_OK == call->local->get_innerHTML(&markup));
	REQUIRE(markup && wcsstr(markup, L"First<br") && wcsstr(markup, L"Second"));
}

static void NestedText (IClassFactory* factory)
{
	View first(factory);
	View second(factory);
	first.Load(SLP(page));
	second.Load(SLP(FORM "<output id='result'>Waiting</output>"));
	Element outer(first.dom, L"reset");
	Element inner(second.dom, L"reset");
	Element a(first.dom, L"other");
	Element b(second.dom, L"result");
	CStackBSTR typed(L"preserve me");
	REQUIRE(S_OK == first.text->put_value(typed));
	TextCall outside = {a.html, b.html, &second};
	TextCall inside = {b.html, a.html, NULL};
	TStackRef<CSink> one;
	TStackRef<CSink> two;
	one.Attach(__new CSink(TritonPreventDefault));
	two.Attach(__new CSink(TritonPreventDefault));
	one->context = &outside;
	two->context = &inside;
	one->during = WriteText;
	two->during = WriteText;
	outer.Add(TritonEventClick, one, TritonOnce);
	inner.Add(TritonEventClick, two, TritonOnce);
	first.Key(outer);
	REQUIRE(1 == one->count && 1 == two->count);
	REQUIRE(S_OK == a.html->put_innerText(NULL));
	REQUIRE(S_OK == b.html->put_innerText(NULL));
	first.CheckValue(typed);
	first.CheckDenied(1);
	second.CheckDenied(0);
	wprintf(L"PASS nested callbacks can update either current document on the STA and preserve form state\n");
}

static void Reentry (IClassFactory* factory)
{
	View view(factory);
	view.Load(SLP(FORM));
	Element outer(view.dom, L"outer");
	Element reset(view.dom, L"reset");
	TStackRef<CSink> callback;
	TStackRef<CSink> pending;
	TStackRef<CSink> added;
	callback.Attach(__new CSink);
	pending.Attach(__new CSink);
	added.Attach(__new CSink);
	Change change = {&view, &reset, pending, added};
	callback->context = &change;
	callback->during = ChangeDuringEvent;
	reset.Add(TritonEventClick, callback);
	reset.Add(TritonEventClick, pending);
	view.Key(reset);
	REQUIRE(1 == callback->count && !pending->count && !added->count);
	view.Key(reset);
	REQUIRE(1 == added->count);
	callback->count = 0;
	change.button = &outer;
	callback->during = Nested;
	outer.Add(TritonEventClick, callback, TritonOnce | TritonCapture);
	outer.Add(TritonEventClick, pending);
	view.Key(reset);
	REQUIRE(1 == callback->count && 2 == pending->count && 2 == added->count);
	callback->context = &view;
	callback->during = CloseDuringEvent;
	outer.Add(TritonEventClick, callback, TritonCapture);
	view.Key(reset);
	REQUIRE(!view.parent && 2 == callback->count && 2 == pending->count && 2 == added->count);
	wprintf(L"PASS self-removal, pending removal, addition, nested once, close from capture callback\n");
}

static void Reload (CSink* sink, const TritonElementEvent*)
{
	Change* change = static_cast<Change*>(sink->context);
	View& view = *change->view;
	TStackRef<IPersistStreamInit> persistence;
	TStackRef<IStream> content;
	TStackRef<IHTMLDocument3> same(view.dom);
	REQUIRE(S_OK == view.dom.QueryInterface(&persistence));
	LARGE_INTEGER start = {0};
	REQUIRE(S_OK == CreateStreamOnHGlobal(NULL, TRUE, &content));
	REQUIRE(S_OK == content->Write(SLP(FORM), NULL));
	REQUIRE(S_OK == content->Seek(start, STREAM_SEEK_SET, NULL));
	Element stale(view.dom, L"other");
	REQUIRE(S_OK == persistence->Load(content));
	REQUIRE(FAILED(stale.html->put_innerText(NULL)));
	view.WaitAndBind();
	REQUIRE(view.dom == static_cast<IHTMLDocument3*>(same));
	Element replacement(view.dom, L"reset");
	Element output(view.dom, L"other");
	CStackBSTR ready(L"Loaded");
	REQUIRE(FAILED(stale.html->put_innerText(ready)));
	REQUIRE(S_OK == output.html->put_innerText(ready));
	REQUIRE(replacement.html != static_cast<IHTMLElement*>(change->button->html));
	replacement.Add(TritonEventClick, change->added);
	CStackBSTR value(L"replacement");
	REQUIRE(S_OK == view.text->put_value(value));
}

static void ReplaceDuringCapture (IClassFactory* factory)
{
	View view(factory);
	view.Load(SLP(FORM));
	Element outer(view.dom, L"outer");
	Element button(view.dom, L"reset");
	TStackRef<CSink> reload;
	TStackRef<CSink> pending;
	TStackRef<CSink> added;
	TStackRef<IPersistStreamInit> persistence;
	REQUIRE(S_OK == view.dom.QueryInterface(&persistence));
	REQUIRE(S_FALSE == persistence->IsDirty());
	reload.Attach(__new CSink);
	pending.Attach(__new CSink);
	added.Attach(__new CSink);
	Change change = {&view, &button, pending, added};
	reload->context = &change;
	reload->during = Reload;
	outer.Add(TritonEventClick, reload, TritonCapture);
	button.Add(TritonEventClick, pending);
	REQUIRE(S_FALSE == persistence->IsDirty());
	view.Key(button);
	REQUIRE(1 == reload->count && !pending->count);
	REQUIRE(!added->count);
	view.CheckValue(L"replacement");
	Element replacement(view.dom, L"reset");
	view.Key(replacement);
	REQUIRE(added->count == 1);
	view.CheckValue(L"initial");
	wprintf(L"PASS clean registration, same-document reload during capture, no stale delivery or default\n");
}

#include "NativeDom.inl"

static void Run (IClassFactory* factory, bool mixed)
{
	NativeDom(factory, mixed);
	if(mixed)
	{
		Mixed(factory);
		REQUIRE(!liveSinks);
		Edits(factory);
		REQUIRE(!liveSinks);
	}
	else
	{
		Denied(factory);
		REQUIRE(!liveSinks);
		ReplaceDuringCapture(factory);
		REQUIRE(!liveSinks);
		Actions(factory);
		REQUIRE(!liveSinks);
		Lifetime(factory);
		REQUIRE(!liveSinks);
		NativeInput(factory);
		REQUIRE(!liveSinks);
		Dialog(factory);
		REQUIRE(!liveSinks);
		ProgrammaticDialog(factory);
		REQUIRE(!liveSinks);
		Reentry(factory);
		REQUIRE(!liveSinks);
		NestedText(factory);
		REQUIRE(!liveSinks);
		Capacity(factory);
		REQUIRE(!liveSinks);
		REQUIRE(!GetModuleHandleW(L"chakra.dll") && !GetModuleHandleW(L"jscript9.dll") && !GetModuleHandleW(L"jscript.dll"));
	}
}

#undef FORM
#undef REQUIRE
}
