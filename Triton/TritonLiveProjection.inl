// Only the admitted script bridge may start a deferred live batch.
HRESULT CTritonDocument::BeginLiveEdit ()
{
	if(!InScript() || !m_srDomOwner || !m_srDomOwner->guard || !AllowScriptDefault())
	{
		return E_ACCESSDENIED;
	}
	return PrepareLiveEdit();
}

bool CTritonDocument::IsNativeDomActive () const
{
	return m_dwThread == GetCurrentThreadId() && !m_retiringListeners && !m_fDesignMode &&
		!m_fEditing && !m_srMarkupOwner && m_pControl && m_pControl->m_srDocument == this &&
		m_pControl->m_nDocumentLoad && !m_pControl->m_srPendingDocument &&
		READYSTATE_COMPLETE == m_pControl->m_eDocumentState && m_pControl->IsBrowserVisible() &&
		!m_pControl->IsFrameContext() && !m_pControl->m_modeChanges && !m_pControl->m_fChangingActivation;
}

bool CTritonDocument::CanWriteNativeDom () const
{
	// Reentry from this document's script cannot use the native write path.
	// An idle runtime and activity in unrelated documents are immaterial.
	return IsNativeDomActive() && !InScript() && m_srDomOwner && !m_srDomOwner->guard;
}

HRESULT CTritonDocument::ProjectNativeEdit (CTritonDomMoves& moves)
{
	HRESULT hr;
	// Publication can release retired listeners and reenter the host even
	// when the caller holds only an element reference.
	TStackRef<CTritonDocument> self(this);
	const bool first = !m_authoredRoot;
	CheckIf(!CanWriteNativeDom(), E_ACCESSDENIED);
	Check(PrepareLiveEdit());
	hr = ProjectLiveEdit(moves);
	if(FAILED(hr) && first)
	{
		m_srDomOwner->metrics.allocated -= m_srDomOwner->authoredBytes;
		m_srDomOwner->authoredBytes = 0;
		m_authoredRoot.Clear();
	}

Cleanup:
	return hr;
}

HRESULT CTritonDocument::PrepareLiveEdit ()
{
	HRESULT hr = S_OK;
	CTritonTextContent* content = m_srTextContent;
	CheckIf(m_fDesignMode || m_fEditing || m_fDirty || m_undo.Length() || m_redo.Length() ||
		!m_pControl || m_pControl->m_srDocument != this || m_pControl->m_fChangingActivation ||
		m_pControl->m_fUpdatingViewport || m_pControl->m_srViewportResources, E_ACCESSDENIED);
	CheckIf(!content || content->FrameCount() || (content->Resources() && !content->Resources()->Finished()), E_ACCESSDENIED);
	if(!m_authoredRoot)
	{
		sysint root = content->FindDomElement(content->DomTree()->root);
		CheckIf(root < 0, E_UNEXPECTED);
		const TritonStyledElement& entry = content->GetElement(root);
		SIZE_T reserve = 16 + sizeof(WCHAR) * (entry.cbMarkupEnd - entry.cbMarkupStart);
		CheckIf(m_srDomOwner->guard && !m_srDomOwner->guard->permit(m_srDomOwner->guard->context, reserve), E_ABORT);
		Check(content->GetElementMarkup(root, &m_authoredRoot));
		m_srDomOwner->authoredBytes = 16 + SysStringByteLen(m_authoredRoot);
		m_srDomOwner->metrics.allocated += m_srDomOwner->authoredBytes;
	}

Cleanup:
	return hr;
}

