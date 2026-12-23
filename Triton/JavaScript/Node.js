	var create=Object.create, define=Object.defineProperty, own=Function.prototype.call.bind(Object.prototype.hasOwnProperty);
	var get=Function.prototype.call.bind(WeakMap.prototype.get), put=Function.prototype.call.bind(WeakMap.prototype.set);
	var records=new WeakMap(), typeError=TypeError;
	function def(el,name,props){
		var d=create(null);
		if(own(props,'get'))
			d.get=props.get;
		if(own(props,'set'))
			d.set=props.set;
		if(own(props,'value'))
			d.value=props.value;
		define(el,name,d);
	}
	function method(el,name,fn){
		var d=create(null);
		d.value=fn;
		d.writable=true;
		d.configurable=true;
		define(el,name,d);
	}
	function fail(name){
		var e=new ErrorType(name);
		def(e,'name',{value:name});
		throw e;
	}
	function verified(el){
		var r=get(records,el);
		if(!r || !api(op.Validate,r.k,r.handle))
			throw new typeError('Node required');
		return r;
	}
	function list(){
		var a=create(null);
		a.length=0;
		return a;
	}
	function route(r,item,remove,detached){
		if(detached)
			return api(op.DetachedListen,r.k,item.type,remove?-1:1);
		return listen(r.el,r.k,item.type,item.fn,item,remove,item.inline,r);
	}
	function regroup(a,b,scan,destination){
		var group=destination?api(op.Component,destination.k):0;
		var groups=create(null);
		function place(el){
			var r=verified(el), id=api(op.Component,r.k);
			var peers=id?(groups[id] || (groups[id]=list())):null;
			if(!!peers!==!!r.members){
				for(var j=0;j<r.events.length;j++){
					var item=r.events[j];
					route(r,item,true,!!r.members);
					route(r,item,false,!!peers);
				}
			}
			if(peers){
				delete cache[r.k];
				peers[peers.length++]=el;
			}else{
				cache[r.k]=el;
			}
			r.members=peers;
			if(!id)
				r.owner=doc;
			else if(destination && group===id && r.t!==9)
				r.owner=destination.owner;
		}
		if(scan){
			for(var k in cache){
				if(api(op.Component,+k))
					place(cache[k]);
			}
		}
		if(a){
			for(var i=0;i<a.length;i++)
				place(a[i]);
		}
		if(b && b!==a){
			for(var j=0;j<b.length;j++)
				place(b[j]);
		}
	}
	// Registrations follow wrappers. A disconnected token retains no observer
	// or callback and a live observer holds no list of its detached targets.
	var observers=new WeakMap(), watching=false, delivery=list(), scheduled=false;
	var turn=Promise.resolve(), enqueue=Function.prototype.call.bind(Promise.prototype.then);
	def(turn,'constructor',{value:undefined});
	function appendValue(array,value){
		var property=create(null);
		property.value=value;
		property.enumerable=true;
		property.configurable=true;
		property.writable=true;
		define(array,array.length,property);
	}
	function take(state){
		var messages=state.messages;
		state.messages=[];
		return messages;
	}
	function notify(){
		var batch=delivery;
		delivery=list();
		scheduled=false;
		for(var i=0;i<batch.length;i++){
			var state=batch[i];
			state.pending=false;
			if(state.messages.length){
				try{
					call(state.callback,state.self,take(state),state.self);
				}catch(e){
					api(op.DataException,0);
				}
			}
		}
	}
	g.MutationObserver=function MutationObserver(callback){
		if(!(this instanceof MutationObserver) || typeof callback!=='function')
			throw new typeError('Observer callback required');
		var token={state:null}, state={callback:callback,self:this,messages:[],pending:false};
		method(this,'observe',function(target,options){
			if((target!==doc && !get(records,target)) || !options)
				throw new typeError('Node and options required');
			var attr=options.attributes, chars=options.characterData, filter=options.attributeFilter;
			var entry={subtree:!!options.subtree,childList:!!options.childList,
				attrOld:!!options.attributeOldValue,charOld:!!options.characterDataOldValue,filter:null};
			entry.attributes=attr===undefined?(filter!==undefined || options.attributeOldValue!==undefined):!!attr;
			entry.characterData=chars===undefined?options.characterDataOldValue!==undefined:!!chars;
			if((!entry.attributes && !entry.characterData && !entry.childList) ||
				(!entry.attributes && (entry.attrOld || filter!==undefined)) || (!entry.characterData && entry.charOld))
				throw new typeError('Invalid observer options');
			if(filter!==undefined){
				entry.filter=create(null);
				for(var i=0;i<filter.length;i++)
					entry.filter[str(filter[i])]=true;
			}
			var previous=get(observers,target), entries=list();
			if(previous){
				for(var j=0;j<previous.length;j++){
					var old=previous[j];
					if(old.token!==token && old.token.state)
						entries[entries.length++]=old;
				}
			}
			token.state=state;
			entry.token=token;
			entries[entries.length++]=entry;
			put(observers,target,entries);
			watching=true;
		});
		method(this,'takeRecords',function(){
			return take(state);
		});
		method(this,'disconnect',function(){
			take(state);
			token.state=null;
			token={state:null};
		});
	};
	function interested(target,type,name){
		if(!watching)
			return null;
		var found=null;
		for(var node=target;node;node=node.parentNode){
			var entries=get(observers,node);
			if(!entries)
				continue;
			for(var i=0;i<entries.length;i++){
				var e=entries[i], state=e.token.state;
				if(!state || (node!==target && !e.subtree) || !e[type] ||
					(type==='attributes' && e.filter && !e.filter[name]))
					continue;
				if(!found)
					found=list();
				var j=0;
				while(j<found.length && found[j].state!==state)
					++j;
				if(j===found.length)
					found[found.length++]={state:state,old:false};
				if(type==='attributes'?e.attrOld:e.charOld)
					found[j].old=true;
			}
		}
		if(!found)
			return null;
		var oldValue=type==='attributes'?api(op.Attr,verified(target).k,name):
			type==='characterData'?target.textContent:null;
		return function(added,removed,prev,next){
			var incoming=mutationNodes(added), outgoing=mutationNodes(removed);
			for(var i=0;i<found.length;i++){
				var state=found[i].state;
				var record={type:type,target:target,attributeName:name||null,attributeNamespace:null,
					oldValue:found[i].old && oldValue!==undefined?oldValue:null,
					addedNodes:incoming,removedNodes:outgoing,previousSibling:prev||null,nextSibling:next||null};
				appendValue(state.messages,record);
				if(!state.pending){
					state.pending=true;
					delivery[delivery.length++]=state;
				}
			}
			if(!scheduled){
				scheduled=true;
				enqueue(turn,notify);
			}
		};
	}
	function mutationNodes(nodes){
		return numbered(function(){
			return nodes?nodes.length:0;
		},function(i){
			return nodes && i<nodes.length?nodes[i]:null;
		});
	}
	function siblings(first,after){
		var nodes=[];
		for(var n=first;n && n!==after;n=n.nextSibling)
			def(nodes,nodes.length,{value:n});
		return nodes;
	}
	function replacing(el,outer){
		if(!watching)
			return null;
		var target=outer?el.parentNode:el, save=interested(target,'childList');
		if(!save)
			return null;
		var prev=outer?el.previousSibling:null, next=outer?el.nextSibling:null;
		var removed=outer?[el]:siblings(target.firstChild,null);
		return function(){
			var added=siblings(prev?prev.nextSibling:target.firstChild,next);
			if(added.length || removed.length)
				save(added,removed,prev,next);
		};
	}
	function moving(el,action,child,ref){
		if(!watching || child && child===ref)
			return null;
		var fragment=child && child.nodeType===11;
		var from=child && (fragment?child:child.parentNode);
		var remove=from && interested(from,'childList'), add=interested(el,'childList');
		if(!remove && !add)
			return null;
		var prev=child && child.previousSibling, next=child && child.nextSibling;
		var before=ref?ref.previousSibling:el.lastChild, after=action===op.Insert?ref:ref.nextSibling;
		var moved=fragment?siblings(child.firstChild,null):child?[child]:[];
		return function(){
			if(remove && moved.length)
				remove([],moved,prev,next);
			if(add && (moved.length || action!==op.Insert))
				add(moved,action===op.Insert?[]:[ref],before===child?prev:before,after===child?next:after);
		};
	}
	function change(el,action,child,ref){
		var a=verified(el), b=child===null?null:verified(child), c=ref===null?null:verified(ref);
		var report=moving(el,action,child,ref);
		if((b && b.t===9) || !api(action,a.k,b?b.k:0,c?c.k:0))
			fail('HierarchyRequestError');
		if(report)
			report();
		if(action===op.Insert && a.members===b.members)
			return child;
		if(action===op.Insert && a.members && b.members && b.members.length===1 && b.t!==11){
			a.members[a.members.length++]=child;
			b.members=a.members;
			b.owner=a.owner;
		}else{
			regroup(a.members,b?b.members:null,(!a.members && action!==op.Insert) || (a.members && b && !b.members),a);
		}
		return action===op.Insert?child:ref;
	}
	function nodeListen(el,type,fn,opt,remove,inline){
		if(typeof fn!=='function')
			return;
		var r=verified(el), capture=opt===true||!!(opt&&opt.capture);
		var passive=!!(opt&&opt.passive), once=!!(opt&&opt.once), l=r.events;
		for(var i=0;i<l.length;i++){
			var item=l[i];
			if(item.fn===fn && item.type===type && item.capture===capture){
				if(remove)
					unlink(r,item);
				return;
			}
		}
		if(!remove){
			var entry={fn:fn,type:type,capture:capture,once:once,passive:passive,inline:inline};
			if(route(r,entry,false,!!r.members))
				l[l.length++]=entry;
		}
	}
	function unlink(r,item){
		var l=r.events;
		for(var i=0;i<l.length;i++){
			if(l[i]===item){
				route(r,item,true,!!r.members);
				item.fn=null;
				for(var j=i+1;j<l.length;j++)
					l[j-1]=l[j];
				delete l[--l.length];
				return;
			}
		}
	}
	function detachedDispatch(el,e,state){
		var k=verified(el).k;
		if(!api(op.DispatchDepth,k,1))
			return;
		var path=list();
		function fire(i,capture){
			var node=path[i], r=verified(node), l=r.events, snapshot=list();
			state.currentTarget=node;
			state.eventPhase=i===0?2:capture?1:3;
			for(var j=0;j<l.length;j++)
				snapshot[snapshot.length++]=l[j];
			for(j=0;j<snapshot.length;j++){
				var item=snapshot[j];
				if(state.immediate)
					break;
				var fn=item.fn;
				if(fn && item.type===state.type && item.capture===capture){
					if(item.once)
						unlink(r,item);
					state.passive=item.passive;
					try{
						call(fn,node,e);
					}catch(ex){
						if(!api(op.DispatchDepth,k,0))
							throw ex;
					}
				}
			}
		}
		try{
			for(var n=el;n;n=wrap(api(op.ParentNode,verified(n).k),n))
				path[path.length++]=n;
			for(var i=path.length-1;i>0 && !state.stop;i--)
				fire(i,true);
			if(!state.stop){
				fire(0,true);
				if(!state.immediate)
					fire(0,false);
			}
			for(i=1;i<path.length && state.bubbles && !state.stop;i++)
				fire(i,false);
		}finally{
			api(op.DispatchDepth,k,-1);
			state.currentTarget=null;
			state.eventPhase=0;
		}
	}
	function nodeProps(el,k,t){
		queries(el,k,t);
		function link(name,opCode,elementOnly){
			def(el,name,{get:function(){
				var id=api(opCode,k);
				if(elementOnly && (id===undefined || api(op.NodeType,id)!==1))
					return null;
				return wrap(id,el);
			}});
		}
		def(el,'nodeType',{value:t});
		def(el,'nodeValue',{get:function(){
			return t===3 || t===8?api(op.Text,k):null;
		},set:function(v){
			if(t===3 || t===8)
				el.textContent=v;
		}});
		def(el,'nodeName',{value:t===9?'#document':api(op.NodeName,k)});
		def(el,'ownerDocument',{get:function(){
			return t===9?null:verified(el).owner;
		}});
		method(el,'dispatchEvent',function(e){
			return dispatch(el,k,e);
		});
		link('parentNode',op.ParentNode,false);
		link('parentElement',op.ParentNode,true);
		link('firstChild',op.FirstChild,false);
		link('lastChild',op.LastChild,false);
		link('nextSibling',op.NextSibling,false);
		link('previousSibling',op.PreviousSibling,false);
		function rootOf(el){
			var node=el;
			while(node.parentNode)
				node=node.parentNode;
			return node;
		}
		method(el,'getRootNode',function(){
			return rootOf(el);
		});
		function asNode(value){
			return get(records,value)?value:construct(op.CreateText,0,str(value),verified(el).owner);
		}
		function put(parent,values,ref,replace){
			if(!parent)
				return;
			var child=null;
			if(values.length===1)
				child=asNode(values[0]);
			else if(values.length){
				// Only join independent, detached roots in a temporary fragment.
				var nodes=list();
				for(var i=0;i<values.length;i++){
					var node=asNode(values[i]);
					if(node.parentNode || node===rootOf(parent) || node.nodeType===9 || node.nodeType===11)
						fail('NotSupportedError');
					nodes[nodes.length++]=node;
				}
				child=construct(op.CreateFragment,0,0,verified(el).owner);
				for(i=0;i<nodes.length;i++)
					change(child,op.Insert,nodes[i],null);
			}
			if(child || replace)
				change(parent,replace?(child?op.Replace:op.Remove):op.Insert,child,ref);
		}
		if(t===1 || t===3 || t===8){
			method(el,'remove',function(){
				if(el.parentNode)
					change(el.parentNode,op.Remove,null,el);
			});
			method(el,'before',function(){
				put(el.parentNode,arguments,el,false);
			});
			method(el,'after',function(){
				put(el.parentNode,arguments,el.nextSibling,false);
			});
			method(el,'replaceWith',function(){
				put(el.parentNode,arguments,el,true);
			});
		}
		def(el,'textContent',{get:function(){
			return t===9?null:api(op.Text,k);
		},set:function(v){
			if(t===9)
				fail('NoModificationAllowedError');
			var text=v==null?'':str(v), r=verified(el);
			var report=t===3 || t===8?interested(el,'characterData'):replacing(el,false);
			var changed=api(op.PutText,k,text);
			if(!changed)
				fail('HierarchyRequestError');
			if(changed===1)
				regroup(r.members,null,!r.members && t===1);
			if(report)
				report();
		}});
		if(t!==9)
			method(el,'cloneNode',function(deep){
			return construct(op.Clone,k,deep?1:0,verified(el).owner);
		});
		if(t===9 && !k)
			return;
		method(el,'addEventListener',function(type,fn,opt){
			nodeListen(el,str(type),fn,opt,false);
		});
		method(el,'removeEventListener',function(type,fn,opt){
			nodeListen(el,str(type),fn,opt,true);
		});
		if(t===1){
			def(el,'tagName',{value:el.nodeName});
			method(el,'click',function(){
				if(verified(el).members)
					dispatch(el,k,new Event('click',{bubbles:true,cancelable:true}));
				else
					api(op.Click,k);
			});
		}
		if(t===1 || t===11){
			method(el,'append',function(){
				put(el,arguments,null,false);
			});
			method(el,'prepend',function(){
				put(el,arguments,el.firstChild,false);
			});
			method(el,'appendChild',function(child){
				return change(el,op.Insert,child,null);
			});
			method(el,'insertBefore',function(child,ref){
				return change(el,op.Insert,child,ref==null?null:ref);
			});
			method(el,'removeChild',function(child){
				return change(el,op.Remove,null,child);
			});
			method(el,'replaceChild',function(child,old){
				return change(el,op.Replace,child,old);
			});
		}
	}
	function construct(action,k,v,owner){
		var key=api(action,k,v);
		if(key===undefined)
			fail('InvalidCharacterError');
		var node=wrap(key);
		if(owner)
			verified(node).owner=owner;
		return node;
	}
	// Form calculations often only read value. Keep one set of traps for
	// all controls and install the other own properties on first use.
	var controlTraps=create(null);
	var setBase=Object.setPrototypeOf;
	var readMember=Reflect.get;
	function installControl(traps,handle)
	{
		var record=get(records,handle);
		// Definitions through the public receiver must now forward directly.
		setBase(traps,null);
		nodeProps(record.el,record.k,1);
		elementProps(record.el,record.k,traps.kind);
	}
	function afterInstall(forward)
	{
		return function(handle,a,b,c)
		{
			installControl(this,handle);
			return forward(handle,a,b,c);
		};
	}
	controlTraps.get=function(handle,name,receiver)
	{
		if(name==='value')
		{
			var value=api(op.Value,get(records,handle).k);
			if(value!==undefined)
				return value;
		}
		installControl(this,handle);
		return readMember(handle,name,receiver);
	};
	controlTraps.set=afterInstall(Reflect.set);
	controlTraps.has=afterInstall(Reflect.has);
	controlTraps.ownKeys=afterInstall(Reflect.ownKeys);
	controlTraps.getOwnPropertyDescriptor=afterInstall(Reflect.getOwnPropertyDescriptor);
	controlTraps.defineProperty=afterInstall(Reflect.defineProperty);
	controlTraps.deleteProperty=afterInstall(Reflect.deleteProperty);
	controlTraps.preventExtensions=afterInstall(Reflect.preventExtensions);
	controlTraps.setPrototypeOf=afterInstall(Reflect.setPrototypeOf);
	function deferredControl(handle,kind)
	{
		var traps=create(controlTraps);
		traps.kind=kind;
		return new proxy(handle,traps);
	}
	function makeNode(k,t,anchor){
		var detached=api(op.Component,k), peers=null;
		if(detached){
			if(!anchor)
				anchor=api(op.GroupAnchor,k);
			peers=anchor?verified(anchor).members:list();
			for(var i=0;i<peers.length;i++){
				var peer=peers[i];
				if(get(records,peer).k===k){
					verified(peer);
					return peer;
				}
			}
		}
		var handle=api(op.Materialize,k);
		if(!handle)
			fail('InvalidStateError');
		var kind=t===1?api(op.Kind,k):0;
		var node=!peers && (kind&8)?deferredControl(handle,kind):handle;
		var owner=doc;
		if(peers && anchor && anchor!==doc){
			var parent=verified(anchor);
			owner=parent.t===9?anchor:parent.owner;
		}
		var record={k:k,t:t,el:node,owner:owner,members:peers,events:list(),handle:handle};
		put(records,node,record);
		// GroupAnchor can return the native handle after a connected move.
		if(node!==handle)
			put(records,handle,record);
		if(peers)
			peers[peers.length++]=node;
		else
			cache[k]=node;
		if(node===handle)
		{
			nodeProps(node,k,t);
			if(t===1)
				elementProps(node,k,kind);
		}
		return node;
	}
	function installDocument(){
		nodeProps(doc,0,9);
		def(doc,'documentElement',{get:function(){
			return wrap(api(op.DocumentElement,0));
		}});
		def(doc,'body',{get:function(){
			return wrap(api(op.Body,0));
		}});
		method(doc,'createElement',function(tag){
			return construct(op.CreateElement,0,str(tag));
		});
		method(doc,'createTextNode',function(value){
			return construct(op.CreateText,0,str(value));
		});
		method(doc,'createDocumentFragment',function(){
			return construct(op.CreateFragment,0,0);
		});
	}
