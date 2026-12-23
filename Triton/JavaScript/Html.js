	var slice=Function.prototype.call.bind(String.prototype.slice);
	var index=Function.prototype.call.bind(String.prototype.indexOf);
	var loc=create(null);
	function address(){
		return api(op.Location,0);
	}
	function parts(obj,read){
		function part(name,fn){
			def(obj,name,{get:function(){
				return fn(read());
			}});
		}
		function host(s){
			var i=index(s,'://');
			if(i<0)
				return '';
			var start=i+3;
			i=start;
			while(i<s.length && s[i]!=='/' && s[i]!=='?' && s[i]!=='#')
				i++;
			return slice(s,start,i);
		}
		part('protocol',function(s){
			return slice(s,0,index(s,':')+1);
		});
		part('host',host);
		part('hostname',function(s){
			var h=host(s), i=index(h,':');
			return i<0?h:slice(h,0,i);
		});
		part('port',function(s){
			var h=host(s), i=index(h,':');
			return i<0?'':slice(h,i+1);
		});
		part('hash',function(s){
			var i=index(s,'#');
			return i<0?'':slice(s,i);
		});
		part('search',function(s){
			var i=index(s,'?'), j=index(s,'#');
			return i<0 || (j>=0 && j<i)?'':slice(s,i,j<0?s.length:j);
		});
		part('pathname',function(s){
			var i=index(s,':')+1, j=index(s,'?'), h=index(s,'#');
			if(index(s,'://')>=0)
				i+=2+host(s).length;
			if(j<0 || (h>=0 && h<j))
				j=h;
			return slice(s,i,j<0?s.length:j);
		});
		def(obj,'toString',{value:read});
	}
	def(loc,'href',{get:address});
	parts(loc,address);
	Object.freeze(loc);
	def(g,'location',{value:loc});
	var nav=create(null);
	def(nav,'appName',{value:'Triton'});
	def(nav,'product',{value:'Triton'});
	def(nav,'vendor',{value:'Simbey'});
	var languages=Object.freeze(languageTags.split('\0'));
	def(nav,'language',{value:languages[0]});
	def(nav,'languages',{value:languages});
	def(nav,'cookieEnabled',{get:function(){
		return !!api(op.CookieEnabled,0);
	}});
	var installedMemory;
	def(nav,'deviceMemory',{get:function(){
		if(installedMemory===undefined)
		{
			installedMemory=api(op.DeviceMemory,0);
		}
		return installedMemory;
	}});
	def(nav,'hardwareConcurrency',{get:function(){
		return api(op.HardwareConcurrency,0);
	}});
	def(nav,'onLine',{get:function(){
		return !!api(op.OnLine,0);
	}});
	def(nav,'userAgent',{value:userAgent});
	var agentPrefix='Mozilla/';
	def(nav,'appVersion',{value:index(userAgent,agentPrefix)===0?slice(userAgent,agentPrefix.length):''});
	// Keep the complete architecture suffix from TritonGetUserAgent, including WOW64.
	var platformStart=index(userAgent,'; ');
	var platformEnd=index(userAgent,')');
	var platform=platformStart>=0 && platformEnd>platformStart+2 && slice(userAgent,platformStart+2,platformEnd).trim();
	def(nav,'platform',{value:platform||'Win32'});
	def(g,'navigator',{value:Object.freeze(nav)});
	def(doc,'location',{value:loc});
	def(doc,'URL',{get:address});
	def(doc,'cookie',{get:function(){
		return api(op.Cookie,0);
	},set:function(value){
		api(op.PutCookie,0,str(value));
	}});
	def(doc,'defaultView',{value:g});
	function viewport(name,metric){
		def(g,name,{get:function(){
			return doc.documentElement[metric];
		}});
	}
	viewport('pageXOffset','scrollLeft');
	viewport('pageYOffset','scrollTop');
	viewport('scrollX','scrollLeft');
	viewport('scrollY','scrollTop');
	viewport('innerWidth','clientWidth');
	viewport('innerHeight','clientHeight');
	def(doc,'readyState',{get:function(){
		var state=api(op.ReadyState,0);
		return state===0?'loading':state===1?'interactive':'complete';
	}});
	def(doc,'head',{get:function(){
		return doc.querySelector('head');
	}});
	function documentProps(owner){
		def(owner,'forms',{get:function(){
			return collection(owner,owner===doc?0:verified(owner).k,op.Tags,'form');
		}});
		def(owner,'title',{get:function(){
			var title=owner.querySelector('head > title');
			return title?title.textContent:'';
		}});
	}
	documentProps(doc);
	var implementation=create(null);
	function inert(source){
		var key=api(op.Markup,0,4,source);
		if(key===undefined)
			fail('NotSupportedError');
		var other=makeNode(key,9,null);
		documentProps(other);
		method(other,'createEvent',eventFactory);
		def(other,'defaultView',{value:null});
		def(other,'location',{value:null});
		def(other,'URL',{value:'about:blank'});
		def(other,'implementation',{value:implementation});
		def(other,'readyState',{value:'complete'});
		def(other,'cookie',{get:function(){
			return '';
		},set:function(){
		}});
		def(other,'documentElement',{get:function(){
			return other.firstElementChild;
		}});
		def(other,'head',{get:function(){
			return other.querySelector('head');
		}});
		def(other,'body',{get:function(){
			return other.querySelector('body');
		}});
		method(other,'createElement',function(tag){
			return construct(op.CreateElement,0,str(tag),other);
		});
		method(other,'createTextNode',function(text){
			return construct(op.CreateText,0,str(text),other);
		});
		method(other,'createDocumentFragment',function(){
			return construct(op.CreateFragment,0,0,other);
		});
		return other;
	}
	method(implementation,'createHTMLDocument',function(title){
		var other=inert('');
		if(arguments.length){
			var tag=other.createElement('title');
			tag.textContent=str(title);
			other.head.appendChild(tag);
		}
		return other;
	});
	def(doc,'implementation',{value:implementation});
	g.DOMParser=function DOMParser(){};
	method(g.DOMParser.prototype,'parseFromString',function(text,mime){
		if(mime!=='text/html')
			fail('NotSupportedError');
		return inert(str(text));
	});
	function markupProps(el,k){
		function markup(name,action){
			def(el,name,{get:function(){
				return api(op.Markup,k,action,'');
			},set:function(value){
				var text=value==null?'':str(value), r=verified(el);
				var report=replacing(el,action===1);
				if(!api(op.Markup,k,action+2,text))
					fail('NotSupportedError');
				regroup(r.members,null,!r.members);
				if(report)
					report();
			}});
		}
		markup('innerHTML',0);
		markup('outerHTML',1);
		function reflect(key){
			def(el,key,{get:function(){
				return api(op.Attr,k,key)||'';
			},set:function(v){
				writeAttribute(el,k,key,str(v),false);
			}});
		}
		reflect('title');
		reflect('lang');
		reflect('dir');
		def(el,'isConnected',{get:function(){
			return !verified(el).members;
		}});
		if(el.nodeName==='A' || el.nodeName==='BASE'){
			function read(){
				return api(op.Attr,k,'href')||'';
			}
			def(el,'href',{get:read,set:function(v){
				writeAttribute(el,k,'href',str(v),false);
			}});
			parts(el,read);
		}
		if(el.nodeName==='OPTION'){
			def(el,'disabled',{get:function(){
				return api(op.Attr,k,'disabled')!==undefined;
			}});
			def(el,'value',{get:function(){
				var v=api(op.Attr,k,'value');
				return v===undefined?el.textContent:v;
			}});
			def(el,'selected',{get:function(){
				var selected=api(op.Option,k);
				return selected===undefined?api(op.Attr,k,'selected')!==undefined:!!selected;
			},set:function(v){
				if(!api(op.Option,k,v?1:0) && !(v?api(op.Attr,k,'selected',1,''):api(op.Attr,k,'selected',0)))
					fail('NotSupportedError');
			}});
		}
		if(el.nodeName==='SELECT')
			def(el,'options',{get:function(){
			return el.getElementsByTagName('option');
		}});
	}
	function control(el,k){
		var input=el.nodeName==='INPUT', area=el.nodeName==='TEXTAREA';
		function read(name){
			return api(op.Attr,k,name);
		}
		function write(name,v){
			writeAttribute(el,k,name,str(v),false);
		}
		function initial(){
			return area?el.textContent:read('value')||'';
		}
		function type(){
			return input?lower(read('type')||'text'):api(op.Type,k)||lower(el.nodeName);
		}
		def(el,'type',{get:type,set:function(v){
			write('type',v);
		}});
		def(el,'value',{get:function(){
			var value=api(op.Value,k);
			if(value!==undefined)
				return value;
			return input && (type()==='checkbox' || type()==='radio') && read('value')===undefined?'on':initial();
		},set:function(v){
			v=v==null?'':str(v);
			if(verified(el).members && input && (type()==='checkbox' || type()==='radio'))
				write('value',v);
			else
				api(op.PutValue,k,v);
		}});
		def(el,'name',{get:function(){
			return read('name')||'';
		},set:function(v){
			write('name',v);
		}});
		def(el,'defaultValue',{get:initial});
		def(el,'disabled',{get:function(){
			var disabled=api(op.Disabled,k);
			return disabled===undefined?read('disabled')!==undefined:!!disabled;
		}});
		if(input){
			def(el,'checked',{get:function(){
				var checked=api(op.Checked,k);
				return checked===undefined?read('checked')!==undefined:!!checked;
			},set:function(v){
				api(op.PutChecked,k,v?1:0);
			}});
			def(el,'defaultChecked',{get:function(){
				return read('checked')!==undefined;
			}});
		}
	}
	var eventData=new WeakMap();
	function init(e,type,options){
		var r=get(eventData,e);
		if(!r){
			r=create(null);
			put(eventData,e,r);
		}
		if(!r.busy && !r.token){
			r.type=str(type);
			r.isTrusted=false;
			r.bubbles=!!(options && options.bubbles);
			r.cancelable=!!(options && options.cancelable);
			r.detail=options && options.detail!==undefined?options.detail:null;
			r.target=r.currentTarget=null;
			r.defaultPrevented=false;
			r.eventPhase=0;
			r.token=0;
		}
	}
	function Event(type,options){
		if(!(this instanceof Event) || !arguments.length)
			throw new typeError('Event required');
		init(this,type,options);
	}
	function eventField(name){
		def(Event.prototype,name,{get:function(){
			return get(eventData,this)[name];
		}});
	}
	eventField('type');
	eventField('target');
	eventField('currentTarget');
	eventField('bubbles');
	eventField('cancelable');
	eventField('defaultPrevented');
	eventField('eventPhase');
	eventField('detail');
	eventField('isTrusted');
	method(Event.prototype,'initEvent',function(name,bubbles,cancelable){
		init(this,name,{bubbles:bubbles,cancelable:cancelable});
	});
	method(Event.prototype,'preventDefault',function(){
		var r=get(eventData,this);
		if(r.cancelable && !r.passive && (!r.token || api(op.PreventDefault,r.token)))
			r.defaultPrevented=true;
	});
	method(Event.prototype,'stopPropagation',function(){
		var r=get(eventData,this);
		r.stop=true;
		if(r.token)
			api(op.Stop,r.token);
	});
	method(Event.prototype,'stopImmediatePropagation',function(){
		var r=get(eventData,this);
		r.stop=r.immediate=true;
		if(r.token)
			api(op.StopImmediate,r.token);
	});
	function CustomEvent(type,options){
		call(Event,this,type,options);
	}
	CustomEvent.prototype=create(Event.prototype);
	method(CustomEvent.prototype,'constructor',CustomEvent);
	method(CustomEvent.prototype,'initCustomEvent',function(type,bubbles,cancelable,detail){
		init(this,type,{bubbles:bubbles,cancelable:cancelable,detail:detail});
	});
	g.Event=Event;
	g.CustomEvent=CustomEvent;
	function eventFactory(type){
		type=lower(str(type));
		if(type==='customevent')
			return new CustomEvent('');
		if(type==='event' || type==='events' || type==='htmlevents')
			return new Event('');
		fail('NotSupportedError');
	}
	function dispatch(el,k,e){
		var r=get(eventData,e);
		if(!r)
			throw new typeError('Event required');
		if(!r.type || r.busy || r.token)
			fail('InvalidStateError');
		r.isTrusted=false;
		r.busy=true;
		r.stop=r.immediate=r.passive=false;
		r.target=el;
		try{
			if(k>0 && verified(el).members)
				detachedDispatch(el,e,r);
			else{
				var ok=api(op.Dispatch,k,r.type,(r.bubbles?1:0)+(r.cancelable?2:0)+(r.defaultPrevented?4:0),e);
				if(ok===undefined)
					fail('NotSupportedError');
				r.defaultPrevented=!ok;
			}
			return !r.defaultPrevented;
		}finally{
			r.busy=r.passive=false;
			r.currentTarget=null;
			r.token=r.eventPhase=0;
		}
	}
	method(doc,'createEvent',eventFactory);
	method(g,'dispatchEvent',function(e){
		return dispatch(g,-1,e);
	});
