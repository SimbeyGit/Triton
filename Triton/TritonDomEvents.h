#pragma once

#include "Library\Core\Array.h"

enum TritonEventOrigin
{
	TritonEventPointer, TritonEventKeyboard, TritonEventAccessibility, TritonEventNative, TritonEventSynthetic
};

const ULONG TritonWindowEventTarget = 0xffffffffUL;

struct TritonEventTarget
{
	ULONG identity;
	IUnknown* object;
};

class CTritonFormData;

class CTritonDomEvent
{
public:
	enum Phase { None, Capture, Target, Bubble };

	PCWSTR type;
	TritonEventOrigin origin;
	TritonEventTarget target;
	TritonEventTarget current;
	ULONG related;
	ULONG submitter;
	IUnknown* submitterObject;
	ULONG source;
	PCWSTR command;
	CTritonFormData* formData;
	PCWSTR inputType;
	PCWSTR data;
	UINT dataLength;
	UINT key;
	bool composing;
	Phase phase;
	bool bubbles;
	bool cancelable;
	bool trusted;
	bool oldOpen;
	bool newOpen;

	CTritonDomEvent (PCWSTR name, TritonEventOrigin source, bool bubble, bool cancel);
	VOID PreventDefault ();
	VOID StopPropagation ();
	VOID StopImmediatePropagation ();
	bool DefaultPrevented () const;

private:
	friend class CTritonDomEvents;
	bool m_canceled;
	bool m_stopped;
	bool m_immediate;
	bool m_passive;
};

struct ITritonDomEventListener : IUnknown
{
	virtual HRESULT HandleEvent (CTritonDomEvent& event) = 0;
};

class CTritonDomEvents
{
	struct Listener
	{
		ULONGLONG serial;
		ULONG target;
		BSTR type;
		IUnknown* identity;
		ITritonDomEventListener* callback;
		bool capture;
		bool once;
		bool passive;
	};

	TArray<Listener> m_listeners;
	ULONGLONG m_serial;
	ULONG m_generation;
	UINT m_depth;

	VOID Remove (sysint index);
	VOID Invoke (CTritonDomEvent& event, const TritonEventTarget& target, CTritonDomEvent::Phase phase, bool capture);

public:
	CTritonDomEvents ();
	~CTritonDomEvents ();
	HRESULT Add (ULONG target, PCWSTR type, ITritonDomEventListener* callback, bool capture, bool once, bool passive);
	VOID Remove (ULONG target, PCWSTR type, ITritonDomEventListener* callback, bool capture);
	VOID Clear ();
	bool HasListeners () const;
	HRESULT Dispatch (CTritonDomEvent& event, const TArray<TritonEventTarget>& path);
};
