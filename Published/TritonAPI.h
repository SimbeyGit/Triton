#pragma once

#include <mshtml.h>
#include "TritonPrintAPI.h"

// On the owning STA, eligible Normal mode MSHTML DOM writes update the
// live presentation independently of script permission and event delivery.
// They leave authored content and editor history unchanged.
// Query the document or a Normal mode fragment for IDocumentSelector,
// or an element for IElementSelector. Fragment selectors and getElementById
// search its current descendants, including all top-level elements.
// Ordinary staged elements support metadata, innerText, innerHTML and
// node edits. insertAdjacentText inserts literal text. insertAdjacentHTML
// and put_outerHTML accept inert markup, including at the fragment root.
// Re-query after edits for current results.
// Joining the page still validates the complete subtree.
// The VS2008 SDK predates these IE8 interfaces. Use the SDK ABI on both builds.
// querySelector returns S_OK and NULL for no match. querySelectorAll returns a
// static collection in tree order. Invalid selectors return E_INVALIDARG.
// Limits are 4096 UTF-8 bytes, 65536 matching steps and 4096 results.
#ifndef __IDocumentSelector_INTERFACE_DEFINED__
#define __IDocumentSelector_INTERFACE_DEFINED__
MIDL_INTERFACE("30510462-98b5-11cf-bb82-00aa00bdce0b")
IDocumentSelector : public IDispatch
{
public:
	IFACEMETHOD(querySelector)(BSTR selector, IHTMLElement** result) = 0;
	IFACEMETHOD(querySelectorAll)(BSTR selector, IHTMLDOMChildrenCollection** result) = 0;
};

extern __declspec(selectany) const IID IID_IDocumentSelector = __uuidof(IDocumentSelector);
#endif

#ifndef __IElementSelector_INTERFACE_DEFINED__
#define __IElementSelector_INTERFACE_DEFINED__
MIDL_INTERFACE("30510463-98b5-11cf-bb82-00aa00bdce0b")
IElementSelector : public IDispatch
{
public:
	IFACEMETHOD(querySelector)(BSTR selector, IHTMLElement** result) = 0;
	IFACEMETHOD(querySelectorAll)(BSTR selector, IHTMLDOMChildrenCollection** result) = 0;
};

extern __declspec(selectany) const IID IID_IElementSelector = __uuidof(IElementSelector);
#endif

// Query an element for ITritonElementMatcher. Both methods start at the
// element itself. Closest walks toward the root and returns S_OK with NULL
// on a miss. Selector syntax and limits follow IElementSelector. The scope
// for :scope stays on the original element throughout the search.
// IHTMLElement::contains includes self. NULL and unrelated trees give false.
interface __declspec(uuid("E35F1745-FA90-4807-9F7B-52731D8379BC")) ITritonElementMatcher : IUnknown
{
	IFACEMETHOD(Matches)(BSTR selector, VARIANT_BOOL* result) = 0;
	IFACEMETHOD(Closest)(BSTR selector, IHTMLElement** result) = 0;
};

extern __declspec(selectany) const IID IID_ITritonElementMatcher = __uuidof(ITritonElementMatcher);

// Query the connected element on the owning STA in active top-level Normal
// mode. Reveal its first rendered box with the minimum movement of each
// enclosing scroll pane and the viewport. Does not focus the element.
// S_OK includes an already visible target or one with no rendered box.
// A modal dialog blocking this element gives E_ACCESSDENIED.
// IHTMLElement::scrollIntoView retains its existing Boolean alignment.
interface __declspec(uuid("9DE40C25-09A3-43AE-9CB3-844183ECEEB9")) ITritonElementView : IUnknown
{
	IFACEMETHOD(ScrollIntoViewNearest)() = 0;
};

extern __declspec(selectany) const IID IID_ITritonElementView = __uuidof(ITritonElementView);

// Same live element, thread and modal restrictions as ITritonElementView.
// Intersect each transformed client box with enclosing overflow clips and
// the viewport. S_OK returns a caller-owned bounding IHTMLRect in CSS pixels
// rounded outwards. S_FALSE and NULL mean no positive-area intersection.
// Geometry only: overlapping elements and opacity do not affect the result.
// Reading the snapshot does not scroll, focus or change the document.
interface __declspec(uuid("E12864F7-A066-4BB2-9F08-0C384973AAD9")) ITritonElementView2 : ITritonElementView
{
	IFACEMETHOD(GetClippedClientRect)(IHTMLRect** result) = 0;
};

extern __declspec(selectany) const IID IID_ITritonElementView2 = __uuidof(ITritonElementView2);

// Same live element, thread and modal restrictions as ITritonElementView2.
// Return the individual boxes used by GetClippedClientRect in client rect
// order. Each fragment is clipped before rounding outwards to CSS pixels.
// S_OK returns a caller-owned snapshot, empty if no positive area remains.
// Fragment changes inside an unchanged union do not trigger a clipped
// bounds notification.
interface __declspec(uuid("46170DFF-3DE4-4DD3-8210-BAB751A4555F")) ITritonElementView3 : ITritonElementView2
{
	IFACEMETHOD(GetClippedClientRects)(IHTMLRectCollection** result) = 0;
};

extern __declspec(selectany) const IID IID_ITritonElementView3 = __uuidof(ITritonElementView3);

