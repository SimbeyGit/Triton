// One lowercase custom scheme and one simple authority. No URL normalization,
// DNS, installed protocol lookup, or fallback from a denied package.
static bool PackageRoot (BSTR root, UINT length)
{
	UINT colon = 0;
	while(colon < length && root[colon] != L':')
	{
		if(root[colon] >= L'A' && root[colon] <= L'Z')
		{
			return false;
		}
		++colon;
	}
	if(length < colon + 5 || root[colon + 1] != L'/' || root[colon + 2] != L'/' ||
		root[length - 1] != L'/' || !IsTritonCustomScheme(root, colon))
	{
		return false;
	}
	UINT first = colon + 3;
	if(length - first - 1 > 63 || root[first] == L'-' || root[length - 2] == L'-')
	{
		return false;
	}
	for(UINT i = first; i < length - 1; ++i)
	{
		WCHAR ch = root[i];
		if(!((ch >= L'a' && ch <= L'z') || (ch >= L'0' && ch <= L'9') || ch == L'-'))
		{
			return false;
		}
	}
	return true;
}

static bool PackageName (PCWSTR root, UINT prefix, PCWSTR name, bool directory)
{
	if(!name || wcsncmp(name, root, prefix))
	{
		return false;
	}
	bool start = true;
	for(UINT i = prefix; i < ScriptPolicy::Location; ++i)
	{
		WCHAR ch = name[i];
		if(!ch)
		{
			return !start || directory;
		}
		if((ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z') || (ch >= L'0' && ch <= L'9') ||
			ch == L'_' || ch == L'-' || (!start && (ch == L'.' || ch == L'/')))
		{
			start = ch == L'/';
		}
		else
		{
			return false;
		}
	}
	return false;
}

static bool ResolvePackage (PCWSTR root, UINT prefix, BSTR document, BSTR base, PCSTR src, PWSTR name)
{
	if(!PackageName(root, prefix, document, true) || !PackageName(root, prefix, base, true) || !*src ||
		SysStringLen(document) >= ScriptPolicy::Location || SysStringLen(base) >= ScriptPolicy::Location ||
		TStrCchChr(document, SysStringLen(document), L'\0') || TStrCchChr(base, SysStringLen(base), L'\0'))
	{
		return false;
	}
	UINT length = 0;
	if(!StrChrA(src, ':'))
	{
		length = static_cast<UINT>(StrRChrW(base, NULL, L'/') - base) + 1;
		CopyMemory(name, base, sizeof(WCHAR) * length);
	}
	for(; *src; ++src)
	{
		if(length >= ScriptPolicy::Location - 1 || static_cast<BYTE>(*src) > 127)
		{
			return false;
		}
		name[length++] = *src;
	}
	name[length] = 0;
	return PackageName(root, prefix, name, false);
}

bool CTritonScript::Permit (HRESULT result)
{
	if(!Authorized())
	{
		return Latch(TritonScriptClosed);
	}
	return Native(result) && S_OK == result;
}

bool CTritonScript::AuthorizeSource (Queue& queue, PCWSTR location, PCWSTR text, UINT units, CScriptCollectionTimer* trace)
{
	CScriptStartupTimer timer(document->m_scriptStartup.authorize);
	// Execution-time reauthorization stays outside collection.
	if(trace)
	{
		trace->Next(TritonCollectAuthorize);
	}
	HRESULT hr = queue.resources->Authorize(status.load, location, text, units);
	if(trace)
	{
		trace->Next(TritonCollectPackage);
	}
	return Permit(hr);
}

bool CTritonScript::Authorize (Queue& queue, Source& item, bool execute, CScriptCollectionTimer* trace)
{
	if(execute)
	{
		for(UINT i = 0; i <= item.hops; ++i)
		{
			if(!Authorized() || !AuthorizeSource(queue, item.route[i], NULL, 0))
			{
				return false;
			}
		}
	}
	BSTR text = queue.sources[item.payload].text;
	if(!text || !Authorized() || !AuthorizeSource(queue, item.route[item.hops], text, SysStringLen(text), trace))
	{
		return false;
	}
	CTritonResources* resources = document->GetTextContent()->Resources();
	return (resources && resources->CheckResponseBudget(queue.reads, queue.fetched)) ||
		Latch(TritonScriptQuota);
}

bool CTritonScript::Decode (Queue& queue, Source& item, PCSTR bytes, UINT length)
{
	if(length > limits.source * 2)
	{
		return Latch(TritonScriptQuota);
	}
	int units = length ? MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes, length, NULL, 0) : 0;
	if(length && (!units || memchr(bytes, 0, length)))
	{
		return false;
	}
	const UINT charge = units * sizeof(WCHAR);
	if(charge > limits.source || charge > limits.totalSource - queue.total)
	{
		return Latch(TritonScriptQuota);
	}
	queue.total += charge;
	return Native(TritonUtf8ToBstr(bytes, length, &item.text));
}

