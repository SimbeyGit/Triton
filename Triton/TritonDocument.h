#pragma once

#include "TritonBoundaries.h"

#include <urlmon.h>
#include <docobj.h>
#include "Library\Core\BaseUnknown.h"
#include "Library\Core\MemoryStream.h"
#include "Library\Util\StackBSTR.h"
#include "TritonFactory.h"
#include "../Published/TritonHost.h"
#include "TritonScriptDiagnostics.h"
#include "TritonBrowserEvents.h"
#include "TritonDomEvents.h"
#include "TritonHtmlDom.h"
#include "TritonTextContent.h"
#include "TritonSelection.h"
#include "TritonResources.h"
#include "TritonPagination.h"

// An instrumented Release build must opt in for the entire Triton project.
// This switch changes the private document layout.
#if defined(_DEBUG) && !defined(TRITON_TRACE_SCRIPT_COLLECTION)
#define TRITON_TRACE_SCRIPT_COLLECTION
#endif

struct GumboInternalOutput;
class CTritonControl;
class CTritonMarkupPointer;
class CTritonDocument;

class CTritonSpellWork;

enum TritonScrollOperation
{
	TritonScrollLeft, TritonScrollTop, TritonScrollWidth, TritonScrollHeight, TritonScrollIntoView
};
class CTritonScript;
class CNativeElementListener;

DWORD TritonNamedEditingCommand (PCWSTR name);
HRESULT TritonEditingCommandText (BSTR name, BSTR* text);
HRESULT TritonEditingCommandResult (HRESULT status, VARIANT_BOOL* result);
DWORD MapTritonEditingCommand (const GUID* group, DWORD command);

enum TritonQuoteEdit
{
	TritonQuoteFormat,
	TritonQuoteRemove,
	TritonQuoteIndent,
	TritonQuoteOutdent
};

struct TritonMarkupEdit
{
	ULONG first;
	ULONG last;
	BSTR markup;
	bool keepTag;
};

struct TritonPeerMarkupEdit
{
	CTritonDocument* document;
	ULONG first;
	ULONG last;
	sysint firstScope;
	sysint lastScope;
	BSTR fragment;
};

struct TritonTypingStyle
{
	TritonBoundary position;
	UINT mask;
	UINT values;
	LONG size;
	DWORD color;
	DWORD fill;
	WCHAR family[48];
};

class __declspec(uuid("D8F99FA1-EAF2-48CF-9C63-53392961401A")) CTritonDocument :
	public CBaseUnknown, public CTritonHtmlDocument, public CTritonHtmlDocument3Base, public CTritonHtmlDocument5Base, public ITritonDocument, public ITritonScriptSession,
	public IPersistMoniker, public IPersistStreamInit, public IOleCommandTarget, public IConnectionPointContainer,
	public IMarkupServices, public IMarkupContainer, public ITritonPrintSourceInternal, public ITritonPrint,
	public ITritonAuthoredMarkup, public ITritonScriptStartupDiagnostics, public IDocumentSelector
#ifdef TRITON_TRACE_SCRIPT_COLLECTION
	, public ITritonScriptCollectionDiagnostics
