#pragma once

#include "Library\Core\Map.h"

struct GumboInternalNode;
class CTritonDomArena;
typedef TMap<ULONG_PTR, bool> TritonDisclosureStates;
typedef TMap<ULONG_PTR, UINT> TritonDialogView;

enum { TritonDialogClosed, TritonDialogNonmodal, TritonDialogFirstModal };

bool IsTritonDialog (const GumboInternalNode* node);
UINT TritonDialogPresentation (const GumboInternalNode* node, const TritonDialogView* view);
PCSTR TritonDialogOpenAttribute (const GumboInternalNode* node, const TritonDialogView* view);

bool IsTritonDetails (const GumboInternalNode* node);
bool IsTritonSummary (const GumboInternalNode* node);
const GumboInternalNode* TritonSummary (const GumboInternalNode* details);
PCSTR TritonDetailsGroup (const GumboInternalNode* details);
bool TritonDetailsOpen (const GumboInternalNode* details, const TritonDisclosureStates* states);
UINT LoadTritonDetailsLabel (PWSTR text, UINT capacity);
HRESULT ProjectTritonDisclosureStates (const GumboInternalNode* root, const TritonDisclosureStates* overrides,
	TritonDisclosureStates& states);

// Edits publish all affected open attributes together. The stage restores the old vectors on failure.
class CTritonAuthoredDisclosures
{
	struct Change;
	TArray<Change*> m_changes;
	CTritonDomArena* m_arena;
	bool m_committed;

	HRESULT Walk (GumboInternalNode* node, TNamedMap<CHAR, const GumboInternalNode*>& groups,
		const GumboInternalNode* incoming, bool seed, const TMap<ULONG_PTR, bool>* incumbent);
	HRESULT Close (GumboInternalNode* node);

public:
	CTritonAuthoredDisclosures (CTritonDomArena* arena);
	~CTritonAuthoredDisclosures ();
	HRESULT Stage (GumboInternalNode* root, const GumboInternalNode* opening = NULL,
		const GumboInternalNode* incoming = NULL, const TMap<ULONG_PTR, bool>* incumbent = NULL);
	VOID Commit ();
};
