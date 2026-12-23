#pragma once

#include <ocidl.h>
#include "..\Core\BaseUnknown.h"
#include "..\Core\Map.h"

// The snapshot owns its items independently of the live connection point.
template <class TInterface, class TItem>
class TConnectionEnumerator : public CBaseUnknown, public TInterface
{
private:
	TArray<TItem> m_aItems;
	sysint m_iNext;

	static IUnknown* GetItemUnknown (const CONNECTDATA& data)
	{
		return data.pUnk;
	}

	static IUnknown* GetItemUnknown (IConnectionPoint* pPoint)
	{
		return pPoint;
	}

public:
	IMP_BASE_UNKNOWN

	BEGIN_UNK_MAP
		UNK_INTERFACE(TInterface)
		*ppvObj = NULL;
	END_UNK_MAP

	TConnectionEnumerator (sysint iNext) : m_iNext(iNext)
	{
	}

	virtual ~TConnectionEnumerator ()
	{
		for(sysint i = 0; i < m_aItems.Length(); i++)
		{
			GetItemUnknown(m_aItems[i])->Release();
		}
	}

	static HRESULT Create (const TItem* pItems, sysint cItems, sysint iNext, TInterface** ppEnum)
	{
		HRESULT hr;
		TStackRef<TConnectionEnumerator> srEnum;

		CheckIf(NULL == ppEnum, E_POINTER);
		*ppEnum = NULL;
		srEnum.Attach(__new TConnectionEnumerator(iNext));
		CheckAlloc(srEnum);
		if(cItems)
		{
			Check(srEnum->m_aItems.Reserve(cItems));
		}
		for(sysint i = 0; i < cItems; i++)
		{
			Check(srEnum->m_aItems.Append(pItems[i]));
			GetItemUnknown(pItems[i])->AddRef();
		}
		*ppEnum = static_cast<TInterface*>(srEnum.Detach());
		hr = S_OK;

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP Next (ULONG cItems, TItem* pItems, ULONG* pcFetched)
	{
		ULONG cFetched = 0;
		if(pcFetched)
		{
			*pcFetched = 0;
		}
		if(!pItems || (!pcFetched && 1 != cItems))
		{
			return E_POINTER;
		}
		while(cFetched < cItems && m_iNext < m_aItems.Length())
		{
			pItems[cFetched] = m_aItems[m_iNext++];
			GetItemUnknown(pItems[cFetched])->AddRef();
			cFetched++;
		}
		if(pcFetched)
		{
			*pcFetched = cFetched;
		}
		return cFetched == cItems ? S_OK : S_FALSE;
	}

	IFACEMETHODIMP Skip (ULONG cItems)
	{
		ULONG cRemaining = static_cast<ULONG>(m_aItems.Length() - m_iNext);
		ULONG cSkipped = min(cItems, cRemaining);
		m_iNext += cSkipped;
		return cSkipped == cItems ? S_OK : S_FALSE;
	}

	IFACEMETHODIMP Reset ()
	{
		m_iNext = 0;
		return S_OK;
	}

	IFACEMETHODIMP Clone (TInterface** ppEnum)
	{
		const TItem* pItems;
		sysint cItems;
		m_aItems.GetData(&pItems, &cItems);
		return Create(pItems, cItems, m_iNext, ppEnum);
	}
};

template <class TSink>
HRESULT EnumConnectionMap (TMap<DWORD, TSink*>& connections, IEnumConnections** ppEnum)
{
	HRESULT hr;
	TArray<CONNECTDATA> items;
	const CONNECTDATA* pItems;
	sysint cItems;

	CheckIf(!ppEnum, E_POINTER);
	*ppEnum = NULL;
	if(connections.Length())
	{
		Check(items.Reserve(connections.Length()));
	}
	for(sysint i = 0; i < connections.Length(); i++)
	{
		CONNECTDATA item;
		item.pUnk = *connections.GetValuePtr(i);
		item.dwCookie = connections.GetKey(i);
		Check(items.Append(item));
	}

	items.GetData(&pItems, &cItems);
	hr = TConnectionEnumerator<IEnumConnections, CONNECTDATA>::Create(pItems, cItems, 0, ppEnum);

Cleanup:
	return hr;
}