// Snapshot of stored HTML attribute names in DOM order. Read on the creating
// STA, even after edits or reload. item returns a caller-owned BSTR, empty
// for an index outside the zero-based range. Free it with SysFreeString.
interface __declspec(uuid("32334161-BA14-43C5-85BD-0A11E090A5B7")) ITritonAttributeNameSnapshot : IUnknown
{
	IFACEMETHOD(get_length)(LONG* count) = 0;
	IFACEMETHOD(item)(LONG index, BSTR* name) = 0;
};

extern __declspec(selectany) const IID IID_ITritonAttributeNameSnapshot = __uuidof(ITritonAttributeNameSnapshot);

// Query an HTML element in active Normal mode on its owning STA. Captures
// names only, without aliases or synthesized state such as a dialog's open
// property. Named reads and writes retain their own rules. Over 4096 names
// or 8 MiB of UTF-16 text returns HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA)
// with no partial snapshot.
interface __declspec(uuid("EBEC94AC-8557-4735-B083-A14D22B253F5")) ITritonAttributeSource : IUnknown
{
	IFACEMETHOD(GetAttributeNames)(ITritonAttributeNameSnapshot** names) = 0;
};

extern __declspec(selectany) const IID IID_ITritonAttributeSource = __uuidof(ITritonAttributeSource);

// Query an HTML element in a live Normal mode document. Class tokens are
// literal, case-sensitive strings. Empty tokens, ASCII whitespace and embedded
// NULs are invalid. Add and Remove are idempotent. Pass NULL to invert, or a
// Boolean to force membership. Toggle returns the resulting membership.
// Changes keep the first occurrence of each token in order (up to 4096).
interface __declspec(uuid("5B92C8D8-A51B-4154-A69D-B6C4CCECFAF9")) ITritonClassList : IUnknown
{
	IFACEMETHOD(Contains)(BSTR token, VARIANT_BOOL* present) = 0;
	IFACEMETHOD(Add)(BSTR token) = 0;
	IFACEMETHOD(Remove)(BSTR token) = 0;
	IFACEMETHOD(Toggle)(BSTR token, const VARIANT_BOOL* force, VARIANT_BOOL* present) = 0;
};

extern __declspec(selectany) const IID IID_ITritonClassList = __uuidof(ITritonClassList);

// Query the HTML element for this optional extension. Live, zero-based
// enumeration returns distinct tokens in first-occurrence order. item
// returns a caller-owned BSTR, empty for an index outside the list.
// Replace validates both tokens and returns true if oldToken was present.
// If both exist, the earlier position wins. A missing or identical token
// leaves the original attribute untouched. Changes are a single live edit.
// Enumeration and edits producing over 4096 distinct tokens fail with
// HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA) without a partial result.
interface __declspec(uuid("E7EE7099-63E4-45C8-9B23-D31967A2EDC6")) ITritonClassList2 : ITritonClassList
{
	IFACEMETHOD(get_length)(LONG* count) = 0;
	IFACEMETHOD(item)(LONG index, BSTR* token) = 0;
	IFACEMETHOD(Replace)(BSTR oldToken, BSTR newToken, VARIANT_BOOL* replaced) = 0;
};

extern __declspec(selectany) const IID IID_ITritonClassList2 = __uuidof(ITritonClassList2);

// Query an HTML element for this optional extension. Each call validates
// all tokens before one live edit. Additions append in argument order and
// removals exclude all matches before the 4096 distinct-token limit applies.
// No membership change preserves the original attribute exactly.
// The caller owns the array and BSTRs. Zero count accepts NULL. Otherwise
// a NULL array returns E_POINTER and an invalid token returns E_INVALIDARG.
// Limit each call to 4096 arguments (ERROR_NOT_ENOUGH_QUOTA) and 8 Mi
// UTF-16 code units in total (ERROR_FILE_TOO_LARGE), including duplicates.
interface __declspec(uuid("32D2F49C-1E0E-4509-9525-7457E583FD57")) ITritonClassList3 : ITritonClassList2
{
	IFACEMETHOD(AddMany)(ULONG count, BSTR const* tokens) = 0;
	IFACEMETHOD(RemoveMany)(ULONG count, BSTR const* tokens) = 0;
};

extern __declspec(selectany) const IID IID_ITritonClassList3 = __uuidof(ITritonClassList3);

// Ordinary elements in a Normal mode fragment accept validated inline edits
// through IHTMLStyle and ITritonInlineStyle. Raw style attribute writes remain
// restricted there. A retained style object follows its element on insertion.
// Query the IHTMLStyle returned by get_style. Enumerate inline declarations
// in source order, including duplicates. Out-of-range items return an empty
// BSTR. Named access uses the same supported CSS and member names as
// IHTMLStyle::getAttribute. The winning priority is "important" or empty.
// Pass NULL or empty for normal priority, or "important" without '!'. An
// empty value removes the property. S_FALSE means the CSS value was ignored.
interface __declspec(uuid("93030F62-7140-4916-BF6B-055BC026F118")) ITritonInlineStyle : IUnknown
{
	IFACEMETHOD(get_length)(LONG* count) = 0;
	IFACEMETHOD(item)(LONG index, BSTR* name) = 0;
	IFACEMETHOD(getPropertyPriority)(BSTR name, BSTR* priority) = 0;
	IFACEMETHOD(setProperty)(BSTR name, BSTR value, BSTR priority) = 0;
};

