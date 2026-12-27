#pragma once

#include <dispex.h>
#include "Library\Core\BaseUnknown.h"
#include "Library\Core\Array.h"
#include "Library\Util\StackBSTR.h"
#include "TritonHtmlInterfaces.h"

struct GumboInternalNode;
struct GumboInternalOutput;
struct TritonComputedStyle;
class CTritonTextContent;
class CTritonDocument;
class CMemoryStream;
class CTritonDomBinding;
class CTritonBoundaryIndex;
class CTritonDomArena;

struct TritonNodeIdentity
{
	ULONG generation;
	ULONG serial;
	LONG kind;
};

// The private parser allocator and the DOM allocator share this aligned prefix.
// Serial zero means that the node has never been exposed.
struct TritonDomHeader
{
	SIZE_T bytes;
	ULONG serial;
};

// Private owner-STA accounting. The guard is installed only while performing
// a native operation on behalf of an admitted runtime.
struct TritonNodeMetrics
{
	UINT created;
	UINT active;
	UINT high;
	UINT reclaimed;
	UINT pinned;
	UINT listeners;
	UINT collections;
	ULONGLONG gcTotal;
	UINT gcMax;
	UINT operations;
	ULONGLONG workTotal;
	UINT workMax;
	SIZE_T peakBytes;
	ULONGLONG allocated;
	UINT adapterBytes;
	UINT recordBytes;
	UINT recordsHeld;
	UINT peakCharged;
	UINT allowance;
	size_t jsStart;
	size_t jsAfterCollection;
	UINT projections;
	UINT rollbacks;
	UINT relinks;
	UINT peakLive;
	ULONGLONG projectionTime;
	ULONGLONG projectionVolume;
	SIZE_T projectionHeld;
	SIZE_T projectionPeak;
	UINT layoutBuilds;
	UINT geometryReads;
	SIZE_T parserPeak;
	ULONGLONG parserVolume;
	UINT localSizes;
	UINT retainedLayouts;
};

struct TritonNodeGuard
{
	void* context;
	bool (*permit)(void*, SIZE_T);
};

class CTritonDomOwner : public CBaseUnknown
{
	CTritonDomOwner& operator= (const CTritonDomOwner&);

public:
	CTritonDocument* document;
	const DWORD thread;
	const ULONG generation;
	ULONG lastSerial;
	SIZE_T detachedBytes;
	CTritonDomArena* groups;
	TritonNodeGuard* guard;
	TritonNodeMetrics metrics;
	SIZE_T liveBytes;
	SIZE_T authoredBytes;
	SIZE_T ScriptBytes () const
	{
		return detachedBytes + liveBytes + authoredBytes;
	}

	explicit CTritonDomOwner (CTritonDocument* owner);
	const GumboInternalNode* Resolve (const TritonNodeIdentity& key) const;

	virtual HRESULT VirtualQueryInterface (REFIID, PVOID* ppvObj)
	{
		*ppvObj = NULL;
		return E_NOINTERFACE;
	}
};

// Value snapshot. Serializing a node must never call a host or a handler.
struct TritonSerializationPrefix
{
	CHAR bytes[36];
	UINT length;

	TritonSerializationPrefix () : length(0)
	{
		ZeroMemory(bytes, sizeof(bytes));
	}
};

class CTritonDomArena : public CBaseUnknown
{
	friend class CTritonDomOwner;
	friend class CTritonDomMoves;
	friend class CTritonDomBinding;
private:
	struct Block;
	TArray<Block*> m_buckets;
	UINT m_blocks;
	UINT m_edits;
	CTritonDomArena* m_next;
	GumboInternalNode* m_root;
	GumboInternalOutput* m_tree;
	HANDLE m_heap;
	SIZE_T m_used;
	SIZE_T m_baseline;
	UINT m_nextText;
	bool m_basic;

	Block** FindBlock (const void* value);
	bool Reindex (sysint count);
	VOID Mark (const void* value);
	VOID Trace (const GumboInternalNode* node);
	VOID Sweep ();
	bool CanAllocate (SIZE_T bytes) const;
	VOID Debit (SIZE_T bytes);
	VOID Credit (SIZE_T bytes);

public:
	TStackRef<CTritonDomOwner> owner;
	CTritonDomBinding* bindings;
	bool checkedPins;
	TritonSerializationPrefix serialization;

