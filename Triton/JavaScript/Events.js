	function listen(el,k,type,fn,opt,remove,inline,record){
		if(k>0 && !record)
			return nodeListen(el,type,fn,opt,remove,inline);
		if(typeof fn!=='function')
			return;
		var flags=opt===true || (opt && opt.capture) ? 1 : 0;
		var once=!remove && opt && opt.once;
		if(!remove && opt && opt.passive)
			flags+=2;
		if(remove)
			flags+=4;
		return api(op.Listen,k,type,flags,fn,function(t){
			if(once){
				if(record)
					unlink(record,opt);
				else
					api(op.Listen,k,type,(flags&1)+4,fn,null);
			}
			var bits=api(op.EventFlags,t), original=api(op.Dispatched,t);
			if(original){
				var state=get(eventData,original);
				state.token=t;
				state.currentTarget=el;
				state.eventPhase=bits&3;
				state.defaultPrevented=!!(bits&32);
				try{
					if(call(fn,el,original)===false && inline)
						api(op.PreventDefault,t);
				}finally{
					state.token=state.eventPhase=0;
					state.currentTarget=null;
				}
				return;
			}
			var e={
				type:type, target:wrap(api(op.EventTarget,t)), currentTarget:el, eventPhase:bits&3,
				bubbles:!!(bits&4), cancelable:!!(bits&8), isTrusted:!!(bits&16), defaultPrevented:!!(bits&32),
				preventDefault:function(){
					if(api(op.PreventDefault,t))
						e.defaultPrevented=true;
				},
				stopPropagation:function(){
					api(op.Stop,t);
				},
				stopImmediatePropagation:function(){
					api(op.StopImmediate,t);
				}
			};
			if(type==='toggle'||type==='beforetoggle'){
				e.oldState=bits&64?'open':'closed';
				e.newState=bits&128?'open':'closed';
			}
			if(type==='submit')
				e.submitter=wrap(api(op.Submitter,t));
			if(type==='focus'||type==='blur'||type==='focusin'||type==='focusout')
				e.relatedTarget=wrap(api(op.Related,t));
			try{
				if(call(fn,el,e)===false && inline)
					api(op.PreventDefault,t);
			}finally{
				e.currentTarget=null;
				e.eventPhase=0;
			}
		});
	}
	function target(el,k){
		el.addEventListener=function(type,fn,opt){
			listen(el,k,str(type),fn,opt,false,false);
		};
		el.removeEventListener=function(type,fn,opt){
			listen(el,k,str(type),fn,opt,true,false);
		};
	}
	function wrap(k,anchor){
		if(k===undefined)
			return null;
		if(k===0)
			return doc;
		if(k===-1)
			return g;
		if(cache[k])
			return cache[k];
		return makeNode(k,api(op.NodeType,k),anchor);
	}
	function elementProps(el,k,kind){
		function prop(name,read,write,convert){
			var pair={get:function(){
				return api(read,k);
			}};
			if(write)
				pair.set=function(v){
					api(write,k,convert(v));
				};
			def(el,name,pair);
		}
		function bit(v){
			return v?1:0;
		}
		attributes(el,k,kind);
		presentation(el,k);
		markupProps(el,k);
		el.focus=function(){
			api(op.Focus,k);
		};
		el.blur=function(){
			api(op.Blur,k);
		};
		if(kind&1){
			def(el,'open',{get:function(){
				return !!api(op.Open,k);
			},set:function(v){
				api(op.PutOpen,k,bit(v));
			}});
		}
		if(kind&2){
			prop('returnValue',op.ReturnValue,op.PutReturnValue,str);
			prop('closedBy',op.ClosedBy);
			function show(modal){
				if(api(op.Show,k,modal)===-1){
					var err=new ErrorType('Invalid dialog state');
					err.name='InvalidStateError';
					throw err;
				}
			}
			el.show=function(){
				show(0);
			};
			el.showModal=function(){
				show(1);
			};
			el.close=function(v){
				if(v===undefined)
					api(op.Close,k);
				else
					api(op.Close,k,str(v));
			};
			el.requestClose=function(v){
				if(v===undefined)
					api(op.RequestClose,k);
				else
					api(op.RequestClose,k,str(v));
			};
		}
		if(kind&4){
			el.reset=function(){
				api(op.Reset,k);
			};
			el.requestSubmit=function(){
				if(!arguments.length)
					api(op.RequestSubmit,k);
			};
			el.submit=function(){
				api(op.Submit,k);
			};
		}
		if(kind&8){
			control(el,k);
			def(el,'form',{get:function(){
				return wrap(api(op.Form,k));
			}});
		}
		if(!(kind&8) && el.nodeName==='INPUT'){
			def(el,'type',{get:function(){
				return api(op.Attr,k,'type');
			},set:function(){
				fail('NotSupportedError');
			}});
		}
		if((kind&8) && el.nodeName==='INPUT'){
			def(el,'indeterminate',{get:function(){
				return !!api(op.Indeterminate,k);
			},set:function(v){
				api(op.PutIndeterminate,k,bit(v));
			}});
		}
		if(kind&32){
			prop('selectionStart',op.SelectionStart,op.PutSelectionStart,num);
			prop('selectionEnd',op.SelectionEnd,op.PutSelectionEnd,num);
			prop('selectionDirection',op.Direction);
			el.setSelectionRange=function(a,b,d){
				api(op.SetRange,k,num(a),num(b),bit(d==='backward'));
			};
			el.select=function(){
				api(op.SetRange,k,0,2147483647,0);
			};
		}
		if(kind&64)
			prop('selectedIndex',op.SelectedIndex,op.PutSelectedIndex,num);
		return el;
	}
	g.window=g;
	g.document=doc;
	target(doc,0);
	target(g,-1);
	function windowHandler(type){
		var handler=null;
		function invoke(e){
			if(handler)
				call(handler,g,e);
		}
		def(g,'on'+type,{
			get:function(){
				return handler;
			},
			set:function(value){
				var next=typeof value==='function'?value:null;
				if(!!next!==!!handler)
					listen(g,-1,type,invoke,false,!next,false);
				handler=next;
			}
		});
	}
	windowHandler('online');
	windowHandler('offline');
	def(doc,'activeElement',{get:function(){
		return wrap(api(op.ActiveElement,0));
	}});
	g.setTimeout=function(fn,ms){
		if(typeof fn==='function')
			return api(op.Timer,fn,num(ms||0));
	};
	g.clearTimeout=function(id){
		api(op.ClearTimer,num(id)||0);
	};
	g.requestAnimationFrame=function(fn){
		if(typeof fn!=='function')
			throw new typeError('Callback required');
		return api(op.Frame,fn,0);
	};
	g.cancelAnimationFrame=function(id){
		api(op.CancelFrame,num(id)||0);
	};
	function named(name){
		var p=desc(g,name);
		if(p && desc(p,'value') && typeof p.value==='function')
			return p.value;
	}
	return function(k,type,name,cancel){
		if(arguments.length===1)
			return named(k);
		if(arguments.length===2){
			var e=create(Event.prototype);
			init(e,type);
			var state=get(eventData,e);
			state.target=g;
			state.isTrusted=true;
			return e;
		}
		var el=wrap(k);
		listen(el,k,type,function(e){
			var fn=named(name);
			if(!name)
				return false;
			if(fn){
				var result=call(fn,el,e);
				if(cancel)
					return result;
			}
		},false,false,true);
	};
})