extern __declspec(selectany) const IID IID_ITritonInlineStyle = __uuidof(ITritonInlineStyle);

// IHTMLElement2::put_tabIndex changes live tab order. Negative values allow
// programmatic focus but skip Tab. Eligible focused elements deliver key
// events through ITritonElementEvents before the default action.

// IHTMLSelectElement::add accepts an option or a complete optgroup.
// Indices count options. Adding a group before a grouped option places it
// before the containing group. A direct group can also anchor a group.
// Use IHTMLDOMNode::removeChild on the select to detach a whole group.
// Set or remove label and disabled with IHTMLElement::setAttribute and
// removeAttribute before import or on a direct group of a live select.
// The presence of disabled disables the group, even with value "false".
// Selected options retain selection but disabled choices are not submitted.
//
// Query an option for IHTMLOptionElement3. get_label returns its display
// caption. put_label sets a literal caption without changing text or value.
// An empty label stays empty. Remove the label with IHTMLElement::removeAttribute
// to restore the text fallback. getAttribute distinguishes an absent label
// (VT_NULL) from an empty one (VT_BSTR). IHTMLSelectElement::add accepts both.

// Query a text input or textarea. Offsets are UTF-16 code units. The
// direction is "forward" or "backward". NULL and "none" use forward.
// Options expose their own disabled flag and effective isDisabled through
// IHTMLElement3. IHTMLSelectElement supports put_multiple and put_length.
interface __declspec(uuid("AF84D777-459A-46BB-AEC0-92015AE8D30C")) ITritonTextControl : IUnknown
{
	IFACEMETHOD(get_selectionStart)(LONG* value) = 0;
	IFACEMETHOD(put_selectionStart)(LONG value) = 0;
	IFACEMETHOD(get_selectionEnd)(LONG* value) = 0;
	IFACEMETHOD(put_selectionEnd)(LONG value) = 0;
	IFACEMETHOD(get_selectionDirection)(BSTR* value) = 0;
	IFACEMETHOD(put_selectionDirection)(BSTR value) = 0;
	IFACEMETHOD(setSelectionRange)(LONG start, LONG end, BSTR direction) = 0;
};

extern __declspec(selectany) const IID IID_ITritonTextControl = __uuidof(ITritonTextControl);

// Query a live, non-password text input or textarea. Replace the current
// selection (NULL or empty deletes it), or insert at the caret. The caret
// follows the normalized insertion. Single-line fields drop line breaks,
// textareas use LF and embedded NULs become U+FFFD in both. A collapsed
// range with nothing to insert returns S_FALSE. A nonempty selection
// collapses even when the replacement text is identical.
// Disabled, read-only and modal-blocked fields deny edits. A split grapheme,
// invalid UTF-16 or an over-limit result fails without changing the field.
// Like put_value, this clears field undo and sends no input/change events.
// Focus, Reset defaults and authored markup are preserved.
interface __declspec(uuid("D0A62C46-CD34-4763-846D-C5F70F61740C")) ITritonTextControl2 : ITritonTextControl
{
	IFACEMETHOD(ReplaceSelection)(BSTR text) = 0;
};

extern __declspec(selectany) const IID IID_ITritonTextControl2 = __uuidof(ITritonTextControl2);

