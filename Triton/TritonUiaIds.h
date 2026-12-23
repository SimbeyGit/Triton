#pragma once

// UI Automation identifiers from the Windows SDK. The VS2008 headers expose the
// provider interfaces, but predate the named numeric identifiers.
enum
{
	UIA_InvokePatternId = 10000,
	UIA_SelectionPatternId = 10001,
	UIA_ValuePatternId = 10002,
	UIA_ExpandCollapsePatternId = 10005,
	UIA_SelectionItemPatternId = 10010,
	UIA_TextPatternId = 10014,
	UIA_TogglePatternId = 10015,

	UIA_StructureChangedEventId = 20002,
	UIA_AutomationFocusChangedEventId = 20005,
	UIA_Text_TextSelectionChangedEventId = 20014,
	UIA_Text_TextChangedEventId = 20015,

	UIA_ControlTypePropertyId = 30003,
	UIA_NamePropertyId = 30005,
	UIA_HasKeyboardFocusPropertyId = 30008,
	UIA_IsKeyboardFocusablePropertyId = 30009,
	UIA_IsEnabledPropertyId = 30010,
	UIA_AutomationIdPropertyId = 30011,
	UIA_HelpTextPropertyId = 30013,
	UIA_IsControlElementPropertyId = 30016,
	UIA_IsContentElementPropertyId = 30017,
	UIA_IsOffscreenPropertyId = 30022,
	UIA_IsPasswordPropertyId = 30019,
	UIA_FrameworkIdPropertyId = 30024,
	UIA_ExpandCollapseExpandCollapseStatePropertyId = 30070,
	UIA_SelectionItemIsSelectedPropertyId = 30079,
	UIA_ToggleToggleStatePropertyId = 30086,
	UIA_HeadingLevelPropertyId = 30173,
	HeadingLevel_None = 80050,

	UIA_IsHiddenAttributeId = 40013,
	UIA_IsReadOnlyAttributeId = 40015,

	UIA_ButtonControlTypeId = 50000,
	UIA_CheckBoxControlTypeId = 50002,
	UIA_ComboBoxControlTypeId = 50003,
	UIA_EditControlTypeId = 50004,
	UIA_HyperlinkControlTypeId = 50005,
	UIA_ImageControlTypeId = 50006,
	UIA_ListItemControlTypeId = 50007,
	UIA_ListControlTypeId = 50008,
	UIA_RadioButtonControlTypeId = 50013,
	UIA_TextControlTypeId = 50020,
	UIA_GroupControlTypeId = 50026,
	UIA_DataItemControlTypeId = 50029,
	UIA_DocumentControlTypeId = 50030,
	UIA_WindowControlTypeId = 50032,
	UIA_HeaderItemControlTypeId = 50035,
	UIA_TableControlTypeId = 50036
};
