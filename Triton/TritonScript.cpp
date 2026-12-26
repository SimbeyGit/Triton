#include <windows.h>
#include <shlwapi.h>
#include <netlistmgr.h>
#include "Library\ActiveX\DLLServer.h"
#include "Library\Core\Check.h"
#include "Gumbo/gumbo.h"
#include "../Published/TritonHost.h"
#include "TritonControl.h"
#include "TritonChakra.h"
#include "TritonBootstrap.h"
#include "Library\Core\MemoryStream.h"
#include "TritonHtmlDom.h"
#include "Library\Core\StringCore.h"

static volatile LONG s_reserved;
static volatile LONG s_quarantined;
static volatile LONG s_nextMember = 0x60000000;

// Windows Chakra cannot switch runtimes inside a native JS callback.
// Reenter only the executing realm. Defer disposal of other views until
// the incumbent has restored the thread context.
static __declspec(thread) CTritonScript* s_executing;

// Fixed storage uses the ceilings. A future approved profile can tighten
// individual limits here without changing the allocation or scheduler code.
struct ScriptPolicy
{
	enum
	{
		MiB = 1024 * 1024, Heap = 32 * MiB, Process = 64 * MiB, Bridge = 4 * MiB,
		WatchdogMs = 5000, Depth = 8, Strings = 32768, Scripts = 32,
		Source = 256 * 1024, TotalSource = MiB, Jobs = 64, Timers = 32,
		Listeners = 256, Wrappers = 1024, MaxDelay = 60000,
		Location = 512, Redirects = 4, Reads = 64, HandlerName = 64,
		Requests = 3, RequestCharge = 96 * 1024, RequestDeadline = 15000
	};

	UINT heap;
	UINT bridge;
	UINT watchdogMs;
	UINT depth;
	UINT strings;
	UINT scripts;
	UINT source;
	UINT totalSource;
	UINT jobs;
	UINT timers;
	UINT listeners;
	UINT wrappers;

	bool Valid () const
	{
		return heap && heap <= Heap && bridge && bridge <= Bridge && watchdogMs && watchdogMs <= WatchdogMs &&
			depth && depth <= Depth && strings && strings <= Strings &&
			scripts && scripts <= Scripts && source && source <= Source && totalSource && totalSource <= TotalSource &&
			jobs && jobs <= Jobs && timers && timers <= Timers && listeners && listeners <= Listeners &&
			wrappers && wrappers <= Wrappers;
	}
};

static const ScriptPolicy s_default =
{
	ScriptPolicy::Heap, ScriptPolicy::Bridge, ScriptPolicy::WatchdogMs,
	ScriptPolicy::Depth, ScriptPolicy::Strings, ScriptPolicy::Scripts, ScriptPolicy::Source,
	ScriptPolicy::TotalSource, ScriptPolicy::Jobs, ScriptPolicy::Timers, ScriptPolicy::Listeners, ScriptPolicy::Wrappers
};

static LONGLONG ClockTicks ()
{
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	return now.QuadPart;
}

// Sample only startup boundaries on the owner thread. No logging, callbacks
// or allocations on the timed path, including when a host revokes the load.
class CScriptStartupTimer
{
private:
	TritonScriptPhaseTime& m_phase;
	LONGLONG m_start;
	ULONGLONG m_thread;

	CScriptStartupTimer (const CScriptStartupTimer&);
	CScriptStartupTimer& operator= (const CScriptStartupTimer&);

	static ULONGLONG ThreadTicks (TritonScriptPhaseTime& phase)
	{
		FILETIME created;
		FILETIME exited;
		FILETIME kernel;
		FILETIME user;
		ULONGLONG ticks = 0;
		if(GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user))
		{
			ticks = (static_cast<ULONGLONG>(kernel.dwHighDateTime) << 32) + kernel.dwLowDateTime;
			ticks += (static_cast<ULONGLONG>(user.dwHighDateTime) << 32) + user.dwLowDateTime;
		}
		else
		{
			phase.threadTimeUnavailable = TRUE;
		}
		return ticks;
	}

public:
	CScriptStartupTimer (TritonScriptPhaseTime& phase) : m_phase(phase),
		m_start(ClockTicks()), m_thread(ThreadTicks(phase))
	{
	}

	~CScriptStartupTimer ()
	{
		LONGLONG elapsed = ClockTicks() - m_start;
		ULONGLONG thread = ThreadTicks(m_phase);
		LARGE_INTEGER frequency;
		++m_phase.calls;
		if(QueryPerformanceFrequency(&frequency))
		{
			m_phase.elapsedMicroseconds += static_cast<UINT>(elapsed * 1000000 / frequency.QuadPart);
		}
		if(!m_phase.threadTimeUnavailable)
		{
			m_phase.threadMicroseconds += static_cast<UINT>((thread - m_thread) / 10);
		}
	}
};

#ifdef TRITON_TRACE_SCRIPT_COLLECTION
// Share each boundary between adjacent operations. Compare raw ticks so
// sub-microsecond calls still have an unambiguous maximum. No allocations,
// logging, host calls or changes to the deadline checks on this path.
class CScriptCollectionTimer
{
private:
	TritonScriptCollectionTiming& m_timing;
	LONGLONG m_frequency;
	LONGLONG m_longest[TritonCollectCount];
	LONGLONG m_start;
	ULONGLONG m_cycles;
	BOOL m_available;
	TritonScriptCollectionStep m_step;
	INT m_element;

	CScriptCollectionTimer (const CScriptCollectionTimer&);
	CScriptCollectionTimer& operator= (const CScriptCollectionTimer&);

public:
	CScriptCollectionTimer (TritonScriptCollectionTiming& timing, LONGLONG frequency) :
		m_timing(timing), m_frequency(frequency), m_start(ClockTicks()), m_cycles(0),
		m_available(QueryThreadCycleTime(GetCurrentThread(), &m_cycles)), m_step(TritonCollectScan), m_element(-1)
	{
		ZeroMemory(m_longest, sizeof(m_longest));
	}

	~CScriptCollectionTimer ()
	{
		Next(TritonCollectNone);
	}

	VOID Visit (sysint element)
	{
		m_element = static_cast<INT>(element);
	}