// Element event kinds are extensible DWORD values. Registration never
// changes bubbling. Resize requires an explicit observation as described below.
enum TritonElementEventKind
{
	TritonEventClick = 1,
	TritonEventInput = 2,
	TritonEventChange = 3,
	TritonEventSubmit = 4,
	TritonEventReset = 5,
	TritonEventBeforeInput = 6,
	TritonEventInvalid = 7,
	TritonEventFormData = 8,
	// Without an eligible focused element, ordinary keys in the active
	// top-level Normal-mode view can target its visible body without
	// focusing it. Keyup resolves its own target after keydown defaults.
	TritonEventKeyDown = 9,
	TritonEventKeyUp = 10,
	TritonEventPointerDown = 11,
	TritonEventPointerUp = 12,
	TritonEventFocus = 13,
	TritonEventBlur = 14,
	TritonEventFocusIn = 15,
	TritonEventFocusOut = 16,
	TritonEventCompositionStart = 17,
	TritonEventCompositionUpdate = 18,
	TritonEventCompositionEnd = 19,
	TritonEventCopy = 20,
	TritonEventCut = 21,
	TritonEventPaste = 22,
	TritonEventBeforeToggle = 23,
	TritonEventToggle = 24,
	TritonEventCommand = 25,
	TritonEventCancel = 26,
	TritonEventClose = 27,
	// Native motion on ordinary HTML elements in active Normal mode.
	// Move bubbles. Enter and leave are non-bubbling and can be observed
	// in capture. All three are noncancelable.
	TritonEventPointerMove = 28,
	TritonEventPointerEnter = 29,
	TritonEventPointerLeave = 30,
	// Trusted, bubbling and cancelable. Follows the second completed
	// primary click on the same ordinary element in a Win32 double-click.
	TritonEventDoubleClick = 31,
	// Posted after an observable scroll change in the active top-level view.
	// Target is the document element for the viewport or the overflow element.
	// Read its IHTMLElement2 scrollLeft/scrollTop. Non-bubbling, noncancelable.
	// Use capture on ancestors, document or window. Programmatic movement
	// (including reveal and layout) requires TritonIncludeSynthetic, even
	// when coalesced with input. Script dispatch cannot raise this notification.
	TritonEventScroll = 32,
	// A direct element listener with TritonIncludeSynthetic observes changes
	// to its IHTMLElement2 clientWidth/clientHeight in the active top-level
	// view. No initial event. Read both values on the target after layout.
	// Posted, coalesced, synthetic, non-bubbling and noncancelable. Ancestor,
	// document and window capture see only explicitly observed elements.
	// Script dispatch cannot raise this event. Avoid resizing in response:
	// after eight consecutive rounds the next layout sets a silent baseline.
	TritonEventResize = 33,
	// Observe the target's IHTMLElement2::getBoundingClientRect in viewport
	// CSS pixels, including transforms and ancestor or viewport scrolling.
	// Also fires when the target gains or loses its rendered boxes. Read
	// getClientRects to distinguish no box from a zero rectangle.
	// Like resize, requires a direct listener with TritonIncludeSynthetic.
	// No initial event. Posted, coalesced, synthetic, native-only, capture
	// but no bubbling or cancellation. Shares resize's eight-round limit.
	TritonEventBoundsChange = 34,
	// Observe ITritonElementView2::GetClippedClientRect on the target.
	// Fires when the final viewport edges change or the intersection becomes
	// empty or nonempty. Movement entirely outside the clip stays silent.
	// Read once after registration and again in the callback. S_FALSE means
	// empty. Same direct opt-in, capture and delivery rules as bounds change.
	TritonEventClippedBoundsChange = 35,
	// Observe ITritonElementView3::GetClippedClientRects. Fires when the
	// ordered list of integer rectangles changes, even inside an unchanged
	// union. Read the list after registration and again on delivery.
	// Same direct TritonIncludeSynthetic opt-in, silent baseline, capture,
	// coalescing and feedback limit as clipped bounds. Native only.
	// A document retains at most 65,536 rectangles across observed lists.
	TritonEventClippedFragmentsChange = 36,
	// Observe a non-password text input or textarea, including read-only
	// and unfocused fields. Read ITritonTextControl on the target for the
	// final UTF-16 start, end and direction. No text is carried by the event.
	// A direct listener with TritonIncludeSynthetic establishes a silent
	// baseline. Changes that cancel out before delivery stay silent.
	// Posted, native-only, synthetic, noncancelable, capture without bubbling.
	// After eight consecutive feedback rounds, refresh the baseline silently.
	TritonEventTextSelectionChange = 37
};

enum TritonElementEventOptions
{
	TritonCapture = 0x01,
	TritonOnce = 0x02,
	TritonPassive = 0x04,
	TritonIncludeSynthetic = 0x08
};

enum TritonElementEventPhase
{
	TritonPhaseCapture = 1,
	TritonPhaseTarget = 2,
	TritonPhaseBubble = 3
};

enum TritonElementEventOrigin
{
	TritonOriginPointer = 1,
	TritonOriginKeyboard = 2,
	TritonOriginAccessibility = 3,
	TritonOriginNative = 4,
	TritonOriginSynthetic = 5
};

enum TritonElementEventState
{
	TritonBubbles = 0x01,
	TritonCancelable = 0x02,
	TritonDefaultPrevented = 0x04,
	TritonTrusted = 0x08
};

enum TritonElementEventActions
{
	TritonPreventDefault = 0x01,
	TritonStopPropagation = 0x02,
	TritonStopImmediate = 0x04
};

// All pointers are borrowed for the synchronous call on the owning STA.
// submitter is optional. Only S_OK with a valid action mask takes effect.
struct TritonElementEvent
{
	DWORD cbSize;
	DWORD kind;
	DWORD phase;
	DWORD origin;
	DWORD state;
	IHTMLElement* target;
	IHTMLElement* currentTarget;
	IHTMLElement* submitter;
};

interface __declspec(uuid("363D6990-6E47-41E5-840B-67D18393917A")) ITritonElementEventSink : IUnknown
{
	IFACEMETHOD(OnElementEvent)(const TritonElementEvent* info, DWORD* actions) = 0;
};

enum TritonEventDetailFlags
{
	TritonHasKey = 0x01,
	TritonHasModifiers = 0x02,
	TritonHasComposition = 0x04,
	TritonHasPointer = 0x08,
	TritonHasToggle = 0x10
};

enum TritonEventModifiers
{
	TritonModifierShift = 0x01,
	TritonModifierControl = 0x02,
	TritonModifierAlt = 0x04,
	TritonModifierWindowsKey = 0x08
};

// Check available before using scalar details. Pointer coordinates are signed
// client pixels in Triton's presentation window. button is the changed MK_*
// button (zero for motion) and buttons is the current MK_* mask. A window
// exit without coordinates omits TritonHasPointer. repeat applies to keydown.
// relatedTarget is the opposite focus endpoint, the previous hit on enter
// or the next hit on leave. It is NULL when unavailable. source identifies
// the invoking element for a command or dialog transition when available.
// Optional strings and elements are borrowed during the callback. inputType
// describes an edit without revealing the inserted text.
struct TritonElementEventDetails
{
	DWORD cbSize;
	DWORD available;
	DWORD virtualKey;
	DWORD modifiers;
	BOOL repeat;
	BOOL composing;
	LONG clientX;
	LONG clientY;
	DWORD button;
	DWORD buttons;
	BOOL oldOpen;
	BOOL newOpen;
	IHTMLElement* relatedTarget;
	IHTMLElement* source;
	PCWSTR command;
	PCWSTR inputType;
};