HRESULT CTritonDocument::UpdateLiveAttribute (CTritonDomArena* arena, sysint index, PCSTR name, PCSTR before,
	PCSTR after, UINT length, const CMemoryStream& tag)
{
	HRESULT hr = S_FALSE;
	CTritonTextContent* content = m_srTextContent;
	TStackRef<CTritonControl> control(m_pControl);
	bool width = false;
	bool resize = !strcmp(name, "style");
	TritonCssLength size = {};
	ULONG available;
	CheckIf(!content || !control || control->m_srDocument != this || content->DomArena() != arena ||
		!m_authoredRoot || !arena->owner->guard || !InScript() || m_fEditing || m_fDesignMode ||
		index < 0 || index >= content->ElementCount(), E_ABORT);
	TritonStyledElement& entry = content->m_aElements[index];
	if(resize)
	{
		// Limit the shortcut to ordinary boxes. Replaced elements, controls,
		// special flow and tables use the complete projection.
		CheckIfIgnore((GUMBO_TAG_DIV != entry.tag && GUMBO_TAG_P != entry.tag && GUMBO_TAG_SECTION != entry.tag &&
			GUMBO_TAG_ARTICLE != entry.tag && GUMBO_TAG_SPAN != entry.tag) ||
			(CssBlock != entry.style.display && !IsCssItemContainer(entry.style.display)), S_FALSE);
		CheckIfIgnore(!CTritonCssSheet::LocalSize(before, after, length, content->m_dependencies,
			entry.style, width, size), S_FALSE);
	}
	else
	{
		CheckIfIgnore(strncmp(name, SLP("data-")) || (content->m_dependencies & TritonDataAttribute), S_FALSE);
	}
	CMemoryStream& markup = content->m_stmMarkup;
	CheckIf(entry.cbInnerStart > markup.DataRemaining() || entry.cbInnerStart - entry.cbMarkupStart != tag.DataRemaining() ||
		!arena->Permitted(), E_ABORT);
	// No allocation or outgoing call between the last guard and publication.
	m_fEditing = true;
	CopyMemory(markup.GetWritePtr(&available) - markup.DataRemaining() + entry.cbMarkupStart,
		tag.GetReadPtr(), tag.DataRemaining());
	++m_nRevision;
	if(resize)
	{
		if(width)
			entry.style.width = size;
		else
			entry.style.height = size;
		++arena->owner->metrics.localSizes;
		control->m_renderer.InvalidateLayout();
		control->ResetEditCaret();
		control->NotifyAccessibility(TritonAccessibleText | TritonAccessibleSelection);
		control->InvalidatePresentation();
		control->CancelSelectionDrag();
	}
	else
		++arena->owner->metrics.retainedLayouts;
	m_fEditing = false;
	hr = S_OK;

Cleanup:
	return hr;
}

class CTritonLiveProjection : public ITritonProjectionStage
{
	CTritonDomMoves& moves;
	CTritonLiveProjection& operator= (const CTritonLiveProjection&);

public:
	TArray<sysint> mapping;
	ULONG nextId;

	CTritonLiveProjection (CTritonDomMoves& changes, ULONG id) : moves(changes), nextId(id)
	{
	}

	virtual HRESULT Prepare (const CTritonTextContent* previous, CTritonTextContent* staged);
};

