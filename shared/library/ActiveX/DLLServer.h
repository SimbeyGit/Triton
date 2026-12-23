#pragma once

class CDLLServer
{
public:
	static CDLLServer* m_pThis;

	volatile LONG m_cReferences;
	HMODULE m_hModule;

public:
	CDLLServer ();
	virtual ~CDLLServer ();

	virtual BOOL Main (HINSTANCE hInstance, DWORD dwReason, PVOID pvReserved);
};

VOID DLLAddRef (VOID);
VOID DLLRelease (VOID);