bool CTritonScript::OpenPackage (Queue& queue, CScriptCollectionTimer& trace)
{
	TStackRef<ITritonScriptPackageOrigin> origin;
	CStackBSTR root;
	queue.queried = true;
	if(!site || !Authorized())
	{
		return false;
	}
	trace.Next(TritonCollectQueryOrigin);
	HRESULT hr = site.QueryInterface(&origin);
	trace.Next(TritonCollectPackage);
	if(!Permit(hr) || !origin)
	{
		return false;
	}
	trace.Next(TritonCollectCopyRoot);
	hr = origin->CopyPackageRoot(status.load, &root);
	trace.Next(TritonCollectPackage);
	bool granted = Permit(hr);
	origin.Release();
	UINT length = root.Length();
	if(!Authorized() || !granted || !length || length >= ARRAYSIZE(queue.root) ||
		SysStringByteLen(root) != length * sizeof(WCHAR) || !PackageRoot(root, length))
	{
		return false;
	}
	CopyMemory(queue.root, static_cast<BSTR>(root), (length + 1) * sizeof(WCHAR));
	queue.prefix = length;
	if(!Authorized())
	{
		return false;
	}
	trace.Next(TritonCollectQueryResources);
	hr = site.QueryInterface(&queue.resources);
	trace.Next(TritonCollectPackage);
	if(!Permit(hr))
	{
		queue.resources.Release();
		return false;
	}
	return queue.resources && Authorized();
}