	VOID Next (TritonScriptCollectionStep step)
	{
		LONGLONG now = ClockTicks();
		ULONGLONG cycles = 0;
		BOOL available = QueryThreadCycleTime(GetCurrentThread(), &cycles);
		LONGLONG elapsed = now - m_start;
		TritonScriptCollectionSample& sample = m_timing.steps[m_step];
		++sample.intervals;
		if(1 == sample.intervals || elapsed > m_longest[m_step])
		{
			if(TritonCollectNone == m_timing.slowest || elapsed > m_longest[m_timing.slowest])
			{
				m_timing.slowest = m_step;
			}
			m_longest[m_step] = elapsed;
			sample.element = m_element;
			sample.elapsedMicroseconds = static_cast<UINT>(elapsed * 1000000 / m_frequency);
			sample.cyclesUnavailable = !m_available || !available || cycles < m_cycles;
			sample.threadCycles = sample.cyclesUnavailable ? 0 : cycles - m_cycles;
		}
		m_step = step;
		m_start = now;
		m_cycles = cycles;
		m_available = available;
	}
};
#else
// Keep one collection path for policy checks, host callbacks and decoding.
// The empty trace has no state and takes no clock or thread samples.
class CScriptCollectionTimer
{
public:
	VOID Visit (sysint)
	{
	}

	VOID Next (TritonScriptCollectionStep)
	{
	}
};
#endif

// Keep a single system loader reference for all runtimes in this process.
static BOOL CALLBACK LoadChakra (PINIT_ONCE, PVOID, PVOID* context)
{
	*context = LoadLibraryExW(L"chakra.dll", NULL, 0x00000800); // LOAD_LIBRARY_SEARCH_SYSTEM32
	return NULL != *context;
}

HRESULT TritonChakra::Load ()
{
	HRESULT hr;
	static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
	PVOID context = NULL;
	HMODULE module;
	CheckIfIgnore(!InitOnceExecuteOnce(&once, LoadChakra, NULL, &context) || !context, E_NOTIMPL);
	module = static_cast<HMODULE>(context);
	Check(TGetFunction(module, "JsCreateRuntime", &JsCreateRuntime));
	Check(TGetFunction(module, "JsCreateExternalObject", &JsCreateExternalObject));
	Check(TGetFunction(module, "JsSetObjectBeforeCollectCallback", &JsSetObjectBeforeCollectCallback));
	Check(TGetFunction(module, "JsGetExternalData", &JsGetExternalData));
	Check(TGetFunction(module, "JsCollectGarbage", &JsCollectGarbage));
	Check(TGetFunction(module, "JsCreateContext", &JsCreateContext));
	Check(TGetFunction(module, "JsSetCurrentContext", &JsSetCurrentContext));
	Check(TGetFunction(module, "JsDisposeRuntime", &JsDisposeRuntime));
	Check(TGetFunction(module, "JsSetRuntimeMemoryLimit", &JsSetRuntimeMemoryLimit));
	Check(TGetFunction(module, "JsGetRuntimeMemoryLimit", &JsGetRuntimeMemoryLimit));
	Check(TGetFunction(module, "JsGetRuntimeMemoryUsage", &JsGetRuntimeMemoryUsage));
	Check(TGetFunction(module, "JsSetRuntimeMemoryAllocationCallback", &JsSetRuntimeMemoryAllocationCallback));
	Check(TGetFunction(module, "JsSetPromiseContinuationCallback", &JsSetPromiseContinuationCallback));
	Check(TGetFunction(module, "JsGetGlobalObject", &JsGetGlobalObject));
	Check(TGetFunction(module, "JsGetUndefinedValue", &JsGetUndefinedValue));
	Check(TGetFunction(module, "JsCreateFunction", &JsCreateFunction));
	Check(TGetFunction(module, "JsRunScript", &JsRunScript));
	Check(TGetFunction(module, "JsCallFunction", &JsCallFunction));
	Check(TGetFunction(module, "JsPointerToString", &JsPointerToString));
	Check(TGetFunction(module, "JsStringToPointer", &JsStringToPointer));
	Check(TGetFunction(module, "JsNumberToDouble", &JsNumberToDouble));
	Check(TGetFunction(module, "JsGetAndClearException", &JsGetAndClearException));
	Check(TGetFunction(module, "JsAddRef", &JsAddRef));
	Check(TGetFunction(module, "JsRelease", &JsRelease));
	Check(TGetFunction(module, "JsDisableRuntimeExecution", &JsDisableRuntimeExecution));
	Check(TGetFunction(module, "JsGetCurrentContext", &JsGetCurrentContext));
	Check(TGetFunction(module, "JsIntToNumber", &JsIntToNumber));
	Check(TGetFunction(module, "JsNumberToInt", &JsNumberToInt));
	Check(TGetFunction(module, "JsBoolToBoolean", &JsBoolToBoolean));
	Check(TGetFunction(module, "JsBooleanToBool", &JsBooleanToBool));
	Check(TGetFunction(module, "JsDoubleToNumber", &JsDoubleToNumber));
	Check(TGetFunction(module, "JsGetNullValue", &JsGetNullValue));
	Check(TGetFunction(module, "JsGetValueType", &JsGetValueType));
Cleanup:
	return hr;
}

typedef TritonChakra::JsRef JsRef;

class CScriptListener : public CBaseUnknown, public ITritonDomEventListener
{
public:
	CTritonScript* script;
	ULONG identity;
	CStackBSTR type;
	bool capture;
	JsRef function;
	JsRef callback;

	IMP_BASE_UNKNOWN
	virtual HRESULT VirtualQueryInterface (REFIID, PVOID* object)
	{
		*object = NULL;
		return E_NOINTERFACE;
	}

	HRESULT HandleEvent (CTritonDomEvent& event);
};

// Windows may call back during Advise or Unadvise. A wake carries no
// state, document pointer or JS handle, and only the current sink can claim it.
class CTritonNetworkSink : public CBaseUnknown, public INetworkListManagerEvents
{
	CTritonNetworkSink& operator= (const CTritonNetworkSink&);

	const HWND m_window;
	const UINT m_message;
	volatile LONG m_pending;

public:
	CTritonNetworkSink (HWND window, UINT message) : m_window(window), m_message(message), m_pending(0)
	{
		DLLAddRef();
	}

	virtual ~CTritonNetworkSink ()
	{
		DLLRelease();
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(INetworkListManagerEvents)
		*ppvObj = NULL;
	END_UNK_MAP

	IFACEMETHODIMP ConnectivityChanged (NLM_CONNECTIVITY)
	{
		if(!InterlockedCompareExchange(&m_pending, 1, 0) && !PostMessageW(m_window, m_message, 0, 0))
		{
			InterlockedCompareExchange(&m_pending, 0, 1);
		}
		return S_OK;
	}

	bool Consume ()
	{
		return 1 == InterlockedCompareExchange(&m_pending, 0, 1);
	}

	VOID Close ()
	{
		InterlockedExchange(&m_pending, -1);
	}
};

class CTritonScript : public CBaseUnknown, private TritonChakra
{
	CTritonScript& operator= (const CTritonScript&);

	enum Entry { Bindings, Inline, External, Automation, Listener, Timeout, Data, Connectivity };

