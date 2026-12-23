#pragma once

#include <mshtml.h>

#define TRITON_FORM_STUB(method, arguments) \
	IFACEMETHODIMP method arguments \
	{ \
		return E_NOTIMPL; \
	}

#define TRITON_FORM_OUT_STUB(method, type) \
	IFACEMETHODIMP method (type value) \
	{ \
		if(value) \
		{ \
			*value = 0; \
		} \
		return E_NOTIMPL; \
	}

#define TRITON_FORM_VARIANT_STUB(method) \
	IFACEMETHODIMP method (VARIANT* value) \
	{ \
		if(value) \
		{ \
			VariantInit(value); \
		} \
		return E_NOTIMPL; \
	}

class CTritonHTMLInputElementBase : public IHTMLInputElement
{
public:
	TRITON_FORM_STUB(put_type, (BSTR))
	TRITON_FORM_OUT_STUB(get_type, BSTR *)
	TRITON_FORM_STUB(put_value, (BSTR))
	TRITON_FORM_OUT_STUB(get_value, BSTR *)
	TRITON_FORM_STUB(put_name, (BSTR))
	TRITON_FORM_OUT_STUB(get_name, BSTR *)
	TRITON_FORM_STUB(put_status, (VARIANT_BOOL))
	TRITON_FORM_OUT_STUB(get_status, VARIANT_BOOL *)
	TRITON_FORM_STUB(put_disabled, (VARIANT_BOOL))
	TRITON_FORM_OUT_STUB(get_disabled, VARIANT_BOOL *)
	TRITON_FORM_OUT_STUB(get_form, IHTMLFormElement **)
	TRITON_FORM_STUB(put_size, (long))
	TRITON_FORM_OUT_STUB(get_size, long *)
	TRITON_FORM_STUB(put_maxLength, (long))
	TRITON_FORM_OUT_STUB(get_maxLength, long *)
	TRITON_FORM_STUB(select, ())
	TRITON_FORM_STUB(put_onchange, (VARIANT))
	TRITON_FORM_VARIANT_STUB(get_onchange)
	TRITON_FORM_STUB(put_onselect, (VARIANT))
	TRITON_FORM_VARIANT_STUB(get_onselect)
	TRITON_FORM_STUB(put_defaultValue, (BSTR))
	TRITON_FORM_OUT_STUB(get_defaultValue, BSTR *)
	TRITON_FORM_STUB(put_readOnly, (VARIANT_BOOL))
	TRITON_FORM_OUT_STUB(get_readOnly, VARIANT_BOOL *)
	TRITON_FORM_OUT_STUB(createTextRange, IHTMLTxtRange **)
	TRITON_FORM_STUB(put_indeterminate, (VARIANT_BOOL))
	TRITON_FORM_OUT_STUB(get_indeterminate, VARIANT_BOOL *)
	TRITON_FORM_STUB(put_defaultChecked, (VARIANT_BOOL))
	TRITON_FORM_OUT_STUB(get_defaultChecked, VARIANT_BOOL *)
	TRITON_FORM_STUB(put_checked, (VARIANT_BOOL))
	TRITON_FORM_OUT_STUB(get_checked, VARIANT_BOOL *)
	TRITON_FORM_STUB(put_border, (VARIANT))
	TRITON_FORM_VARIANT_STUB(get_border)
	TRITON_FORM_STUB(put_vspace, (long))
	TRITON_FORM_OUT_STUB(get_vspace, long *)
	TRITON_FORM_STUB(put_hspace, (long))
	TRITON_FORM_OUT_STUB(get_hspace, long *)
	TRITON_FORM_STUB(put_alt, (BSTR))
	TRITON_FORM_OUT_STUB(get_alt, BSTR *)
	TRITON_FORM_STUB(put_src, (BSTR))
	TRITON_FORM_OUT_STUB(get_src, BSTR *)
	TRITON_FORM_STUB(put_lowsrc, (BSTR))
	TRITON_FORM_OUT_STUB(get_lowsrc, BSTR *)
	TRITON_FORM_STUB(put_vrml, (BSTR))
	TRITON_FORM_OUT_STUB(get_vrml, BSTR *)
	TRITON_FORM_STUB(put_dynsrc, (BSTR))
	TRITON_FORM_OUT_STUB(get_dynsrc, BSTR *)
	TRITON_FORM_OUT_STUB(get_readyState, BSTR *)
	TRITON_FORM_OUT_STUB(get_complete, VARIANT_BOOL *)
	TRITON_FORM_STUB(put_loop, (VARIANT))
	TRITON_FORM_VARIANT_STUB(get_loop)
	TRITON_FORM_STUB(put_align, (BSTR))
	TRITON_FORM_OUT_STUB(get_align, BSTR *)
	TRITON_FORM_STUB(put_onload, (VARIANT))
	TRITON_FORM_VARIANT_STUB(get_onload)
	TRITON_FORM_STUB(put_onerror, (VARIANT))
	TRITON_FORM_VARIANT_STUB(get_onerror)
	TRITON_FORM_STUB(put_onabort, (VARIANT))
	TRITON_FORM_VARIANT_STUB(get_onabort)
	TRITON_FORM_STUB(put_width, (long))
	TRITON_FORM_OUT_STUB(get_width, long *)
	TRITON_FORM_STUB(put_height, (long))
	TRITON_FORM_OUT_STUB(get_height, long *)
	TRITON_FORM_STUB(put_start, (BSTR))
	TRITON_FORM_OUT_STUB(get_start, BSTR *)
};