bool CTritonScript::Fetch (Queue& queue, Source& item, PCSTR location, CScriptCollectionTimer& trace)
{
	if((!queue.queried && !OpenPackage(queue, trace)) || !queue.resources || !Authorized())
	{
		return false;
	}
	BSTR base = document->m_bstrBaseUrl ? static_cast<BSTR>(document->m_bstrBaseUrl) : static_cast<BSTR>(document->m_bstrUrl);
	if(!ResolvePackage(queue.root, queue.prefix, document->m_bstrUrl, base, location, item.route[0]))
	{
		return false;
	}
	CMemoryStream buffer;
	BYTE* utf8 = NULL;
	for(;;)
	{
		PCWSTR url = item.route[item.hops];
		for(UINT i = 0; i < item.hops; ++i)
		{
			if(CSTR_EQUAL == CompareStringOrdinal(item.route[i], -1, url, -1, FALSE))
			{
				return false;
			}
		}
		if(!Authorized() || !AuthorizeSource(queue, url, NULL, 0, &trace))
		{
			return false;
		}
		// Cache only authenticated final responses, keyed by exact URL within
		// this startup. Recheck content even on a hit and charge each use.
		for(UINT i = 0; i < queue.count; ++i)
		{
			Source& prior = queue.sources[i];
			if(prior.accepted && prior.route[0][0] &&
				CSTR_EQUAL == CompareStringOrdinal(prior.route[prior.hops], -1, url, -1, FALSE))
			{
				item.payload = prior.payload;
				UINT charge = queue.sources[item.payload].text.Length() * sizeof(WCHAR);
				if(charge > limits.totalSource - queue.total)
				{
					return Latch(TritonScriptQuota);
				}
				queue.total += charge;
				return Authorize(queue, item, false, &trace);
			}
		}
		if(++queue.reads > ScriptPolicy::Reads)
		{
			return Latch(TritonScriptQuota);
		}
		CTritonResources* resources = document->GetTextContent()->Resources();
		UINT available = 0;
		if(!resources || !resources->CheckResponseBudget(queue.reads, queue.fetched, &available) || !available)
		{
			return Latch(TritonScriptQuota);
		}
		const UINT capacity = min(available, limits.source);
		if(!utf8 && (!Native(buffer.Reserve(limits.source)) || !Native(buffer.WriteAdvance(&utf8, limits.source))))
		{
			return false;
		}
		UINT length = 0;
		TritonScriptResponse kind = TritonScriptUnsupported;
		WCHAR redirect[ScriptPolicy::Location] = {0};
		if(!Authorized())
		{
			return false;
		}
		{
			CScriptStartupTimer timer(document->m_scriptStartup.readScript);
			trace.Next(TritonCollectRead);
			HRESULT hr = queue.resources->ReadScript(status.load, url, utf8, capacity,
				&length, redirect, ARRAYSIZE(redirect), &kind);
			trace.Next(TritonCollectPackage);
			if(!Permit(hr))
			{
				return false;
			}
		}
		if(length > capacity || length > limits.totalSource - queue.fetched)
		{
			return Latch(TritonScriptQuota);
		}
		queue.fetched += length;
		if(TritonScriptClassicUtf8 == kind && !*redirect)
		{
			trace.Next(TritonCollectPackageDecode);
			bool decoded = Decode(queue, item, reinterpret_cast<PCSTR>(utf8), length);
			trace.Next(TritonCollectPackage);
			return decoded && Authorize(queue, item, false, &trace);
		}
		if(TritonScriptRedirect != kind || length || item.hops == ScriptPolicy::Redirects ||
			!PackageName(queue.root, queue.prefix, redirect, false))
		{
			return false;
		}
		CopyMemory(item.route[++item.hops], redirect, sizeof(redirect));
	}
}

static bool ScriptElement (const TritonStyledElement& entry)
{
	if(!entry.node || entry.nameSpace != GUMBO_NAMESPACE_HTML)
	{
		return false;
	}
	const GumboNode* parent = entry.node->parent;
	while(parent && GUMBO_NODE_ELEMENT == parent->type && parent->v.element.tag_namespace == GUMBO_NAMESPACE_HTML &&
		parent->v.element.tag != GUMBO_TAG_TEMPLATE)
	{
		parent = parent->parent;
	}
	return parent && GUMBO_NODE_DOCUMENT == parent->type;
}

static bool ClassicScript (const TritonStyledElement& entry)
{
	if(GUMBO_TAG_SCRIPT != entry.tag || !ScriptElement(entry))
	{
		return false;
	}
	const GumboVector& attrs = entry.node->v.element.attributes;
	const GumboAttribute* type = gumbo_get_attribute(&attrs, "type");
	const GumboAttribute* language = gumbo_get_attribute(&attrs, "language");
	return !gumbo_get_attribute(&attrs, "async") && !gumbo_get_attribute(&attrs, "defer") &&
		(!type || !*type->value || !lstrcmpiA(type->value, "text/javascript") || !lstrcmpiA(type->value, "application/javascript")) &&
		(!language || !*language->value || !lstrcmpiA(language->value, "JavaScript"));
}

