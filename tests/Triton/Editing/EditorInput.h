#pragma once

enum EditorModifier
{
	EditorShift = 1,
	EditorControl = 2,
	EditorAlt = 4,
	EditorWindows = 8
};

struct EditorKeyTrace
{
	int requested;
	int initialBeforeDown;
	int beforeDown;
	int afterDown;
	int beforeChar;
	int afterChar;
};

static int ReadEditorModifiers ()
{
	int modifiers = 0;
	if(GetKeyState(VK_SHIFT) < 0)
	{
		modifiers |= EditorShift;
	}
	if(GetKeyState(VK_CONTROL) < 0)
	{
		modifiers |= EditorControl;
	}
	if(GetKeyState(VK_MENU) < 0)
	{
		modifiers |= EditorAlt;
	}
	if(GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0)
	{
		modifiers |= EditorWindows;
	}
	return modifiers;
}

static void PrepareEditorModifiers (BYTE* keys, bool shift, bool control)
{
	const BYTE modifiers[] = {VK_SHIFT, VK_LSHIFT, VK_RSHIFT, VK_CONTROL, VK_LCONTROL, VK_RCONTROL,
		VK_MENU, VK_LMENU, VK_RMENU, VK_LWIN, VK_RWIN};
	// A held Alt key would otherwise turn a synthetic Ctrl+A into Ctrl+Alt+A.
	for(UINT i = 0; i < ARRAYSIZE(modifiers); i++)
	{
		keys[modifiers[i]] = 0;
	}
	if(shift)
	{
		keys[VK_SHIFT] = 0x80;
		keys[VK_LSHIFT] = 0x80;
	}
	if(control)
	{
		keys[VK_CONTROL] = 0x80;
		keys[VK_LCONTROL] = 0x80;
	}
}

static HRESULT ApplyEditorModifiers (BYTE* keys, int requested, int& observed, int* initial = NULL)
{
	HRESULT hr = S_OK;
	CheckIfGetLastError(!SetKeyboardState(keys));
	observed = ReadEditorModifiers();
	if(initial)
	{
		*initial = observed;
	}
	if(observed != requested)
	{
		// Retry preparation only. Never repeat a delivered message.
		CheckIfGetLastError(!SetKeyboardState(keys));
		observed = ReadEditorModifiers();
	}
	CheckIf(observed != requested, HRESULT_FROM_WIN32(ERROR_INVALID_DATA));

Cleanup:
	return hr;
}

static HRESULT PressEditorKey (HWND editor, UINT key, bool shift, bool control = false, EditorKeyTrace* trace = NULL)
{
	HRESULT hr = S_OK;
	BYTE original[256];
	BYTE keys[256];
	bool saved = false;
	bool sentDown = false;
	EditorKeyTrace observed = {(shift ? EditorShift : 0) | (control ? EditorControl : 0), -1, -1, -1, -1, -1};
	UINT scan = MapVirtualKeyW(key, MAPVK_VK_TO_VSC_EX);
	LPARAM keyData = 1 | ((scan & 0xff) << 16) | (scan > 0xff ? 0x01000000 : 0);
	CheckIfGetLastError(!GetKeyboardState(original));
	saved = true;
	CopyMemory(keys, original, sizeof(keys));
	PrepareEditorModifiers(keys, shift, control);
	Check(ApplyEditorModifiers(keys, observed.requested, observed.beforeDown, &observed.initialBeforeDown));
	SendMessageW(editor, WM_KEYDOWN, key, keyData);
	sentDown = true;
	observed.afterDown = ReadEditorModifiers();
	if(VK_RETURN == key || VK_BACK == key)
	{
		// The editor samples modifiers again when it receives the character.
		CheckIfGetLastError(!SetKeyboardState(keys));
		observed.beforeChar = ReadEditorModifiers();
		CheckIf(observed.beforeChar != observed.requested, HRESULT_FROM_WIN32(ERROR_INVALID_DATA));
		SendMessageW(editor, WM_CHAR, key, keyData);
		observed.afterChar = ReadEditorModifiers();
	}

Cleanup:
	if(sentDown)
	{
		SendMessageW(editor, WM_KEYUP, key, keyData | 0xc0000000);
	}
	if(saved && !SetKeyboardState(original) && SUCCEEDED(hr))
	{
		hr = HrEnsureLastError();
	}
	if(trace)
	{
		*trace = observed;
	}
	return hr;
}

static HRESULT GetEditorElementRect (IHTMLElement* element, RECT& rect)
{
	HRESULT hr;
	TStackRef<IHTMLElement2> geometry;
	TStackRef<IHTMLRect> bounds;
	Check(element->QueryInterface(IID_PPV_ARGS(&geometry)));
	Check(geometry->getBoundingClientRect(&bounds));
	Check(bounds->get_left(&rect.left));
	Check(bounds->get_top(&rect.top));
	Check(bounds->get_right(&rect.right));
	Check(bounds->get_bottom(&rect.bottom));

Cleanup:
	return hr;
}
