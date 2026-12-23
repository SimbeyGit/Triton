#include <windows.h>
#include <olectl.h>
#include "Library\ActiveX\ConnectionEnumerator.h"
#include "TritonBrowserEvents.h"

CTritonDispatchEvents::CTritonDispatchEvents (IConnectionPointContainer* pContainer, REFIID iidEvents, const ULONG_PTR* pnCurrentLoad) :
	m_pContainer(pContainer),
	m_iidEvents(iidEvents),
	m_dwThread(GetCurrentThreadId()),
	m_pnCurrentLoad(pnCurrentLoad),
	m_dwNextCookie(1),
	m_nDelivery(0),
	m_fDisconnecting(false)
{
}

CTritonDispatchEvents::~CTritonDispatchEvents ()
{
	DisconnectAll();
}

IFACEMETHODIMP CTritonDispatchEvents::QueryInterface (REFIID riid, PVOID* ppvObject)
{
	HRESULT hr;
	CheckIf(NULL == ppvObject, E_POINTER);
	*ppvObject = NULL;
	CheckIf(riid != IID_IUnknown && riid != IID_IConnectionPoint, E_NOINTERFACE);
	*ppvObject = static_cast<IConnectionPoint*>(this);
	AddRef();
	hr = S_OK;

Cleanup:
	return hr;
}

STDMETHODIMP_(ULONG) CTritonDispatchEvents::AddRef ()
{
	return m_pContainer->AddRef();
}

STDMETHODIMP_(ULONG) CTritonDispatchEvents::Release ()
{
	return m_pContainer->Release();
}

IFACEMETHODIMP CTritonDispatchEvents::GetConnectionInterface (IID* pIID)
{
	if(!pIID)
		return E_POINTER;
	*pIID = m_iidEvents;
	return S_OK;
}

IFACEMETHODIMP CTritonDispatchEvents::GetConnectionPointContainer (IConnectionPointContainer** ppContainer)
{
	return m_pContainer->QueryInterface(IID_IConnectionPointContainer, reinterpret_cast<PVOID*>(ppContainer));
}

IFACEMETHODIMP CTritonDispatchEvents::Advise (IUnknown* pSink, DWORD* pdwCookie)
{
	HRESULT hr;
	TStackRef<IConnectionPointContainer> srContainer(m_pContainer);
	TStackRef<IDispatch> srSink;
	CONNECTDATA data;
	ULONGLONG nDelivery;
	CheckIf(NULL == pdwCookie, E_POINTER);
	*pdwCookie = 0;
	CheckIf(NULL == pSink, E_POINTER);
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(m_fDisconnecting, CONNECT_E_CANNOTCONNECT);
	nDelivery = m_nDelivery;

	hr = pSink->QueryInterface(m_iidEvents, reinterpret_cast<PVOID*>(&srSink));
	if(E_NOINTERFACE == hr)
		hr = pSink->QueryInterface(IID_IDispatch, reinterpret_cast<PVOID*>(&srSink));
	CheckIf(E_NOINTERFACE == hr, CONNECT_E_CANNOTCONNECT);
	Check(hr);
	CheckIf(nDelivery != m_nDelivery || m_fDisconnecting || !srSink, CONNECT_E_CANNOTCONNECT);
	CheckIf(0 == m_dwNextCookie, CONNECT_E_ADVISELIMIT);
	data.pUnk = static_cast<IDispatch*>(srSink);
	data.dwCookie = m_dwNextCookie;
	Check(m_aConnections.Append(data));
	srSink.Detach();
	*pdwCookie = m_dwNextCookie++;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDispatchEvents::Unadvise (DWORD dwCookie)
{
	HRESULT hr;
	CONNECTDATA data;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	hr = CONNECT_E_NOCONNECTION;
	for(sysint i = 0; i < m_aConnections.Length(); i++)
	{
		if(m_aConnections[i].dwCookie == dwCookie)
		{
			m_aConnections.Remove(i, &data);
			data.pUnk->Release();
			hr = S_OK;
			break;
		}
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDispatchEvents::EnumConnections (IEnumConnections** ppEnum)
{
	HRESULT hr;
	const CONNECTDATA* pData;
	sysint cData;
	CheckIf(NULL == ppEnum, E_POINTER);
	*ppEnum = NULL;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	m_aConnections.GetData(&pData, &cData);
	hr = TConnectionEnumerator<IEnumConnections, CONNECTDATA>::Create(pData, cData, 0, ppEnum);

Cleanup:
	return hr;
}

bool CTritonDispatchEvents::HasConnections () const
{
	return m_aConnections.Length() != 0;
}

HRESULT CTritonDispatchEvents::EnumPoint (IEnumConnectionPoints** ppEnum)
{
	IConnectionPoint* pPoint = this;
	return TConnectionEnumerator<IEnumConnectionPoints, IConnectionPoint*>::Create(&pPoint, 1, 0, ppEnum);
}

HRESULT CTritonDispatchEvents::Fire (DISPID dispid, VARIANTARG* pvArgs, UINT cArgs, ULONG_PTR nDocumentLoad, IDispatch* target)
{
	HRESULT hr = S_FALSE;
	ULONGLONG nDelivery = m_nDelivery;
	if(m_aConnections.Length())
	{
		TStackRef<IEnumConnections> srEnum;
		if(SUCCEEDED(EnumConnections(&srEnum)))
		{
			CONNECTDATA data;
			DISPPARAMS params = {pvArgs, NULL, cArgs, 0};
			// The snapshot keeps sinks alive through Unadvise. Close invalidates this delivery.
			while(nDelivery == m_nDelivery && (!nDocumentLoad || (m_pnCurrentLoad && nDocumentLoad == *m_pnCurrentLoad)) &&
				S_OK == srEnum->Next(1, &data, NULL))
			{
				IDispatch* pSink = static_cast<IDispatch*>(data.pUnk);
				// Only the connected client site can answer a permission request.
				if(!target || target == pSink)
				{
					hr = pSink->Invoke(dispid, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD, &params, NULL, NULL, NULL);
				}
				pSink->Release();
				if(target && target == pSink)
				{
					break;
				}
			}
		}
	}
	return hr;
}

VOID CTritonDispatchEvents::DisconnectAll ()
{
	TArray<CONNECTDATA> aConnections;
	m_nDelivery++;
	m_fDisconnecting = true;
	aConnections.Swap(m_aConnections);
	for(sysint i = 0; i < aConnections.Length(); i++)
		aConnections[i].pUnk->Release();
	m_fDisconnecting = false;
}
