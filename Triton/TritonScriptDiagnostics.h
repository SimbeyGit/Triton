#pragma once

#include "../Published/TritonAPI.h"

// Timings belong to one document load and survive retirement. Thread time is
// kernel plus user time at the resolution supplied by GetThreadTimes.
struct TritonScriptPhaseTime
{
	UINT calls;
	UINT elapsedMicroseconds;
	UINT threadMicroseconds;
	BOOL threadTimeUnavailable;
};

struct TritonScriptStartupTiming
{
	TritonScriptPhaseTime startup;
	TritonScriptPhaseTime open;
	TritonScriptPhaseTime runtime;
	TritonScriptPhaseTime context;
	TritonScriptPhaseTime configure;
	TritonScriptPhaseTime collect;
	TritonScriptPhaseTime readScript;
	TritonScriptPhaseTime authorize;
	TritonScriptPhaseTime bindings;
	TritonScriptPhaseTime scripts;
	TritonScriptPhaseTime ready;
};

// Private, independently queryable diagnostics. The published status layout
// and session vtable are fixed. Open includes runtime and context creation.
// Collection includes package reads and the first authorization checks.
interface __declspec(uuid("89FF4748-F1C3-4105-86B3-9DD1579A7FCD")) ITritonScriptStartupDiagnostics : IUnknown
{
	IFACEMETHOD(ReadScriptStartup)(TritonScriptStartupTiming* timing) = 0;
};

// Exclusive intervals during source collection. A scan covers the elements
// between script tags. Package work excludes its separately timed callbacks.
enum TritonScriptCollectionStep
{
	TritonCollectNone,
	TritonCollectScan,
	TritonCollectClassify,
	TritonCollectInlineDecode,
	TritonCollectPackage,
	TritonCollectQueryOrigin,
	TritonCollectCopyRoot,
	TritonCollectQueryResources,
	TritonCollectAuthorize,
	TritonCollectRead,
	TritonCollectPackageDecode,
	TritonCollectCount
};

// For each step keep only the longest interval and its owner-thread cycles.
// The zero-based element index is the last element visited for a scan, or
// -1 before the first element. A zero interval count means no sample.
struct TritonScriptCollectionSample
{
	UINT intervals;
	INT element;
	UINT elapsedMicroseconds;
	BOOL cyclesUnavailable;
	ULONGLONG threadCycles;
};

struct TritonScriptCollectionTiming
{
	TritonScriptCollectionStep slowest;
	TritonScriptCollectionSample steps[TritonCollectCount];
};

// Keep the original startup interface and caller-allocated buffer unchanged.
interface __declspec(uuid("16270F5D-663E-4F0F-A095-7F4B79FD6E83")) ITritonScriptCollectionDiagnostics : IUnknown
{
	IFACEMETHOD(ReadScriptCollection)(TritonScriptCollectionTiming* timing) = 0;
};

// Private interpretation of the reserved words for the engine and its
// qualification fixtures. Copy across the boundary without type punning.
struct TritonScriptDiagnostics
{
	ULONG_PTR load;
	LONG fault;
	UINT scripts;
	UINT exceptions;
	INT engineStatus;
	UINT rejectedEffects;
	UINT exceptionSource;
	UINT executedJobs;
	UINT timers;
	UINT retained;
	UINT released;
	UINT peakSampleBytes;
	UINT initialMicroseconds;
	UINT lastTurnMicroseconds;
	BOOL disposed;
	LONG reservedBytes;
};

C_ASSERT(sizeof(TritonScriptDiagnostics) == sizeof(TritonScriptStatus));
C_ASSERT(FIELD_OFFSET(TritonScriptDiagnostics, engineStatus) == FIELD_OFFSET(TritonScriptStatus, reserved));
C_ASSERT(FIELD_OFFSET(TritonScriptDiagnostics, disposed) == FIELD_OFFSET(TritonScriptStatus, disposed));
C_ASSERT(FIELD_OFFSET(TritonScriptDiagnostics, reservedBytes) == FIELD_OFFSET(TritonScriptStatus, reservedTail));

inline HRESULT ReadTritonDiagnostics (ITritonScriptSession* session, TritonScriptDiagnostics* result)
{
	HRESULT hr;
	TritonScriptStatus status;
	hr = session->ReadScriptStatus(&status);
	if(S_OK == hr)
	{
		CopyMemory(result, &status, sizeof(status));
	}
	return hr;
}