class CTritonHTMLTextAreaElementBase : public IHTMLTextAreaElement
{
public:
	TRITON_FORM_OUT_STUB(get_type, BSTR *)
	TRITON_FORM_STUB(put_value, (BSTR))
	TRITON_FORM_OUT_STUB(get_value, BSTR *)
	TRITON_FORM_STUB(put_name, (BSTR))
	TRITON_FORM_OUT_STUB(get_name, BSTR *)
	TRITON_FORM_STUB(put_status, (VARIANT))
	TRITON_FORM_VARIANT_STUB(get_status)
	TRITON_FORM_STUB(put_disabled, (VARIANT_BOOL))
	TRITON_FORM_OUT_STUB(get_disabled, VARIANT_BOOL *)
	TRITON_FORM_OUT_STUB(get_form, IHTMLFormElement **)
	TRITON_FORM_STUB(put_defaultValue, (BSTR))
	TRITON_FORM_OUT_STUB(get_defaultValue, BSTR *)
	TRITON_FORM_STUB(select, ())
	TRITON_FORM_STUB(put_onchange, (VARIANT))
	TRITON_FORM_VARIANT_STUB(get_onchange)
	TRITON_FORM_STUB(put_onselect, (VARIANT))
	TRITON_FORM_VARIANT_STUB(get_onselect)
	TRITON_FORM_STUB(put_readOnly, (VARIANT_BOOL))
	TRITON_FORM_OUT_STUB(get_readOnly, VARIANT_BOOL *)
	TRITON_FORM_STUB(put_rows, (long))
	TRITON_FORM_OUT_STUB(get_rows, long *)
	TRITON_FORM_STUB(put_cols, (long))
	TRITON_FORM_OUT_STUB(get_cols, long *)
	TRITON_FORM_STUB(put_wrap, (BSTR))
	TRITON_FORM_OUT_STUB(get_wrap, BSTR *)
	TRITON_FORM_OUT_STUB(createTextRange, IHTMLTxtRange **)
};

class CTritonHTMLSelectElementBase : public IHTMLSelectElement
{
public:
	TRITON_FORM_STUB(put_size, (long))
	TRITON_FORM_OUT_STUB(get_size, long *)
	TRITON_FORM_STUB(put_multiple, (VARIANT_BOOL))
	TRITON_FORM_OUT_STUB(get_multiple, VARIANT_BOOL *)
	TRITON_FORM_STUB(put_name, (BSTR))
	TRITON_FORM_OUT_STUB(get_name, BSTR *)
	TRITON_FORM_OUT_STUB(get_options, IDispatch **)
	TRITON_FORM_STUB(put_onchange, (VARIANT))
	TRITON_FORM_VARIANT_STUB(get_onchange)
	TRITON_FORM_STUB(put_selectedIndex, (long))
	TRITON_FORM_OUT_STUB(get_selectedIndex, long *)
	TRITON_FORM_OUT_STUB(get_type, BSTR *)
	TRITON_FORM_STUB(put_value, (BSTR))
	TRITON_FORM_OUT_STUB(get_value, BSTR *)
	TRITON_FORM_STUB(put_disabled, (VARIANT_BOOL))
	TRITON_FORM_OUT_STUB(get_disabled, VARIANT_BOOL *)
	TRITON_FORM_OUT_STUB(get_form, IHTMLFormElement **)
	TRITON_FORM_STUB(add, (IHTMLElement *, VARIANT))
	TRITON_FORM_STUB(remove, (long))
	TRITON_FORM_STUB(put_length, (long))
	TRITON_FORM_OUT_STUB(get_length, long *)
	TRITON_FORM_OUT_STUB(get__newEnum, IUnknown **)
	IFACEMETHODIMP item (VARIANT, VARIANT, IDispatch ** result)
	{
		if(result)
		{
			*result = NULL;
		}
		return E_NOTIMPL;
	}
	IFACEMETHODIMP tags (VARIANT, IDispatch ** result)
	{
		if(result)
		{
			*result = NULL;
		}
		return E_NOTIMPL;
	}
};

