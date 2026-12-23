#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <exdispid.h>
#include <math.h>
#include "Library\Util\Shell.h"
#include "TritonControl.h"

enum { InlineFrameTimeout = 30000 };

CTritonControl* CTritonControl::FrameRoot ()
{
	CTritonControl* root = this;
	while(root->m_frameParent)
	{
		root = root->m_frameParent;
	}
	return root;
}

CTritonControl* CTritonControl::FindInlineFrame (PCWSTR name, UINT depth)
{
	if(!m_srDocument || depth >= TritonMaxInlineDepth)
	{
		return NULL;
	}
	CTritonTextContent* content = m_srDocument->GetTextContent();
	for(sysint i = 0; i < content->FrameCount(); i++)
	{
		const TritonInlineFrame& frame = content->Frame(i);
		if(frame.control)
		{
			if(frame.name && 0 == lstrcmpW(frame.name, name))
			{
				return frame.control;
			}
			CTritonControl* match = frame.control->FindInlineFrame(name, depth + 1);
			if(match)
			{
				return match;
			}
		}
	}
	return NULL;
}

HRESULT CTritonControl::CheckInlineFrameUrl (PCWSTR url) const
{
	HRESULT hr = S_OK;
	if(m_frameDepth)
	{
		CheckIf(!m_frameParent, OLE_E_NOCONNECTION);
		if(IsTritonHttpUrl(url))
		{
			CheckIf(!m_frameOrigin || !IsTritonSameOrigin(m_frameOrigin, url), E_ACCESSDENIED);
		}
		else if(TStrMatchLeftIChecked(url, SLP(L"file:")))
		{
			CheckIf(!m_frameOrigin || !TStrMatchLeftIChecked(static_cast<BSTR>(m_frameOrigin), SLP(L"file:")), E_ACCESSDENIED);
		}
		else if(0 != lstrcmpiW(url, L"about:blank") && !TStrMatchLeftIChecked(url, SLP(L"data:")))
		{
			CheckIf(!m_frameOrigin || !HasSameTritonCustomScheme(m_frameOrigin, url), E_ACCESSDENIED);
		}
	}

Cleanup:
	return hr;
}

HRESULT CTritonControl::ResolveNavigationTarget (PCWSTR target, CTritonControl** result)
{
	HRESULT hr = S_OK;
	CTritonControl* destination = this;
	if(target && *target && 0 != lstrcmpiW(target, L"_self"))
	{
		if(0 == lstrcmpiW(target, L"_parent"))
		{
			destination = m_frameParent ? m_frameParent : this;
		}
		else if(0 == lstrcmpiW(target, L"_top"))
		{
			destination = FrameRoot();
		}
		else
		{
			CheckIf(*target == L'_', E_NOTIMPL);
			destination = FrameRoot()->FindInlineFrame(target);
			CheckIf(!destination, OLE_E_NOCONNECTION);
		}
	}
	CheckIf(m_fFrameSandboxed && destination != this, E_ACCESSDENIED);
	*result = destination;

Cleanup:
	return hr;
}

HRESULT CTritonControl::QueueTargetNavigation (BSTR url, PCWSTR target, LONG flags, CMemoryStream* post, PCWSTR type, DWORD kind)
{
	HRESULT hr;
	CTritonControl* destination;
	CStackBSTR base;
	CStackBSTR resolved;
	Check(ResolveNavigationTarget(target, &destination));
	if(destination != this && !UrlIsW(url, URLIS_URL))
	{
		CheckIf(!m_srDocument, OLE_E_NOCONNECTION);
		Check(m_srDocument->GetBaseUrl(&base));
		WCHAR combined[4096];
		DWORD length = ARRAYSIZE(combined);
		Check(UrlCombineW(base, url, combined, &length, 0));
		resolved.Attach(SysAllocStringLen(combined, length));
		CheckAlloc(resolved);
		url = resolved;
	}
	hr = destination->QueueNavigation(url, flags, post, type, target, destination == this && !IsFrameContext() ? kind : 0);

Cleanup:
	return hr;
}

