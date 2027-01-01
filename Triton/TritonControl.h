#pragma once

#include "TritonSpellWork.h"

#include <OleIdl.h>
#include <ExDisp.h>
#include <docobj.h>
#include "../shared/library/core/BaseUnknown.h"
#include "TritonFactory.h"
#include "TritonBrowserEvents.h"
#include "TritonDocument.h"
#include "../Published/TritonAPI.h"
#include "TritonUrlLoad.h"
#include "TritonRendering.h"
#include "../Published/TritonHost.h"
#include "../Published/InternetProtocol.h"

extern const CLSID CLSID_TritonControl;
class CTritonAccessibility;
class CTritonInlineSpelling;
struct IAccPropServices;

class CTritonControl :
	public CBaseUnknown,
	public IOleObject,
	public IOleInPlaceObject,
	public IOleInPlaceActiveObject,
	public IWebBrowser2,
	public IConnectionPointContainer,
	public ITritonCanvasCapabilities,
	public ITritonDocumentLoader,
	public ITritonDocumentLifecycle,
	public IOleCommandTarget,
	public ITritonPrint,
	public ITritonLivePrint,
	public IDropTarget,
	private ITritonFormSite,
	private ITritonFramePresenter,
	private ITritonViewObserver
{
private:
	friend class CTritonDocument;
	HRESULT LivePrintDocument (CTritonDocument** result);
	friend class CTritonScript;
	friend class CTritonFindSession;
	friend class CTritonDropTarget;
	friend class CTritonTextServices;
	friend class CTritonAccessibility;

	HINSTANCE m_hInstance;
	DWORD m_dwThread;
	HWND m_hwnd;
	HWND m_spellFocus;
	HWND m_findWindow;
	TStackRef<CTritonInlineSpelling> m_inlineSpelling;
	TStackRef<IOleClientSite> m_srClientSite;
	TritonSerializationPrefix m_serialization;
	TStackRef<IOleInPlaceSite> m_srInPlaceSite;
	TStackRef<IOleInPlaceFrame> m_srInPlaceFrame;
	TStackRef<IOleInPlaceUIWindow> m_srInPlaceDocument;
	bool m_fFrameActiveObject;
	bool m_fDocumentActiveObject;
	TStackRef<IOleAdviseHolder> m_srAdvise;
	TStackRef<ITypeInfo> m_srBrowserTypeInfo;
	CTritonDispatchEvents m_browserEvents;
	TStackRef<CTritonDocumentRequest> m_srPendingDocument;
	TStackRef<CTritonDocumentRequest> m_srUrlRequest;
	TStackRef<CTritonUrlLoad> m_srUrlLoad;
	TStackRef<CTritonDocumentRequest> m_srResourceRequest;
	TStackRef<CTritonResources> m_srViewportResources;
	bool m_fUpdatingViewport;
	TStackRef<CTritonDocument> m_srDocument;
	CTritonDocument* m_pBootstrapDocument;
	CTritonWindowRenderer m_renderer;
	UINT m_viewEventHold;
	bool m_viewEventPosted;
	virtual VOID ScrollChanged (CTritonTextContent* content, sysint element, POINT before, bool pixelChanged, TritonEventOrigin origin);
	virtual VOID LayoutChanged (CTritonTextContent* content);
	VOID PostViewEvents ();
	TritonPickerView m_picker;
	ULONG_PTR m_pickerLoad;
	DWORD m_pickerTypeTick;
	WCHAR m_pickerSearch[64];
	UINT m_pickerSearchLength;
	ULONG m_pickerSearchField;
	int m_choiceWheel;
	TStackRef<CTritonAccessibility> m_accessibility;
	UINT m_accessibilityEvents;
	bool m_accessibilityClosing;
	TArray<CTritonDocumentRequest*> m_aHistory;
	sysint m_iHistory;
	ULONG_PTR m_nDocumentLoad;
	ULONG_PTR m_canvasInputLoad;
	ULONG m_cookieEpoch;
	UINT m_modeChanges;
	LONG m_cbDocumentProgress;
	READYSTATE m_eDocumentState;
	BSTR m_bstrStatusText;
	SIZEL m_sizeExtent;
	bool m_fUIActive;
	bool m_fChangingActivation;
	enum { ImagesIdle, ImagesRegistering, ImagesCancelled } m_imageRegistration;
	bool m_fSelecting;
	bool m_fShowingContextMenu;
	bool m_fPendingSelectionDrag;
	bool m_fRegisterDropTarget;
	bool m_fDropCaret;
	bool m_fDropTrailing;
	TritonBoundary m_dropCaret;
	ULONG m_dropRevision;
	bool m_fEditCaretVisible;
	UINT m_editCaretInterval;
	DWORD m_editCaretTick;
	TStackRef<IDropTarget> m_srDropTarget;
	TStackRef<IDropTarget> m_srNativeDropTarget;
	TStackRef<IInternetProtocolHandlerEx> m_srImageProtocol;
	TStackRef<IInternetProtocolHandler> m_srImageHandler;
	CStackBSTR m_imageAuthority;
	WCHAR m_highSurrogate;
	LPARAM m_cancelledFormKey;
	TStackRef<IUnknown> m_textServices;
	LPARAM m_textServiceScan;
	CStackBSTR m_imeText;
	ULONG m_imeRevision;
	ULONG m_imeField;
	UINT m_imeStart;
	UINT m_imeEnd;
	UINT m_imeCursor;
	bool m_fImeComposing;
	TStackRef<IHTMLElement> m_resizeElement;
	RECT m_resizeStart;
	RECT m_resizePreview;
	POINT m_resizeOrigin;
	INT m_resizeWidth;
	INT m_resizeHeight;
	ULONG m_resizeRevision;
	UINT m_resizeEdges;
	LPARAM m_labelDownPoint;
	sysint m_linkDown;
	CTritonControl* m_frameParent;
	CTritonTextContent* m_pFrameOwner;
	TStackRef<CTritonDocumentRequest> m_srFrameRequest;
	CStackBSTR m_frameOrigin;
	UINT m_frameDepth;
	UINT m_frameCount;
	sysint m_frameElement;
	bool m_fFrameStaged;
	bool m_fFrameComplete;
	bool m_fFrameSandboxed;
	bool m_fFrameForms;
	bool m_fFrameScrolling;
	TritonFrameViewport m_frameViewport;
	TArray<TritonViewportClip> m_frameClips;
	FLOAT m_framePaintScrollX;
	FLOAT m_framePaintScrollY;
	ULONG m_nextAccessibleScope;
	ULONG m_accessibleScope;
	ULONG_PTR m_frameScene;
	CTritonControl* m_viewFocus;
	CTritonControl* m_viewCapture;
	CTritonControl* m_viewHover;
	ULONG_PTR m_viewFocusRevision;
	ULONG_PTR m_blurredViewLoad;
	ULONG m_blurredViewElement;
	ULONG_PTR m_viewCaptureLoad;
	POINT m_viewCapturePoint;
	UINT m_viewScrollDrag;
	ULONG m_scrollDragElement;
	ULONG m_scrollKeyElement;
	ULONG_PTR m_scrollKeyLoad;
	FLOAT m_viewScrollGrab;
	struct FrameWork
	{
		CTritonControl* owner;
		ULONG_PTR generation;
		UINT kind;
		UINT_PTR token;
		UINT interval;
		DWORD due;
	};
	TArray<FrameWork> m_frameWork;
	UINT_PTR m_nextFrameWork;

	bool SelectAtPoint (LPARAM point, bool fExtend);
	bool SelectWordAtPoint (LPARAM point);
	bool HitSelectionBoundary (INT x, INT y, TritonBoundary& boundary, UINT& offset, bool& trailing) const;
	bool IsComposing () const;
	VOID StartTextServices ();
	VOID QueueTextServicesUpdate ();
	VOID StopTextServices ();
	VOID CancelFormIme ();
	VOID UpdateTextServices ();
	bool OfferTextServiceKey (UINT message, WPARAM wp, LPARAM lp);
	bool HandleIme (UINT message, WPARAM wp, LPARAM lp);
	VOID ReadComposition (TritonSelectionGeometry& geometry);
	VOID ReadFormComposition (TritonSelectionGeometry& geometry, CStackBSTR& scratch);
	HRESULT EnsureAccessibility ();
	VOID NotifyAccessibility (UINT events);
	VOID CloseAccessibility ();
	VOID DeliverAccessibility ();
	bool PressObject (LPARAM point, bool extend);
	bool DragObjectResize (UINT message, LPARAM point);
	bool ObjectResizeCursor (LPARAM point);
	VOID CancelObjectResize ();
	VOID ReadObjectOutlines (TArray<RECT>& boxes);
	bool PointInSelection (LPARAM point);
	HRESULT ShowContextMenu (LPARAM position, bool resumedSpelling = false);
	VOID ResetInlineSpelling ();
	VOID UpdateInlineSpelling ();
	VOID PollInlineSpelling ();
	bool IsContextMenuCurrent (HWND window, CTritonDocument* document, ULONG_PTR load, ULONG revision, bool edit) const;
	VOID StartSelectionDrag ();
	HRESULT RegisterEditorDropTarget (IOleClientSite* site);
	VOID RevokeEditorDropTarget ();
	VOID CancelEditorDrop ();
	VOID ValidateEditorDrop ();
	VOID RetireDropView (CTritonControl* view);
	VOID ScrollEditorDrop ();
	HRESULT FilterTransferData (IDataObject* original, IDataObject** filtered);
	HRESULT StoreTransferImage (const CMemoryStream& png, BSTR* url, bool inlineFallback = true);
	bool CurrentImageSite (IOleClientSite* site, ULONG_PTR generation) const;
	HRESULT QueryImageScheme (IOleClientSite* site, ULONG_PTR generation,
		TStackRef<IInternetProtocolHandlerEx>& extended, CStackBSTR& scheme);
	HRESULT ExportTransferImage (PCWSTR url, BSTR* portable);
	VOID ReleaseTransferImages ();
	sysint DisclosureAtPoint (LPARAM point) const;
	sysint m_imagePress;
	ULONG m_imageElement;
	ULONG m_disclosurePress;
	ULONG m_disclosureSpace;
	ULONG m_elementPress;

	// Windows recognizes the gesture. We also require the same live hit.
	struct ElementClicks
	{
		ULONG first;
		ULONG_PTR load;
		ULONG generation;
		ULONG serial;
		bool second;

		ElementClicks () : first(0), load(0), generation(0), serial(0), second(false)
		{
		}

		VOID Reset ()
		{
			++serial;
			first = 0;
			second = false;
		}
	} m_clicks;

	ULONG m_simplePress;
	ULONG m_simplePressControl;
	ULONG m_simpleSpace;
	ULONG m_textPress;
	ULONG m_textPressLabel;
	UINT m_textAnchor;
	UINT m_textWordEnd;
	LPARAM m_selectionPoint;
	bool m_selectionTimer;
	bool CancelKeyDefault (UINT message, WPARAM key, LPARAM flags);
	bool HandleDisclosureKey (UINT message, WPARAM key, LPARAM flags);
	bool HandleSimpleFormKey (UINT message, WPARAM key, LPARAM flags);
	bool IsCurrentPress (CTritonDocument* document, HWND hwnd, ULONG_PTR load, ULONG generation) const;
	bool BeginElementPress (LPARAM point, WPARAM state, ULONG& pressed);
	VOID ReleaseElementPress (LPARAM point, WPARAM state);
	VOID DispatchElementRelease (CTritonDocument* document, ULONG pressed, const ElementClicks& clicks, LPARAM point, WPARAM state);
	bool PressSimpleForm (LPARAM point, WPARAM state, bool selectLabel);
	VOID ReleaseSimpleForm (LPARAM point, WPARAM state);
	VOID CloseFormPicker ();
	bool ReadFormPicker (TritonPickerView& view);
	HRESULT OpenFormPicker (sysint field);
	HRESULT DefaultFormPicker (sysint field, TritonEventOrigin origin, const LPARAM* point);
	bool HandleFormPickerKey (UINT message, WPARAM key);
	bool HandleFormPickerChar (WPARAM key);
	bool HandleFormPickerPointer (UINT message, LPARAM point);
	bool HandleFormPickerWheel (WPARAM keys, LPARAM point);
	bool HandleNumberPointer (LPARAM point, WPARAM state);
	VOID RevealFormChoice (TritonFormControl& field, sysint option, sysint visible, sysint& first);
	VOID CommitFormChoice (sysint field, sysint option, TritonEventOrigin origin, bool range, bool toggle, bool all);
	VOID CommitFormDate (sysint field, const SYSTEMTIME* date, TritonEventOrigin origin);
	sysint WindowlessFormAtPoint (LPARAM point, sysint& target, sysint& label) const;
	sysint FindDisclosureTabStop (sysint previous, bool backward);
	sysint LinkAtPoint (LPARAM point) const;
	bool UpdatePointer (UINT message, LPARAM point, WPARAM keys = 0);
	VOID CancelSelectionDrag ();
	VOID StopSelectionScroll ();
	VOID TrackSelectionScroll (LPARAM point);
	VOID ScrollCapturedSelection ();
	bool PromoteLabelSelection (LPARAM point);
	bool SelectionDragThreshold (LPARAM point) const;
	HRESULT NavigateForm (BSTR bstrAction, PCWSTR target, CMemoryStream* pPost, PCWSTR type);
	HRESULT GetFormUrls (BSTR* pbstrDocument, BSTR* pbstrBase);
	HRESULT CompleteDialogForm (CTritonForms& model, sysint element, BSTR result, TritonEventOrigin origin);
	HRESULT DispatchFormEvent (CTritonForms& model, sysint element, CTritonDomEvent& event, sysint submitter = -1);
	HRESULT ActivateFormSubmitter (CTritonForms& model, sysint element, TritonEventOrigin origin);
	VOID FormControlChanged (sysint field);
	VOID FormSelectionChanged (sysint field);
	bool FormTextKey (UINT message, WPARAM key);
	bool FormTextChar (WPARAM key, LPARAM flags);
	bool PressFormText (LPARAM point, WPARAM state, bool word, bool extend);
	VOID DragFormText (UINT message, LPARAM point, WPARAM state);
	DWORD FormTextCommandFlags (sysint field, DWORD command) const;
	HRESULT RunFormTextCommand (sysint field, DWORD command);
	VOID FocusFormControl (sysint field);
	VOID FocusFormControl (sysint field, TritonEventOrigin origin);
	sysint FindFormTabStop (sysint previous, bool fBackward);
	bool TabFormControl (sysint previous, bool fBackward);
	bool MoveFormRadio (sysint previous, bool fBackward);
	HRESULT CreateHostWindow (HWND hwndParent);
	HRESULT StageInlineFrames (CTritonDocumentRequest* request, CTritonDocument* document, BSTR url, ULONG_PTR load);
	VOID PollInlineFrames ();
	VOID CancelInlineFrames ();
	VOID DetachInlineFrames (CTritonDocument* document);
	VOID PublishInlineFrames (CTritonDocument* document, ULONG_PTR load);
	bool IsFrameContext () const;
	HWND PresentationWindow () const;
	bool HasViewFocus () const;
	bool FocusView ();
	bool ViewClientRect (RECT& rect) const;
	bool ToLocalPoint (POINT& point, bool screen) const;
	bool ViewPoint (POINT& screen) const;
	bool HitViewPoint (POINT& client) const;
	HRESULT ScreenViewRect (const D2D1_RECT_F& local, D2D1_RECT_F& screen, bool& clipped) const;
	bool ToScreenPoint (POINT& point) const;
	bool CaptureView ();
	bool HasViewCapture () const;
	VOID ReleaseViewCapture ();
	CTritonControl* FocusedView ();
	bool ContainsView (const CTritonControl* view) const;
	bool HasCurrentViewport () const;
	VOID SetViewFocus (CTritonControl* view);
	VOID BlurView ();
	VOID RestoreViewFocus ();
	VOID RetireViewInput ();
	VOID ValidateViewInput ();
	CTritonControl* ViewAtPoint (POINT point);
	bool RouteViewInput (HWND hwnd, UINT message, WPARAM keys, LPARAM point, LRESULT& result);
	static LRESULT HandleViewInput (CTritonControl* control, HWND hwnd, UINT message, WPARAM keys, LPARAM point);
	bool ScrollViewWheel (WPARAM keys, LPARAM point, bool horizontal);
	bool ScrollAncestor (sysint element, UINT axis, FLOAT step, bool page, TritonEventOrigin origin);
	bool ScrollElementKey (UINT key);
	bool HandleElementScrollbar (UINT message, LPARAM point);
	bool HandleViewScrollbar (UINT message, LPARAM point);
	sysint FindViewTabStop (sysint previous, bool backward);
	bool TraverseViewTab (bool backward, bool apply);
	VOID ReadViewPaint (CTritonTextContent* content, TritonViewportPaint& paint);
	VOID ReadDocumentViewport (FLOAT& width, FLOAT& height);
	HRESULT PrepareDocumentLayout (CTritonTextContent* content);
	VOID InvalidatePresentation ();
	virtual VOID BeginFrameReplay ();
	virtual HRESULT PrepareFrame (const CTritonTextContent& owner, sysint element, const TritonFrameViewport& viewport,
		const TArray<TritonViewportClip>& clips, const CTritonDisplayList** display, FLOAT& scrollX, FLOAT& scrollY, TritonViewportPaint& paint);
	HRESULT PostDocumentLoad (ULONG_PTR generation);
	HRESULT StartDocumentTimer (UINT kind, UINT interval);
	VOID StopDocumentTimer (UINT kind);
	HRESULT QueueFrameWork (UINT kind, ULONG_PTR generation, UINT interval);
	VOID DispatchFrameWork (UINT_PTR token);
	VOID DispatchFrameTimer ();
	HRESULT ArmFrameTimer ();
	VOID RemoveFrameWork (sysint index);
	VOID ClearFrameWork ();
	HRESULT QueueInlineFrame (TritonInlineFrame& item, BSTR base, bool fExternalResources);
	HRESULT ResolveNavigationTarget (PCWSTR target, CTritonControl** destination);
	HRESULT QueueTargetNavigation (BSTR url, PCWSTR target, LONG flags, CMemoryStream* post = NULL, PCWSTR type = NULL,
		DWORD kind = TritonCookieNavigate);
	HRESULT FollowLink (sysint element);
	HRESULT CheckInlineFrameUrl (PCWSTR url) const;
	CTritonControl* FrameRoot ();
	CTritonDocument* FocusedCommandDocument ();
	CTritonControl* FindInlineFrame (PCWSTR name, UINT matchDepth = 0);
	bool FireNavigationEvent (DISPID id, VARIANTARG* args, UINT count, ULONG_PTR load);

public:
	IMP_BASE_UNKNOWN

	BEGIN_UNK_MAP
		UNK_INTERFACE(IOleObject)
		UNK_INTERFACE(IOleInPlaceObject)
		UNK_INTERFACE(IOleInPlaceActiveObject)
		UNK_INTERFACE_PATH(IOleWindow, IOleInPlaceObject)
		UNK_INTERFACE(IWebBrowser2)
		UNK_INTERFACE_PATH(IWebBrowserApp, IWebBrowser2)
		UNK_INTERFACE_PATH(IWebBrowser, IWebBrowser2)
		UNK_INTERFACE_PATH(IDispatch, IWebBrowser2)
		UNK_INTERFACE(IConnectionPointContainer)
		UNK_INTERFACE(ITritonCanvasCapabilities)
		UNK_INTERFACE(ITritonDocumentLoader)
		UNK_INTERFACE(ITritonDocumentLifecycle)
		UNK_INTERFACE(IOleCommandTarget)
		UNK_INTERFACE(ITritonPrint)
		UNK_INTERFACE(ITritonLivePrint)
		UNK_INTERFACE(IDropTarget)
		*ppvObj = NULL;
	END_UNK_MAP

	CTritonControl (HINSTANCE hInstance);
	virtual ~CTritonControl ();
	static HRESULT WINAPI QueryCreateIID (REFIID riid, PVOID* ppvObject);
	IFACEMETHOD(GetCanvasCapabilities)(TRITON_CANVAS_CAPABILITIES* pCapabilities);
	IFACEMETHOD(LoadHtml)(PCWSTR pcwzHtml, UINT cchHtml, PCWSTR pcwzBaseUrl);
	IFACEMETHOD(LoadContent)(IUnknown* pContent);
	IFACEMETHOD_(VOID, OnContentQueued)(IMoniker* content);
	IFACEMETHOD(BeginModeChange)();
	IFACEMETHOD_(VOID, EndModeChange)();
	IFACEMETHOD(QueryStatus)(const GUID* pGroup, ULONG cCommands, OLECMD* pCommands, OLECMDTEXT* pText);
	IFACEMETHOD(Exec)(const GUID* pGroup, DWORD dwCommand, DWORD dwOptions, VARIANT* pvInput, VARIANT* pvOutput);
	IFACEMETHOD(PrintLive)(const TritonPrintOptions* options, ITritonPrintJob** job);
	IFACEMETHOD(PreviewLive)(const TritonPrintPreviewOptions* options, ITritonPrintPreview** preview);
	IFACEMETHOD(PrintDirect)(const TritonPrintOptions* options, ITritonPrintJob** job);
	IFACEMETHOD(ShowPrintPreview)(const TritonPrintPreviewOptions* options, ITritonPrintPreview** preview);

	// IOleObject
	IFACEMETHOD(SetClientSite)(IOleClientSite* pClientSite);
	IFACEMETHOD(GetClientSite)(IOleClientSite** ppClientSite);
	IFACEMETHOD(SetHostNames)(LPCOLESTR pcwzContainerApp, LPCOLESTR pcwzContainerObject);
	IFACEMETHOD(Close)(DWORD dwSaveOption);
	IFACEMETHOD(SetMoniker)(DWORD dwWhichMoniker, IMoniker* pMoniker);
	IFACEMETHOD(GetMoniker)(DWORD dwAssign, DWORD dwWhichMoniker, IMoniker** ppMoniker);
	IFACEMETHOD(InitFromData)(IDataObject* pDataObject, BOOL fCreation, DWORD dwReserved);
	IFACEMETHOD(GetClipboardData)(DWORD dwReserved, IDataObject** ppDataObject);
	IFACEMETHOD(DragEnter)(IDataObject* data, DWORD keys, POINTL point, DWORD* effect);
	IFACEMETHOD(DragOver)(DWORD keys, POINTL point, DWORD* effect);
	IFACEMETHOD(DragLeave)();
	IFACEMETHOD(Drop)(IDataObject* data, DWORD keys, POINTL point, DWORD* effect);
	IFACEMETHOD(DoVerb)(LONG iVerb, LPMSG pmsg, IOleClientSite* pActiveSite, LONG lIndex, HWND hwndParent, LPCRECT prcPosition);
	IFACEMETHOD(EnumVerbs)(IEnumOLEVERB** ppEnumVerb);
	IFACEMETHOD(Update)();
	IFACEMETHOD(IsUpToDate)();
	IFACEMETHOD(GetUserClassID)(CLSID* pClsid);
	IFACEMETHOD(GetUserType)(DWORD dwForm, LPOLESTR* ppwzType);
	IFACEMETHOD(SetExtent)(DWORD dwAspect, SIZEL* pSize);
	IFACEMETHOD(GetExtent)(DWORD dwAspect, SIZEL* pSize);
	IFACEMETHOD(Advise)(IAdviseSink* pSink, DWORD* pdwConnection);
	IFACEMETHOD(Unadvise)(DWORD dwConnection);
	IFACEMETHOD(EnumAdvise)(IEnumSTATDATA** ppEnumAdvise);
	IFACEMETHOD(GetMiscStatus)(DWORD dwAspect, DWORD* pdwStatus);
	IFACEMETHOD(SetColorScheme)(LOGPALETTE* pPalette);

	// IOleWindow and IOleInPlaceObject
	IFACEMETHOD(GetWindow)(HWND* phwnd);
	IFACEMETHOD(ContextSensitiveHelp)(BOOL fEnterMode);
	IFACEMETHOD(InPlaceDeactivate)();
	IFACEMETHOD(UIDeactivate)();
	IFACEMETHOD(SetObjectRects)(LPCRECT prcPosition, LPCRECT prcClip);
	IFACEMETHOD(ReactivateAndUndo)();

	// IOleInPlaceActiveObject
	IFACEMETHOD(TranslateAccelerator)(LPMSG message);
	IFACEMETHOD(OnFrameWindowActivate)(BOOL active);
	IFACEMETHOD(OnDocWindowActivate)(BOOL active);
	IFACEMETHOD(ResizeBorder)(LPCRECT border, IOleInPlaceUIWindow* window, BOOL frame);
	IFACEMETHOD(EnableModeless)(BOOL enable);

	// IConnectionPointContainer
	IFACEMETHOD(EnumConnectionPoints)(IEnumConnectionPoints** ppEnum);
	IFACEMETHOD(FindConnectionPoint)(REFIID riid, IConnectionPoint** ppPoint);

	// IDispatch
	IFACEMETHOD(GetTypeInfoCount)(UINT* pcTypeInfo);
	IFACEMETHOD(GetTypeInfo)(UINT iTypeInfo, LCID lcid, ITypeInfo** ppTypeInfo);
	IFACEMETHOD(GetIDsOfNames)(REFIID riid, LPOLESTR* ppwzNames, UINT cNames, LCID lcid, DISPID* pDispIDs);
	IFACEMETHOD(Invoke)(DISPID dispid, REFIID riid, LCID lcid, WORD wFlags, DISPPARAMS* pParams,
		VARIANT* pvResult, EXCEPINFO* pException, UINT* piArgError);

	// IWebBrowser
	IFACEMETHOD(GoBack)();
	IFACEMETHOD(GoForward)();
	IFACEMETHOD(GoHome)();
	IFACEMETHOD(GoSearch)();
	IFACEMETHOD(Navigate)(BSTR bstrURL, VARIANT* pvFlags, VARIANT* pvTarget, VARIANT* pvPost, VARIANT* pvHeaders);
	IFACEMETHOD(Refresh)();
	IFACEMETHOD(Refresh2)(VARIANT* pvLevel);
	IFACEMETHOD(Stop)();
	IFACEMETHOD(get_Application)(IDispatch** ppDispatch);
	IFACEMETHOD(get_Parent)(IDispatch** ppDispatch);
	IFACEMETHOD(get_Container)(IDispatch** ppDispatch);
	IFACEMETHOD(get_Document)(IDispatch** ppDispatch);
	IFACEMETHOD(get_TopLevelContainer)(VARIANT_BOOL* pfTopLevel);
	IFACEMETHOD(get_Type)(BSTR* pbstrType);
	IFACEMETHOD(get_Left)(long* pnLeft);
	IFACEMETHOD(put_Left)(long nLeft);
	IFACEMETHOD(get_Top)(long* pnTop);
	IFACEMETHOD(put_Top)(long nTop);
	IFACEMETHOD(get_Width)(long* pnWidth);
	IFACEMETHOD(put_Width)(long nWidth);
	IFACEMETHOD(get_Height)(long* pnHeight);
	IFACEMETHOD(put_Height)(long nHeight);
	IFACEMETHOD(get_LocationName)(BSTR* pbstrName);
	IFACEMETHOD(get_LocationURL)(BSTR* pbstrURL);
	IFACEMETHOD(get_Busy)(VARIANT_BOOL* pfBusy);

	// IWebBrowserApp
	IFACEMETHOD(Quit)();
	IFACEMETHOD(ClientToWindow)(int* pcx, int* pcy);
	IFACEMETHOD(PutProperty)(BSTR bstrProperty, VARIANT value);
	IFACEMETHOD(GetProperty)(BSTR bstrProperty, VARIANT* pvValue);
	IFACEMETHOD(get_Name)(BSTR* pbstrName);
	IFACEMETHOD(get_HWND)(SHANDLE_PTR* phwnd);
	IFACEMETHOD(get_FullName)(BSTR* pbstrFile);
	IFACEMETHOD(get_Path)(BSTR* pbstrPath);
	IFACEMETHOD(get_Visible)(VARIANT_BOOL* pfVisible);
	IFACEMETHOD(put_Visible)(VARIANT_BOOL fVisible);
	IFACEMETHOD(get_StatusBar)(VARIANT_BOOL* pfStatusBar);
	IFACEMETHOD(put_StatusBar)(VARIANT_BOOL fStatusBar);
	IFACEMETHOD(get_StatusText)(BSTR* pbstrText);
	IFACEMETHOD(put_StatusText)(BSTR bstrText);
	IFACEMETHOD(get_ToolBar)(int* pnToolBar);
	IFACEMETHOD(put_ToolBar)(int nToolBar);
	IFACEMETHOD(get_MenuBar)(VARIANT_BOOL* pfMenuBar);
	IFACEMETHOD(put_MenuBar)(VARIANT_BOOL fMenuBar);
	IFACEMETHOD(get_FullScreen)(VARIANT_BOOL* pfFullScreen);
	IFACEMETHOD(put_FullScreen)(VARIANT_BOOL fFullScreen);

	// IWebBrowser2
	IFACEMETHOD(Navigate2)(VARIANT* pvURL, VARIANT* pvFlags, VARIANT* pvTarget, VARIANT* pvPost, VARIANT* pvHeaders);
	IFACEMETHOD(QueryStatusWB)(OLECMDID command, OLECMDF* pFlags);
	IFACEMETHOD(ExecWB)(OLECMDID command, OLECMDEXECOPT options, VARIANT* pvIn, VARIANT* pvOut);
	IFACEMETHOD(ShowBrowserBar)(VARIANT* pvClsid, VARIANT* pvShow, VARIANT* pvSize);
	IFACEMETHOD(get_ReadyState)(READYSTATE* pReadyState);
	IFACEMETHOD(get_Offline)(VARIANT_BOOL* pfOffline);
	IFACEMETHOD(put_Offline)(VARIANT_BOOL fOffline);
	IFACEMETHOD(get_Silent)(VARIANT_BOOL* pfSilent);
	IFACEMETHOD(put_Silent)(VARIANT_BOOL fSilent);
	IFACEMETHOD(get_RegisterAsBrowser)(VARIANT_BOOL* pfRegister);
	IFACEMETHOD(put_RegisterAsBrowser)(VARIANT_BOOL fRegister);
	IFACEMETHOD(get_RegisterAsDropTarget)(VARIANT_BOOL* pfRegister);
	IFACEMETHOD(put_RegisterAsDropTarget)(VARIANT_BOOL fRegister);
	IFACEMETHOD(get_TheaterMode)(VARIANT_BOOL* pfTheater);
	IFACEMETHOD(put_TheaterMode)(VARIANT_BOOL fTheater);
	IFACEMETHOD(get_AddressBar)(VARIANT_BOOL* pfAddressBar);
	IFACEMETHOD(put_AddressBar)(VARIANT_BOOL fAddressBar);
	IFACEMETHOD(get_Resizable)(VARIANT_BOOL* pfResizable);
	IFACEMETHOD(put_Resizable)(VARIANT_BOOL fResizable);

private:
	enum { WM_TRITON_LOAD_DOCUMENT = WM_APP + 1, WM_TRITON_TEXT_SERVICES = WM_APP + 2, WM_TRITON_ACCESSIBILITY = WM_APP + 3,
		WM_TRITON_DISCLOSURE = WM_APP + 8, WM_TRITON_FRAME_WORK = WM_APP + 9,
		WM_TRITON_CONNECTIVITY = WM_APP + 10, WM_TRITON_VIEW_EVENTS = WM_APP + 11,
		TRITON_FRAME_TIMER = 11, TRITON_SCRIPT_TIMER = 12,
		TRITON_URL_TIMER = 1, TRITON_IFRAME_TIMER = 2, TRITON_VIEWPORT_TIMER = 3, TRITON_CARET_TIMER = 4,
		TRITON_SPELL_TIMER = 6, TRITON_SELECTION_TIMER = 7, TRITON_DISCLOSURE_WORK = 8, TRITON_ACCESSIBILITY_WORK = 9, TRITON_DROP_TIMER = 10 };
	TritonSpellWindow m_spellWindow;

	bool IsCurrentInput (CTritonDocument* owner, ULONG_PTR load, ULONG revocation) const;
	VOID AdmitScript (IUnknown* content, BSTR url, ULONG_PTR load);
	HRESULT QueueDocument (CTritonDocumentRequest* pRequest);
	HRESULT QueueNavigation (BSTR bstrUrl, LONG dwFlags, CMemoryStream* pPost, PCWSTR pcwzPostType, PCWSTR target, DWORD kind);
	VOID CookieSite (ITritonCookieSite** site);
	HRESULT CheckCookieHop (CTritonDocumentRequest* request, BSTR url, ULONG_PTR load, bool completion);
	VOID AdmitCookies (CTritonDocumentRequest* request, BSTR url, ULONG_PTR load);
	HRESULT QueueContent (IUnknown* pContent, IBindCtx* pBindContext, CTritonDocument* pTarget);
	VOID ProcessDocument (ULONG_PTR nLoad);
	HRESULT StartUrlLoad (CTritonDocumentRequest* pRequest, BSTR bstrUrl, ULONG_PTR nLoad, bool fHttp);
	VOID PollUrlLoad ();
	VOID CancelPendingLoads ();
	VOID CancelDocumentLoad ();
	VOID RetryImage (sysint image);
	VOID RefreshViewport ();
	VOID FinishViewport ();
	VOID ResetEditCaret ();
	VOID StopEditCaret ();
	VOID BlinkEditCaret ();
	HRESULT CommitDocument (CTritonDocumentRequest* pRequest, BSTR bstrUrl, BSTR bstrSource, ULONG_PTR nLoad);
	VOID ScrollToFragment (BSTR url, ULONG_PTR load);
	VOID FailDocument (BSTR bstrUrl, HRESULT hr, ULONG_PTR nLoad);
	HRESULT QueueHistory (sysint iHistory, bool fRefresh);
	HRESULT UpdateHistory (CTritonDocumentRequest* pRequest, BSTR bstrUrl, BSTR bstrSource);
	VOID TrimHistory (sysint cKeep);
	HRESULT BeforeDocumentLoad (BSTR bstrUrl, CTritonDocumentRequest* pRequest, ULONG_PTR nLoad);
	HRESULT NotifyContentBootstrap (BSTR bstrUrl, const CTritonDocumentRequest* pRequest, ULONG_PTR nLoad);
	VOID NotifyDocumentLoad (DISPID dispid, BSTR bstrUrl, ULONG_PTR nLoad);
	bool NotifyDocumentError (BSTR bstrUrl, LONG nStatus, ULONG_PTR nLoad);
	bool IsBrowserVisible () const;
	VOID NotifyBrowserVisibility (bool fWasVisible);
	HRESULT GetBrowserRect (RECT* prcWindow);
	HRESULT Activate (bool fUIActivate, IOleClientSite* pActiveSite, HWND hwndParent, LPCRECT prcPosition);
	HRESULT CreateInPlaceWindow (IOleInPlaceSite* pSite, HWND hwndParent, LPCRECT prcPosition);
	HRESULT DeactivateInPlace ();
	HRESULT DeactivateUI ();
	HRESULT EnsureAdviseHolder ();
	static LRESULT CALLBACK WindowProc (HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam);
};