class CTritonHTMLFormElementBase : public IHTMLFormElement
{
public:
	TRITON_FORM_STUB(put_action, (BSTR))
	TRITON_FORM_OUT_STUB(get_action, BSTR *)
	TRITON_FORM_STUB(put_dir, (BSTR))
	TRITON_FORM_OUT_STUB(get_dir, BSTR *)
	TRITON_FORM_STUB(put_encoding, (BSTR))
	TRITON_FORM_OUT_STUB(get_encoding, BSTR *)
	TRITON_FORM_STUB(put_method, (BSTR))
	TRITON_FORM_OUT_STUB(get_method, BSTR *)
	TRITON_FORM_OUT_STUB(get_elements, IDispatch **)
	TRITON_FORM_STUB(put_target, (BSTR))
	TRITON_FORM_OUT_STUB(get_target, BSTR *)
	TRITON_FORM_STUB(put_name, (BSTR))
	TRITON_FORM_OUT_STUB(get_name, BSTR *)
	TRITON_FORM_STUB(put_onsubmit, (VARIANT))
	TRITON_FORM_VARIANT_STUB(get_onsubmit)
	TRITON_FORM_STUB(put_onreset, (VARIANT))
	TRITON_FORM_VARIANT_STUB(get_onreset)
	TRITON_FORM_STUB(submit, ())
	TRITON_FORM_STUB(reset, ())
	TRITON_FORM_STUB(put_length, (long))
	TRITON_FORM_OUT_STUB(get_length, long *)
	TRITON_FORM_OUT_STUB(get__newEnum, IUnknown **)
	IFACEMETHODIMP item (VARIANT, VARIANT, IDispatch ** result)
	{
		if(result)
		{
			*result = NULL;
		}
		return E_NOTIMPL;
	}
	IFACEMETHODIMP tags (VARIANT, IDispatch ** result)
	{
		if(result)
		{
			*result = NULL;
		}
		return E_NOTIMPL;
	}
};

class CTritonHTMLButtonElementBase : public IHTMLButtonElement
{
public:
	TRITON_FORM_OUT_STUB(get_type, BSTR *)
	TRITON_FORM_STUB(put_value, (BSTR))
	TRITON_FORM_OUT_STUB(get_value, BSTR *)
	TRITON_FORM_STUB(put_name, (BSTR))
	TRITON_FORM_OUT_STUB(get_name, BSTR *)
	TRITON_FORM_STUB(put_status, (VARIANT))
	TRITON_FORM_VARIANT_STUB(get_status)
	TRITON_FORM_STUB(put_disabled, (VARIANT_BOOL))
	TRITON_FORM_OUT_STUB(get_disabled, VARIANT_BOOL *)
	TRITON_FORM_OUT_STUB(get_form, IHTMLFormElement **)
	TRITON_FORM_OUT_STUB(createTextRange, IHTMLTxtRange **)
};

class CTritonHTMLOptionElementBase : public IHTMLOptionElement
{
public:
	TRITON_FORM_STUB(put_selected, (VARIANT_BOOL))
	TRITON_FORM_OUT_STUB(get_selected, VARIANT_BOOL *)
	TRITON_FORM_STUB(put_value, (BSTR))
	TRITON_FORM_OUT_STUB(get_value, BSTR *)
	TRITON_FORM_STUB(put_defaultSelected, (VARIANT_BOOL))
	TRITON_FORM_OUT_STUB(get_defaultSelected, VARIANT_BOOL *)
	TRITON_FORM_STUB(put_index, (LONG))
	TRITON_FORM_OUT_STUB(get_index, LONG *)
	TRITON_FORM_STUB(put_text, (BSTR))
	TRITON_FORM_OUT_STUB(get_text, BSTR *)
	TRITON_FORM_OUT_STUB(get_form, IHTMLFormElement **)
};

#undef TRITON_FORM_STUB
#undef TRITON_FORM_OUT_STUB
#undef TRITON_FORM_VARIANT_STUB