sysint CTritonControl::LinkAtPoint (LPARAM point) const
{
	if(m_srDocument && !m_srDocument->IsDesignMode())
	{
		CTritonTextContent* content = m_srDocument->GetTextContent();
		bool text;
		return content->LinkElement(m_renderer.ElementAtPoint(content, GET_X_LPARAM(point), GET_Y_LPARAM(point), &text));
	}
	return -1;
}

HRESULT CTritonControl::FollowLink (sysint index)
{
	HRESULT hr;
	TStackRef<CTritonDocument> document(m_srDocument);
	CheckIf(!m_srDocument || m_srDocument->IsDesignMode(), E_ACCESSDENIED);
	CTritonTextContent* content = m_srDocument->GetTextContent();
	const TritonStyledElement& link = content->GetElement(index);
	CheckIf(!link.bstrHref || TStrMatchLeftIChecked(link.bstrHref, SLP(L"javascript:")), E_ACCESSDENIED);
	PCWSTR target = link.bstrTarget ? static_cast<BSTR>(link.bstrTarget) : content->BaseTarget();
	if(TStrMatchLeftIChecked(link.bstrHref, SLP(L"mailto:")))
	{
		CStackBSTR url(SysAllocStringLen(link.bstrHref, SysStringLen(link.bstrHref)));
		CheckAlloc(url);
		CheckIf(m_fFrameSandboxed, E_ACCESSDENIED);
		CheckIf(url.Length() >= 4096, E_INVALIDARG);
		for(UINT i = 0; i < url.Length(); i++)
		{
			WCHAR ch = static_cast<BSTR>(url)[i];
			CheckIf(ch < L' ' || 0x7f == ch, E_INVALIDARG);
		}
		TStackRef<CTritonDocumentRequest> request;
		request.Attach(__new CTritonDocumentRequest(CTritonDocumentRequest::Url));
		CheckAlloc(request);
		if(target && *target)
		{
			request->m_bstrTargetName.Attach(SysAllocString(target));
			CheckAlloc(request->m_bstrTargetName);
		}
		ULONG_PTR load = m_nDocumentLoad;
		Check(BeforeDocumentLoad(url, request, load));
		CheckIfIgnore(load != m_nDocumentLoad || !PresentationWindow() || document != static_cast<CTritonDocument*>(m_srDocument), E_ABORT);
		SHELLEXECUTEINFOW execute = {sizeof(execute)};
		execute.fMask = SEE_MASK_FLAG_NO_UI;
		execute.hwnd = GetAncestor(PresentationWindow(), GA_ROOT);
		execute.lpVerb = L"open";
		execute.lpFile = url;
		execute.nShow = SW_SHOWNORMAL;
		hr = HrShellExecuteEx(&execute);
		if(FAILED(hr))
		{
			NotifyDocumentError(url, hr, load);
		}
	}
	else
	{
		hr = QueueTargetNavigation(link.bstrHref, target, 0, NULL, NULL, TritonCookieLink);
	}

Cleanup:
	return hr;
}

HRESULT CTritonControl::QueueInlineFrame (TritonInlineFrame& item, BSTR base, bool fExternalResources)
{
	HRESULT hr;
	TStackRef<CTritonDocumentRequest> request;
	CStackBSTR url;
	bool fInline = item.srcdoc || !SysStringLen(item.src);
	if(!fInline)
	{
		WCHAR combined[4096];
		DWORD length = ARRAYSIZE(combined);
		if(SUCCEEDED(UrlCombineW(base, item.src, combined, &length, 0)) && SUCCEEDED(CheckInlineFrameUrl(combined)))
		{
			url.Attach(SysAllocStringLen(combined, length));
			CheckAlloc(url);
			fInline = 0 == lstrcmpiW(url, L"about:blank");
		}
		else
		{
			fInline = true;
		}
	}
	request.Attach(__new CTritonDocumentRequest(fInline ? CTritonDocumentRequest::Html : CTritonDocumentRequest::Url));
	CheckAlloc(request);
	if(fInline)
	{
		request->m_fExternalResources = fExternalResources;
		request->m_bstrText.Attach(SysAllocStringLen(item.srcdoc, SysStringLen(item.srcdoc)));
		CheckAlloc(request->m_bstrText);
		request->m_bstrUrl.Attach(SysAllocString(item.srcdoc ? L"about:srcdoc" : L"about:blank"));
		CheckAlloc(request->m_bstrUrl);
		request->m_bstrFallbackBase.Attach(SysAllocStringLen(base, SysStringLen(base)));
		CheckAlloc(request->m_bstrFallbackBase);
	}
	else
	{
		request->m_bstrUrl.Attach(url.Detach());
	}
	hr = QueueDocument(request);

Cleanup:
	return hr;
}