	struct Source
	{
		CStackBSTR text;
		WCHAR route[ScriptPolicy::Redirects + 1][ScriptPolicy::Location];
		UINT hops;
		UINT payload;
		bool accepted;
	};

	struct Queue
	{
		Source sources[ScriptPolicy::Scripts];
		TStackRef<ITritonScriptResources> resources;
		WCHAR root[100];
		UINT prefix;
		UINT count;
		UINT reads;
		UINT total;
		UINT fetched;
		bool queried;

		Queue () : prefix(0), count(0), reads(0), total(0), fetched(0), queried(false)
		{
		}
	};

	struct Request
	{
		TStackRef<CTritonUrlLoad> loader;
		TStackRef<CMemoryStream> post;
		CStackBSTR url;
		CStackBSTR headers;
		CStackBSTR text;
		const TritonDataTransfer* reply;
		JsRef callback;
		LONGLONG sent;
		LONGLONG due;
		int ticket;
		UINT hops;
		ULONG bytes;
		bool local;
		bool cookies;

		Request () : reply(NULL), callback(NULL), sent(0), due(0), ticket(0), hops(0), bytes(0), local(false), cookies(false)
		{
		}
	};

	struct Timer
	{
		int ticket;
		JsRef function;
		LONGLONG due;
		bool frame;
	};

	struct Wrapper
	{
		TritonNodeIdentity key;
		CTritonDomBinding* pin;
		JsRef anchor;
		volatile LONG before;
		volatile LONG final;
		int ticket;
		UINT listeners;
		bool exposed;
		ULONG identity;
		UINT retained;
		UINT pending;

		UINT Reserved () const
		{
			return max(retained, pending);
		}
	};

	struct Cell
	{
		Wrapper* current;
		int last;
		UINT charge;
	};

	struct Member
	{
		Member* next;
		DISPID id;
		CStackBSTR name;
	};

	struct Call
	{
		PCWSTR name;
		UINT length;
		DISPPARAMS* args;
		VARIANT* result;
		HRESULT hr;
	};

	struct State
	{
		JsRef runtime;
		JsRef context;
		JsRef global;
		JsRef undefined;
		JsRef resolver;
		JsRef jobs[ScriptPolicy::Jobs];
		Timer timers[ScriptPolicy::Timers];
		Request* requests[ScriptPolicy::Requests];
		LONGLONG wake;
		LONGLONG networkDue;
		DWORD networkCookie;
		UINT networkListeners;
		UINT networkChanges;
		bool onLine;
		bool preferTimer;
		BYTE requestSlots;
		UINT cursor;
		int serial;
		CScriptListener* listeners[ScriptPolicy::Listeners];
		Cell wrappers[ScriptPolicy::Wrappers];
		TritonLiveBatch batch;
		LONGLONG startupStart;
		bool checking;
		UINT writeLimit;
		UINT reservedWrites;
		UINT turnWrites;
		UINT queued;
		UINT head;
		UINT listenersUsed;
		UINT wrappersUsed;
		UINT occupied;
		UINT detachedListeners;
		UINT nodeBytes;
		size_t heapCollectionThreshold;
		UINT dispatchDepth;
		UINT depth;
		UINT eventSerial;
		UINT activeSerial;
		UINT readiness;
		CTritonDomEvent* synthetic;
		JsRef dispatched;
		CTritonDomEvent* event;
		Member* members;
		LONGLONG frequency;
		LONGLONG origin;
		double frameTime;
		LONGLONG watchdogEnd;
		HANDLE trip;
		HANDLE stop;
		HANDLE watchdog;
		volatile LONG fault;
		bool reserved;
		bool contextRoot;
		bool timerArmed;
		bool retired;
		bool deferred;
		CTritonScript* next;
		CTritonScript* pending;
	} m;

	const ScriptPolicy& limits;
	CTritonDocument* document;
	TStackRef<CTritonDomOwner> nodeOwner;
	const ULONG generation;
	TStackRef<ITritonScriptSite> site;
	TStackRef<ITritonDataSite> dataSite;
	TStackRef<CTritonDataPool> dataPool;
	TStackRef<CTritonLanguages> languages;
	TStackRef<INetworkListManager> networkManager;
	TStackRef<IConnectionPoint> networkPoint;
	TStackRef<CTritonNetworkSink> networkSink;
	HWND window;
	UINT timer;
	TritonScriptDiagnostics& status;

	static DWORD WINAPI Watch (PVOID data);
	static bool CALLBACK Observe (PVOID data, int event, size_t bytes);
	static void CALLBACK Enqueue (JsRef job, PVOID data);
	static JsRef CALLBACK Bridge (JsRef function, bool construct, JsRef* args, unsigned short count, PVOID data);
	bool Live ();
	bool Authorized ();
	bool Latch (LONG fault);
	bool Engine (JsStatus code);
	bool Evaluate (JsStatus code, UINT source);
	bool Hold (JsRef value);
	VOID Drop (JsRef value);
	VOID Drain ();
	bool Open ();
	VOID RunStartup ();
	bool Install ();
	bool Schedule ();
	HRESULT WatchNetwork ();
	VOID StopNetwork ();
	bool ReadNetwork (bool baseline);
	bool NetworkTurn ();
	HRESULT DispatchWindow (CTritonDomEvent& event);
	void ConfigureData ();
	JsRef DataAccess (int op, int key, JsRef* args, UINT count);
	bool AllowData (Request& request, bool completion);
	bool ResolveData (BSTR input, CStackBSTR& url);
	int PollData (Request& request);
	VOID CancelData (UINT index);
	bool DataTick ();
	bool Collect (Queue& queue);
	bool Fetch (Queue& queue, Source& item, PCSTR location, CScriptCollectionTimer& trace);
	bool OpenPackage (Queue& queue, CScriptCollectionTimer& trace);
	bool AuthorizeSource (Queue& queue, PCWSTR location, PCWSTR text, UINT units, CScriptCollectionTimer* trace = NULL);
	bool Authorize (Queue& queue, Source& item, bool execute, CScriptCollectionTimer* trace = NULL);
	bool Decode (Queue& queue, Source& item, PCSTR bytes, UINT length);
	HRESULT Automate (Call& call);
	bool Handlers ();
	bool Ready ();
	bool Permit (HRESULT result);
	UINT LiveCharge (const Wrapper& slot);
	bool BeginWrite (Wrapper& slot, UINT units, UINT& outer);
	VOID EndWrite (Wrapper& slot, UINT outer, HRESULT result);
	bool Native (HRESULT result);
	JsRef Wrap (ULONG identity);
	Wrapper* Slot (int ticket);
	JsRef WrapNode (CTritonDomArena* arena, GumboNode* node, ULONG identity = 0);
	JsRef NodeAccess (int op, int key, JsRef* args, UINT count);
	JsRef NodeText (GumboNode* node);
	bool ReadText (GumboNode* node, CMemoryStream& text, bool root);
	static void CALLBACK BeforeNode (JsRef object, void* data);
	static void CALLBACK FinalNode (void* data);
	static bool PermitNode (void* data, SIZE_T bytes);
	VOID SweepNodes (bool disposed);
	VOID FinishNodes (size_t usage);
	VOID RecordWork (LONGLONG start);
	bool FlushLive ();
	JsRef Number (int value);
	JsRef String (BSTR value);
	JsRef Attribute (CTritonDomBinding* pin, JsRef* args, UINT count);
	JsRef Markup (CTritonDomBinding* pin, JsRef* args, UINT count);
	JsRef SendEvent (int key, JsRef* args, UINT count);
	JsRef Query (int mode, CTritonDomArena* arena, GumboNode* root, JsRef* args, UINT count);
	JsRef Style (CTritonDomBinding* pin, JsRef* args, UINT count);
	JsRef Geometry (CTritonDomBinding* pin, JsRef* args, UINT count);
	HRESULT Measure (sysint index, int op, bool write, LONG& value, RECT& box, GumboNode** parent);
	JsRef Element (Wrapper& slot, int op, sysint index, JsRef* args, UINT count);
	JsRef Field (Wrapper& slot, int op, CTritonTextContent* content, sysint index, JsRef* args);
	JsRef Event (int op, UINT token);
	VOID Unlisten (UINT index);
	JsRef Access (JsRef* args, UINT count);
	bool Listen (ULONG identity, PCWSTR type, int flags, JsRef function, JsRef callback);
	bool CopyString (JsRef value, CStackBSTR& copy);
	VOID Dispose ();
	bool Turn (Entry entry, JsRef function, PCWSTR source, UINT index, Call* call, UINT token);

public:
	CTritonScript (CTritonDocument* owner, TStackRef<ITritonScriptSite>& policy, HWND hwnd, UINT id) :
		m(), limits(s_default), document(owner), nodeOwner(owner->m_srDomOwner), generation(owner->m_domGeneration),
		window(hwnd), timer(id), status(owner->m_scriptStatus)
	{
		m.heapCollectionThreshold = limits.heap / 2;
		site.Attach(policy.Detach());
	}

