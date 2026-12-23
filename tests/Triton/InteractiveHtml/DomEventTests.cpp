#include <windows.h>
#include <stdio.h>
#include "shared/library/core/BaseUnknown.h"
#include "Triton/TritonDomEvents.h"

struct EventTrace
{
	UCHAR log[64];
	UINT count;
	CTritonDomEvents* dispatch;
	ITritonDomEventListener* removed;
	ITritonDomEventListener* added;
	bool nested;
};

class CListener : public CBaseUnknown, public ITritonDomEventListener
{
	EventTrace& m_trace;
	UCHAR m_code;
	ULONG m_target;
	CTritonDomEvent::Phase m_phase;
	CListener& operator= (const CListener&);

public:
	CListener (EventTrace& trace, UCHAR code, ULONG target, CTritonDomEvent::Phase phase) :
		m_trace(trace), m_code(code), m_target(target), m_phase(phase)
	{
	}

	IMP_BASE_UNKNOWN

	HRESULT VirtualQueryInterface (REFIID, void** result)
	{
		*result = NULL;
		return E_NOINTERFACE;
	}

	HRESULT HandleEvent (CTritonDomEvent& event)
	{
		if(event.current.identity != m_target || event.phase != m_phase || !event.target.object)
		{
			m_trace.log[m_trace.count++] = '!';
			return E_UNEXPECTED;
		}
		m_trace.log[m_trace.count++] = m_code;
		switch(m_code)
		{
		case 'p':
		case 'c':
			event.PreventDefault();
			break;
		case 's':
			event.StopPropagation();
			break;
		case 'i':
			event.StopImmediatePropagation();
			break;
		case 'z':
			m_trace.dispatch->Clear();
			m_trace.dispatch->Add(1, event.type, m_trace.added, false, false, false);
			break;
		case 'm':
			m_trace.dispatch->Remove(m_target, event.type, m_trace.removed, false);
			m_trace.dispatch->Add(m_target, event.type, m_trace.added, false, false, false);
			{
				TArray<TritonEventTarget> moved;
				TritonEventTarget leaf = {event.target.identity, event.target.object};
				TritonEventTarget parent = {4, event.current.object};
				moved.Append(leaf);
				moved.Append(parent);
				CTritonDomEvent nested(L"move", TritonEventSynthetic, true, false);
				m_trace.nested = S_OK == m_trace.dispatch->Dispatch(nested, moved) && !nested.trusted;
			}
			return E_FAIL; // A failing listener does not suppress the remaining path.
		}
		return S_OK;
	}
};

static bool TestDispatch ()
{
	CTritonDomEvents events;
	EventTrace trace = {{0}, 0, &events, NULL, NULL, false};
	TStackRef<CListener> root, parent, passive, mutate, removed, added, cancel, outer, moved, stop, immediate;
	root.Attach(__new CListener(trace, 'r', 3, CTritonDomEvent::Capture));
	parent.Attach(__new CListener(trace, 'a', 2, CTritonDomEvent::Capture));
	passive.Attach(__new CListener(trace, 'p', 1, CTritonDomEvent::Target));
	mutate.Attach(__new CListener(trace, 'm', 1, CTritonDomEvent::Target));
	removed.Attach(__new CListener(trace, 'x', 1, CTritonDomEvent::Target));
	added.Attach(__new CListener(trace, '+', 1, CTritonDomEvent::Target));
	cancel.Attach(__new CListener(trace, 'c', 2, CTritonDomEvent::Bubble));
	outer.Attach(__new CListener(trace, 'b', 3, CTritonDomEvent::Bubble));
	moved.Attach(__new CListener(trace, 'n', 4, CTritonDomEvent::Bubble));
	stop.Attach(__new CListener(trace, 's', 1, CTritonDomEvent::Target));
	immediate.Attach(__new CListener(trace, 'i', 1, CTritonDomEvent::Target));
	if(!root || !parent || !passive || !mutate || !removed || !added || !cancel || !outer || !moved || !stop || !immediate)
	{
		return false;
	}
	TArray<TritonEventTarget> path;
	TritonEventTarget leaf = {1, static_cast<CBaseUnknown*>(static_cast<CListener*>(mutate))};
	TritonEventTarget branch = {2, static_cast<CBaseUnknown*>(static_cast<CListener*>(parent))};
	TritonEventTarget top = {3, static_cast<CBaseUnknown*>(static_cast<CListener*>(root))};
	path.Append(leaf);
	path.Append(branch);
	path.Append(top);
	trace.removed = removed;
	trace.added = added;
	events.Add(3, L"click", root, true, false, false);
	events.Add(2, L"click", parent, true, false, false);
	events.Add(1, L"click", passive, true, false, true);
	events.Add(1, L"click", mutate, false, true, false);
	events.Add(1, L"click", removed, false, false, false);
	events.Add(2, L"click", cancel, false, false, false);
	events.Add(3, L"click", outer, false, false, false);
	events.Add(4, L"move", moved, false, false, false);

	CTritonDomEvent click(L"click", TritonEventPointer, true, true);
	if(S_FALSE != events.Add(3, L"click", root, true, true, true) ||
		S_FALSE != events.Dispatch(click, path) || !click.DefaultPrevented() || !trace.nested ||
		7 != trace.count || memcmp(trace.log, "rapmncb", 7))
	{
		return false;
	}
	trace.count = 0;
	CTritonDomEvent again(L"click", TritonEventSynthetic, false, true);
	if(S_OK != events.Dispatch(again, path) || again.DefaultPrevented() || 4 != trace.count ||
		memcmp(trace.log, "rap+", 4))
	{
		return false;
	}
	trace.count = 0;
	events.Add(1, L"focus", stop, true, false, false);
	events.Add(1, L"focus", added, true, false, false);
	events.Add(1, L"focus", removed, false, false, false);
	events.Add(3, L"focus", outer, false, false, false);
	CTritonDomEvent focused(L"focus", TritonEventNative, true, false);
	if(S_OK != events.Dispatch(focused, path) || 2 != trace.count || memcmp(trace.log, "s+", 2))
	{
		return false;
	}
	trace.count = 0;
	events.Add(1, L"test", immediate, false, false, false);
	events.Add(1, L"test", removed, false, false, false);
	CTritonDomEvent stopped(L"test", TritonEventNative, true, false);
	if(S_OK != events.Dispatch(stopped, path) || 1 != trace.count || trace.log[0] != 'i')
	{
		return false;
	}
	trace.count = 0;
	TStackRef<CListener> replace;
	replace.Attach(__new CListener(trace, 'z', 3, CTritonDomEvent::Capture));
	if(!replace || S_OK != events.Add(3, L"reload", replace, true, false, false))
	{
		return false;
	}
	CTritonDomEvent reload(L"reload", TritonEventNative, true, false);
	CTritonDomEvent fresh(L"reload", TritonEventNative, true, false);
	return S_OK == events.Dispatch(reload, path) && 1 == trace.count &&
		S_OK == events.Dispatch(fresh, path) && 2 == trace.count && !memcmp(trace.log, "z+", 2);
}

int wmain ()
{
	bool passed = TestDispatch();
	wprintf(L"%s DOM event capture, target, bubble, cancellation, once, passive, stops, reentrant path, listener changes and reload\n",
		passed ? L"PASS" : L"FAIL");
	return passed ? 0 : 1;
}
