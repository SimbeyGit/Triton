#pragma once

#include <OCIdl.h>
#include "Library\Core\CoreDefs.h"
#include "Library\Core\Array.h"

class CTritonDispatchEvents : public IConnectionPoint
{
private:
	IConnectionPointContainer* m_pContainer;
	IID m_iidEvents;
	DWORD m_dwThread;
	const ULONG_PTR* m_pnCurrentLoad;
	TArray<CONNECTDATA> m_aConnections;
	DWORD m_dwNextCookie;
	ULONGLONG m_nDelivery;
	bool m_fDisconnecting;

public:
	CTritonDispatchEvents (IConnectionPointContainer* pContainer, REFIID iidEvents, const ULONG_PTR* pnCurrentLoad = NULL);
	~CTritonDispatchEvents ();

	IFACEMETHOD(QueryInterface)(REFIID riid, PVOID* ppvObject);
	IFACEMETHOD_(ULONG, AddRef)();
	IFACEMETHOD_(ULONG, Release)();
	IFACEMETHOD(GetConnectionInterface)(IID* pIID);
	IFACEMETHOD(GetConnectionPointContainer)(IConnectionPointContainer** ppContainer);
	IFACEMETHOD(Advise)(IUnknown* pSink, DWORD* pdwCookie);
	IFACEMETHOD(Unadvise)(DWORD dwCookie);
	IFACEMETHOD(EnumConnections)(IEnumConnections** ppEnum);

	bool HasConnections () const;
	HRESULT EnumPoint (IEnumConnectionPoints** ppEnum);
	HRESULT Fire (DISPID dispid, VARIANTARG* pvArgs, UINT cArgs, ULONG_PTR nDocumentLoad = 0, IDispatch* target = NULL);
	VOID DisconnectAll ();
};