	CTritonDomArena (HANDLE heap, SIZE_T used, CTritonDomOwner* document);
	~CTritonDomArena ();
	HRESULT NewGroup (CTritonDomArena** group);
	VOID SetRoot (GumboInternalNode* root, GumboInternalOutput* tree = NULL);
	bool Detached () const;
	const GumboInternalNode* NativeFragmentRoot () const;
	bool Basic () const
	{
		return m_basic;
	}
	bool Permitted () const
	{
		return !owner || !owner->guard || owner->guard->permit(owner->guard->context, 0);
	}
	HRESULT Identify (const GumboInternalNode* node, TritonNodeIdentity& key);
	VOID BeginEdit ();
	VOID EndEdit ();
	PVOID Allocate (SIZE_T size);
	VOID Free (PVOID value);
	VOID FreeNodeText (GumboInternalNode* node, PCSTR text);
	HRESULT CopyUtf8 (BSTR value, PCSTR* utf8);
	UINT NextTextPosition ();
	SIZE_T BytesUsed () const
	{
		return m_used;
	}
	bool FitsProjection (SIZE_T bytes) const;

	virtual HRESULT VirtualQueryInterface (REFIID, PVOID* ppvObj)
	{
		*ppvObj = NULL;
		return E_NOINTERFACE;
	}
};

// An edit pins the arena through rollback. Only the outermost scope sweeps.
class CTritonDomEditScope
{
	TStackRef<CTritonDomArena> m_arena;

public:
	explicit CTritonDomEditScope (CTritonDomArena* arena) : m_arena(arena)
	{
		m_arena->BeginEdit();
	}

	~CTritonDomEditScope ()
	{
		m_arena->EndEdit();
	}
};

struct __declspec(uuid("1AA152AE-6943-45E3-A757-683100DA0EF5")) ITritonDomBinding : IUnknown
{
	virtual CTritonDomBinding* STDMETHODCALLTYPE GetBinding () = 0;
};

class CTritonDomBinding : public IHTMLDOMNode, public IHTMLDOMNode2, public ITritonDomBinding
{
friend class CTritonDomChildren;
friend class CTritonTextContent;
friend class CTritonDomMoves;
protected:
	TStackRef<CTritonDomArena> m_arena;
	GumboInternalNode* m_node;
	TStackRef<CTritonTextContent> m_detached;
	CTritonDomBinding* m_next;
	TritonNodeIdentity m_identity;

	VOID Unbind ();
	HRESULT GetSibling (bool next, IHTMLDOMNode** result);
	HRESULT ChangeChildren (IHTMLDOMNode* insert, IHTMLDOMNode* remove, IHTMLDOMNode* before);
	static DISPID DomDispId (PCWSTR name);
	HRESULT InvokeDom (DISPID id, WORD flags, DISPPARAMS* args, VARIANT* result);

public:
	CTritonDomBinding (CTritonDomArena* arena, GumboInternalNode* node);
	~CTritonDomBinding ();
	VOID Bind (CTritonDomArena* arena, GumboInternalNode* node);
	GumboInternalNode* Node () const
	{
		return m_node;
	}
	const TritonNodeIdentity& Identity () const
	{
		return m_identity;
	}
	CTritonDomArena* Arena () const
	{
		return m_arena;
	}
	CTritonTextContent* Projection () const
	{
		return m_detached;
	}
	bool ExternallyHeld () const;
	HRESULT EnsureControls (CTritonTextContent* source = NULL, const GumboInternalNode* original = NULL);
	bool scriptPin;
	bool lightweight;
	static CTritonDomBinding* Find (CTritonDomArena* arena, const GumboInternalNode* node, bool light = false);
	IFACEMETHOD_(CTritonDomBinding*, GetBinding)();
	IFACEMETHOD(get_nodeType)(LONG* type);
	IFACEMETHOD(get_parentNode)(IHTMLDOMNode** result);
	IFACEMETHOD(hasChildNodes)(VARIANT_BOOL* children);
	IFACEMETHOD(get_childNodes)(IDispatch** children);
	IFACEMETHOD(get_attributes)(IDispatch** attributes);
	IFACEMETHOD(insertBefore)(IHTMLDOMNode* child, VARIANT before, IHTMLDOMNode** result);
	IFACEMETHOD(removeChild)(IHTMLDOMNode* child, IHTMLDOMNode** result);
	IFACEMETHOD(replaceChild)(IHTMLDOMNode* child, IHTMLDOMNode* oldChild, IHTMLDOMNode** result);
	IFACEMETHOD(cloneNode)(VARIANT_BOOL deep, IHTMLDOMNode** result);
	IFACEMETHOD(removeNode)(VARIANT_BOOL deep, IHTMLDOMNode** result);
	IFACEMETHOD(swapNode)(IHTMLDOMNode*, IHTMLDOMNode** result);
	IFACEMETHOD(replaceNode)(IHTMLDOMNode* child, IHTMLDOMNode** result);
	IFACEMETHOD(appendChild)(IHTMLDOMNode* child, IHTMLDOMNode** result);
	IFACEMETHOD(get_nodeName)(BSTR* name);
	IFACEMETHOD(put_nodeValue)(VARIANT value);
	IFACEMETHOD(get_nodeValue)(VARIANT* value);
	IFACEMETHOD(get_firstChild)(IHTMLDOMNode** result);
	IFACEMETHOD(get_lastChild)(IHTMLDOMNode** result);
	IFACEMETHOD(get_previousSibling)(IHTMLDOMNode** result);
	IFACEMETHOD(get_nextSibling)(IHTMLDOMNode** result);
	IFACEMETHOD(get_ownerDocument)(IDispatch** document);
};