HRESULT CTritonControl::StageInlineFrames (CTritonDocumentRequest* request, CTritonDocument* document, BSTR url, ULONG_PTR load)
{
	HRESULT hr = S_OK;
	CTritonTextContent* content = document->GetTextContent();
	CheckIfIgnore(!content->FrameCount() || m_frameDepth >= TritonMaxInlineDepth, S_OK);
	if(!request->m_srStagedDocument)
	{
		TStackRef<CTritonControl> root(FrameRoot());
		CStackBSTR base;
		Check(document->GetBaseUrl(&base));
		PCWSTR origin = m_frameDepth ? static_cast<BSTR>(m_frameOrigin) : url;
		if(!m_frameDepth && !request->m_fAllowOriginResources &&
			(IsTritonHttpUrl(origin) || TStrMatchLeftIChecked(origin, SLP(L"file:"))))
		{
			origin = NULL;
		}
		request->m_srStagedDocument.Set(document);
		request->m_dwFrameStart = GetTickCount();
		for(sysint i = 0; i < content->FrameCount() && root->m_frameCount < TritonMaxInlineFrames; i++)
		{
			TritonInlineFrame& frame = content->Frame(i);
			frame.base.Attach(SysAllocStringLen(base, SysStringLen(base)));
			CheckAlloc(frame.base);
			TStackRef<CTritonControl> child;
			child.Attach(__new CTritonControl(m_hInstance));
			CheckAlloc(child);
			CStackBSTR blank;
			blank.Attach(SysAllocString(L"about:blank"));
			CheckAlloc(blank);
			child->m_serialization = content->DomArena()->serialization;
			Check(CTritonDocument::Create(NULL, blank, false, &child->m_srDocument, child->m_serialization, NULL, base));
			if(origin)
			{
				child->m_frameOrigin.Attach(SysAllocString(origin));
				CheckAlloc(child->m_frameOrigin);
			}
			child->m_frameParent = this;
			child->m_pFrameOwner = content;
			child->m_frameDepth = m_frameDepth + 1;
			child->m_frameElement = frame.element;
			child->m_fFrameStaged = true;
			child->m_fFrameSandboxed = m_fFrameSandboxed || frame.sandboxed;
			child->m_fFrameForms = m_fFrameForms && (!frame.sandboxed || frame.allowForms);
			child->m_fFrameScrolling = !frame.scrolling || 0 != lstrcmpiW(frame.scrolling, L"no");
			frame.control = child;
			frame.browser.Set(child.StaticCast<IWebBrowser2>());
			root->m_frameCount++;
			CheckIf(root->m_nextAccessibleScope == ULONG_MAX, HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW));
			child->m_accessibleScope = ++root->m_nextAccessibleScope;
			child->m_srDocument->SetControl(child);
			Check(child->QueueInlineFrame(frame, base, request->m_fExternalResources));
			CheckIfIgnore(load != m_nDocumentLoad, E_ABORT);
		}
	}
	for(sysint i = 0; i < content->FrameCount(); i++)
	{
		CTritonControl* child = content->Frame(i).control;
		if(child && (READYSTATE_LOADING == child->m_eDocumentState || READYSTATE_INTERACTIVE == child->m_eDocumentState))
		{
			CheckIfIgnore(GetTickCount() - request->m_dwFrameStart < InlineFrameTimeout, S_FALSE);
			child->CancelDocumentLoad();
		}
	}
	hr = S_OK;

