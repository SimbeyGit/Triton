	if(api(op.DataSite,0))
	{
		(function(){
			var parse=JSON.parse, requests=new WeakMap();
			var forms=new WeakMap();
			function FormData(form)
			{
				if(!(this instanceof FormData) || get(forms,this))
					throw new typeError('Constructor required');
				if(form!==undefined)
					fail('NotSupportedError');
				var entries=create(null);
				entries.count=0;
				put(forms,this,entries);
			}
			function entriesOf(form)
			{
				var entries=get(forms,form);
				if(!entries)
					throw new typeError('FormData required');
				return entries;
			}
			function update(form,name,value,mode)
			{
				var entries=entriesOf(form), k=str(name), v=str(value);
				if(index(k,'\0')>=0 || index(v,'\0')>=0)
					fail('NotSupportedError');
				if(mode!==1)
				{
					var n=0;
					for(var i=0;i<entries.count;i++)
					{
						var old=entries[i];
						if(old[0]!==k)
							entries[n++]=old;
						else if(mode===2)
						{
							entries[n++]=[k,v];
							mode=0;
						}
					}
					while(entries.count>n)
						delete entries[--entries.count];
				}
				if(mode)
				{
					if(entries.count>=32)
						fail('QuotaExceededError');
					entries[entries.count++]=[k,v];
				}
			}
			method(FormData.prototype,'append',function(k,v){
				if(arguments.length!==2)
					fail('NotSupportedError');
				update(this,k,v,1);
			});
			method(FormData.prototype,'set',function(k,v){
				if(arguments.length!==2)
					fail('NotSupportedError');
				update(this,k,v,2);
			});
			method(FormData.prototype,'delete',function(k){
				update(this,k,'',0);
			});
			function values(form,name)
			{
				var entries=entriesOf(form), k=str(name), result=[];
				for(var i=0;i<entries.count;i++)
				{
					if(entries[i][0]===k)
						result[result.length]=entries[i][1];
				}
				return result;
			}
			method(FormData.prototype,'getAll',function(k){
				return values(this,k);
			});
			method(FormData.prototype,'get',function(k){
				var result=values(this,k);
				return result.length?result[0]:null;
			});
			method(FormData.prototype,'has',function(k){
				return values(this,k).length!==0;
			});
			method(FormData.prototype,'forEach',function(fn,receiver){
				var entries=entriesOf(this);
				for(var i=0;i<entries.count;i++)
					call(fn,receiver,entries[i][1],entries[i][0],this);
			});
			function pack(entries)
			{
				var body='';
				for(var i=0;i<entries.count;i++)
				{
					body+=entries[i][0]+'\0'+entries[i][1]+'\0';
					if(body.length>4096)
						fail('QuotaExceededError');
				}
				return body;
			}
			def(g,'FormData',{value:FormData});
			var names=['readystatechange','loadstart','progress','load','error','abort','timeout','loadend'];
			function slot(xhr)
			{
				var r=get(requests,xhr);
				if(!r)
					throw new typeError('XMLHttpRequest required');
				return r;
			}
			function reset(r)
			{
				r.status=r.bytes=0;
				r.statusText=r.responseURL=r.headers=r.text='';
				r.json=null;
			}
			function XHR()
			{
				if(!(this instanceof XHR) || get(requests,this))
					throw new typeError('Constructor required');
				var r=create(null);
				put(requests,this,r);
				r.readyState=r.ticket=r.timeout=r.version=r.count=0;
				r.responseType='';
				r.listeners=create(null);
				reset(r);
				for(var i=0;i<names.length;i++)
					method(this,'on'+names[i],null);
			}
			var proto=XHR.prototype;
			function constant(name,value)
			{
				def(XHR,name,{value:value});
				def(proto,name,{value:value});
			}
			constant('UNSENT',0);
			constant('OPENED',1);
			constant('HEADERS_RECEIVED',2);
			constant('LOADING',3);
			constant('DONE',4);
			function read(name)
			{
				def(proto,name,{get:function(){
					return slot(this)[name];
				}});
			}
			read('readyState');
			read('status');
			read('statusText');
			read('responseURL');
			def(proto,'withCredentials',{get:function(){
				return false;
			},set:function(value){
				if(value)
					fail('SecurityError');
			}});
			def(proto,'timeout',{get:function(){
				return slot(this).timeout;
			},set:function(value){
				var r=slot(this), n=num(value)>>>0;
				r.timeout=n>15000?15000:n;
				if(r.ticket)
					api(op.TimeData,r.ticket,r.timeout);
			}});
			def(proto,'responseType',{get:function(){
				return slot(this).responseType;
			},set:function(value){
				var r=slot(this), s=str(value);
				if(r.readyState>=3)
					fail('InvalidStateError');
				if(s!=='' && s!=='text' && s!=='json')
					fail('NotSupportedError');
				r.responseType=s;
			}});
			def(proto,'responseText',{get:function(){
				var r=slot(this);
				if(r.responseType==='json')
					fail('InvalidStateError');
				return r.text;
			}});
			def(proto,'response',{get:function(){
				var r=slot(this);
				return r.responseType==='json'?r.json:r.text;
			}});
			function listen(xhr,name,fn,opt,remove)
			{
				var r=slot(xhr), key=str(name), capture=opt===true || !!(opt && opt.capture);
				if(typeof fn!=='function')
					return;
				var list=r.listeners, next=null;
				for(var i=0;i<r.count;i++)
				{
					var old=list[i];
					if(!old)
						continue;
					if(old.name===key && old.fn===fn && old.capture===capture)
					{
						if(remove)
							list[i]=null;
						return;
					}
				}
				if(remove)
					return;
				if(r.count>=256)
				{
					var write=0;
					for(i=0;i<r.count;i++)
					{
						if(list[i])
							list[write++]=list[i];
					}
					r.count=write;
					if(write>=256)
						fail('QuotaExceededError');
				}
				next=create(null);
				next.name=key;
				next.fn=fn;
				next.capture=capture;
				next.once=!!(opt && opt.once);
				list[r.count++]=next;
			}
			method(proto,'addEventListener',function(name,fn,opt){
				listen(this,name,fn,opt,false);
			});
			method(proto,'removeEventListener',function(name,fn,opt){
				listen(this,name,fn,opt,true);
			});
			function notify(fn,xhr,e)
			{
				try
				{
					call(fn,xhr,e);
				}
				catch(exception)
				{
					api(op.DataException,0);
				}
			}
			function emit(xhr,r,name,version)
			{
				var e=new Event(name), state=get(eventData,e), count=r.count;
				state.busy=true;
				state.eventPhase=2;
				state.currentTarget=state.target=xhr;
				def(e,'loaded',{value:r.bytes});
				def(e,'total',{value:r.bytes});
				def(e,'lengthComputable',{value:!!r.bytes});
				try
				{
					for(var phase=0;phase<2;phase++)
					{
						for(var i=0;i<count && !state.immediate;i++)
						{
							var item=r.listeners[i];
							if(item && item.name===name && item.capture===(phase===0))
							{
								if(item.once)
									r.listeners[i]=null;
								notify(item.fn,xhr,e);
								if(r.version!==version || !api(op.DataSite,0))
									return false;
							}
						}
					}
					var fn=xhr['on'+name];
					if(!state.immediate && typeof fn==='function')
						notify(fn,xhr,e);
				}
				finally
				{
					state.busy=false;
					state.eventPhase=0;
					state.currentTarget=null;
				}
				return r.version===version && api(op.DataSite,0);
			}
			function change(xhr,r,value,version)
			{
				r.readyState=value;
				return emit(xhr,r,'readystatechange',version);
			}
			function cancel(r)
			{
				if(r.ticket)
					api(op.AbortData,r.ticket);
				r.ticket=0;
				return ++r.version;
			}
			function end(xhr,r,name,version)
			{
				r.ticket=0;
				if(change(xhr,r,4,version) && emit(xhr,r,name,version))
					emit(xhr,r,'loadend',version);
			}
			method(proto,'abort',function(){
				var r=slot(this), active=r.ticket, version=cancel(r);
				reset(r);
				if(active)
					end(this,r,'abort',version);
				if(version===r.version)
					r.readyState=0;
			});
			method(proto,'open',function(method,url,async,user,password){
				var r=slot(this), verb=lower(str(method)), absolute=api(op.ResolveData,0,str(url));
				if(!absolute || (verb!=='get' && verb!=='post') || (async!==undefined && !async) || user!=null || password!=null)
					fail('SecurityError');
				var version=cancel(r);
				reset(r);
				r.post=verb==='post';
				r.url=absolute;
				r.fields=create(null);
				r.size=0;
				if(r.readyState!==1)
					change(this,r,1,version);
			});
			method(proto,'setRequestHeader',function(name,value){
				var r=slot(this), k=lower(str(name)), v=str(value);
				if(r.readyState!==1 || r.ticket)
					fail('InvalidStateError');
				if(k!=='accept' && k!=='content-type' && k!=='x-requested-with' && k!=='if-none-match' && k!=='if-modified-since' && index(k,'x-app-')!==0)
					fail('SecurityError');
				if(index(v,'\r')>=0 || index(v,'\n')>=0 || index(k,':')>=0 || index(k,'\r')>=0 || index(k,'\n')>=0)
					fail('SyntaxError');
				r.size+=k.length+v.length+4;
				if(r.size>=2048)
					fail('QuotaExceededError');
				r.fields[k]=own(r.fields,k)?r.fields[k]+', '+v:v;
			});
			method(proto,'getAllResponseHeaders',function(){
				return slot(this).headers;
			});
			method(proto,'getResponseHeader',function(name){
				var raw=slot(this).headers, key=lower(str(name)), result=null;
				for(var i=0;i<raw.length;)
				{
					var end=index(raw,'\r\n',i), colon=index(raw,':',i);
					if(end<0 || colon<0)
						break;
					if(lower(slice(raw,i,colon))===key)
					{
						var at=colon+1;
						while(raw[at]===' ' || raw[at]==='\t')
							at++;
						result=(result===null?'':result+', ')+slice(raw,at,end);
					}
					i=end+2;
				}
				return result;
			});
			method(proto,'send',function(body){
				var xhr=this, r=slot(xhr), fields=get(forms,body);
				var data=fields?pack(fields):body==null?'':str(body);
				if(r.post && fields && own(r.fields,'content-type'))
					fail('InvalidStateError');
				if(r.readyState!==1 || r.ticket)
					fail('InvalidStateError');
				if(r.post && !fields && body!=null && !own(r.fields,'content-type'))
					r.fields['content-type']='text/plain;charset=UTF-8';
				var headers='';
				for(var name in r.fields)
					headers+=name+': '+r.fields[name]+'\r\n';
				var version=++r.version;
				function poll(ticket)
				{
					var status=api(op.PollData,ticket);
					if(!status || r.version!==version)
						return;
					var text='', bytes=0;
					try
					{
						if(status>0)
						{
							r.status=status;
							text=api(op.ReadData,ticket,0);
							r.responseURL=api(op.ReadData,ticket,1);
							r.headers=api(op.ReadData,ticket,2);
							r.statusText=api(op.ReadData,ticket,3);
							bytes=api(op.ReadData,ticket,4);
						}
					}
					finally
					{
						api(op.AbortData,ticket);
					}
					if(status<0)
					{
						end(xhr,r,status===-2?'timeout':'error',version);
						return;
					}
					if(!change(xhr,r,2,version))
						return;
					r.bytes=bytes;
					r.text=text;
					if(bytes && (!change(xhr,r,3,version) || !emit(xhr,r,'progress',version)))
						return;
					if(r.responseType==='json')
					{
						try
						{
							r.json=parse(text);
						}
						catch(ignore)
						{
							r.json=null;
						}
					}
					end(xhr,r,'load',version);
				}
				r.ticket=api(op.SendData,r.post?(fields?2:1):0,r.url,headers,data,r.timeout,poll);
				if(!r.ticket)
					fail('QuotaExceededError');
				emit(xhr,r,'loadstart',version);
			});
			def(g,'XMLHttpRequest',{value:XHR});
		})();
	}