// AddEventListener queries for this optional interface at registration.
// When available only OnElementEvent2 is called, with the same action rules.
interface __declspec(uuid("ECA06267-06B3-46C3-ADA1-C4E867262755")) ITritonElementEventSink2 : ITritonElementEventSink
{
	IFACEMETHOD(OnElementEvent2)(const TritonElementEvent* info, const TritonElementEventDetails* details, DWORD* actions) = 0;
};

extern __declspec(selectany) const IID IID_ITritonElementEventSink2 = __uuidof(ITritonElementEventSink2);

// Query the element on an active normal-mode document. The key is the
// element, event kind, sink's IUnknown and capture bit. Duplicate adds and
// absent removals return S_FALSE. Synthetic delivery requires explicit opt-in.
interface __declspec(uuid("70E8CDC5-385B-4919-B665-94041FD0606B")) ITritonElementEvents : IUnknown
{
	IFACEMETHOD(AddEventListener)(DWORD kind, ITritonElementEventSink* sink, DWORD options) = 0;
	IFACEMETHOD(RemoveEventListener)(DWORD kind, ITritonElementEventSink* sink, DWORD options) = 0;
};

extern __declspec(selectany) const IID IID_ITritonElementEventSink = __uuidof(ITritonElementEventSink);
extern __declspec(selectany) const IID IID_ITritonElementEvents = __uuidof(ITritonElementEvents);

// Document and window positions on the propagation path of an element
// event. These scopes share the existing event kinds, flags and actions.
enum TritonDocumentEventScope
{
	TritonScopeDocument = 1,
	TritonScopeWindow = 2
};

// All pointers are borrowed during the synchronous callback. target is
// the original element. Query currentTarget for IHTMLDocument2 (document)
// or IHTMLWindow2 (window). submitter is optional.
struct TritonDocumentEvent
{
	DWORD cbSize;
	DWORD scope;
	DWORD kind;
	DWORD phase;
	DWORD origin;
	DWORD state;
	IHTMLElement* target;
	IUnknown* currentTarget;
	IHTMLElement* submitter;
};

interface __declspec(uuid("1601B1FD-2FF9-4820-AD4E-82B3BCC561F0")) ITritonDocumentEventSink : IUnknown
{
	IFACEMETHOD(OnDocumentEvent)(const TritonDocumentEvent* info, const TritonElementEventDetails* details, DWORD* actions) = 0;
};

// Query the active top-level document on its owning STA in Normal mode.
// Reacquire after navigation or a mode change, even for the same document
// identity. The key is scope, kind, sink IUnknown and capture. Duplicate
// adds and absent removals return S_FALSE. Synthetic events require opt-in.
// A non-bubbling element event is observable only with TritonCapture.
interface __declspec(uuid("06176A82-FDB2-470B-BF2A-6EC94AFE8905")) ITritonDocumentEvents : IUnknown
{
	IFACEMETHOD(AddEventListener)(DWORD scope, DWORD kind, ITritonDocumentEventSink* sink, DWORD options) = 0;
	IFACEMETHOD(RemoveEventListener)(DWORD scope, DWORD kind, ITritonDocumentEventSink* sink, DWORD options) = 0;
};

extern __declspec(selectany) const IID IID_ITritonDocumentEventSink = __uuidof(ITritonDocumentEventSink);
extern __declspec(selectany) const IID IID_ITritonDocumentEvents = __uuidof(ITritonDocumentEvents);

// Query input, textarea, select or button elements on the owning STA in an
// active Normal mode document. This snapshot never dispatches events, moves
// focus or returns field data. Both outputs are required. An excluded control
// returns VARIANT_FALSE and zero reasons. For eligible controls, zero means
// valid. Multiple failures can apply, independently of form novalidate.
enum TritonValidityFlags
{
	TritonValidityValueMissing = 0x01,
	TritonValidityTypeMismatch = 0x02, // Email or URL.
	TritonValidityTooShort = 0x04,
	TritonValidityTooLong = 0x08,
	TritonValidityRangeUnderflow = 0x10,
	TritonValidityRangeOverflow = 0x20,
	TritonValidityStepMismatch = 0x40,
	TritonValidityBadInput = 0x80, // Unparseable number or date.
	TritonValidityCustomError = 0x100
};

interface __declspec(uuid("72CD6A85-ABB4-4799-BE7F-3E816A068496")) ITritonControlValidity : IUnknown
{
	IFACEMETHOD(GetValidity)(VARIANT_BOOL* willValidate, DWORD* reasons) = 0;
};

extern __declspec(selectany) const IID IID_ITritonControlValidity = __uuidof(ITritonControlValidity);

