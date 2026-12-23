#pragma once

// Generate the native dispatch constants and the private JavaScript
// operation table from one allowlist. Neither is exposed on the global.
#define TRITON_SCRIPT_OPERATIONS(X) \
	X(FindId, 1) \
	X(Value, 2) \
	X(PutValue, 3) \
	X(Listen, 4) \
	X(PreventDefault, 5) \
	X(Timer, 6) \
	X(EventFlags, 7) \
	X(EventTarget, 8) \
	X(Stop, 9) \
	X(StopImmediate, 10) \
	X(Submitter, 11) \
	X(Related, 12) \
	X(Kind, 13) \
	X(Attribute, 14) \
	X(Id, 15) \
	X(TagName, 16) \
	X(Parent, 17) \
	X(Focus, 19) \
	X(Blur, 20) \
	X(Click, 21) \
	X(Open, 22) \
	X(PutOpen, 23) \
	X(ReturnValue, 24) \
	X(PutReturnValue, 25) \
	X(ClosedBy, 26) \
	X(Show, 27) \
	X(Close, 28) \
	X(RequestClose, 29) \
	X(Reset, 30) \
	X(RequestSubmit, 31) \
	X(Submit, 32) \
	X(DefaultValue, 33) \
	X(Name, 34) \
	X(Type, 35) \
	X(Disabled, 36) \
	X(Form, 37) \
	X(Checked, 38) \
	X(PutChecked, 39) \
	X(DefaultChecked, 40) \
	X(Indeterminate, 41) \
	X(PutIndeterminate, 42) \
	X(SelectionStart, 43) \
	X(PutSelectionStart, 44) \
	X(SelectionEnd, 45) \
	X(PutSelectionEnd, 46) \
	X(Direction, 47) \
	X(SetRange, 48) \
	X(SelectedIndex, 49) \
	X(PutSelectedIndex, 50) \
	X(ActiveElement, 51) \
	X(Materialize, 52) \
	X(Validate, 53) \
	X(Component, 54) \
	X(NodeType, 55) \
	X(NodeName, 56) \
	X(DocumentElement, 57) \
	X(Body, 58) \
	X(ParentNode, 59) \
	X(FirstChild, 60) \
	X(LastChild, 61) \
	X(NextSibling, 62) \
	X(PreviousSibling, 63) \
	X(CreateElement, 64) \
	X(CreateText, 65) \
	X(CreateFragment, 66) \
	X(Clone, 67) \
	X(Text, 68) \
	X(PutText, 69) \
	X(Insert, 70) \
	X(Remove, 71) \
	X(Replace, 72) \
	X(DetachedListen, 73) \
	X(DispatchDepth, 74) \
	X(GroupAnchor, 75) \
	X(First, 76) \
	X(All, 77) \
	X(Matches, 78) \
	X(Closest, 79) \
	X(Lookup, 80) \
	X(Tags, 81) \
	X(Classes, 82) \
	X(Children, 83) \
	X(Nodes, 84) \
	X(Contains, 85) \
	X(Attr, 86) \
	X(Style, 87) \
	X(Geometry, 88) \
	X(Markup, 89) \
	X(Location, 90) \
	X(ReadyState, 91) \
	X(Dispatch, 92) \
	X(Dispatched, 93) \
	X(Position, 94) \
	X(Option, 95) \
	X(ClearTimer, 96) \
	X(DataSite, 97) \
	X(ResolveData, 98) \
	X(SendData, 99) \
	X(PollData, 100) \
	X(ReadData, 101) \
	X(AbortData, 102) \
	X(TimeData, 103) \
	X(DataException, 104) \
	X(OnLine, 105) \
	X(Cookie, 106) \
	X(PutCookie, 107) \
	X(CookieEnabled, 108) \
	X(HardwareConcurrency, 109) \
	X(DeviceMemory, 110) \
	X(Frame, 111) \
	X(CancelFrame, 112)

#define TRITON_SCRIPT_ENUM(key, value) Bind##key = value,
enum ScriptBinding
{
	TRITON_SCRIPT_OPERATIONS(TRITON_SCRIPT_ENUM)
};
#undef TRITON_SCRIPT_ENUM

#define TRITON_SCRIPT_WIDE(text) L##text
#define TRITON_SCRIPT_KEY(key, value) TRITON_SCRIPT_WIDE(#key) L":" TRITON_SCRIPT_WIDE(#value) L","
