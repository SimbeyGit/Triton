#include <windows.h>
#include <oleauto.h>
#include "Library\Core\Check.h"
#include "Library\Core\Pointers.h"
#include "TritonDomEvents.h"

CTritonDomEvent::CTritonDomEvent (PCWSTR name, TritonEventOrigin source, bool bubble, bool cancel) :
	type(name), origin(source), target(), current(), related(0), submitter(0), submitterObject(NULL),
	source(0), relatedObject(NULL), sourceObject(NULL), command(NULL), formData(NULL), nativeFormCallback(false),
	inputType(NULL), data(NULL), dataLength(0), mouse(), key(0), modifiers(0), repeat(false),
	composing(false), phase(None), bubbles(bubble),
	cancelable(cancel), trusted(TritonEventSynthetic != source), nativeOnly(false), hasToggle(false), oldOpen(false), newOpen(false),
	m_canceled(false), m_stopped(false), m_immediate(false), m_passive(false)
{
}

VOID CTritonDomEvent::PreventDefault ()
{
	if(cancelable && !m_passive)
	{
		m_canceled = true;
	}
}

VOID CTritonDomEvent::StopPropagation ()
{
	m_stopped = true;
}

VOID CTritonDomEvent::StopImmediatePropagation ()
{
	m_immediate = true;
	m_stopped = true;
}

bool CTritonDomEvent::DefaultPrevented () const
{
	return m_canceled;
}

CTritonDomEvents::CTritonDomEvents () : m_serial(0), m_generation(0), m_depth(0)
{
}

CTritonDomEvents::~CTritonDomEvents ()
{
	Clear();
}

HRESULT CTritonDomEvents::Add (ULONG target, PCWSTR type, ITritonDomEventListener* callback,
	bool capture, bool once, bool passive, bool nativeOnly)
{
	HRESULT hr;
	TStackRef<IUnknown> identity;
	BSTR name = NULL;
	CheckIf(!type || !*type || !callback, E_INVALIDARG);
	Check(callback->QueryInterface(IID_IUnknown, reinterpret_cast<void**>(&identity)));
	for(sysint i = 0; i < m_listeners.Length(); ++i)
	{
		const Listener& entry = m_listeners[i];
		CheckIfIgnore(entry.target == target && entry.capture == capture && entry.identity == static_cast<IUnknown*>(identity) &&
			0 == lstrcmpW(type, entry.type), S_FALSE);
	}
	CheckIfIgnore(m_listeners.Length() >= 4096, HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
	name = SysAllocString(type);
	CheckAlloc(name);
	{
		Listener entry = {++m_serial, target, name, identity, callback, capture, once, passive, nativeOnly};
		Check(m_listeners.Append(entry));
	}
	identity.Detach();
	callback->AddRef();
	name = NULL;

Cleanup:
	SysFreeString(name);
	return hr;
}

VOID CTritonDomEvents::Remove (sysint index)
{
	Listener entry;
	m_listeners.Remove(index, &entry);
	SysFreeString(entry.type);
	entry.identity->Release();
	entry.callback->Release();
}

VOID CTritonDomEvents::Remove (ULONG target, PCWSTR type, ITritonDomEventListener* callback, bool capture)
{
	TStackRef<IUnknown> identity;
	if(callback && SUCCEEDED(callback->QueryInterface(IID_IUnknown, reinterpret_cast<void**>(&identity))))
	{
		for(sysint i = 0; i < m_listeners.Length(); ++i)
		{
			const Listener& entry = m_listeners[i];
			if(entry.target == target && entry.capture == capture && entry.identity == static_cast<IUnknown*>(identity) &&
				0 == lstrcmpW(entry.type, type))
			{
				Remove(i);
				break;
			}
		}
	}
}

VOID CTritonDomEvents::Clear ()
{
	++m_generation;
	while(m_listeners.Length())
	{
		Remove(m_listeners.Length() - 1);
	}
}

bool CTritonDomEvents::HasListeners () const
{
	return m_listeners.Length() != 0;
}

VOID CTritonDomEvents::Invoke (CTritonDomEvent& event, const TritonEventTarget& target,
	CTritonDomEvent::Phase phase, bool capture)
{
	event.current = target;
	event.phase = phase;
	const ULONG generation = m_generation;
	const ULONGLONG last = m_serial;
	ULONGLONG called = 0;
	for(sysint i = 0; !event.m_immediate && i < m_listeners.Length(); ++i)
	{
		const Listener& entry = m_listeners[i];
		if(entry.serial > last)
		{
			break;
		}
		if(entry.serial > called && entry.target == target.identity && capture == entry.capture &&
			entry.nativeOnly == event.nativeOnly && 0 == lstrcmpW(event.type, entry.type))
		{
			TStackRef<ITritonDomEventListener> callback(entry.callback);
			called = entry.serial;
			event.m_passive = entry.passive;
			if(entry.once)
			{
				Remove(i);
			}
			if(FAILED(callback->HandleEvent(event)))
			{
				OutputDebugStringW(L"Triton: DOM event listener failed\n");
			}
			event.m_passive = false;
			// A callback may remove any preceding entry, clear the dispatcher or start a nested dispatch.
			i = -1;
		}
	}
	// A replacement can reuse the same target IDs. The serial cutoff protects
	// this group, but later phases must not enter the replacement's list.
	if(generation != m_generation)
	{
		event.StopImmediatePropagation();
	}
}

// Nested dispatch (even on a different document on this STA) hides the
// outer submission. Clear() invalidates a frame even if a new load reuses
// the same form identity and dispatcher.
struct TritonSubmissionDispatch
{
	const CTritonDomEvents* owner;
	ULONG generation;
	CTritonDomEvent* event;
};

static __declspec(thread) const TritonSubmissionDispatch* s_submission;

CTritonFormData* CTritonDomEvents::SubmittingData (ULONG target) const
{
	const TritonSubmissionDispatch* active = s_submission;
	if(active && active->owner == this && active->generation == m_generation &&
		active->event->nativeFormCallback && active->event->target.identity == target)
	{
		return active->event->formData;
	}
	return NULL;
}

HRESULT CTritonDomEvents::Dispatch (CTritonDomEvent& event, const TArray<TritonEventTarget>& path)
{
	HRESULT hr;
	bool entered = false;
	const TritonSubmissionDispatch* previous = s_submission;
	const TritonSubmissionDispatch frame = {this, m_generation, &event};
	CheckIf(!event.type || !path.Length() || CTritonDomEvent::None != event.phase, E_INVALIDARG);
	CheckIf(m_depth >= 32, HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
	entered = true;
	++m_depth;
	s_submission = event.formData ? &frame : NULL;
	event.target = path[0];
	for(sysint i = path.Length() - 1; i > 0 && !event.m_stopped; --i)
	{
		Invoke(event, path[i], CTritonDomEvent::Capture, true);
	}
	if(!event.m_stopped)
	{
		Invoke(event, path[0], CTritonDomEvent::Target, true);
		if(!event.m_stopped)
		{
			Invoke(event, path[0], CTritonDomEvent::Target, false);
		}
	}
	for(sysint i = 1; event.bubbles && !event.m_stopped && i < path.Length(); ++i)
	{
		Invoke(event, path[i], CTritonDomEvent::Bubble, false);
	}
	hr = event.DefaultPrevented() ? S_FALSE : S_OK;

Cleanup:
	if(entered)
	{
		s_submission = previous;
		--m_depth;
		event.phase = CTritonDomEvent::None;
		event.current.identity = 0;
		event.current.object = NULL;
		event.target.object = NULL;
		event.m_stopped = false;
		event.m_immediate = false;
	}
	return hr;
}