	virtual HRESULT VirtualQueryInterface (REFIID, PVOID* object)
	{
		*object = NULL;
		return E_NOINTERFACE;
	}

	friend class CTritonDocument;
	VOID Initialize ();
	VOID Retire ();
	VOID Tick ();
	bool Dispatch (JsRef callback, CTritonDomEvent& event);
	HRESULT Resolve (PCWSTR name, DISPID* id);
	HRESULT Invoke (DISPID id, WORD flags, DISPPARAMS* args, VARIANT* result);
};

bool CTritonScript::Latch (LONG fault)
{
	if(!InterlockedCompareExchange(&m.fault, fault, 0) && m.trip)
	{
		SetEvent(m.trip);
	}
	return false;
}

bool CTritonScript::Live ()
{
	if(m.fault)
	{
		return false;
	}
	if(document->m_script != this || document->m_domGeneration != generation || document->m_fDesignMode)
	{
		return Latch(TritonScriptClosed);
	}
	// Native host calls cannot be interrupted. Check the same watchdog when they return.
	return !m.watchdogEnd || ClockTicks() < m.watchdogEnd || Latch(TritonScriptDeadline);
}

bool CTritonScript::Authorized ()
{
	// QueueDocument posts work. Suspend effects until BeforeNavigate2
	// has either vetoed the request or retired the incumbent.
	return Live() && document->m_pControl && READYSTATE_LOADING != document->m_pControl->m_eDocumentState;
}

bool CTritonDocument::InScript () const
{
	return s_executing && s_executing->document == this;
}

bool CTritonDocument::AllowScriptDefault () const
{
	return !InScript() || s_executing->Authorized();
}

bool CALLBACK CTritonScript::Observe (PVOID data, int event, size_t)
{
	if(2 == event) // JsMemoryFailure. No JSRT, COM, allocation or diagnostics here.
	{
		static_cast<CTritonScript*>(data)->Latch(TritonScriptMemory);
	}
	return true;
}

DWORD WINAPI CTritonScript::Watch (PVOID data)
{
	CTritonScript* self = static_cast<CTritonScript*>(data);
	State& state = self->m;
	HANDLE signals[] = {state.trip, state.stop};
	LONGLONG left = state.watchdogEnd - ClockTicks();
	DWORD ms = left > 0 ? static_cast<DWORD>((left * 1000 + state.frequency - 1) / state.frequency) : 0;
	DWORD wait = WaitForMultipleObjects(ARRAYSIZE(signals), signals, FALSE, ms);
	if(WAIT_OBJECT_0 + 1 != wait)
	{
		self->Latch(WAIT_TIMEOUT == wait ? TritonScriptDeadline : TritonScriptEngine);
		self->JsDisableRuntimeExecution(state.runtime);
	}
	return 0;
}

bool CTritonScript::Engine (JsStatus code)
{
	if(code)
	{
		status.engineStatus = code;
		return Latch(OutOfMemory == code ? TritonScriptMemory : TritonScriptEngine);
	}
	return Live();
}

bool CTritonScript::Evaluate (JsStatus code, UINT source)
{
	if(0x30004 == code && Live()) // JsErrorScriptEvalDisabled has no pending exception.
	{
		++status.exceptions;
		status.exceptionSource = source;
		return false;
	}
	if((ScriptException == code || ScriptCompile == code) && Live())
	{
		JsRef exception;
		if(Engine(JsGetAndClearException(&exception)))
		{
			++status.exceptions;
			status.exceptionSource = source;
		}
		return false;
	}
	return Engine(code);
}

bool CTritonScript::Hold (JsRef value)
{
	JsStatus code = JsAddRef(value, NULL);
	if(code)
	{
		return Engine(code);
	}
	++status.retained;
	return true;
}

VOID CTritonScript::Drop (JsRef value)
{
	if(value)
	{
		JsStatus code = JsRelease(value, NULL);
		if(code)
		{
			status.engineStatus = code;
			Latch(TritonScriptEngine);
		}
		else
		{
			++status.released;
		}
	}
}

void CALLBACK CTritonScript::Enqueue (JsRef job, PVOID data)
{
	CTritonScript* self = static_cast<CTritonScript*>(data);
	State& state = self->m;
	if(self->Live())
	{
		if(state.queued >= self->limits.jobs)
		{
			self->Latch(TritonScriptQuota);
		}
		else if(self->Hold(job))
		{
			state.jobs[(state.head + state.queued) % self->limits.jobs] = job;
			++state.queued;
		}
	}
}

VOID CTritonScript::Drain ()
{
	UINT count = 0;
	while(m.queued && Authorized())
	{
		if(++count > limits.jobs)
		{
			Latch(TritonScriptQuota);
			break;
		}
		JsRef job = m.jobs[m.head];
		m.head = (m.head + 1) % limits.jobs;
		--m.queued;
		JsRef result;
		++status.executedJobs;
		Evaluate(JsCallFunction(job, &m.undefined, 1, &result), 0);
		Drop(job);
	}
}

bool CTritonScript::Open ()
{
	CScriptStartupTimer opening(document->m_scriptStartup.open);
	LARGE_INTEGER frequency;
	JsRef current = NULL;
	if(!limits.Valid() || s_quarantined || !QueryPerformanceFrequency(&frequency) ||
		FAILED(Load()) || JsGetCurrentContext(&current) || current)
	{
		return Latch(TritonScriptUnavailable);
	}
	// Reserve fixed records and worst-case copies, including reentrant
	// strings and the live value projection. Source payload is preflighted.
	const UINT fixed = sizeof(*this) + sizeof(Queue) +
		limits.totalSource + 16 * limits.scripts +
		limits.source + 256 * limits.listeners + (limits.strings + 8) * sizeof(WCHAR) * 4 * limits.depth;
	if(fixed >= limits.bridge)
	{
		return Latch(TritonScriptQuota);
	}
	// Replacements share a retained slot. The transient copies above cover
	// overlap with the old value while the native setter commits.
	m.writeLimit = limits.bridge - fixed;
	document->m_srDomOwner->metrics.adapterBytes = TritonBasicAdapterBytes();
	document->m_srDomOwner->metrics.recordBytes = sizeof(Wrapper);
	document->m_srDomOwner->metrics.allowance = m.writeLimit;
	m.frequency = frequency.QuadPart;
	m.origin = ClockTicks();
	LONG used;
	do
	{
		used = s_reserved;
		if(used > static_cast<LONG>(ScriptPolicy::Process - limits.heap))
		{
			return Latch(TritonScriptQuota);
		}
	} while(InterlockedCompareExchange(&s_reserved, used + limits.heap, used) != used);
	m.reserved = true;
	m.trip = CreateEventW(NULL, TRUE, FALSE, NULL);
	m.stop = CreateEventW(NULL, TRUE, FALSE, NULL);
	if(!m.trip || !m.stop)
	{
		return Latch(TritonScriptUnavailable);
	}
	const DWORD flags = AllowScriptInterrupt | DisableNativeCodeGeneration | DisableEval | DisableFatalOnOOM;
	size_t bytes;
	{
		CScriptStartupTimer runtime(document->m_scriptStartup.runtime);
		if(!Engine(JsCreateRuntime(flags, NULL, &m.runtime)) ||
			!Engine(JsSetRuntimeMemoryAllocationCallback(m.runtime, this, Observe)) ||
			!Engine(JsSetRuntimeMemoryLimit(m.runtime, limits.heap)) ||
			!Engine(JsGetRuntimeMemoryLimit(m.runtime, &bytes)) || bytes != limits.heap)
		{
			return Latch(TritonScriptEngine);
		}
	}
	{
		CScriptStartupTimer context(document->m_scriptStartup.context);
		if(!Engine(JsCreateContext(m.runtime, &m.context)) || !Hold(m.context))
		{
			return Latch(TritonScriptEngine);
		}
	}
	m.contextRoot = true;
	return Live();
}

#include "TritonScriptBindings.inl"

bool CTritonScript::CopyString (JsRef value, CStackBSTR& copy)
{
	PCWSTR text;
	size_t length;
	if(!Engine(JsStringToPointer(value, &text, &length)))
	{
		return false;
	}
	if(length > limits.strings)
	{
		return Latch(TritonScriptQuota);
	}
	copy.Attach(SysAllocStringLen(text, length));
	return copy ? Live() : Latch(TritonScriptMemory);
}

JsRef CALLBACK CTritonScript::Bridge (JsRef, bool construct, JsRef* args, unsigned short count, PVOID data)
{
	CTritonScript* self = static_cast<CTritonScript*>(data);
	JsRef result = self->m.undefined;
	if(!construct && self->Authorized())
	{
		result = self->Access(args, count);
	}
	else
	{
		++self->status.rejectedEffects;
	}
	return self->Authorized() ? result : self->m.undefined;
}

bool CTritonScript::Schedule ()
{
	LONGLONG first = m.networkChanges ? ClockTicks() : m.networkDue;
	for(UINT i = 0; i < m.requestSlots; ++i)
	{
		if(m.requests[i])
		{
			LONGLONG poll = ClockTicks() + m.frequency / 100;
			if(!first || poll < first)
			{
				first = poll;
			}
			break;
		}
	}
	for(UINT i = 0; i < limits.timers; ++i)
	{
		if(m.timers[i].function && (!first || m.timers[i].due < first))
		{
			first = m.timers[i].due;
		}
	}
	if(first && Live())
	{
		if(m.timerArmed && m.wake <= first)
		{
			return true;
		}
		m.wake = first;
		LONGLONG left = first - ClockTicks();
		UINT delay = left > 0 ? static_cast<UINT>((left * 1000 + m.frequency - 1) / m.frequency) : 1;
		if(!SetTimer(window, timer, delay, NULL))
		{
			return Latch(TritonScriptUnavailable);
		}
		m.timerArmed = true;
	}
	return Live();
}

VOID CTritonScript::Tick ()
{
	if(m.startupStart || m.depth || !m.timerArmed || s_executing || nodeOwner->guard || !Authorized())
	{
		return;
	}
	TStackRef<CTritonDocument> owner(document);
	TStackRef<CTritonScript> self(this);
	KillTimer(window, timer);
	m.timerArmed = false;
	UINT index = limits.timers;
	LONGLONG due = ClockTicks();
	if(m.networkChanges || (m.networkDue && m.networkDue <= due))
	{
		Turn(Connectivity, NULL, NULL, 0, NULL, 0);
		if(!Live())
		{
			Retire();
		}
		return;
	}
	for(UINT i = 0; i < limits.timers; ++i)
	{
		if(m.timers[i].function && m.timers[i].due <= due &&
			(index == limits.timers || m.timers[i].due < due || m.timers[i].ticket < m.timers[index].ticket))
		{
			index = i;
			due = m.timers[i].due;
		}
	}
	if((index == limits.timers || !m.preferTimer) && DataTick())
	{
		m.preferTimer = true;
		if(!Live())
		{
			Retire();
		}
		return;
	}
	if(index < limits.timers && Live())
	{
		m.preferTimer = false;
		JsRef callback = m.timers[index].function;
		m.frameTime = m.timers[index].frame ? (due - m.origin) * 1000.0 / m.frequency : 0.0;
		m.timers[index].function = NULL;
		++status.timers;
		Turn(Timeout, callback, NULL, 0, NULL, 0);
		if(!Live())
		{
			Retire();
		}
		return;
	}
	if(!Schedule())
	{
		Retire();
	}
}

bool CTritonScript::Turn (Entry entry, JsRef function, PCWSTR source, UINT index, Call* call, UINT token)
{
	if(nodeOwner->guard)
	{
		// A live projection is still publishing native adapters. A site
		// notification cannot start a second transaction in that interval.
		return false;
	}
	if(!Live() || m.depth + m.dispatchDepth >= limits.depth)
	{
		return Latch(TritonScriptQuota);
	}
	bool outer = !m.depth++;
	bool success = false;
	bool finishNodes = false;
	JsRef previous = NULL;
	JsRef result;
	LONGLONG start = ClockTicks();
	if(outer)
	{
		s_executing = this;
		m.turnWrites = 0;
		// Startup owns one watchdog across all scripts. Later turns share
		// their watchdog with nested callbacks and the Promise checkpoint.
		if(!m.startupStart)
		{
			m.watchdogEnd = start + limits.watchdogMs * m.frequency / 1000;
		}
		ResetEvent(m.stop);
		m.watchdog = CreateThread(NULL, 0, Watch, this, 0, NULL);
		if(!m.watchdog)
		{
			Latch(TritonScriptUnavailable);
		}
	}
	bool entered = Live() && Engine(JsGetCurrentContext(&previous)) &&
		(previous == m.context || Engine(JsSetCurrentContext(m.context)));
	if(entered)
	{
		if(Inline == entry || External == entry)
		{
			++status.scripts;
			success = Evaluate(JsRunScript(source, index, External == entry ? L"triton:package" : L"triton:inline", &result), index);
		}
		else if(Bindings == entry)
		{
			success = Install();
		}
		else if(Connectivity == entry)
		{
			success = NetworkTurn();
		}
		else if(Automation == entry)
		{
			call->hr = Automate(*call);
			success = Live();
		}
		else
		{
			JsRef args[] = {m.global, m.undefined};
			bool frame = Timeout == entry && m.frameTime > 0.0;
			if((frame ? Engine(JsDoubleToNumber(m.frameTime, &args[1])) :
				(!token || Engine(JsIntToNumber(token, &args[1])))) && Live())
			{
				success = Evaluate(JsCallFunction(function, args, frame || token ? 2 : 1, &result), 0);
			}
		}
		if(outer)
		{
			// preventDefault belongs to the synchronous dispatch only.
			m.activeSerial = 0;
			Drain();
			finishNodes = FlushLive() && Authorized();
		}
		else
		{
			FlushLive();
		}
	}
	if(Timeout == entry)
	{
		Drop(function);
	}
	if(outer)
	{
		// Sample before collection so diagnostics retain the high-water mark.
		// Keep collection inside the outer turn's watchdog and current context.
		size_t usage;
		if(!JsGetRuntimeMemoryUsage(m.runtime, &usage))
		{
			status.peakSampleBytes = max(status.peakSampleBytes, usage);
			if(finishNodes && Live())
			{
				FinishNodes(usage);
			}
		}
		else
		{
			Latch(TritonScriptEngine);
		}
		Live();
		if(m.watchdog)
		{
			SetEvent(m.stop);
			WaitForSingleObject(m.watchdog, INFINITE);
			CloseHandle(m.watchdog);
			m.watchdog = NULL;
		}
		if(!m.startupStart)
		{
			m.watchdogEnd = 0;
		}
	}
	if(entered && previous != m.context && JsSetCurrentContext(previous))
	{
		Latch(TritonScriptEngine);
	}
	--m.depth;
	if(outer)
	{
		status.lastTurnMicroseconds = static_cast<UINT>((ClockTicks() - start) * 1000000 / m.frequency);
		Schedule();
		s_executing = NULL;
		while(m.pending)
		{
			CTritonScript* pending = m.pending;
			m.pending = pending->m.next;
			CTritonDocument* owner = pending->document;
			pending->m.deferred = false;
			pending->Retire();
			owner->Release();
		}
	}
	return success && Authorized();
}

bool CTritonScript::Dispatch (JsRef callback, CTritonDomEvent& event)
{
	TStackRef<CTritonDocument> owner(document);
	TStackRef<CTritonScript> self(this);
	CTritonDomEvent* previous = m.event;
	UINT serial = m.activeSerial;
	m.event = &event;
	m.activeSerial = ++m.eventSerial;
	if(m.activeSerial > INT_MAX)
	{
		Latch(TritonScriptQuota);
	}
	bool success = !m.checking && (!s_executing || s_executing == this) && Authorized() &&
		Turn(Listener, callback, NULL, 0, NULL, m.activeSerial);
	m.event = previous;
	m.activeSerial = serial;
	if(!Live())
	{
		Retire();
	}
	return success;
}

HRESULT CScriptListener::HandleEvent (CTritonDomEvent& event)
{
	return script && script->Dispatch(callback, event) ? S_OK : S_FALSE;
}

// Resolve the current own data property on every call. Keep only the name
// and DISPID in native storage so replacing a function does not pin it.
HRESULT CTritonScript::Automate (Call& call)
{
	HRESULT hr = DISP_E_EXCEPTION;
	JsRef values[33] = {m.global};
	JsRef function;
	JsRef result;
	int type;
	UINT units = 0;
	if(!Engine(JsPointerToString(call.name, call.length, &values[1])) ||
		!Evaluate(JsCallFunction(m.resolver, values, 2, &function), 0) ||
		!Engine(JsGetValueType(function, &type)))
	{
		goto Cleanup;
	}
	CheckIfIgnore(type != Function, call.args ? DISP_E_MEMBERNOTFOUND : DISP_E_UNKNOWNNAME);
	CheckIfIgnore(!call.args, S_OK);
	CheckIfIgnore(call.args->cArgs >= ARRAYSIZE(values), DISP_E_BADPARAMCOUNT);
	for(UINT i = 0; i < call.args->cArgs; ++i)
	{
		const VARIANTARG& value = call.args->rgvarg[call.args->cArgs - 1 - i];
		JsRef& converted = values[i + 1];
		JsStatus statusCode;
		switch(value.vt)
		{
		case VT_EMPTY:
			converted = m.undefined;
			continue;
		case VT_NULL:
			statusCode = JsGetNullValue(&converted);
			break;
		case VT_BOOL:
			statusCode = JsBoolToBoolean(VARIANT_FALSE != value.boolVal, &converted);
			break;
		case VT_I4:
			statusCode = JsIntToNumber(value.lVal, &converted);
			break;
		case VT_R8:
			statusCode = JsDoubleToNumber(value.dblVal, &converted);
			break;
		case VT_BSTR:
			if(SysStringLen(value.bstrVal) > limits.strings - units)
			{
				Latch(TritonScriptQuota);
				hr = DISP_E_OVERFLOW;
				goto Cleanup;
			}
			units += SysStringLen(value.bstrVal);
			converted = String(value.bstrVal);
			if(!Authorized())
			{
				goto Cleanup;
			}
			continue;
		default:
			hr = DISP_E_TYPEMISMATCH;
			goto Cleanup;
		}
		if(!Engine(statusCode))
		{
			goto Cleanup;
		}
	}
	if(!Evaluate(JsCallFunction(function, values, static_cast<unsigned short>(call.args->cArgs + 1), &result), 0))
	{
		goto Cleanup;
	}
	if(call.result && Engine(JsGetValueType(result, &type)))
	{
		CStackBSTR copy;
		bool flag;
		switch(type)
		{
		case 0: // undefined
			break;
		case 1:
			call.result->vt = VT_NULL;
			break;
		case 2:
			if(Engine(JsNumberToDouble(result, &call.result->dblVal)))
			{
				call.result->vt = VT_R8;
			}
			break;
		case 3:
			if(CopyString(result, copy))
			{
				call.result->bstrVal = copy.Detach();
				call.result->vt = VT_BSTR;
			}
			break;
		case 4:
			if(Engine(JsBooleanToBool(result, &flag)))
			{
				call.result->boolVal = flag ? VARIANT_TRUE : VARIANT_FALSE;
				call.result->vt = VT_BOOL;
			}
			break;
		default:
			hr = DISP_E_TYPEMISMATCH;
			goto Cleanup;
		}
	}
	hr = S_OK;

Cleanup:
	return hr;
}

HRESULT CTritonScript::Resolve (PCWSTR name, DISPID* id)
{
	HRESULT hr = DISP_E_UNKNOWNNAME;
	TStackRef<CTritonScript> self(this);
	TStackRef<CTritonDocument> owner(document);
	Call call = {name};
	Member* item = NULL;
	UINT charge;
	CheckIfIgnore(!id || !name, E_POINTER);
	*id = DISPID_UNKNOWN;
	CheckIfIgnore(m.checking || !m.resolver || !Authorized(), DISP_E_UNKNOWNNAME);
	call.length = TStrLenAssert(name);
	CheckIfIgnore(!call.length || call.length > limits.strings, DISP_E_UNKNOWNNAME);
	for(item = m.members; item; item = item->next)
	{
		if(CSTR_EQUAL == CompareStringOrdinal(name, call.length, item->name, item->name.Length(), FALSE))
		{
			break;
		}
	}
	// A known DISPID is safe to report during another realm's callback.
	// Invoke still rejects cross-runtime entry and resolves the live value.
	if(s_executing && s_executing != this)
	{
		CheckIfIgnore(!item, DISP_E_UNKNOWNNAME);
	}
	else
	{
		CheckIfIgnore(!Turn(Automation, NULL, NULL, 0, &call, 0) || FAILED(call.hr), DISP_E_UNKNOWNNAME);
	}
	if(!item)
	{
		charge = sizeof(Member) + sizeof(UINT) + (call.length + 1) * sizeof(WCHAR);
		CheckIfIgnore(!PermitNode(this, charge), E_OUTOFMEMORY);
		item = __new Member;
		CheckAlloc(item);
		item->next = m.members;
		m.members = item;
		m.writeLimit -= charge;
		nodeOwner->metrics.allowance = m.writeLimit;
		item->id = InterlockedIncrement(&s_nextMember);
		item->name.Attach(SysAllocStringLen(name, call.length));
		if(!item->name || item->id >= 0x70000000)
		{
			Latch(item->name ? TritonScriptQuota : TritonScriptMemory);
			hr = E_OUTOFMEMORY;
			goto Cleanup;
		}
	}
	*id = item->id;
	hr = S_OK;

Cleanup:
	if(!Live())
	{
		Retire();
	}
	return hr;
}

HRESULT CTritonScript::Invoke (DISPID id, WORD flags, DISPPARAMS* args, VARIANT* result)
{
	HRESULT hr = DISP_E_MEMBERNOTFOUND;
	TStackRef<CTritonDocument> owner(document);
	TStackRef<CTritonScript> self(this);
	CheckIfIgnore(m.checking || !(flags & DISPATCH_METHOD) || (flags & ~(DISPATCH_METHOD | DISPATCH_PROPERTYGET)) ||
		!Authorized(), DISP_E_MEMBERNOTFOUND);
	CheckIfIgnore(s_executing && s_executing != this, RPC_E_CALL_REJECTED);
	CheckIfIgnore(!args || (args->cArgs && !args->rgvarg), E_POINTER);
	CheckIfIgnore(args->cNamedArgs, DISP_E_NONAMEDARGS);
	if(result)
	{
		VariantInit(result);
	}
	for(Member* item = m.members; item; item = item->next)
	{
		if(item->id == id)
		{
			Call call = {item->name, item->name.Length(), args, result, DISP_E_EXCEPTION};
			hr = Turn(Automation, NULL, NULL, 0, &call, 0) ? call.hr : DISP_E_EXCEPTION;
			break;
		}
	}

Cleanup:
	if(!Live())
	{
		Retire();
	}
	return hr;
}

#include "TritonScriptSources.inl"

VOID CTritonScript::Retire ()
{
	Latch(TritonScriptClosed);
	if(!m.startupStart && !m.depth && !m.retired && !m.deferred)
	{
		if(s_executing)
		{
			document->AddRef();
			m.deferred = true;
			m.next = s_executing->m.pending;
			s_executing->m.pending = this;
			return;
		}
		m.retired = true;
		document->m_script = NULL;
		if(m.timerArmed)
		{
			KillTimer(window, timer);
		}
		Dispose();
		status.fault = m.fault;
		Release(); // document ownership
	}
}

VOID CTritonScript::Dispose ()
{
	Assert(!m.depth && !m.watchdog);
	JsRef previous = NULL;
	bool attached = m.contextRoot && !JsGetCurrentContext(&previous) && !JsSetCurrentContext(m.context);
	if(attached)
	{
		JsRef ignored;
		JsGetAndClearException(&ignored);
	}
	for(UINT i = 0; i < m.requestSlots; ++i)
	{
		CancelData(i);
	}
	while(m.listenersUsed)
	{
		Unlisten(m.listenersUsed - 1);
	}
	for(UINT i = 0; i < limits.timers; ++i)
	{
		Drop(m.timers[i].function);
	}
	while(m.queued)
	{
		Drop(m.jobs[m.head]);
		m.head = (m.head + 1) % limits.jobs;
		--m.queued;
	}
	while(m.members)
	{
		Member* item = m.members;
		m.members = item->next;
		__delete item;
	}
	Drop(m.resolver);
	for(UINT i = 0; i < m.wrappersUsed; ++i)
	{
		Wrapper* slot = m.wrappers[i].current;
		if(slot)
		{
			Drop(slot->anchor);
			slot->anchor = NULL;
		}
	}
	if(m.contextRoot)
	{
		Drop(m.context);
	}
	if(attached)
	{
		JsSetCurrentContext(previous == m.context ? NULL : previous);
	}
	if(m.runtime)
	{
		if(JsDisposeRuntime(m.runtime))
		{
			// The observer can still run. Pin its storage and code and keep
			// the reservation charged until process exit.
			InterlockedExchange(&s_quarantined, 1);
			InterlockedExchange(&m.fault, TritonScriptTeardown);
			DLLAddRef();
			AddRef();
			return;
		}
		status.disposed = TRUE;
		SweepNodes(true);
	}
	if(m.reserved)
	{
		InterlockedExchangeAdd(&s_reserved, -static_cast<LONG>(limits.heap));
	}
	if(m.trip)
	{
		CloseHandle(m.trip);
	}
	if(m.stop)
	{
		CloseHandle(m.stop);
	}
}

bool CTritonControl::IsCurrentInput (CTritonDocument* owner, ULONG_PTR load, ULONG revocation) const
{
	return owner && load && m_canvasInputLoad == load && m_nDocumentLoad == load &&
		!m_modeChanges && !m_fChangingActivation && m_hwnd && m_srClientSite &&
		READYSTATE_INTERACTIVE == m_eDocumentState && m_srDocument == owner &&
		owner->m_scriptRevocation == revocation && !owner->IsDesignMode() && !owner->m_scriptStatus.load;
}

VOID CTritonControl::AdmitScript (IUnknown* content, BSTR url, ULONG_PTR load)
{
	TStackRef<CTritonDocument> owner(m_srDocument);
	TStackRef<IDispatch> sink;
	TStackRef<ITritonScriptSite> site;
	const ULONG revocation = owner ? owner->m_scriptRevocation : 0;
	bool admitted = false;
	if(IsCurrentInput(owner, load, revocation))
	{
		CTritonTextContent* model = owner->GetTextContent();
		for(sysint i = 0; i < model->ElementCount(); ++i)
		{
			if(!ClassicScript(model->GetElement(i)))
			{
				continue;
			}
			VARIANT_BOOL allow = VARIANT_FALSE;
			VARIANTARG args[5] = {0};
			args[0].vt = VT_BOOL | VT_BYREF;
			args[0].pboolVal = &allow;
			args[1].vt = VT_UI4;
			args[1].ulVal = load;
			args[2].vt = VT_BSTR;
			args[2].bstrVal = url;
			args[3].vt = VT_UNKNOWN;
			args[3].punkVal = content;
			args[4].vt = VT_DISPATCH;
			args[4].pdispVal = static_cast<IWebBrowser2*>(this);
			admitted = S_OK == m_srClientSite.QueryInterface(&sink) && sink && IsCurrentInput(owner, load, revocation) &&
				S_OK == m_browserEvents.Fire(DISPID_TRITON_ALLOWSCRIPTS, args, ARRAYSIZE(args), load, sink) &&
				VARIANT_TRUE == allow && IsCurrentInput(owner, load, revocation);
			break;
		}
	}
	if(admitted)
	{
		// Existing optional application services only. A plain host needs none.
		TStackRef<IServiceProvider> services;
		if(S_OK == m_srClientSite.QueryInterface(&services) && services && IsCurrentInput(owner, load, revocation) &&
			S_OK != services->QueryService(__uuidof(ITritonScriptSite), IID_PPV_ARGS(&site)))
		{
			site.Release();
		}
	}
	admitted = admitted && IsCurrentInput(owner, load, revocation);
	if(m_canvasInputLoad == load)
	{
		m_canvasInputLoad = 0;
	}
	if(admitted)
	{
		owner->StartScript(site, load, m_hwnd, TRITON_SCRIPT_TIMER);
	}
}

VOID CTritonDocument::StartScript (TStackRef<ITritonScriptSite>& site, ULONG_PTR load, HWND window, UINT timer)
{
	if(!m_script && !m_scriptStatus.load)
	{
		m_scriptStatus.load = load;
		if(s_executing)
		{
			m_scriptStatus.fault = TritonScriptUnavailable;
			return;
		}
		m_script = __new CTritonScript(this, site, window, timer);
		if(m_script)
		{
			m_script->Initialize();
		}
		else
		{
			m_scriptStatus.fault = TritonScriptMemory;
		}
	}
}

IFACEMETHODIMP CTritonDocument::RevokeScript ()
{
	HRESULT hr = m_dwThread == GetCurrentThreadId() ? S_OK : RPC_E_WRONG_THREAD;
	if(S_OK == hr)
	{
		++m_scriptRevocation;
		m_cookieLoad = 0;
		m_cookieUrl.Clear();
		TStackRef<ITritonCookieSite> site;
		site.Attach(m_cookieSite.Detach());
		if(m_script)
		{
			m_script->Retire();
		}
	}
	return hr;
}

IFACEMETHODIMP CTritonDocument::ReadScriptStatus (TritonScriptStatus* status)
{
	HRESULT hr;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(!status, E_POINTER);
	CopyMemory(status, &m_scriptStatus, sizeof(*status));
	status->reservedTail = s_reserved;
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::ReadScriptStartup (TritonScriptStartupTiming* timing)
{
	HRESULT hr;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(!timing, E_POINTER);
	*timing = m_scriptStartup;
	hr = S_OK;

Cleanup:
	return hr;
}

#ifdef TRITON_TRACE_SCRIPT_COLLECTION
IFACEMETHODIMP CTritonDocument::ReadScriptCollection (TritonScriptCollectionTiming* timing)
{
	HRESULT hr;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(!timing, E_POINTER);
	*timing = m_scriptCollection;
	hr = S_OK;

Cleanup:
	return hr;
}
#endif

VOID CTritonDocument::RunScriptTimer ()
{
	if(m_script)
	{
		m_script->Tick();
	}
}

HRESULT CTritonDocument::ResolveScript (PCWSTR name, DISPID* id)
{
	return m_dwThread == GetCurrentThreadId() && m_script ? m_script->Resolve(name, id) : DISP_E_UNKNOWNNAME;
}

HRESULT CTritonDocument::InvokeScript (DISPID id, WORD flags, DISPPARAMS* args, VARIANT* result)
{
	return m_dwThread == GetCurrentThreadId() && m_script ?
		m_script->Invoke(id, flags, args, result) : DISP_E_MEMBERNOTFOUND;
}