HRESULT CTritonLiveProjection::Prepare (const CTritonTextContent* previous, CTritonTextContent* staged)
{
	HRESULT hr;
	CTritonDomArena* arena = previous->DomArena();
	TMap<ULONG_PTR, sysint> positions;
	Check(mapping.Resize(previous->ElementCount()));
	for(sysint i = 0; i < staged->ElementCount(); ++i)
	{
		CheckIf(!arena->Permitted(), E_ABORT);
		Check(positions.Add(reinterpret_cast<ULONG_PTR>(staged->GetElement(i).node), i));
		staged->SetEditId(i, 0);
	}
	for(sysint i = 0; i < mapping.Length(); ++i)
	{
		CheckIf(!arena->Permitted(), E_ABORT);
		mapping[i] = -1;
		if(S_OK == positions.Find(reinterpret_cast<ULONG_PTR>(previous->GetElement(i).node), &mapping[i]))
		{
			staged->SetEditId(mapping[i], previous->GetElement(i).editId);
		}
	}
	for(sysint i = 0; i < staged->ElementCount(); ++i)
	{
		if(!staged->GetElement(i).editId)
		{
			CheckIf(nextId >= LONG_MAX, HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
			staged->SetEditId(i, ++nextId);
		}
	}
	CheckIf(!arena->Permitted(), E_ABORT);
	Check(previous->CopyLiveFormState(*staged, mapping));
	CheckIf(!arena->Permitted(), E_ABORT);
	Check(moves.Prepare(staged));
	if(previous->Forms() && staged->Forms())
	{
		for(sysint i = 0; i < previous->Forms()->ControlCount(); ++i)
		{
			const TritonFormControl& old = previous->Forms()->Control(i);
			if(old.kind == TritonFormControl::Select && mapping[old.element] >= 0)
			{
				TritonFormControl& field = staged->Forms()->Control(staged->GetElement(mapping[old.element]).iField);
				if(!field.fMultiple && (old.fMultiple || field.choices.Length() != old.choices.Length()))
				{
					const sysint selected = old.fMultiple ? -1 : old.SelectedOption();
					const sysint element = selected < 0 ? -1 : old.choices[selected]->element;
					field.ReconcileChoices(old, element < 0 ? -1 : mapping[element]);
				}
			}
		}
	}

Cleanup:
	return hr;
}

HRESULT CTritonDocument::ProjectLiveEdit (CTritonDomMoves& moves)
{
	HRESULT hr;
	TStackRef<CTritonDocument> next;
	TStackRef<CTritonTextContent> previous(m_srTextContent);
	TStackRef<CTritonControl> control(m_pControl);
	CTritonDomArena* arena = previous->DomArena();
	CTritonLiveProjection projection(moves, m_nextEditNode);
	TritonBoundaryChange change;
	TritonCssPointerTargets targets = previous->ResolvePointerTargets(m_pointerState);
	ULONG revision = m_nRevision;
	ULONG_PTR generation = control->m_nDocumentLoad;
	const ULONG domGeneration = m_domGeneration;
	LARGE_INTEGER start;
	LARGE_INTEGER finish;
	LARGE_INTEGER frequency;
	QueryPerformanceCounter(&start);
	m_fEditing = true;
	CheckIf(!arena->Permitted(), E_ABORT);
	next.Attach(__new CTritonDocument);
	CheckAlloc(next);
	next->m_viewWidth = m_viewWidth;
	next->m_viewHeight = m_viewHeight;
	Check(CopyBstr(m_bstrUrl, &next->m_bstrUrl));
	Check(next->ReadMetadata(previous->DomTree(), previous->Resources(), m_bstrFallbackBase, arena, false, true,
		&targets, &m_disclosureView, previous, &m_dialogView, &projection));
	CTritonTextContent* staged = next->m_srTextContent;
	CheckIf(staged->Markup().DataRemaining() > TRITON_MAX_INPUT_BYTES, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	staged->SetPointerState(m_pointerState);
	change = BoundaryDifference(previous->Markup(), staged->Markup());
	Check(PrepareBoundaries(*next, projection.mapping, &change, 1));
	CheckIf(!arena->Permitted(), E_ABORT);
	SIZE_T payload = staged->ProjectionPayload();
	SIZE_T overlap = previous->ProjectionPayload() + payload;
	CheckIf(!arena->FitsProjection(overlap), HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
	arena->owner->metrics.projectionPeak = max(arena->owner->metrics.projectionPeak, overlap);
	arena->owner->metrics.projectionVolume += payload;
	CheckIf(control != m_pControl || generation != control->m_nDocumentLoad || domGeneration != m_domGeneration ||
		revision != m_nRevision || m_srTextContent != static_cast<CTritonTextContent*>(previous) || !arena->Permitted(), E_ABORT);
	m_nextEditNode = projection.nextId;
	PublishEdit(next, projection.mapping, NULL, 0, previous->GetTextLength(), NULL, NULL, true, &change, 1,
		NULL, -1, -1, NULL, NULL, NULL, NULL, &moves, true);
	++arena->owner->metrics.projections;
	arena->owner->metrics.projectionHeld = payload;

Cleanup:
	m_fEditing = false;
	QueryPerformanceCounter(&finish);
	QueryPerformanceFrequency(&frequency);
	arena->owner->metrics.projectionTime += (finish.QuadPart - start.QuadPart) * 1000000 / frequency.QuadPart;
	return hr;
}
