#pragma once

HRESULT TritonTypeInfoCount (UINT* count);
HRESULT TritonTypeInfo (REFGUID type, UINT index, ITypeInfo** result);
HRESULT TritonDispatchNames (REFGUID type, REFIID iid, LPOLESTR* names, UINT count, DISPID* ids);
HRESULT TritonDispatchInvoke (IUnknown* object, const IID* interfaces, UINT count, DISPID member, REFIID iid, WORD flags,
	DISPPARAMS* arguments, VARIANT* result, EXCEPINFO* exception, UINT* argumentError);

template <typename Interface>
HRESULT TritonDispatchInvoke (Interface* object, DISPID member, REFIID iid, WORD flags, DISPPARAMS* arguments,
	VARIANT* result, EXCEPINFO* exception, UINT* argumentError)
{
	return TritonDispatchInvoke(object, &__uuidof(Interface), 1, member, iid, flags, arguments, result, exception, argumentError);
}