HRESULT TritonStyleInput (BSTR value, CMemoryStream& buffer);
// A fragment document controls this node view. The children belong to the
// originating DOM owner, independently of the markup service's document shell.
class CTritonFragmentNode : public CTritonDomBinding
{
private:
	IUnknown* m_document;

public:
	CTritonFragmentNode (IUnknown* document, CTritonDomArena* arena, GumboInternalNode* root) :
		CTritonDomBinding(arena, root), m_document(document)
	{
	}

	IFACEMETHODIMP QueryInterface (REFIID iid, void** result)
	{
		return m_document->QueryInterface(iid, result);
	}

	IFACEMETHODIMP_(ULONG) AddRef ()
	{
		return m_document->AddRef();
	}

	IFACEMETHODIMP_(ULONG) Release ()
	{
		return m_document->Release();
	}

	IFACEMETHOD(GetTypeInfoCount)(UINT* count);
	IFACEMETHOD(GetTypeInfo)(UINT index, LCID locale, ITypeInfo** result);
	IFACEMETHOD(GetIDsOfNames)(REFIID iid, LPOLESTR* names, UINT count, LCID locale, DISPID* ids);
	IFACEMETHOD(Invoke)(DISPID id, REFIID iid, LCID locale, WORD flags, DISPPARAMS* args, VARIANT* result,
		EXCEPINFO* exception, UINT* error);
};

UINT TritonBasicAdapterBytes ();
HRESULT CreateTritonBasicNode (CTritonDomArena* arena, GumboInternalNode* source, BSTR value, LONG kind,
	bool deep, IHTMLDOMNode** result);
HRESULT ReadTritonNodeName (const GumboInternalNode* node, BSTR* result, UINT limit = UINT_MAX);
struct TritonLiveBatch
{
	struct Saved;
	Saved* saved;
	CTritonDomArena* arena;
	// The script wrapper pins the empty fragment until the turn is flushed.
	CTritonDomBinding* fragment;

	HRESULT Touch (GumboInternalNode* parent, UINT capacity);
	HRESULT TouchAttributes (CTritonDomArena* storage, GumboInternalNode* node);
	HRESULT TryAttributeUpdate ();
	HRESULT Attribute (CTritonDomBinding* target, BSTR name, BSTR value, bool style);
	HRESULT Markup (CTritonDomBinding* target, bool outer, BSTR text);
	HRESULT Flush (bool publish);
};

HRESULT ParseTritonInert (CTritonDomArena* arena, const GumboInternalNode* context, BSTR text, IHTMLDOMNode** result);
HRESULT ReadTritonMarkup (CTritonDomBinding* target, bool outer, BSTR* result, UINT limit);

enum TritonNodeEdit { ScriptNodeEdit, NativeNodeEdit, NativeOptionEdit, NativeGroupEdit, NativeMarkupEdit };

HRESULT EditTritonNode (TritonLiveBatch& batch, CTritonDomBinding* target, CTritonDomBinding* add,
	CTritonDomBinding* remove, CTritonDomBinding* before, bool replaceText, BSTR value, TritonNodeEdit edit = ScriptNodeEdit);

class CTritonDomMoves
{
	struct Group;
	struct Move;
	TArray<Group*> m_groups;
	TArray<Move*> m_moves;
	TStackRef<CTritonDomOwner> m_owner;
	SIZE_T m_charge;
	CTritonTextContent* m_before;
	CTritonTextContent* m_after;
	const TArray<sysint>* m_mapping;
	ULONG m_first;
	ULONG m_last;
	ULONG m_suffix;