#endif
{
private:
	struct EditState
	{
		TStackRef<CTritonDomArena> arena;
		GumboInternalOutput* tree;
		TArray<ULONG> nodes;
		TArray<ULONG> identities;
		TArray<ULONG> controls;
		ULONG_PTR revision;
		TritonBoundary anchor;
		TritonBoundary focus;
		bool trailing;
	};
	TArray<EditState*> m_undo;
	TArray<EditState*> m_redo;
	const EditState* m_rangeEditSelection;
	ULONG_PTR m_editRevision;
	ULONG_PTR m_nextEditRevision;
	ULONG_PTR m_savedEditRevision;
	ULONG m_nextEditNode;
	ULONG m_nextBoundaryId;
	TritonTypingStyle m_typing;
	ULONG_PTR m_lastKeyboardEdit;
	DWORD m_lastKeyboardTick;
	TritonBoundary m_lastKeyboardCaret;
	bool m_fContinueTyping;
	UINT m_undoUnitDepth;
	bool m_fUndoUnitRecorded;
	friend class CTritonScript;
	CTritonControl* m_pControl;
	CTritonScript* m_script;
	ULONG m_scriptRevocation;
	ULONG_PTR m_cookieLoad;
	bool m_cookieChecking;
	TStackRef<ITritonCookieSite> m_cookieSite;
	CStackBSTR m_cookieUrl;
	bool CookieCurrent () const;
	enum CookieOperation { CheckCookiePolicy, ReadCookies, WriteCookie };
	HRESULT AccessCookies (CookieOperation operation, BSTR assignment, BSTR* result);
	TritonScriptDiagnostics m_scriptStatus;
	TritonScriptStartupTiming m_scriptStartup;
#ifdef TRITON_TRACE_SCRIPT_COLLECTION
	TritonScriptCollectionTiming m_scriptCollection;
#endif
	DWORD m_dwThread;
	ULONG m_nRevision;
	bool m_fDirty;
	bool m_fDesignMode;
	bool m_fPositioning;
	bool m_fQuirksMode;
	bool m_fLegacyInput;
	bool m_fEditing;
	bool m_fSpellReview;
	TStackRef<CTritonSpellWork> m_spellAddition;
	HWND m_findDialog;
	CStackBSTR m_findQuery;
	CStackBSTR m_findReplacement;
	DWORD m_findOptions;
	TStackRef<IHTMLTxtRange> m_findScope;
	FLOAT m_viewWidth;
	FLOAT m_viewHeight;
	TritonPointerState m_pointerState;
	CStackBSTR m_bstrSource;
	CStackBSTR m_authoredRoot;
	CStackBSTR m_bstrUrl;
	CStackBSTR m_bstrBaseUrl;
	CStackBSTR m_bstrFallbackBase;
	CStackBSTR m_bstrTitle;
	TStackRef<IMoniker> m_srMoniker;
	TStackRef<IHTMLElement> m_srBody;
	TStackRef<CTritonTextContent> m_srTextContent;
	TStackRef<IUnknown> m_srPrintPreferences;
	TStackRef<CTritonDomOwner> m_srDomOwner;
	TStackRef<CTritonSelection> m_srSelection;
	TStackRef<CTritonDocument> m_srMarkupOwner;
	CTritonFragmentNode* m_fragment;
	CTritonMarkupPointer* m_markupPointers;
	TStackRef<CTritonHtmlWindow> m_srWindow;
	TStackRef<CMemoryStream> m_srWriteBuffer;
	CTritonDispatchEvents m_documentEvents;
	CTritonDomEvents m_domEvents;
	friend class CNativeElementListener;
	class CDocumentEvents;
	HRESULT GetFragmentQueryContent (CTritonTextContent** content) const;
	HRESULT QueryDocumentEvents (PVOID* result);
	HRESULT ChangeNativeListener (CTritonDomBinding* binding, DWORD scope, DWORD kind, ITritonElementEventSink* elementSink,
		ITritonDocumentEventSink* documentSink, DWORD options, bool add);
	HRESULT PrepareLiveEdit ();
	CNativeElementListener* m_elementListeners;
	bool m_retiringListeners;

	struct PendingScroll
	{
		ULONG identity;
		POINT before;
		TritonEventOrigin origin;
	};
	TArray<PendingScroll> m_scrollEvents;
	UINT m_scrollListeners;
	VOID ChangeListenerCount (const CNativeElementListener* listener, bool add);
	VOID DeliverScrollEvents ();

	struct FieldSelectionWatch
	{
		sysint element;
		UINT listeners;
		UINT due;
		DWORD start;
		DWORD end;
		bool backward;

		bool Update (const TritonFormControl& field);
	};
	TMap<ULONG, FieldSelectionWatch> m_fieldSelections;
	bool m_fieldSelectionPending;
	UINT m_fieldSelectionRounds;
	HRESULT WatchFieldSelection (ULONG identity, sysint element);
	VOID DeliverFieldSelectionEvents (bool notify);

	// One baseline per live element and kind, shared by all opted-in sinks.
	// Only fragment listeners retain an ordered list. Bound the combined
	// storage even if many nested elements cover the same wrapped text.
	enum { MaxWatchedFragments = 65536 };
	struct GeometryWatch
	{
		ULONG identity;
		sysint element;
		DWORD kind;
		UINT listeners;
		SIZE size;
		RECT bounds;
		bool hasBox;
		bool valid;
		RECT* fragments;
		sysint fragmentCount;
	};
	struct GeometrySample
	{
		ULONG clippedIdentity;
		TArray<RECT> rects;

		GeometrySample () : clippedIdentity(0)
		{
		}
	};
	TArray<GeometryWatch> m_geometryWatches;
	sysint m_watchedFragments;
	sysint m_geometryCursor;
	UINT m_geometryRounds;
	UINT m_boundsWatches;
	bool m_layoutPending;
	bool m_boundsPending;
	bool GeometryPending () const;
	VOID ReleaseFragments (GeometryWatch& watch);
	HRESULT UpdateFragments (GeometryWatch& watch, const TArray<RECT>& rects, bool& changed);
	HRESULT MeasureGeometry (GeometryWatch& watch, GeometrySample& sample, bool& changed);
	HRESULT WatchGeometry (ULONG identity, sysint element, DWORD kind);
	VOID UnwatchGeometry (ULONG identity, DWORD kind);
	VOID ResetGeometryBaselines ();
	VOID DeliverGeometryEvents ();

	// The last ordinary hit is independent of CSS hover and button capture.
	struct PointerListeners
	{
		UINT move;
		UINT enter;
		UINT leave;
		sysint target;
		ULONG serial;

		PointerListeners () : move(0), enter(0), leave(0), target(-1), serial(0)
		{
		}

		bool Active () const
		{
			return move || enter || leave;
		}

		VOID ResetTarget ()
		{
			target = -1;
			++serial;
		}

		VOID Change (DWORD kind, bool add);
	} m_pointerListeners;

	bool DispatchPointerMotion (sysint hit, const LPARAM* point, WPARAM keys);

	VOID RemoveElementListener (CNativeElementListener* listener);
	CNativeElementListener* UnlinkElementListeners (const TArray<sysint>* mapping);
	static VOID ReleaseElementListeners (CNativeElementListener* listeners);
	TArray<ULONG> m_formActivations;
	TritonDisclosureStates m_disclosureView;
	TritonDialogView m_dialogView;
	struct DialogState
	{
		ULONG identity;
		ULONG restoreFocus;
		BSTR result;
		UINT order;
		UINT group;
	};
	struct DialogEvent
	{
		ULONG identity;
		ULONG source;
		bool before;
		bool after;
		bool close;
	};
	TArray<DialogState> m_dialogStates;
	TArray<DialogEvent> m_dialogEvents;
	UINT m_nextDialogLayer;
	ULONG m_dialogRevision;
	ULONG m_dialogDispatch;
	ULONG m_dialogPointerDown;
	UINT m_allowedDialogGroups;
	bool m_nextActivationAddsDialogGroup;
	bool m_dialogHistoryActivation;

	VOID ClearDialogs ();
	HRESULT ResetDialogPresentation ();
	VOID PostInteractionEvents ();
	VOID QueueDialogEvent (ULONG identity, ULONG source, bool before, bool after, bool close);
	VOID DeliverDialogEvents ();
	sysint FocusDialog (sysint element, TritonEventOrigin origin);
	sysint DismissibleDialog (bool pointer) const;
	UINT CountDialogGroups (UINT& last) const;
	bool ProcessDialogCloseSignal ();
	struct DisclosureToggle
	{
		ULONG identity;
		bool oldOpen;
		bool newOpen;
	};
	TArray<DisclosureToggle> m_disclosureToggles;
	ULONG m_domGeneration;
	ULONG m_focusRevision;
	bool m_togglePosted;

	HRESULT ReadMetadata (GumboInternalOutput* pDocument, CTritonResources* pResources, BSTR fallbackBase,
		CTritonDomArena* arena, bool makeBody, bool indexBoundaries = true,
		const TritonCssPointerTargets* pointerTargets = NULL, const TritonDisclosureStates* disclosure = NULL,
		const CTritonTextContent* live = NULL, const TritonDialogView* dialogs = NULL,
		ITritonProjectionStage* projection = NULL);
	VOID QueueDisclosureToggle (ULONG identity, bool oldOpen, bool newOpen);
	VOID ResetDomInteraction ();
	HRESULT PrepareBoundaries (CTritonDocument& next, const TArray<sysint>& mapping, const TritonBoundaryChange* changes,
		sysint count, sysint moved = -1);
	HRESULT PrepareFragmentImages (CTritonDomArena* arena, const TArray<GumboInternalNode*>& nodes);
	VOID PublishEdit (CTritonDocument* next, const TArray<sysint>& mapping, BSTR source, UINT first, UINT last,
		UINT* start, UINT* end, bool structural, const TritonBoundaryChange* changes, sysint count = 1,
		IHTMLElement* adopted = NULL, sysint adoptedIndex = -1, sysint moved = -1, const GumboInternalNode* movedDom = NULL,
		const TArray<TritonTextRelocation>* text = NULL, const EditState* restored = NULL, const TMap<ULONG, TritonSplitContainer>* splitContainers = NULL,
		CTritonDomMoves* moves = NULL, bool live = false);
	static VOID ClearEditStates (TArray<EditState*>& states);
	static VOID TrimEditStates (TArray<EditState*>& states);
	HRESULT CaptureEditState (EditState** state) const;
	HRESULT CaptureRepresentation (BOOL selectionOnly, bool live, CTritonPrintSnapshot** result);
	HRESULT PreviewRepresentation (const TritonPrintPreviewOptions* options, bool live, ITritonPrintPreview** preview);
	HRESULT PrintRepresentation (const TritonPrintOptions* options, bool live, ITritonPrintJob** result);
	HRESULT StartRepresentation (const TritonPrintJobOptions* options, bool live, ITritonPrintJobInternal** result);
	HRESULT CapturePrintTree (bool selectionOnly, bool live, UINT depth, UINT& frames, SIZE_T& allowance, CTritonPrintSnapshot** result) const;
	bool NeedsUndoSnapshot () const;
	HRESULT RecordEdit (CTritonDocument* next, const TArray<sysint>& mapping, EditState** prepared = NULL);
	HRESULT ReplayEdit (bool redo);
	HRESULT StageCommandSource (BSTR source, CTritonDocument** next);
	HRESULT BuildHistoryMapping (const EditState& snapshot, CTritonTextContent& next, TArray<sysint>& mapping) const;
	HRESULT ApplyMarkupEdits (const TArray<TritonMarkupEdit>& edits, IHTMLElement* adopted = NULL, sysint moved = -1,
		ULONG adoptedOffset = 0);
	CTritonDocument* MarkupOwner ();
	VOID ClearMarkupPointers ();
	VOID RebaseMarkupPointers (const CTritonBoundaryRelocation& relocation, const CTritonTextContent& next);
#ifdef _DEBUG
	VOID ValidateMarkupPointers () const;
#endif
	HRESULT ParseMarkup (BSTR html, DWORD flags, IMarkupContainer** result, IMarkupPointer* first, IMarkupPointer* last);
	HRESULT TransferMarkup (IMarkupPointer* first, IMarkupPointer* last, IMarkupPointer* target, bool move);
	HRESULT MoveDomElementRange (const TritonBoundaryRange& range, const TritonBoundary& target);
	HRESULT MoveDomContents (const TritonBoundaryRange& range, const TritonBoundary& target);
	HRESULT WrapDomRange (const TritonBoundaryRange& range, IHTMLElement* element);
	DWORD EditingCommandFlags (DWORD command, const CTritonSelection* scope = NULL) const;
	HRESULT EditingCommandValue (DWORD command, VARIANT* value, const CTritonSelection* scope = NULL);
	HRESULT ExecuteDialogAuthoring (DWORD command, VARIANT* input, VARIANT* output);
	HRESULT ExecuteEditingCommand (DWORD command, DWORD options, VARIANT* input, VARIANT* output);
	HRESULT ExecuteInlineCommand (DWORD command, VARIANT* input, VARIANT* output);
	HRESULT ExecuteBlockCommand (DWORD command);
	HRESULT ParagraphFormatValue (const CTritonSelection& selection, VARIANT* output) const;
	HRESULT ExecuteParagraphFormat (VARIANT* input, VARIANT* output);
	HRESULT ExecuteClearFormatting ();
	bool TypingClearPending () const;
	HRESULT ExecuteHyperlink (DWORD options, VARIANT* input);
	DWORD SpellCommandFlags () const;
	DWORD FindCommandFlags (DWORD command) const;
	HRESULT ExecuteFindCommand (DWORD command, DWORD options, VARIANT* input, VARIANT* output);
	HRESULT RepeatFind (bool backward);
	VOID CloseFind (bool discard);
	HRESULT ExecuteSpellCommand (DWORD options, VARIANT* input, VARIANT* output);
	HRESULT QueryNamedCommand (BSTR name, DWORD flag, VARIANT_BOOL* result);
	HRESULT ReplaceSelection (BSTR text, bool html, bool backwards = false);
	HRESULT EditSelectedControls (BSTR text, bool html);
	HRESULT ApplyTypingStyle (BSTR text, BSTR* markup) const;
	bool TypingStyleActive () const;
	VOID UpdateTypingPosition (const TritonBoundary& oldPosition, const TritonBoundary& newPosition);
	HRESULT LoadPersisted (IUnknown* pContent, IBindCtx* pBindContext);
	HRESULT WriteHtml (SAFEARRAY* pValues, bool fNewline);
	HRESULT EditMarkup (ULONG first, ULONG last, sysint startElement, sysint endElement, BSTR text, bool fHtml,
		UINT& start, UINT& end, const TritonPeerMarkupEdit* peer = NULL, TritonBoundaryRange* inserted = NULL);

public:
	friend class CTritonControl;
	friend class CTritonFindSession;
	friend class CTritonTextServices;
	friend class CTritonTextRange;
	friend class CTritonMarkupPointer;
	CTritonDocument ();
	~CTritonDocument ();

	IMP_BASE_UNKNOWN

	BEGIN_UNK_MAP
		UNK_INTERFACE_PATH(IDispatch, CTritonHtmlDocument)
		UNK_INTERFACE_PATH(IHTMLDocument, CTritonHtmlDocument)
		UNK_INTERFACE_PATH(IHTMLDocument2, CTritonHtmlDocument)
		UNK_INTERFACE_PATH(IHTMLDocument3, CTritonHtmlDocument3Base)
		UNK_INTERFACE_PATH(IHTMLDocument5, CTritonHtmlDocument5Base)
		UNK_INTERFACE(IDocumentSelector)
		if(!m_fragment && IID_ITritonDocumentEvents == riid)
		{
			return QueryDocumentEvents(ppvObj);
		}
		UNK_INTERFACE(ITritonDocument)
		UNK_INTERFACE(ITritonScriptSession)
		UNK_INTERFACE(ITritonScriptStartupDiagnostics)
#ifdef TRITON_TRACE_SCRIPT_COLLECTION
		UNK_INTERFACE(ITritonScriptCollectionDiagnostics)
#endif
		UNK_INTERFACE(ITritonPrintSourceInternal)
		UNK_INTERFACE(ITritonPrint)
		UNK_INTERFACE(ITritonAuthoredMarkup)
		UNK_INTERFACE(IPersistMoniker)
		UNK_INTERFACE(IPersistStreamInit)
		UNK_INTERFACE_PATH(IPersist, IPersistStreamInit)
		UNK_INTERFACE(IOleCommandTarget)
		UNK_INTERFACE(IConnectionPointContainer)
		UNK_INTERFACE(IMarkupServices)
		UNK_INTERFACE(IMarkupContainer)
		UNK_INTERFACE(CTritonDocument)
		if(m_fragment)
		{
			if(riid == __uuidof(IHTMLDOMNode))
			{
				*ppvObj = static_cast<IHTMLDOMNode*>(m_fragment);
			}
			else if(riid == __uuidof(IHTMLDOMNode2))
			{
				*ppvObj = static_cast<IHTMLDOMNode2*>(m_fragment);
			}
			else if(riid == __uuidof(ITritonDomBinding))
			{
				*ppvObj = static_cast<ITritonDomBinding*>(m_fragment);
			}
			else
			{
				*ppvObj = NULL;
				return E_NOINTERFACE;
			}
			AddRef();
			goto exit;
		}
		*ppvObj = NULL;
	END_UNK_MAP

	static HRESULT Create (BSTR bstrSource, BSTR bstrUrl, bool fLegacyInput, CTritonDocument** ppDocument,
		const TritonSerializationPrefix& prefix, CTritonResources* pResources = NULL, BSTR fallbackBase = NULL,
		FLOAT width = -1.0f, FLOAT height = -1.0f, bool designMode = false);
	IFACEMETHOD(CapturePrintSnapshot)(BOOL selectionOnly, CTritonPrintSnapshot** result);
	IFACEMETHOD(StartPrintJob)(const TritonPrintJobOptions* options, ITritonPrintJobInternal** result);
	IFACEMETHOD(PrintDirect)(const TritonPrintOptions* options, ITritonPrintJob** job);
	IFACEMETHOD(ShowPrintPreview)(const TritonPrintPreviewOptions* options, ITritonPrintPreview** preview);
	HRESULT CaptureConfiguredPrint (const TritonPrintJobOptions* options, CTritonPrintSnapshot** result, bool live = false);
	HRESULT ExecutePrintCommand (DWORD command, DWORD options, VARIANT* input, VARIANT* output);
	bool NeedsViewport (FLOAT width, FLOAT height) const;
	HRESULT UpdateViewport (FLOAT width, FLOAT height, const ULONG_PTR* current, ULONG_PTR generation,
		const TritonDisclosureStates* disclosure = NULL, const TritonDialogView* dialogs = NULL);
	IFACEMETHOD(RevokeScript)();
	IFACEMETHOD(get_cookie)(BSTR* result);
	IFACEMETHOD(put_cookie)(BSTR value);
	IFACEMETHOD(ReadScriptStatus)(TritonScriptStatus* status);
	IFACEMETHOD(ReadScriptStartup)(TritonScriptStartupTiming* timing);
#ifdef TRITON_TRACE_SCRIPT_COLLECTION
	IFACEMETHOD(ReadScriptCollection)(TritonScriptCollectionTiming* timing);
#endif
	bool InScript () const;
	bool IsNativeDomActive () const;
	bool CanWriteNativeDom () const;
	HRESULT ProjectNativeEdit (CTritonDomMoves& moves);
	HRESULT BeginLiveEdit ();
	bool CanDeferFragmentMove (const GumboInternalNode* branch) const;
	HRESULT ProjectLiveEdit (CTritonDomMoves& moves);
	HRESULT UpdateLiveAttribute (CTritonDomArena* arena, sysint index, PCSTR name, PCSTR before, PCSTR after,
		UINT length, const CMemoryStream& tag);
	bool AllowScriptDefault () const;
	VOID StartScript (TStackRef<ITritonScriptSite>& site, ULONG_PTR load, HWND window, UINT timer);
	VOID RunScriptTimer ();
	VOID OnConnectivityChange ();
	HRESULT ResolveScript (PCWSTR name, DISPID* id);
	HRESULT InvokeScript (DISPID id, WORD flags, DISPPARAMS* args, VARIANT* result);
	CTritonDomEvents& DomEvents ();
	static HRESULT ChangeElementListener (CTritonDomBinding& binding, DWORD kind, ITritonElementEventSink* sink,
		DWORD options, bool add);
	VOID EndInteractiveSession ();
	HRESULT DispatchDomEvent (sysint element, CTritonDomEvent& event);
	sysint FindDomIdentity (ULONG identity) const;
	sysint FocusedDomElement () const;
	sysint KeyboardBodyTarget () const;
	sysint FocusedTextField () const;
	sysint SpellableFormField (PCSTR* language = NULL) const;
	enum FormTextHistory
	{
		FormTextNoHistory,
		FormTextUndo,
		FormTextRedo
	};
	HRESULT ReplaceFormText (sysint field, UINT start, UINT end, PCWSTR text, UINT length, TritonEventOrigin origin,
		PCWSTR inputType = L"insertText", bool composing = false, FormTextHistory history = FormTextNoHistory);
	HRESULT CommitFormTextChange (sysint field, TritonEventOrigin origin);
	HRESULT StepFormNumber (sysint field, bool up, TritonEventOrigin origin);
	bool IsOrdinaryTarget (sysint element) const;
	bool CanFocusDomElement (sysint element, bool tab) const;
	INT DomTabOrder (sysint element) const;
	HRESULT FocusDomElement (sysint element, TritonEventOrigin origin);
	VOID ValidateDomFocus (sysint fallback);
	sysint DisclosureAt (sysint element, bool text) const;
	bool IsDisclosureLabel (sysint element) const;
	sysint RetryableImage (sysint element) const;
	HRESULT SetDisclosureView (sysint details, bool open, bool enforceModal = false);
	HRESULT ActivateDisclosure (sysint label, TritonEventOrigin origin, const TritonMouseInput* mouse = NULL);
	HRESULT ActivateWindowlessForm (sysint element, TritonEventOrigin origin, const TritonMouseInput* mouse = NULL);
	VOID DeliverDisclosureToggles ();
	enum DialogOperation { ShowDialog, ShowModalDialog, CloseDialog, RequestDialogClose, ReflectDialogOpen, ReflectDialogClosed };
	HRESULT ActivateDialogCommand (sysint element, const TritonFormControl& button, TritonEventOrigin origin);
	HRESULT OperateDialog (ULONG identity, DialogOperation operation, BSTR result = NULL, ULONG source = 0,
		TritonEventOrigin origin = TritonEventNative, bool cancelable = true);
	HRESULT ReadDialogResult (ULONG identity, BSTR* result) const;
	HRESULT WriteDialogResult (ULONG identity, CStackBSTR& result);
	sysint ModalDialog () const;
	bool ModalSelectionBounds (TritonBoundaryRange& range) const;
	bool DialogAllowsElement (sysint element) const;
	VOID NotifyDialogUserActivation ();
	bool HandleDialogEscape (LPARAM flags);
	bool HandleDialogPointer (sysint hit, UINT message);
	PCSTR EffectiveDisclosureOpen (const GumboInternalNode* node) const;
	PCSTR EffectiveDialogOpen (const GumboInternalNode* node) const;
	VOID SetControl (CTritonControl* pControl);
	VOID ApplyContent (CTritonDocument* pDocument);
	VOID SetMoniker (IMoniker* pMoniker);
	VOID SetLocation (BSTR bstrUrl);
	VOID SetDirty (bool fDirty);
	HRESULT GetUrl (BSTR* pbstrUrl);
	HRESULT GetTitle (BSTR* pbstrTitle);
	CTritonTextContent* GetTextContent () const;
	ULONG Revision () const;
	HRESULT StartSpellingAddition (CTritonSpellWork& addition);
	VOID CancelSpellingAddition (CTritonSpellWork* addition = NULL);
	CTritonSelection* GetSelection () const;
	HRESULT GetRelatedWindow (bool fTop, IHTMLWindow2** ppWindow);
	HRESULT GetFrameElement (IHTMLFrameBase** ppFrame);
	VOID AdoptInlineWindow (CTritonDocument* previous);
	HRESULT ScrollViewport (LONG x, LONG y, bool relative);
	HRESULT ElementScroll (sysint element, TritonScrollOperation operation, LONG& value, bool write);
	HRESULT RangeFromPoint (LONG x, LONG y, TritonBoundary& boundary);
	HRESULT GetElementClientSize (sysint element, SIZE& size);
	HRESULT GetClippedClientRects (sysint element, TArray<RECT>& rects);
	HRESULT GetElementRects (sysint element, bool layout, TArray<RECT>& rects);
	IFACEMETHOD(elementFromPoint)(LONG x, LONG y, IHTMLElement** element);
	HRESULT ScrollToRange (UINT offset, bool trailing, bool top, const TritonBoundary* boundary = NULL);
	HRESULT ScrollToControl (sysint element, bool top);
	HRESULT ResizeControl (IHTMLElement* element, INT width, INT height, UINT edges);
	HRESULT DeleteSelectedControls ();
	HRESULT GetControlData (IDataObject** result);
	HRESULT ReplaceBoundaryRange (const TritonBoundaryRange& range, UINT start, UINT end, BSTR text, bool html,
		TritonBoundaryRange& result);
	HRESULT ReplaceDomRange (const TritonBoundaryRange& range, BSTR text, bool html, TritonBoundaryRange& result, bool joinLines = true);
	HRESULT ApplyTextPatches (const TArray<TritonTextPatch>& patches);
	const GumboInternalNode* EditingRoot (const TritonBoundary& boundary) const;
	bool IsEditingBoundary (const GumboInternalNode* node) const;
	HRESULT SplitDomLine (const TritonBoundaryRange& range, bool trailing, TritonBoundary& caret);
	HRESULT ReplaceDomFlowRange (const TritonBoundaryRange& range, const TArray<GumboInternalNode*>& insertion,
		TritonBoundaryRange& result);
	HRESULT SplitEditLine (const TritonBoundaryRange& range, bool trailing, const TArray<GumboInternalNode*>* insertion,
		TritonBoundaryRange& result);
	HRESULT DeleteDomUnit (bool backwards, TritonBoundaryRange& range, TritonBoundary& caret);
	bool CanDeleteDomUnit (const CTritonSelection& selection) const;
	HRESULT CheckEditRange (const TritonBoundaryRange& range) const;
	VOID GetEditingRootBounds (const TritonBoundary& caret, TritonBoundaryRange& range) const;
	HRESULT FormatDomRange (const TritonBoundaryRange& range, BSTR wrapper);
	HRESULT ChangeParagraphFormat (const CTritonSelection& selection, INT tag, INT* current,
		TritonQuoteEdit quoteEdit = TritonQuoteFormat, TritonCssAlignment alignment = CssStart);
	HRESULT ClearDomFormatting (const TritonBoundaryRange& range);
	HRESULT InsertClearedText (const TritonBoundaryRange& range, BSTR text, TritonBoundaryRange& result);
	bool PrepareEditLine (TritonBoundaryRange& range, bool deleting) const;
	HRESULT CheckDomEdit () const;
	HRESULT PasteDataObject (IDataObject* object, const TritonBoundary* drop = NULL, bool filtered = false);
	HRESULT LocalizeTransferImage (PCSTR url, BSTR* local);
	HRESULT ExportTransferImage (PCSTR url, BSTR* portable);
	class DomEditSnapshot
	{
		friend class CTritonDocument;
		EditState* m_before;
		const GumboInternalNode* m_disclosure;
		bool m_opening;

		DomEditSnapshot (const DomEditSnapshot&);
		DomEditSnapshot& operator= (const DomEditSnapshot&);

	public:
		DomEditSnapshot ();
		CTritonDomMoves moves;
		~DomEditSnapshot ();
		HRESULT Capture (CTritonDocument* document);
		VOID SetDisclosureChange (const GumboInternalNode* node, bool opening);
	};
	HRESULT ProjectDomEdit (UINT first, UINT last, DomEditSnapshot& snapshot, const GumboInternalNode* moved = NULL,
		const TArray<TritonTextRelocation>* text = NULL, TritonDomEditResult* result = NULL, const TMap<ULONG, TritonSplitContainer>* splitContainers = NULL);
	IFACEMETHOD(createElement)(BSTR name, IHTMLElement** element);
	IFACEMETHOD(createTextNode)(BSTR value, IHTMLDOMNode** text);
	IFACEMETHOD(createDocumentFragment)(IHTMLDocument2** result);
	VOID NotifySelectionChanged ();
	bool HasSelectionHost () const;
	VOID InvalidateSelectionView ();
	HRESULT FocusHostedElement (sysint element);
	VOID EndTypingSequence ();
	HRESULT InsertKeyboardText (PCWSTR text, UINT length);
	HRESULT InsertKeyboardBreak (bool soft);
	HRESULT CommitTextInput (UINT start, UINT end, BSTR text);
	HRESULT DeleteBackwards ();
	bool IsDesignMode () const;
	IFACEMETHOD(CopyAuthoredMarkup)(BSTR* root, BSTR* source);
	IFACEMETHOD(GetSource)(BSTR* pbstrSource);
	IFACEMETHOD(GetBaseUrl)(BSTR* pbstrBaseUrl);
	IFACEMETHOD(get_Script)(IDispatch** ppScript);
	IFACEMETHOD(get_body)(IHTMLElement** ppBody);
	IFACEMETHOD(get_activeElement)(IHTMLElement** result);
	IFACEMETHOD(get_all)(IHTMLElementCollection** result);
	IFACEMETHOD(get_images)(IHTMLElementCollection** result);
	IFACEMETHOD(get_forms)(IHTMLElementCollection** ppForms);
	IFACEMETHOD(get_frames)(IHTMLFramesCollection2** ppFrames);
	IFACEMETHOD(get_selection)(IHTMLSelectionObject** ppSelection);
	IFACEMETHOD(get_documentElement)(IHTMLElement** ppRoot);
	enum ElementQuery { QueryDescendants, QuerySelf, QueryClosest };
	HRESULT CheckSelectorAccess (CTritonTextContent* content) const;
	HRESULT QueryElements (CTritonTextContent* content, sysint root, BSTR selector,
		IHTMLElement** first, IHTMLDOMChildrenCollection** all, ElementQuery mode = QueryDescendants);
	IFACEMETHOD(querySelector)(BSTR selector, IHTMLElement** result);
	IFACEMETHOD(querySelectorAll)(BSTR selector, IHTMLDOMChildrenCollection** result);
	IFACEMETHOD(getElementById)(BSTR bstrId, IHTMLElement** ppElement);
	IFACEMETHOD(getElementsByTagName)(BSTR tag, IHTMLElementCollection** result);
	IFACEMETHOD(getElementsByName)(BSTR name, IHTMLElementCollection** result);
	IFACEMETHOD(get_parentWindow)(IHTMLWindow2** ppWindow);
	IFACEMETHOD(get_title)(BSTR* pbstrTitle);
	IFACEMETHOD(get_URL)(BSTR* pbstrUrl);
	IFACEMETHOD(get_readyState)(BSTR* pbstrState);
	IFACEMETHOD(get_compatMode)(BSTR* result);
	IFACEMETHOD(open)(BSTR bstrType, VARIANT vName, VARIANT vFeatures, VARIANT vReplace, IDispatch** ppWindow);
	IFACEMETHOD(write)(SAFEARRAY* pValues);
	IFACEMETHOD(writeln)(SAFEARRAY* pValues);
	IFACEMETHOD(close)();
	IFACEMETHOD(get_designMode)(BSTR* pbstrMode);
	IFACEMETHOD(put_designMode)(BSTR bstrMode);
	IFACEMETHOD(queryCommandSupported)(BSTR name, VARIANT_BOOL* result);
	IFACEMETHOD(queryCommandEnabled)(BSTR name, VARIANT_BOOL* result);
	IFACEMETHOD(queryCommandState)(BSTR name, VARIANT_BOOL* result);
	IFACEMETHOD(queryCommandIndeterm)(BSTR name, VARIANT_BOOL* result);
	IFACEMETHOD(queryCommandValue)(BSTR name, VARIANT* result);
	IFACEMETHOD(queryCommandText)(BSTR name, BSTR* result);
	IFACEMETHOD(execCommandShowHelp)(BSTR name, VARIANT_BOOL* result);
	IFACEMETHOD(OwningDoc)(IHTMLDocument2** result);
	IFACEMETHOD(CreateMarkupPointer)(IMarkupPointer** result);
	IFACEMETHOD(CreateMarkupContainer)(IMarkupContainer** result);
	IFACEMETHOD(CreateElement)(ELEMENT_TAG_ID id, OLECHAR* attributes, IHTMLElement** result);
	IFACEMETHOD(CloneElement)(IHTMLElement* element, IHTMLElement** result);
	IFACEMETHOD(InsertElement)(IHTMLElement* element, IMarkupPointer* first, IMarkupPointer* last);
	IFACEMETHOD(RemoveElement)(IHTMLElement* element);
	IFACEMETHOD(Remove)(IMarkupPointer* first, IMarkupPointer* last);
	IFACEMETHOD(Copy)(IMarkupPointer* first, IMarkupPointer* last, IMarkupPointer* target);
	IFACEMETHOD(Move)(IMarkupPointer* first, IMarkupPointer* last, IMarkupPointer* target);
	IFACEMETHOD(InsertText)(OLECHAR* text, LONG length, IMarkupPointer* target);
	IFACEMETHOD(ParseString)(OLECHAR* html, DWORD flags, IMarkupContainer** result, IMarkupPointer* first, IMarkupPointer* last);
	IFACEMETHOD(ParseGlobal)(HGLOBAL html, DWORD flags, IMarkupContainer** result, IMarkupPointer* first, IMarkupPointer* last);
	IFACEMETHOD(IsScopedElement)(IHTMLElement* element, BOOL* scoped);
	IFACEMETHOD(GetElementTagId)(IHTMLElement* element, ELEMENT_TAG_ID* id);
	IFACEMETHOD(GetTagIDForName)(BSTR name, ELEMENT_TAG_ID* id);
	IFACEMETHOD(GetNameForTagID)(ELEMENT_TAG_ID id, BSTR* name);
	IFACEMETHOD(MovePointersToRange)(IHTMLTxtRange* range, IMarkupPointer* first, IMarkupPointer* last);
	IFACEMETHOD(MoveRangeToPointers)(IMarkupPointer* first, IMarkupPointer* last, IHTMLTxtRange* range);
	IFACEMETHOD(BeginUndoUnit)(OLECHAR* title);
	IFACEMETHOD(EndUndoUnit)();
	IFACEMETHOD(execCommand)(BSTR name, VARIANT_BOOL prompt, VARIANT argument, VARIANT_BOOL* result);
	IFACEMETHOD(QueryStatus)(const GUID* pGroup, ULONG cCommands, OLECMD* pCommands, OLECMDTEXT* pText);
	IFACEMETHOD(Exec)(const GUID* pGroup, DWORD dwCommand, DWORD dwOptions, VARIANT* pvInput, VARIANT* pvOutput);
	IFACEMETHOD(EnumConnectionPoints)(IEnumConnectionPoints** ppEnum);
	IFACEMETHOD(FindConnectionPoint)(REFIID riid, IConnectionPoint** ppPoint);
	IFACEMETHOD(GetClassID)(CLSID* pClassID);
	IFACEMETHOD(IsDirty)();
	IFACEMETHOD(Load)(IStream* pStream);
	IFACEMETHOD(Load)(BOOL fFullyAvailable, IMoniker* pMoniker, IBindCtx* pBindContext, DWORD grfMode);
	IFACEMETHOD(Save)(IStream* pStream, BOOL fClearDirty);
	IFACEMETHOD(Save)(IMoniker* pMoniker, IBindCtx* pBindContext, BOOL fRemember);
	IFACEMETHOD(SaveCompleted)(IMoniker* pMoniker, IBindCtx* pBindContext);
	IFACEMETHOD(GetCurMoniker)(IMoniker** ppMoniker);
	IFACEMETHOD(GetSizeMax)(ULARGE_INTEGER* pcbSize);
	IFACEMETHOD(InitNew)();
	IFACEMETHOD(GetTypeInfoCount)(UINT* pcTypeInfo);
	IFACEMETHOD(GetTypeInfo)(UINT iTypeInfo, LCID lcid, ITypeInfo** ppTypeInfo);
	IFACEMETHOD(GetIDsOfNames)(REFIID riid, LPOLESTR* ppwzNames, UINT cNames, LCID lcid, DISPID* pDispIDs);
	IFACEMETHOD(Invoke)(DISPID dispid, REFIID riid, LCID lcid, WORD wFlags, DISPPARAMS* pParams,
		VARIANT* pvResult, EXCEPINFO* pException, UINT* piArgError);
};