// Optional commands on the same controls, including those without a form.
// Both return S_OK with VARIANT_TRUE for valid or excluded controls. An
// invalid control dispatches one cancelable, non-bubbling synthetic invalid
// event and yields VARIANT_FALSE even if canceled. Use TritonIncludeSynthetic.
// ReportControlValidity requests focus on this control if the event was
// uncanceled and the control remains invalid and focusable. Neither command
// submits. GetValidity remains silent. The output is required and cleared on
// failure. Recursive checks of the same owner form or unowned control fail
// with HRESULT_FROM_WIN32(ERROR_BUSY).
interface __declspec(uuid("71CFFC3D-471D-4F4A-A4D9-C4F73B63203B")) ITritonControlValidity2 : ITritonControlValidity
{
	IFACEMETHOD(CheckControlValidity)(VARIANT_BOOL* valid) = 0;
	IFACEMETHOD(ReportControlValidity)(VARIANT_BOOL* valid) = 0;
};

extern __declspec(selectany) const IID IID_ITritonControlValidity2 = __uuidof(ITritonControlValidity2);

// Query the same controls as ITritonControlValidity. This read is silent:
// no invalid event, focus change, UI or submission. Free the owned BSTR
// with SysFreeString. Valid and excluded controls return an empty string.
// An active custom error wins, then missing value, bad input, type, minimum
// length, maximum length, underflow, overflow and step, in that order.
// For application-specific wording use GetValidity and GetCustomValidity.
interface __declspec(uuid("B0039F35-A4A5-4118-8B28-D208398A8952")) ITritonControlValidity3 : ITritonControlValidity2
{
	IFACEMETHOD(GetValidationMessage)(BSTR* message) = 0;
};

extern __declspec(selectany) const IID IID_ITritonControlValidity3 = __uuidof(ITritonControlValidity3);

// Query a validation-capable control on the owning STA in active Normal
// mode. The host supplies plain text (up to 32767 UTF-16 units, no embedded
// NUL). NULL or empty clears the error. GetCustomValidity returns an owned
// BSTR, empty when clear. The message is never inserted into the DOM.
//
// Value edits and same-control moves preserve the message. A successful
// form reset clears it. Disabled or read-only fields retain it while
// excluded from validation. An eligible field reports TritonValidityCustomError
// alongside any built-in failures. Neither method triggers validation events.
interface __declspec(uuid("AFF6DA29-A92F-42FC-963F-027513CCA0A3")) ITritonCustomValidity : IUnknown
{
	IFACEMETHOD(SetCustomValidity)(BSTR message) = 0;
	IFACEMETHOD(GetCustomValidity)(BSTR* message) = 0;
};

extern __declspec(selectany) const IID IID_ITritonCustomValidity = __uuidof(ITritonCustomValidity);

// Query a connected, validation-capable control in active Normal mode.
// Required applies even when disabled or read-only currently excludes the
// field from validation. Text inputs and textareas use UTF-16 lengths from
// 0 through 32767. -1 means absent and clears the limit on write. The
// maxLength methods also implement IHTMLInputElement on text inputs.
// Tightening a limit leaves the current value intact.
//
// Number and date inputs accept min, max and a positive step or "any".
// Use invariant numbers and YYYY-MM-DD dates. NULL or empty clears a range
// property and an absent property reads as an empty BSTR. An invalid value
// or inapplicable property returns E_INVALIDARG without changing the field.
// Rules affect live attributes, validation and input. Reset keeps the rules.
interface __declspec(uuid("45C790CD-05AC-4B0E-9191-26B400F41A9D")) ITritonControlConstraints : IUnknown
{
	IFACEMETHOD(get_required)(VARIANT_BOOL* value) = 0;
	IFACEMETHOD(put_required)(VARIANT_BOOL value) = 0;
	IFACEMETHOD(get_minLength)(LONG* value) = 0;
	IFACEMETHOD(put_minLength)(LONG value) = 0;
	IFACEMETHOD(get_maxLength)(LONG* value) = 0;
	IFACEMETHOD(put_maxLength)(LONG value) = 0;
	IFACEMETHOD(get_min)(BSTR* value) = 0;
	IFACEMETHOD(put_min)(BSTR value) = 0;
	IFACEMETHOD(get_max)(BSTR* value) = 0;
	IFACEMETHOD(put_max)(BSTR value) = 0;
	IFACEMETHOD(get_step)(BSTR* value) = 0;
	IFACEMETHOD(put_step)(BSTR value) = 0;
};

extern __declspec(selectany) const IID IID_ITritonControlConstraints = __uuidof(ITritonControlConstraints);

// Query a form on an active Normal mode document. Both validity checks
// dispatch invalid events. Only ReportValidity focuses the first unhandled
// invalid field. RequestSubmit accepts NULL or a submit button owned by this
// form and returns S_FALSE for invalid or canceled requests. Register with
// TritonIncludeSynthetic for invalid, submit and formdata notifications.
// A recursive validity check on the same form fails with ERROR_BUSY mapped
// to HRESULT. IHTMLFormElement::submit still bypasses validation and submit.
interface __declspec(uuid("757C63E0-94EE-4B09-B484-C0BF76DA6DD4")) ITritonHtmlFormElement : IUnknown
{
	IFACEMETHOD(CheckValidity)(VARIANT_BOOL* valid) = 0;
	IFACEMETHOD(ReportValidity)(VARIANT_BOOL* valid) = 0;
	IFACEMETHOD(RequestSubmit)(IHTMLElement* submitter) = 0;
};