bool CTritonScript::Collect (Queue& queue)
{
	CScriptStartupTimer timer(document->m_scriptStartup.collect);
#ifdef TRITON_TRACE_SCRIPT_COLLECTION
	CScriptCollectionTimer trace(document->m_scriptCollection, m.frequency);
#else
	CScriptCollectionTimer trace;
#endif
	TStackRef<CTritonTextContent> content(document->GetTextContent());
	for(sysint i = 0; i < content->ElementCount() && Authorized(); ++i)
	{
		trace.Visit(i);
		const TritonStyledElement& entry = content->GetElement(i);
		// Keep ordinary elements in one scan interval without per-node clock calls.
		if(GUMBO_TAG_SCRIPT != entry.tag)
		{
			continue;
		}
		trace.Next(TritonCollectClassify);
		if(!ClassicScript(entry))
		{
			trace.Next(TritonCollectScan);
			continue;
		}
		const GumboAttribute* src = gumbo_get_attribute(&entry.node->v.element.attributes, "src");
		if(queue.count == limits.scripts)
		{
			return Latch(TritonScriptQuota);
		}
		Source& item = queue.sources[queue.count];
		item.payload = queue.count;
		item.hops = 0;
		item.route[0][0] = 0;
		if(src)
		{
			trace.Next(TritonCollectPackage);
			item.accepted = Fetch(queue, item, src->value, trace);
		}
		else
		{
			trace.Next(TritonCollectInlineDecode);
			PCSTR bytes = reinterpret_cast<PCSTR>(content->Markup().GetReadPtr()) + entry.cbInnerStart;
			item.accepted = Decode(queue, item, bytes, entry.cbInnerEnd - entry.cbInnerStart);
		}
		trace.Next(TritonCollectScan);
		++queue.count;
	}
	return Authorized();
}

// Restricted inline handler grammar. Never splice an attribute into JS
// source. Only direct calls to a named own data property are recognized.
static bool HandlerName (PCSTR text, PWSTR name, UINT& size, bool& cancel)
{
	cancel = !strncmp(text, "return ", StaticLength("return "));
	if(cancel)
	{
		text += StaticLength("return ");
	}
	size = 0;
	if(cancel && (!strcmp(text, "false") || !strcmp(text, "false;")))
	{
		return true;
	}
	for(; *text && *text != '('; ++text)
	{
		if(size == ScriptPolicy::HandlerName || !((*text >= 'A' && *text <= 'Z') || (*text >= 'a' && *text <= 'z') ||
			*text == '_' || *text == '$' || (size && *text >= '0' && *text <= '9')))
		{
			return false;
		}
		name[size++] = *text;
	}
	return size && (!strcmp(text, "(event)") || !strcmp(text, "(event);") || !strcmp(text, "()") || !strcmp(text, "();"));
}

bool CTritonScript::Handlers ()
{
	TStackRef<CTritonTextContent> content(document->GetTextContent());
	for(sysint i = 0; i < content->ElementCount() && Authorized(); ++i)
	{
		const TritonStyledElement& entry = content->GetElement(i);
		if(!entry.node || !entry.editId)
		{
			continue;
		}
		const GumboVector& attrs = entry.node->v.element.attributes;
		for(UINT j = 0; j < attrs.length && Authorized(); ++j)
		{
			const GumboAttribute* attr = static_cast<const GumboAttribute*>(attrs.data[j]);
			if(strncmp(attr->name, "on", 2) || !ScriptElement(entry))
			{
				continue;
			}
			WCHAR name[ScriptPolicy::HandlerName];
			UINT size;
			bool cancel;
			if(!HandlerName(attr->value, name, size, cancel))
			{
				continue;
			}
			WCHAR type[32];
			int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, attr->name + 2, -1, type, ARRAYSIZE(type));
			if(!units)
			{
				continue;
			}
			CStackBSTR key(type, units - 1);
			if(!key)
			{
				return Latch(TritonScriptMemory);
			}
			if(!EventName(key))
			{
				continue;
			}
			const bool windowLoad = entry.tag == GUMBO_TAG_BODY && !lstrcmpW(type, L"load");
			JsRef args[] = {m.global, Wrap(windowLoad ? TritonWindowEventTarget : entry.editId), String(key), NULL, NULL};
			JsRef result;
			if(!Live() || !Engine(JsPointerToString(name, size, &args[3])) || !Engine(JsIntToNumber(cancel, &args[4])) ||
				!Engine(JsCallFunction(m.resolver, args, ARRAYSIZE(args), &result)))
			{
				return false;
			}
		}
	}
	return Authorized();
}