class CTritonDocumentRequest : public CBaseUnknown
{
private:
	CTritonDocumentRequest& operator= (const CTritonDocumentRequest&);

public:
	enum Source { Html, Content, Url, Fragment };

	virtual HRESULT VirtualQueryInterface (REFIID, PVOID* ppvObject)
	{
		*ppvObject = NULL;
		return E_NOINTERFACE;
	}

	const Source m_eSource;
	CStackBSTR m_bstrText;
	CStackBSTR m_bstrUrl;
	TStackRef<IUnknown> m_srContent;
	TStackRef<IMoniker> m_srMoniker;
	TStackRef<IBindCtx> m_srBindContext;
	TStackRef<CTritonDocument> m_srTarget;
	TStackRef<CTritonLanguages> m_srLanguages;
	TStackRef<CTritonResources> m_srResources;
	CStackBSTR m_bstrStagedSource;
	CStackBSTR m_bstrStagedUrl;
	CStackBSTR m_bstrFallbackBase;
	CStackBSTR m_bstrTargetName;
	TStackRef<CTritonDocument> m_srStagedDocument;
	TStackRef<CMemoryStream> m_srPost;
	CStackBSTR m_bstrPostType;
	sysint m_iHistory;
	LONG m_dwFlags;
	DWORD m_dwFrameStart;
	DWORD m_cookieKind;
	ULONG m_cookieEpoch;
	ULONG_PTR m_initiatorLoad;
	CStackBSTR m_cookieSource;
	TStackRef<ITritonCookieSite> m_cookieSite;
	UINT m_cookieHops;
	DWORD m_cookieStart;
	bool m_fAddHistory;
	bool m_fReloadUrl;
	bool m_fAllowOriginResources;
	bool m_fLegacyInput;
	bool m_fExternalResources;

	CTritonDocumentRequest (Source eSource) :
		m_eSource(eSource),
		m_iHistory(-1),
		m_dwFlags(0),
		m_dwFrameStart(0),
		m_cookieKind(0),
		m_cookieEpoch(0),
		m_initiatorLoad(0),
		m_cookieHops(0),
		m_cookieStart(0),
		m_fAddHistory(true),
		m_fReloadUrl(Url == eSource),
		m_fAllowOriginResources(Url == eSource),
		m_fLegacyInput(false),
		m_fExternalResources(false)
	{
	}

	HRESULT GetUrl (BSTR* pbstrUrl);
	HRESULT ReadSource (BSTR bstrUrl, BSTR* pbstrSource,
		const ULONG_PTR* pnCurrentLoad, ULONG_PTR nLoad);
};


HRESULT DecodeTritonHtml (const BYTE* pb, ULONG cb, PCWSTR pcwzContentType, BSTR* pbstrSource);