Cleanup:
	return hr;
}

bool CTritonControl::IsFrameContext () const
{
	return 0 != m_frameDepth;
}

HWND CTritonControl::PresentationWindow () const
{
	const CTritonControl* root = this;
	while(root->m_frameParent)
	{
		root = root->m_frameParent;
	}
	return root->m_hwnd;
}

VOID CTritonControl::ReadDocumentViewport (FLOAT& width, FLOAT& height)
{
	if(IsFrameContext())
	{
		width = m_frameViewport.width > 0.0f ? m_frameViewport.width : -1.0f;
		height = m_frameViewport.height > 0.0f ? m_frameViewport.height : -1.0f;
	}
	else
	{
		m_renderer.ReadViewport(m_hwnd, width, height);
	}
}

HRESULT CTritonControl::PrepareDocumentLayout (CTritonTextContent* content)
{
	if(!IsFrameContext())
	{
		return m_renderer.PrepareContent(m_hwnd, content);
	}
	if(m_frameViewport.width <= 0.0f || m_frameViewport.height <= 0.0f)
	{
		return S_FALSE;
	}
	return m_renderer.PrepareViewport(content, m_frameViewport.width, m_frameViewport.height, FrameRoot()->m_renderer.Graphics());
}

VOID CTritonControl::InvalidatePresentation ()
{
	if(m_hwnd)
	{
		InvalidateRect(m_hwnd, NULL, FALSE);
	}
	else if(IsFrameContext() && m_frameParent)
	{
		CTritonControl* root = FrameRoot();
		const D2D1_RECT_F& clip = m_frameViewport.rootClip;
		if(root->m_hwnd && m_frameScene == root->m_frameScene && clip.left < clip.right && clip.top < clip.bottom)
		{
			// Include the antialiased edge of the last painted viewport.
			RECT pixels = {
				static_cast<LONG>(floorf(root->m_renderer.CssToClientPixels(clip.left))),
				static_cast<LONG>(floorf(root->m_renderer.CssToClientPixels(clip.top))),
				static_cast<LONG>(ceilf(root->m_renderer.CssToClientPixels(clip.right))),
				static_cast<LONG>(ceilf(root->m_renderer.CssToClientPixels(clip.bottom)))};
			InvalidateRect(root->m_hwnd, &pixels, FALSE);
		}
	}
}

VOID CTritonControl::BeginFrameReplay ()
{
	if(!++m_frameScene)
	{
		++m_frameScene;
	}
}

HRESULT CTritonControl::PrepareFrame (const CTritonTextContent& owner, sysint element, const TritonFrameViewport& viewport,
	const TArray<TritonViewportClip>& clips, const CTritonDisplayList** display, FLOAT& scrollX, FLOAT& scrollY, TritonViewportPaint& paint)
{
	HRESULT hr;
	const sysint index = owner.GetElement(element).iFrame;
	CheckIfIgnore(index < 0 || index >= owner.FrameCount(), S_FALSE);
	CTritonControl* child = owner.Frame(index).control;
	CheckIfIgnore(!child || !child->IsFrameContext() || !child->m_srDocument || child->m_pFrameOwner != &owner, S_FALSE);
	const sysint count = clips.Length();
	const bool moved = 0 != memcmp(&viewport, &child->m_frameViewport, sizeof(viewport)) || count != child->m_frameClips.Length() ||
		(count && 0 != memcmp(&clips[0], &child->m_frameClips[0], count * sizeof(TritonViewportClip)));
	Check(child->m_frameClips.Resize(count));
	if(count)
	{
		CopyMemory(&child->m_frameClips[0], &clips[0], count * sizeof(TritonViewportClip));
	}
	child->m_frameViewport = viewport;
	child->m_frameScene = m_frameScene;
	CTritonTextContent* content = child->m_srDocument->GetTextContent();
	if(READYSTATE_COMPLETE == child->m_eDocumentState &&
		(content->HasViewportQueries() || content->HasPointerRules() || content->HasWindowlessForms()) &&
		child->m_srDocument->NeedsViewport(viewport.width, viewport.height))
	{
		// Updating styles can resume URLMON or call out to the host. Do it after paint.
		Check(child->StartDocumentTimer(TRITON_VIEWPORT_TIMER, 15));
	}
	Check(child->PrepareDocumentLayout(content));
	child->m_renderer.ReadScroll(scrollX, scrollY);
	child->ReadViewPaint(content, paint);
	if(paint.selection.formComposition &&
		S_OK == child->m_renderer.Display().PrepareFormComposition(m_renderer.Graphics(), paint.selection, &paint.formComposition))
	{
		paint.selection.formCompositionLayout = paint.formComposition;
	}
	if(moved || child->m_framePaintScrollX != scrollX || child->m_framePaintScrollY != scrollY)
	{
		child->m_framePaintScrollX = scrollX;
		child->m_framePaintScrollY = scrollY;
		if(child->m_textServices)
		{
			child->QueueTextServicesUpdate();
		}
	}
	if(child->m_fFrameScrolling)
	{
		child->m_renderer.ReadViewportScrollbars(paint.scrollbars);
	}
	*display = &child->m_renderer.Display();
	hr = S_OK;

Cleanup:
	return hr;
}

