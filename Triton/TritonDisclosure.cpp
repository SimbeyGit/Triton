#include <windows.h>
#include "Library\Core\Check.h"
#include "Gumbo/gumbo.h"
#include "TritonDisclosure.h"
#include "TritonDisclosureResources.h"

UINT LoadTritonDetailsLabel (PWSTR text, UINT capacity)
{
	static const WCHAR fallback[] = L"Details";
	HMODULE module = NULL;
	INT length = 0;
	if(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		fallback, &module))
	{
		length = LoadStringW(module, IDS_TRITON_DETAILS_LABEL, text, capacity);
	}
	if(!length && capacity >= ARRAYSIZE(fallback))
	{
		CopyMemory(text, fallback, sizeof(fallback));
		length = ARRAYSIZE(fallback) - 1;
	}
	return length;
}

static bool HasTag (const GumboNode* node, GumboTag tag)
{
	return node && GUMBO_NODE_ELEMENT == node->type &&
		GUMBO_NAMESPACE_HTML == node->v.element.tag_namespace && tag == node->v.element.tag;
}

bool IsTritonDialog (const GumboNode* node)
{
	return HasTag(node, GUMBO_TAG_DIALOG);
}

UINT TritonDialogPresentation (const GumboNode* node, const TritonDialogView* view)
{
	UINT mode = TritonDialogClosed;
	if(IsTritonDialog(node))
	{
		if(!view || S_OK != view->Find(reinterpret_cast<ULONG_PTR>(node), &mode))
		{
			mode = gumbo_get_attribute(&node->v.element.attributes, "open") ? TritonDialogNonmodal : TritonDialogClosed;
		}
	}
	return mode;
}

PCSTR TritonDialogOpenAttribute (const GumboNode* node, const TritonDialogView* view)
{
	UINT mode;
	if(IsTritonDialog(node))
	{
		if(view && S_OK == view->Find(reinterpret_cast<ULONG_PTR>(node), &mode))
		{
			return mode ? "" : NULL;
		}
		const GumboAttribute* open = gumbo_get_attribute(&node->v.element.attributes, "open");
		if(open)
		{
			return open->value;
		}
	}
	return NULL;
}

bool IsTritonDetails (const GumboNode* node)
{
	return HasTag(node, GUMBO_TAG_DETAILS);
}

bool IsTritonSummary (const GumboNode* node)
{
	return HasTag(node, GUMBO_TAG_SUMMARY);
}

const GumboNode* TritonSummary (const GumboNode* details)
{
	if(IsTritonDetails(details))
	{
		const GumboVector& children = details->v.element.children;
		for(UINT i = 0; i < children.length; ++i)
		{
			const GumboNode* child = static_cast<const GumboNode*>(children.data[i]);
			if(IsTritonSummary(child))
			{
				return child;
			}
		}
	}
	return NULL;
}

PCSTR TritonDetailsGroup (const GumboNode* details)
{
	const GumboAttribute* name = IsTritonDetails(details) ?
		gumbo_get_attribute(&details->v.element.attributes, "name") : NULL;
	return name && *name->value ? name->value : NULL;
}

bool TritonDetailsOpen (const GumboNode* details, const TritonDisclosureStates* states)
{
	bool open;
	if(states && S_OK == states->Find(reinterpret_cast<ULONG_PTR>(details), &open))
	{
		return open;
	}
	return IsTritonDetails(details) && gumbo_get_attribute(&details->v.element.attributes, "open");
}

static HRESULT ProjectStates (const GumboNode* node, const TritonDisclosureStates* overrides,
	TNamedMap<CHAR, bool>& groups, TritonDisclosureStates& states)
{
	HRESULT hr = S_OK;
	if(GUMBO_NODE_ELEMENT == node->type)
	{
		if(IsTritonDetails(node))
		{
			bool open = TritonDetailsOpen(node, overrides);
			PCSTR name = TritonDetailsGroup(node);
			if(open && name)
			{
				if(groups.GetKeyPtr(name))
				{
					open = false;
				}
				else
				{
					Check(groups.Add(name, true));
				}
			}
			Check(states.Add(reinterpret_cast<ULONG_PTR>(node), open));
		}
		const GumboVector& children = node->v.element.children;
		for(UINT i = 0; i < children.length; ++i)
		{
			Check(ProjectStates(static_cast<const GumboNode*>(children.data[i]), overrides, groups, states));
		}
	}

Cleanup:
	return hr;
}

HRESULT ProjectTritonDisclosureStates (const GumboNode* root, const TritonDisclosureStates* overrides,
	TritonDisclosureStates& states)
{
	TNamedMap<CHAR, bool> groups(strcmp);
	return ProjectStates(root, overrides, groups, states);
}