HRESULT CTritonScript::DispatchWindow (CTritonDomEvent& event)
{
	HRESULT hr;
	TArray<TritonEventTarget> path;
	TStackRef<IHTMLWindow2> window;
	TritonEventTarget target = {TritonWindowEventTarget, NULL};
	Check(document->get_parentWindow(&window));
	target.object = window;
	Check(path.Append(target));
	CheckIfIgnore(!Authorized(), E_ABORT);
	hr = document->DomEvents().Dispatch(event, path);

Cleanup:
	return hr;
}

bool CTritonScript::Ready ()
{
	CTritonDomEvent ready(L"DOMContentLoaded", TritonEventNative, true, false);
	CTritonDomEvent load(L"load", TritonEventNative, false, false);
	CTritonDomEvent interactive(L"readystatechange", TritonEventNative, false, false);
	CTritonDomEvent complete(L"readystatechange", TritonEventNative, false, false);
	m.readiness = 1;
	if(!Native(document->DispatchDomEvent(-1, interactive)) || !Native(document->DispatchDomEvent(-1, ready)))
	{
		return false;
	}
	m.readiness = 2;
	return Native(document->DispatchDomEvent(-1, complete)) && Native(DispatchWindow(load));
}

VOID CTritonScript::RunStartup ()
{
	TritonScriptStartupTiming& phases = document->m_scriptStartup;
	CScriptStartupTimer startup(phases.startup);
	LONGLONG start = ClockTicks();
	if(Open())
	{
		// Policy calls can synchronously revoke the load. Keep the runtime
		// alive until the queue and the optional host service have unwound.
		m.startupStart = start;
		m.watchdogEnd = start + limits.watchdogMs * m.frequency / 1000;
		Queue* queue = __new Queue;
		m.checking = true;
		if(!queue)
		{
			Latch(TritonScriptMemory);
		}
		else
		{
			CScriptStartupTimer timer(phases.configure);
			ConfigureData();
		}
		if(queue && Authorized() && Collect(*queue))
		{
			m.checking = false;
			bool installed;
			{
				CScriptStartupTimer timer(phases.bindings);
				installed = Turn(Bindings, NULL, NULL, 0, NULL, 0);
			}
			if(installed)
			{
				for(UINT i = 0; i < queue->count && Authorized(); ++i)
				{
					Source& item = queue->sources[i];
					bool external = 0 != item.route[0][0];
					m.checking = true;
					bool run = item.accepted && (!external || Authorize(*queue, item, true));
					m.checking = false;
					if(run && Authorized())
					{
						CScriptStartupTimer timer(phases.scripts);
						Turn(external ? External : Inline, NULL, queue->sources[item.payload].text, i + 1, NULL, 0);
					}
				}
				if(Authorized())
				{
					CScriptStartupTimer timer(phases.ready);
					Ready();
				}
			}
		}
		m.checking = true;
		__delete queue;
		m.checking = false;
		if(!Authorized())
		{
			Latch(TritonScriptClosed);
		}
		m.watchdogEnd = 0;
		status.initialMicroseconds = static_cast<UINT>((ClockTicks() - m.startupStart) * 1000000 / m.frequency);
		m.startupStart = 0;
	}
}

VOID CTritonScript::Initialize ()
{
	TStackRef<CTritonScript> self(this);
	TStackRef<CTritonDocument> owner(document);
	RunStartup();
	if(!Live())
	{
		Retire();
	}
}