HRESULT CTritonControl::PostDocumentLoad (ULONG_PTR generation)
{
	HRESULT hr = S_OK;
	if(IsFrameContext())
	{
		hr = QueueFrameWork(0, generation, 0);
	}
	else
	{
		CheckIfGetLastError(!PostMessageW(m_hwnd, WM_TRITON_LOAD_DOCUMENT, generation, 0));
	}

Cleanup:
	return hr;
}

HRESULT CTritonControl::StartDocumentTimer (UINT kind, UINT interval)
{
	HRESULT hr = S_OK;
	if(IsFrameContext())
	{
		hr = QueueFrameWork(kind, m_nDocumentLoad, interval);
	}
	else
	{
		CheckIfGetLastError(!SetTimer(m_hwnd, kind, interval, NULL));
	}

Cleanup:
	return hr;
}

VOID CTritonControl::StopDocumentTimer (UINT kind)
{
	if(IsFrameContext())
	{
		CTritonControl* root = FrameRoot();
		for(sysint i = root->m_frameWork.Length(); i > 0; i--)
		{
			const FrameWork& work = root->m_frameWork[i - 1];
			if(work.owner == this && work.kind == kind)
			{
				root->RemoveFrameWork(i - 1);
			}
		}
		root->ArmFrameTimer();
	}
	else if(m_hwnd && kind)
	{
		KillTimer(m_hwnd, kind);
	}
}

HRESULT CTritonControl::QueueFrameWork (UINT kind, ULONG_PTR generation, UINT interval)
{
	HRESULT hr;
	CTritonControl* root = FrameRoot();
	sysint previous = -1;
	FrameWork work = {this, generation, kind, 0, interval, GetTickCount() + interval};
	CheckIf(root->m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(root == this || !root->m_hwnd || root->m_fChangingActivation, OLE_E_NOT_INPLACEACTIVE);
	for(sysint i = 0; i < root->m_frameWork.Length(); i++)
	{
		const FrameWork& current = root->m_frameWork[i];
		if(current.owner == this && current.kind == kind)
		{
			CheckIfIgnore(current.generation == generation, S_OK);
			previous = i;
			break;
		}
	}
	// Never reuse a token. A removed timer may still have a message in the queue.
	CheckIf(root->m_nextFrameWork == static_cast<UINT_PTR>(-1), HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW));
	work.token = ++root->m_nextFrameWork;
	Check(root->m_frameWork.Append(work));
	AddRef();
	if(interval ? FAILED(root->ArmFrameTimer()) : !PostMessageW(root->m_hwnd, WM_TRITON_FRAME_WORK, work.token, 0))
	{
		hr = E_FAIL;
		root->RemoveFrameWork(root->m_frameWork.Length() - 1);
		goto Cleanup;
	}
	if(previous >= 0)
	{
		root->RemoveFrameWork(previous);
		if(interval)
		{
			root->ArmFrameTimer();
		}
	}
	hr = S_OK;

Cleanup:
	return hr;
}