extern __declspec(selectany) const IID IID_ITritonHtmlFormElement = __uuidof(ITritonHtmlFormElement);

// An immutable, ordered copy of the current submission entries, before
// encoding. Read it on the creating STA, including after edits or reload.
// GetEntry uses a zero-based index (DISP_E_BADINDEX outside the snapshot).
// All outputs are required. Free the returned BSTRs with SysFreeString.
// Text includes empty strings. Password and file entries have a NULL value.
// No password, file path or file content is copied into the snapshot.
enum TritonFormDataEntryKind
{
	TritonFormDataText = 1,
	TritonFormDataPassword,
	TritonFormDataFile
};

interface __declspec(uuid("D6415B80-79C2-4687-9BB6-197BB17041A7")) ITritonFormDataSnapshot : IUnknown
{
	IFACEMETHOD(get_length)(LONG* length) = 0;
	IFACEMETHOD(GetEntry)(LONG index, BSTR* name, BSTR* value, DWORD* kind) = 0;
};

extern __declspec(selectany) const IID IID_ITritonFormDataSnapshot = __uuidof(ITritonFormDataSnapshot);

// Query a form in active Normal mode on its owning STA. Pass NULL for no
// submitter or a submit button belonging to the form. Includes the leading
// _charset_=UTF-8 entry and preserves repeated names. No validation, events,
// submission or navigation occur. Failure returns no partial snapshot.
interface __declspec(uuid("328B311F-AEB2-4F04-B778-5E378A70030B")) ITritonFormDataSource : IUnknown
{
	IFACEMETHOD(GetFormDataSnapshot)(IHTMLElement* submitter, ITritonFormDataSnapshot** snapshot) = 0;
};

extern __declspec(selectany) const IID IID_ITritonFormDataSource = __uuidof(ITritonFormDataSource);

// Query the target form during a native formdata callback. The collected
// entries include the actual submitter where applicable and precede encoding
// or dialog completion. Later field edits cannot change them. The snapshot
// has the same redaction, ownership and STA rules as GetFormDataSnapshot.
// S_FALSE and NULL on a live form outside its own innermost submission
// callback, including submit and script-created events. Failure clears the
// output. Use TritonIncludeSynthetic for events raised by RequestSubmit.
interface __declspec(uuid("C74A2A7F-22B2-4A14-96D3-D1065F4C9478")) ITritonFormDataSource2 : ITritonFormDataSource
{
	IFACEMETHOD(GetSubmittingFormDataSnapshot)(ITritonFormDataSnapshot** snapshot) = 0;
};

extern __declspec(selectany) const IID IID_ITritonFormDataSource2 = __uuidof(ITritonFormDataSource2);

// Query an HTML <details> element. Calls require a connected element on
// the owning STA in the active top-level Normal-mode document. Read the
// effective state, including same-name group exclusion. Setting the current
// state returns S_FALSE. A change returns S_OK and queues native toggle
// events without clicking the summary. If a modal blocks the target or
// an open peer that would close, the entire write returns E_ACCESSDENIED.
interface __declspec(uuid("CD8FF9E4-1277-4CA5-9749-4AF762FD9AE0")) ITritonHtmlDetailsElement : IUnknown
{
	IFACEMETHOD(get_open)(VARIANT_BOOL* value) = 0;
	IFACEMETHOD(put_open)(VARIANT_BOOL value) = 0;
};

extern __declspec(selectany) const IID IID_ITritonHtmlDetailsElement = __uuidof(ITritonHtmlDetailsElement);

// Query an HTML dialog element. ShowModal uses the document's top layer and
// returns immediately. Synchronous beforetoggle and cancel are synthetic and
// require TritonIncludeSynthetic. Queued toggle and close have native origin.
// A null close result retains the previous value. An empty BSTR clears it.
interface __declspec(uuid("D27273AC-77D8-4A5A-BBD0-EB3E38AF2754")) ITritonHtmlDialogElement : IUnknown
{
	IFACEMETHOD(get_open)(VARIANT_BOOL* value) = 0;
	IFACEMETHOD(put_open)(VARIANT_BOOL value) = 0;
	IFACEMETHOD(get_modal)(VARIANT_BOOL* value) = 0;
	IFACEMETHOD(get_returnValue)(BSTR* value) = 0;
	IFACEMETHOD(put_returnValue)(BSTR value) = 0;
	IFACEMETHOD(Show)() = 0;
	IFACEMETHOD(ShowModal)() = 0;
	IFACEMETHOD(Close)(BSTR result) = 0;
	IFACEMETHOD(RequestClose)(BSTR result) = 0;
};

extern __declspec(selectany) const IID IID_ITritonHtmlDialogElement = __uuidof(ITritonHtmlDialogElement);

// On the owner STA, QueryService for the site, then QueryInterface on that
// site for optional package and data capabilities. Only S_OK admits the exact
// input and load. Pointers are borrowed unless ownership is explicitly given.
interface __declspec(uuid("14947D09-1822-43D3-A1A5-9008D08F54BB")) ITritonScriptSite : IUnknown
{
	IFACEMETHOD(AdmitDocument)(IMoniker* content, PCWSTR location, PCWSTR source, UINT length, ULONG_PTR load) = 0;
	IFACEMETHOD_(VOID, ValueCommitted)(ULONG_PTR load) = 0;
};

