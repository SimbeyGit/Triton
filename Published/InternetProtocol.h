#pragma once

#include <objidl.h>

interface ISeekableStream;

// Shared host protocol. Keep the original virtual method order and calling convention.
interface __declspec(uuid("85B20095-3EDD-4e6b-8C39-549D39E23A74")) IInternetProtocolHandler : IUnknown
{
	virtual HRESULT CreateStream (PCWSTR pcwzUrl, DWORD grfPI, __deref_out ISeekableStream** ppstmData,
		__out HANDLE* phData, __out ULONG* pcbData, __out_ecount(cchMaxContentType) PWSTR pwzContentType, INT cchMaxContentType) = 0;
};

interface __declspec(uuid("F9649FDF-CEAB-40a1-9924-10C729F03284")) IInternetProtocolFactory : IUnknown
{
	virtual HRESULT RegisterProtocol (VOID) = 0;
	virtual HRESULT UnregisterProtocol (VOID) = 0;
};

interface __declspec(uuid("AE3037DE-FCA6-49d9-B5AE-14DE181F23E6")) IInternetProtocolHandlerEx : IInternetProtocolHandler
{
	virtual HRESULT CreateInternetProtocolFactory (const IID& clsid, __deref_out IInternetProtocolFactory** ppFactory) = 0;
	virtual HRESULT RegisterSubHandler (PCWSTR pcwzServer, IInternetProtocolHandler* pHandler) = 0;
	virtual HRESULT UnregisterSubHandler (PCWSTR pcwzServer) = 0;
};