VOID CTritonControl::RemoveFrameWork (sysint index)
{
	FrameWork work;
	m_frameWork.Remove(index, &work);
	work.owner->Release();
}

VOID CTritonControl::ClearFrameWork ()
{
	if(m_hwnd)
	{
		KillTimer(m_hwnd, TRITON_FRAME_TIMER);
	}
	while(m_frameWork.Length())
	{
		RemoveFrameWork(m_frameWork.Length() - 1);
	}
}

HRESULT CTritonControl::ArmFrameTimer ()
{
	HRESULT hr = S_OK;
	CheckIfIgnore(!m_hwnd, S_OK);
	const DWORD now = GetTickCount();
	DWORD delay = MAXDWORD;
	for(sysint i = 0; i < m_frameWork.Length(); i++)
	{
		const FrameWork& work = m_frameWork[i];
		if(work.interval)
		{
			delay = min(delay, static_cast<DWORD>(max(1L, static_cast<LONG>(work.due - now))));
		}
	}
	if(MAXDWORD == delay)
	{
		KillTimer(m_hwnd, TRITON_FRAME_TIMER);
	}
	else
	{
		CheckIfGetLastError(!SetTimer(m_hwnd, TRITON_FRAME_TIMER, delay, NULL));
	}

Cleanup:
	return hr;
}

VOID CTritonControl::DispatchFrameTimer ()
{
	KillTimer(m_hwnd, TRITON_FRAME_TIMER);
	const DWORD ready = GetTickCount();
	const UINT_PTR last = m_nextFrameWork;
	UINT_PTR previous = 0;
	// Callbacks can replace the tree or enqueue new work. Look up each token again after dispatch.
	while(m_hwnd)
	{
		bool found = false;
		for(sysint i = 0; i < m_frameWork.Length(); i++)
		{
			FrameWork& work = m_frameWork[i];
			if(work.interval && work.token > previous && work.token <= last && static_cast<LONG>(ready - work.due) >= 0)
			{
				work.due = ready + work.interval;
				previous = work.token;
				found = true;
				break;
			}
		}
		if(!found)
		{
			break;
		}
		DispatchFrameWork(previous);
	}
	ArmFrameTimer();
}

VOID CTritonControl::DispatchFrameWork (UINT_PTR token)
{
	for(sysint i = 0; i < m_frameWork.Length(); i++)
	{
		const FrameWork work = m_frameWork[i];
		if(work.token != token)
		{
			continue;
		}
		TStackRef<CTritonControl> owner(work.owner);
		if(owner->m_nDocumentLoad != work.generation || !owner->m_frameParent || owner->FrameRoot() != this)
		{
			RemoveFrameWork(i);
			return;
		}
		switch(work.kind)
		{
		case 0:
			RemoveFrameWork(i);
			owner->ProcessDocument(work.generation);
			break;
		case TRITON_URL_TIMER:
			owner->PollUrlLoad();
			break;
		case TRITON_IFRAME_TIMER:
			owner->PollInlineFrames();
			break;
		case TRITON_ACCESSIBILITY_WORK:
			RemoveFrameWork(i);
			owner->DeliverAccessibility();
			break;
		case TRITON_DISCLOSURE_WORK:
			RemoveFrameWork(i);
			if(owner->m_srDocument)
			{
				owner->m_srDocument->DeliverDisclosureToggles();
			}
			break;
		case TRITON_CARET_TIMER:
			owner->BlinkEditCaret();
			break;
		case TRITON_SELECTION_TIMER:
			owner->ScrollCapturedSelection();
			break;
		case TRITON_SPELL_TIMER:
			owner->PollInlineSpelling();
			break;
		case TRITON_VIEWPORT_TIMER:
			if(!owner->m_srViewportResources)
			{
				RemoveFrameWork(i);
			}
			owner->RefreshViewport();
			break;
		}
		return;
	}
}

