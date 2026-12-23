#pragma once

class CTritonPrintSnapshot;
struct TritonPrintSheet;
class CTritonPrintManagerSession;

HRESULT OpenTritonPrintManager (HWND owner, CTritonPrintSnapshot* snapshot, const TritonPrintSheet& initialSheet,
	BSTR name, const FLOAT* margins, CTritonPrintManagerSession** session);
HRESULT PollTritonPrintManager (CTritonPrintManagerSession* session, bool& fallback);
VOID CloseTritonPrintManager (CTritonPrintManagerSession* session);
