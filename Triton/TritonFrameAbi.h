#pragma once

#include <mshtml.h>
#include <mshtmdid.h>

// The SDK configured by the VS2008 project predates the IE8 iframe interface.
#ifndef __IHTMLIFrameElement3_INTERFACE_DEFINED__
#define __IHTMLIFrameElement3_INTERFACE_DEFINED__

MIDL_INTERFACE("30510433-98b5-11cf-bb82-00aa00bdce0b")
IHTMLIFrameElement3 : public IDispatch
{
public:
	virtual HRESULT STDMETHODCALLTYPE get_contentDocument (IDispatch** document) = 0;
	virtual HRESULT STDMETHODCALLTYPE put_src (BSTR value) = 0;
	virtual HRESULT STDMETHODCALLTYPE get_src (BSTR* value) = 0;
	virtual HRESULT STDMETHODCALLTYPE put_longDesc (BSTR value) = 0;
	virtual HRESULT STDMETHODCALLTYPE get_longDesc (BSTR* value) = 0;
	virtual HRESULT STDMETHODCALLTYPE put_frameBorder (BSTR value) = 0;
	virtual HRESULT STDMETHODCALLTYPE get_frameBorder (BSTR* value) = 0;
};

#endif

#ifndef DISPID_IHTMLIFRAMEELEMENT3_CONTENTDOCUMENT
#define DISPID_IHTMLIFRAMEELEMENT3_CONTENTDOCUMENT (DISPID_FRAMESITE + 1120)
#endif