VOID CTritonControl::PollInlineFrames ()
{
	TStackRef<CTritonControl> self(this);
	TStackRef<CTritonDocumentRequest> request(m_srFrameRequest);
	if(request)
	{
		ULONG_PTR load = m_nDocumentLoad;
		HRESULT hr = CommitDocument(request, request->m_bstrStagedUrl, request->m_bstrStagedSource, load);
		if(FAILED(hr) && load == m_nDocumentLoad)
		{
			CancelInlineFrames();
			FailDocument(request->m_bstrStagedUrl, hr, load);
		}
	}
}

VOID CTritonControl::CancelInlineFrames ()
{
	TStackRef<CTritonDocumentRequest> request;
	request.Attach(m_srFrameRequest.Detach());
	if(request)
	{
		StopDocumentTimer(TRITON_IFRAME_TIMER);
		DetachInlineFrames(request->m_srStagedDocument);
		request->m_srStagedDocument.Release();
	}
}

VOID CTritonControl::DetachInlineFrames (CTritonDocument* document)
{
	if(!document)
	{
		return;
	}
	CTritonControl* root = FrameRoot();
	TStackRef<CTritonTextContent> content(document->GetTextContent());
	for(sysint i = 0; i < content->FrameCount(); i++)
	{
		TritonInlineFrame& frame = content->Frame(i);
		TStackRef<CTritonControl> child(frame.control);
		if(child)
		{
			frame.control = NULL;
			child->RetireViewInput();
			frame.browser.Release();
			child->Close(OLECLOSE_NOSAVE);
			child->m_frameParent = NULL;
			child->m_pFrameOwner = NULL;
			root->m_frameCount--;
		}
	}
}

VOID CTritonControl::PublishInlineFrames (CTritonDocument* document, ULONG_PTR load)
{
	if(!document)
	{
		return;
	}
	TStackRef<CTritonTextContent> content(document->GetTextContent());
	TStackRef<CTritonControl> root(FrameRoot());
	ULONG_PTR rootLoad = root->m_nDocumentLoad;
	for(sysint i = 0; i < content->FrameCount() && load == m_nDocumentLoad && rootLoad == root->m_nDocumentLoad; i++)
	{
		TStackRef<CTritonControl> child(content->Frame(i).control);
		if(child && child->m_fFrameStaged)
		{
			child->m_fFrameStaged = false;
			ULONG_PTR childLoad = child->m_nDocumentLoad;
			child->PublishInlineFrames(child->m_srDocument, childLoad);
			CStackBSTR url;
			if(child->m_fFrameComplete && child->m_srDocument && childLoad == child->m_nDocumentLoad &&
				rootLoad == root->m_nDocumentLoad && SUCCEEDED(child->m_srDocument->GetUrl(&url)))
			{
				child->m_fFrameComplete = false;
				child->m_eDocumentState = READYSTATE_INTERACTIVE;
				child->NotifyDocumentLoad(DISPID_NAVIGATECOMPLETE2, url, childLoad);
				if(childLoad == child->m_nDocumentLoad)
				{
					child->m_eDocumentState = READYSTATE_COMPLETE;
					if(rootLoad == root->m_nDocumentLoad)
					{
						child->NotifyDocumentLoad(DISPID_DOCUMENTCOMPLETE, url, childLoad);
					}
				}
			}
		}
	}
}

bool CTritonControl::FireNavigationEvent (DISPID id, VARIANTARG* args, UINT count, ULONG_PTR load)
{
	TStackRef<CTritonControl> root(FrameRoot());
	ULONG_PTR rootLoad = root->m_nDocumentLoad;
	m_browserEvents.Fire(id, args, count, load);
	if(m_frameParent && load == m_nDocumentLoad && rootLoad == root->m_nDocumentLoad)
	{
		root->m_browserEvents.Fire(id, args, count, rootLoad);
	}
	return load == m_nDocumentLoad && rootLoad == root->m_nDocumentLoad;
}