	GumboInternalNode* Successor (const GumboInternalNode* node) const;
	HRESULT Reserve (CTritonDomArena* arena, SIZE_T bytes);

	HRESULT Pair (Group* group, CTritonDomArena* first, CTritonDomArena* second,
		const GumboInternalNode* source, GumboInternalNode* copy);
	HRESULT Stage (CTritonDomArena* first, CTritonDomArena* second, const GumboInternalNode* skip, bool shell = false);

public:
	CTritonDomMoves () : m_charge(0), m_before(NULL)
	{
	}
	~CTritonDomMoves ();
	bool Includes (const GumboInternalNode* parent, const GumboInternalNode* child) const;
	HRESULT Replace (CTritonTextContent& before, CTritonTextContent& after, const TArray<sysint>& mapping,
		ULONG first = ULONG_MAX, ULONG last = ULONG_MAX, ULONG suffix = 0, IHTMLElement* adopted = NULL, sysint adoptedIndex = -1);
	HRESULT Join (CTritonDomArena* destination, CTritonDomArena* origin, GumboInternalNode* child, GumboInternalNode** copy);
	HRESULT Split (CTritonDomArena* first, CTritonDomArena* second = NULL, const GumboInternalNode* skip = NULL);
	HRESULT Prepare (CTritonTextContent* content);
	VOID Commit (CTritonTextContent* content, CTritonDomArena* destination = NULL);
};

HRESULT CreateTritonBody (const GumboInternalNode* document, CTritonTextContent* pContent, IHTMLElement** ppBody,
	CTritonBoundaryIndex* boundaries);
HRESULT SerializeTritonLiveElement (const GumboInternalNode* node, const CTritonDocument& document, CMemoryStream& markup);
HRESULT SerializeTritonFragment (const GumboInternalNode* root, CMemoryStream& markup, const TritonSerializationPrefix& prefix,
	CTritonDocument* transfer = NULL, const CTritonDocument* live = NULL);
HRESULT AppendTritonTextMarkup (CMemoryStream& markup, BSTR text, bool fBreaks);
struct TritonBoundary;
HRESULT GetTritonRangeMarkup (const CTritonTextContent& content, const TritonBoundary& start, const TritonBoundary& end,
	BSTR* html, bool portable = false);
HRESULT GetTritonEditTag (const TritonSerializationPrefix& prefix, const GumboInternalNode* node, BSTR attribute, BSTR value, bool omitId, BSTR* markup);
HRESULT GetTritonMarkupElement (CTritonTextContent* content, IHTMLElement* element, sysint& index, bool* scoped = NULL,
	BSTR* opening = NULL);
HRESULT GetDetachedTritonWrapper (CTritonDomArena* arena, IHTMLElement* element, GumboInternalNode** wrapper, CTritonDomMoves& moves);
UINT TritonDomDepth (const GumboInternalNode* node);
VOID AdoptTritonMarkupElement (CTritonTextContent* content, sysint index, IHTMLElement* element);
HRESULT SetTritonMarkupAttributes (CTritonTextContent* content, IHTMLElement* element, PCWSTR attributes);
bool IsTritonRawTextTag (INT tag);
bool IsTritonVoidNode (const GumboInternalNode* node);
bool TritonTagStripsInitialLf (INT tag);
HRESULT CreateTritonElement (CTritonTextContent* pContent, sysint iElement, IHTMLElement** ppElement);
HRESULT CreateTritonDomElement (CTritonDomArena* arena, BSTR name, IHTMLElement** element);
HRESULT CreateTritonDomText (CTritonDomArena* arena, BSTR value, IHTMLDOMNode** text);
HRESULT ImportTritonDomNode (CTritonDomArena* arena, const GumboInternalNode* source, GumboInternalNode** node);
HRESULT CloneTritonDomTree (const GumboInternalOutput* source, CTritonDomArena** arena, GumboInternalOutput** tree);
HRESULT CloneTritonDomShell (CTritonDomArena* arena, const GumboInternalNode* source, GumboInternalNode** node);
HRESULT CreateTritonEditText (CTritonDomArena* arena, BSTR value, GumboInternalNode** node);
HRESULT ParseTritonDomChildren (CTritonDomArena* arena, BSTR text, bool html, const GumboInternalNode* context,
	TArray<GumboInternalNode*>& children, bool native = false);