// Optional origin grant on the admitted application site for this load only.
// S_OK returns a caller-owned canonical custom scheme://authority/ BSTR.
// Each executable file still requires independent manifest authorization.
interface __declspec(uuid("714FC2FB-EE6F-461D-88BE-1A91EA3039BE")) ITritonScriptPackageOrigin : IUnknown
{
	IFACEMETHOD(CopyPackageRoot)(ULONG_PTR load, BSTR* root) = 0;
};

// Optional, independent capability on the site forwarded by IServiceProvider.
// Only S_OK permits this exact method, resolved address and headers for this
// admitted load. Recheck on delivery and before each new hop. A local grant
// requires a host-owned, registered, nonblocking in-memory URLMON namespace
// held for the load, with no redirects, credentials or external I/O.
enum TritonDataFlags
{
	TritonDataLocal = 1, TritonDataCompletion = 2, TritonDataRedirect = 4
};

interface __declspec(uuid("C4CA9530-951A-451A-BD15-00E1254C9FDD")) ITritonDataSite : IUnknown
{
	IFACEMETHOD(AuthorizeRequest)(ULONG_PTR load, PCWSTR method, PCWSTR location, PCWSTR headers, DWORD flags) = 0;
};

// Independent, optional owner-STA service (SID == IID). Authorize each
// exact HTTPS hop, including its method. S_OK shares the Windows cookie
// store. S_FALSE starts anonymously. Failure vetoes the request. Once
// enabled, redirects and completion require S_OK. No pointers transfer.
enum TritonCookieFlags
{
	TritonCookieNavigate = 1, TritonCookieLink = 2, TritonCookieForm = 4,
	TritonCookieData = 8, TritonCookieRedirect = 16, TritonCookieCompletion = 32
};

interface __declspec(uuid("63B7BE6C-90C7-4B56-90CE-628B8E6B9158")) ITritonCookieSite : IUnknown
{
	IFACEMETHOD(AuthorizeCookieRequest)(ULONG_PTR load, ULONG_PTR initiatorLoad, PCWSTR documentUrl,
		PCWSTR method, PCWSTR destination, DWORD flags) = 0;
	// Authenticate the exact hosted input and location. NULL input denotes
	// the response to an authorized top-level navigation.
	IFACEMETHOD(AuthorizeCookieDocument)(ULONG_PTR load, IUnknown* input, PCWSTR location) = 0;
	// NULL requests a script-visible read. Only grant specific preference
	// names for writes. Cookie namespaces may span hosts, paths and ports.
	IFACEMETHOD(AuthorizeCookieAccess)(ULONG_PTR load, PCWSTR location, PCWSTR writeName) = 0;
};

// Optional on an admitted ITritonDataSite host. Called once on the owner
// STA for this load before scripts run. Return S_OK with 0 (disable data)
// or 1..3 simultaneous requests. Absence retains three. A failed or invalid
// selection prevents script startup. Capacity grants no destination rights.
interface __declspec(uuid("4939635B-CC4C-41CB-958B-DD6FC4E107C6")) ITritonRequestCapacity : IUnknown
{
	IFACEMETHOD(GetRequestCapacity)(ULONG_PTR load, UINT* slots) = 0;
};

enum TritonScriptResponse
{
	TritonScriptUnsupported, TritonScriptClassicUtf8, TritonScriptRedirect
};

// Optional capability on the admitted site only. The STA host supplies one
// bounded application-package response, with no implicit redirects or I/O.
// Authorize(NULL) checks an exact location. Authorize(text) must authenticate
// the complete decoded source against the manifest for this load. Only S_OK
// permits use. A redirect must return an absolute location and no bytes.
// Classify only JavaScript MIME types in the manifest as ClassicUtf8.
interface __declspec(uuid("7DDC833E-8877-4B46-ACEF-914E67DE0289")) ITritonScriptResources : IUnknown
{
	IFACEMETHOD(Authorize)(ULONG_PTR load, PCWSTR location, PCWSTR text, UINT units) = 0;
	IFACEMETHOD(ReadScript)(ULONG_PTR load, PCWSTR location, BYTE* utf8, UINT capacity, UINT* bytes,
		PWSTR redirect, UINT characters, TritonScriptResponse* kind) = 0;
};

enum TritonScriptFault
{
	TritonScriptHealthy, TritonScriptClosed, TritonScriptUnavailable, TritonScriptMemory,
	TritonScriptDeadline, TritonScriptQuota, TritonScriptEngine, TritonScriptTeardown
};

// A snapshot for this document on its owner STA. A zero load means no
// admission. Reserved fields preserve the original binary layout. Hosts
// must ignore their values. Revocation leaves committed native state intact.
struct TritonScriptStatus
{
	ULONG_PTR load;
	LONG fault;
	UINT scripts;
	UINT exceptions;
	UINT reserved[10];
	BOOL disposed;
	LONG reservedTail;
};

interface __declspec(uuid("7520E7E4-0E97-425B-A96E-8BF228D65F31")) ITritonScriptSession : IUnknown
{
	IFACEMETHOD(RevokeScript)() = 0;
	IFACEMETHOD(ReadScriptStatus)(TritonScriptStatus* status) = 0;
};

extern "C" HRESULT WINAPI TritonGetUserAgent (__deref_out BSTR* pbstrUserAgent);
