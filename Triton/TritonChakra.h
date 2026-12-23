#pragma once

// Desktop chakrart.h signatures for the pre-JSRT VC9 SDK. Loaded only
// after host permission. All JsRefs stay on the owner STA.
struct TritonChakra
{
	typedef void* JsRef;
	typedef int JsStatus;
	typedef void (CALLBACK* BackgroundWork)(void*);
	typedef bool (CALLBACK* ThreadService)(BackgroundWork, void*);
	typedef JsRef (CALLBACK* NativeFunction)(JsRef, bool, JsRef*, unsigned short, void*);
	typedef bool (CALLBACK* AllocationCallback)(void*, int, size_t);
	typedef void (CALLBACK* PromiseCallback)(JsRef, void*);
	typedef void (CALLBACK* Finalizer)(void*);
	typedef void (CALLBACK* BeforeCollect)(JsRef, void*);
	JsStatus (WINAPI* JsCreateExternalObject)(void*, Finalizer, JsRef*);
	JsStatus (WINAPI* JsSetObjectBeforeCollectCallback)(JsRef, void*, BeforeCollect);
	JsStatus (WINAPI* JsGetExternalData)(JsRef, void**);
	JsStatus (WINAPI* JsCollectGarbage)(JsRef);
	enum { OutOfMemory = 0x20001, ScriptException = 0x30001, ScriptCompile = 0x30002, Function = 6 };
	enum { AllowScriptInterrupt = 2, DisableNativeCodeGeneration = 8, DisableEval = 16, DisableFatalOnOOM = 128 };
	JsStatus (WINAPI* JsCreateRuntime)(DWORD, ThreadService, JsRef*);
	JsStatus (WINAPI* JsCreateContext)(JsRef, JsRef*);
	JsStatus (WINAPI* JsSetCurrentContext)(JsRef);
	JsStatus (WINAPI* JsDisposeRuntime)(JsRef);
	JsStatus (WINAPI* JsSetRuntimeMemoryLimit)(JsRef, size_t);
	JsStatus (WINAPI* JsGetRuntimeMemoryLimit)(JsRef, size_t*);
	JsStatus (WINAPI* JsGetRuntimeMemoryUsage)(JsRef, size_t*);
	JsStatus (WINAPI* JsSetRuntimeMemoryAllocationCallback)(JsRef, void*, AllocationCallback);
	JsStatus (WINAPI* JsSetPromiseContinuationCallback)(PromiseCallback, void*);
	JsStatus (WINAPI* JsGetGlobalObject)(JsRef*);
	JsStatus (WINAPI* JsGetUndefinedValue)(JsRef*);
	JsStatus (WINAPI* JsCreateFunction)(NativeFunction, void*, JsRef*);
	JsStatus (WINAPI* JsRunScript)(PCWSTR, DWORD_PTR, PCWSTR, JsRef*);
	JsStatus (WINAPI* JsCallFunction)(JsRef, JsRef*, unsigned short, JsRef*);
	JsStatus (WINAPI* JsPointerToString)(PCWSTR, size_t, JsRef*);
	JsStatus (WINAPI* JsStringToPointer)(JsRef, PCWSTR*, size_t*);
	JsStatus (WINAPI* JsNumberToDouble)(JsRef, double*);
	JsStatus (WINAPI* JsGetAndClearException)(JsRef*);
	JsStatus (WINAPI* JsAddRef)(JsRef, unsigned int*);
	JsStatus (WINAPI* JsRelease)(JsRef, unsigned int*);
	JsStatus (WINAPI* JsDisableRuntimeExecution)(JsRef);
	JsStatus (WINAPI* JsGetCurrentContext)(JsRef*);
	JsStatus (WINAPI* JsIntToNumber)(int, JsRef*);
	JsStatus (WINAPI* JsNumberToInt)(JsRef, int*);
	JsStatus (WINAPI* JsBoolToBoolean)(bool, JsRef*);
	JsStatus (WINAPI* JsBooleanToBool)(JsRef, bool*);
	JsStatus (WINAPI* JsDoubleToNumber)(double, JsRef*);
	JsStatus (WINAPI* JsGetNullValue)(JsRef*);
	JsStatus (WINAPI* JsGetValueType)(JsRef, int*);

	HRESULT Load ();
};