HRESULT CreateTritonFormCollection (CTritonTextContent* pContent, sysint form, sysint select, IHTMLElementCollection** ppCollection);
HRESULT CreateTritonDocumentCollection (CTritonTextContent* content, PCWSTR tag, BSTR name, IHTMLElementCollection** result);
HRESULT CreateTritonCurrentStyle (const TritonComputedStyle& style, IHTMLCurrentStyle** ppStyle);
HRESULT ReadTritonComputedStyle (const TritonComputedStyle& style, PCWSTR name, BSTR* text);
UINT TritonComputedProperties (int index, PCWSTR* name);

class CTritonHtmlWindow : public CBaseUnknown, public CTritonHtmlWindowBase, public CTritonHtmlWindow4Base, public IDispatchEx
{
private:
	struct HostProperty
	{
		BSTR bstrName;
		DISPID dispid;
		IDispatch* pObject;
	};

	DWORD m_dwThread;
	CTritonDocument* m_pDocument;
	TArray<HostProperty> m_aProperties;
	CStackBSTR m_name;
	DISPID m_nNextProperty;

	sysint FindProperty (DISPID dispid);
	HRESULT ScrollViewport (LONG x, LONG y, bool relative);

public:
	CTritonHtmlWindow (CTritonDocument* pDocument);
	~CTritonHtmlWindow ();
	VOID DetachDocument (CTritonDocument* pDocument);
	VOID SetDocument (CTritonDocument* pDocument);

	IMP_BASE_UNKNOWN

	BEGIN_UNK_MAP
		UNK_INTERFACE_PATH(IHTMLWindow2, CTritonHtmlWindowBase)
		UNK_INTERFACE_PATH(IHTMLFramesCollection2, CTritonHtmlWindowBase)
		UNK_INTERFACE_PATH(IHTMLWindow4, CTritonHtmlWindow4Base)
		UNK_INTERFACE_PATH(IDispatch, CTritonHtmlWindowBase)
		UNK_INTERFACE(IDispatchEx)
		*ppvObj = NULL;
	END_UNK_MAP

	IFACEMETHOD(get_document)(IHTMLDocument2** ppDocument);
	IFACEMETHOD(get_self)(IHTMLWindow2** ppWindow);
	IFACEMETHOD(get_window)(IHTMLWindow2** ppWindow);
	IFACEMETHOD(get_top)(IHTMLWindow2** ppWindow);
	IFACEMETHOD(get_parent)(IHTMLWindow2** ppWindow);
	IFACEMETHOD(get_frames)(IHTMLFramesCollection2** ppFrames);
	IFACEMETHOD(get_name)(BSTR* value);
	IFACEMETHOD(put_name)(BSTR value);
	IFACEMETHOD(get_frameElement)(IHTMLFrameBase** ppFrame);
	IFACEMETHOD(item)(VARIANT* index, VARIANT* result);
	IFACEMETHOD(get_length)(LONG* pcFrames);
	IFACEMETHOD(scroll)(LONG x, LONG y);
	IFACEMETHOD(scrollBy)(LONG x, LONG y);
	IFACEMETHOD(scrollTo)(LONG x, LONG y);
	IFACEMETHOD(GetTypeInfoCount)(UINT* pcTypeInfo);
	IFACEMETHOD(GetTypeInfo)(UINT iTypeInfo, LCID lcid, ITypeInfo** ppTypeInfo);
	IFACEMETHOD(GetIDsOfNames)(REFIID riid, LPOLESTR* ppwzNames, UINT cNames, LCID lcid, DISPID* pDispIDs);
	IFACEMETHOD(Invoke)(DISPID dispid, REFIID riid, LCID lcid, WORD wFlags, DISPPARAMS* pParams,
		VARIANT* pvResult, EXCEPINFO* pException, UINT* piArgError);
	IFACEMETHOD(GetDispID)(BSTR bstrName, DWORD dwFlags, DISPID* pDispID);
	IFACEMETHOD(InvokeEx)(DISPID dispid, LCID lcid, WORD wFlags, DISPPARAMS* pParams, VARIANT* pvResult,
		EXCEPINFO* pException, IServiceProvider* pCaller);
	IFACEMETHOD(DeleteMemberByName)(BSTR bstrName, DWORD dwFlags);
	IFACEMETHOD(DeleteMemberByDispID)(DISPID dispid);
	IFACEMETHOD(GetMemberProperties)(DISPID dispid, DWORD dwFetch, DWORD* pdwFlags);
	IFACEMETHOD(GetMemberName)(DISPID dispid, BSTR* pbstrName);
	IFACEMETHOD(GetNextDispID)(DWORD dwFlags, DISPID dispid, DISPID* pNext);
	IFACEMETHOD(GetNameSpaceParent)(IUnknown** ppParent);
};
