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
interface IHTMLElement;

struct TritonMouseInput
{
	LPARAM point;
	DWORD buttons;
	DWORD modifiers;
	bool present;
};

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
	IHTMLElement* relatedObject;
	IHTMLElement* sourceObject;
	PCWSTR command;
	CTritonFormData* formData;
	bool nativeFormCallback;
	PCWSTR inputType;
	PCWSTR data;
	UINT dataLength;
	TritonMouseInput mouse;
	UINT key;
	DWORD modifiers;
	bool repeat;
	bool composing;
	Phase phase;
	bool bubbles;
	bool cancelable;
	bool trusted;
	bool nativeOnly;
	bool hasToggle;
	bool oldOpen;
	bool newOpen;

	CTritonDomEvent (PCWSTR name, TritonEventOrigin source, bool bubble, bool cancel);
	VOID CaptureKey (WPARAM value, LPARAM flags, bool ime, bool down);
	VOID CapturePointer (LPARAM point, WPARAM state);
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
		bool nativeOnly;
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
	HRESULT Add (ULONG target, PCWSTR type, ITritonDomEventListener* callback, bool capture, bool once, bool passive, bool nativeOnly = false);
	VOID Remove (ULONG target, PCWSTR type, ITritonDomEventListener* callback, bool capture);
	VOID Clear ();
	bool HasListeners () const;
	CTritonFormData* SubmittingData (ULONG target) const;
	HRESULT Dispatch (CTritonDomEvent& event, const TArray<TritonEventTarget>& path);
};
