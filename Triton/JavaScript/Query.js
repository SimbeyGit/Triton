	var code=Function.prototype.call.bind(String.prototype.charCodeAt);
	var proxy=Proxy, iterator=Symbol.iterator;
	function indexOfKey(key){
		if(typeof key!=='string')
			return -1;
		var n=num(key);
		return n>=0 && n===(n|0) && str(n)===key?n:-1;
	}
	function numbered(length,at,named){
		var target=create(null);
		def(target,'length',{get:length});
		method(target,'item',function(i){
			return at(num(i)>>>0);
		});
		if(named)
			method(target,'namedItem',named);
		method(target,iterator,function(){
			var pos=0;
			return {next:function(){
				return pos<length()?{value:at(pos++),done:false}:{done:true};
			}};
		});
		method(target,'forEach',function(fn,self){
			for(var i=0,n=length();i<n;i++)
				call(fn,self,at(i),i,result);
		});
		var result=new proxy(target,{
			get:function(obj,key){
				var i=indexOfKey(key);
				if(i>=0){
					var value=at(i);
					return value===null?undefined:value;
				}
				if(own(obj,key))
					return obj[key];
				if(named && typeof key==='string')
					return named(key)||undefined;
			},
			has:function(obj,key){
				var i=indexOfKey(key);
				return i>=0?i<length():own(obj,key);
			}
		});
		return result;
	}
	function collection(el,k,mode,filter){
		function length(){
			return api(mode,k,filter,-1);
		}
		function at(i){
			return i<0 || i>2147483647?null:wrap(api(mode,k,filter,i),el);
		}
		function named(name){
			name=str(name);
			if(name){
				for(var i=0,n=length();i<n;i++){
					var item=at(i), key=verified(item).k;
					if(api(op.Attr,key,'id')===name || api(op.Attr,key,'name')===name)
						return item;
				}
			}
			return null;
		}
		return numbered(length,at,mode===op.Nodes?null:named);
	}
	function select(el,k,mode,selector){
		var result=api(mode,k,str(selector),0);
		if(result===-1)
			fail('SyntaxError');
		if(mode===op.Matches)
			return !!result;
		if(mode!==op.All)
			return wrap(result,el);
		var nodes=list();
		for(var i=0;i<result.length;i+=2)
			nodes[nodes.length++]=wrap(code(result,i)+65536*code(result,i+1),el);
		return numbered(function(){
			return nodes.length;
		},function(i){
			return nodes[i]||null;
		},null);
	}
	function oneElement(k,el,start){
		return wrap(api(start,k,1),el);
	}
	function queries(el,k,t){
		var nodes,children;
		def(el,'childNodes',{get:function(){
			return nodes||(nodes=collection(el,k,op.Nodes,''));
		}});
		method(el,'compareDocumentPosition',function(other){
			return api(op.Position,this===doc?0:verified(this).k,other===doc?0:verified(other).k);
		});
		method(el,'contains',function(other){
			return other!=null && !!api(op.Contains,this===doc?0:verified(this).k,other===doc?0:verified(other).k);
		});
		if(t!==9 && t!==11){
			def(el,'nextElementSibling',{get:function(){
				return oneElement(k,el,op.NextSibling);
			}});
			def(el,'previousElementSibling',{get:function(){
				return oneElement(k,el,op.PreviousSibling);
			}});
		}
		if(t!==1 && t!==9 && t!==11)
			return;
		def(el,'children',{get:function(){
			return children||(children=collection(el,k,op.Children,''));
		}});
		def(el,'childElementCount',{get:function(){
			return api(op.Children,k,'',-1);
		}});
		def(el,'firstElementChild',{get:function(){
			return oneElement(k,el,op.FirstChild);
		}});
		def(el,'lastElementChild',{get:function(){
			return oneElement(k,el,op.LastChild);
		}});
		method(el,'querySelector',function(q){
			return select(el,k,op.First,q);
		});
		method(el,'querySelectorAll',function(q){
			return select(el,k,op.All,q);
		});
		if(t===1){
			method(el,'matches',function(q){
				return select(this,verified(this).k,op.Matches,q);
			});
			method(el,'closest',function(q){
				return select(this,verified(this).k,op.Closest,q);
			});
		}else{
			method(el,'getElementById',function(id){
				return wrap(api(op.Lookup,k,str(id),0),el);
			});
		}
		if(t!==11){
			method(el,'getElementsByTagName',function(name){
				return collection(el,k,op.Tags,str(name));
			});
			method(el,'getElementsByClassName',function(name){
				return collection(el,k,op.Classes,str(name));
			});
		}
	}
	function tokens(value){
		var a=list(), s='', seen=create(null);
		for(var i=0;i<=value.length;i++){
			var c=code(value,i);
			if(i===value.length || c===32 || c===9 || c===10 || c===12 || c===13){
				if(s && !seen[s]){
					a[a.length++]=s;
					seen[s]=true;
				}
				s='';
			}else
				s+=value[i];
		}
		return a;
	}
	function tokenList(read,write){
		function check(v){
			v=str(v);
			if(!v)
				fail('SyntaxError');
			if(tokens(v)[0]!==v)
				fail('InvalidCharacterError');
			return v;
		}
		function find(a,s){
			for(var i=0;i<a.length;i++)
				if(a[i]===s)
					return i;
			return -1;
		}
		function save(a){
			var text='';
			for(var i=0;i<a.length;i++)
				if(a[i])
					text+=(text?' ':'')+a[i];
			write(text);
		}
		function change(args,add){
			var v=list();
			for(var i=0;i<args.length;i++)
				v[v.length++]=check(args[i]);
			var a=tokens(read());
			for(i=0;i<v.length;i++){
				var pos=find(a,v[i]);
				if(add && pos<0)
					a[a.length++]=v[i];
				if(!add && pos>=0)
					a[pos]='';
			}
			save(a);
		}
		var obj=numbered(function(){
			return tokens(read()).length;
		},function(i){
			return tokens(read())[i]||null;
		},null);
		def(obj,'value',{get:read,set:write});
		method(obj,'toString',read);
		method(obj,'contains',function(v){
			v=str(v);
			return find(tokens(read()),v)>=0;
		});
		method(obj,'add',function(){
			change(arguments,true);
		});
		method(obj,'remove',function(){
			change(arguments,false);
		});
		method(obj,'toggle',function(v,force){
			v=check(v);
			var a=tokens(read()), pos=find(a,v), on=arguments.length>1?!!force:pos<0;
			if(on && pos<0)
				a[a.length++]=v;
			else if(!on && pos>=0)
				a[pos]='';
			else
				return on;
			save(a);
			return on;
		});
		method(obj,'replace',function(old,next){
			old=check(old);
			next=check(next);
			var a=tokens(read()), i=find(a,old), j=find(a,next);
			if(i<0)
				return false;
			if(j>i)
				a[j]='';
			a[i]=j<0 || j>=i?next:'';
			save(a);
			return true;
		});
		return obj;
	}
	function dataMap(names,read,write){
		function attribute(key){
			if(typeof key!=='string')
				return null;
			var name='data-';
			for(var i=0;i<key.length;i++){
				var c=code(key,i);
				if(c===45 && code(key,i+1)>=97 && code(key,i+1)<=122)
					return null;
				name+=c>=65 && c<=90?'-'+small[c-65]:key[i];
			}
			return name;
		}
		function lookup(key){
			var name=attribute(key), value=name && read(name);
			return value===null?undefined:value;
		}
		function assign(target,key,value){
			var name=attribute(key);
			if(!name)
				fail('SyntaxError');
			write(name,value,false);
			return true;
		}
		return new proxy(create(null),{
			get:function(target,key){
				return lookup(key);
			},
			has:function(target,key){
				return lookup(key)!==undefined;
			},
			ownKeys:function(){
				var all=names(), keys=[];
				for(var i=0;i<all.length;i++){
					var name=all[i], key='';
					if(name[0]!=='d' || name[1]!=='a' || name[2]!=='t' || name[3]!=='a' || name[4]!=='-')
						continue;
					for(var j=5;j<name.length;j++){
						var c=code(name,j+1);
						if(name[j]==='-' && c>=97 && c<=122){
							key+='ABCDEFGHIJKLMNOPQRSTUVWXYZ'[c-97];
							j++;
						}else
							key+=name[j];
					}
					def(keys,keys.length,{value:key});
				}
				return keys;
			},
			getOwnPropertyDescriptor:function(target,key){
				var value=lookup(key);
				if(value!==undefined)
					return {value:value,configurable:true,enumerable:true,writable:true};
			},
			set:assign,
			defineProperty:function(target,key,descriptor){
				return descriptor.configurable===true && own(descriptor,'value') && assign(target,key,descriptor.value);
			},
			preventExtensions:function(){
				return false;
			},
			deleteProperty:function(target,key){
				var name=attribute(key);
				if(name && read(name)!==null)
					write(name,'',true);
				return true;
			}
		});
	}
	function writeAttribute(el,k,name,value,remove){
		var report=interested(el,'attributes',name);
		var missing=report && remove && api(op.Attr,k,name)===undefined;
		if(!(remove?api(op.Attr,k,name,0):api(op.Attr,k,name,1,value)))
			fail('NotSupportedError');
		if(report && !missing)
			report();
	}
	function attributes(el,k,kind){
		var classes, data;
		function names(){
			var all=[], key=verified(el).k;
			for(var i=0;;i++){
				var name=api(op.Attr,key,undefined,i);
				if(name===undefined)
					return all;
				appendValue(all,name);
			}
		}
		function read(name){
			var text=api(op.Attr,verified(el).k,lower(str(name)));
			return text===undefined?null:text;
		}
		function write(name,value,remove){
			name=lower(str(name));
			if(!remove)
				value=str(value);
			if(name==='open' && (kind&1)){
				if(remove || value==='')
					api(op.PutOpen,k,remove?0:1);
				return;
			}
			writeAttribute(el,k,name,value,remove);
		}
		function className(){
			return read('class')||'';
		}
		function setClass(v){
			write('class',v,false);
		}
		method(el,'getAttribute',read);
		method(el,'getAttributeNames',names);
		method(el,'toggleAttribute',function(name,force){
			name=str(name);
			var present=read(name)!==null;
			var wanted=arguments.length>1?!!force:!present;
			if(wanted!==present)
				write(name,'',!wanted);
			return wanted;
		});
		def(el,'dataset',{get:function(){
			return data||(data=dataMap(names,read,write));
		}});
		def(el,'hidden',{get:function(){
			return read('hidden')!==null;
		},set:function(value){
			write('hidden','',!value);
		}});
		def(el,'role',{get:function(){
			return read('role');
		},set:function(value){
			write('role',value,value==null);
		}});
		if(el.nodeName==='INPUT' || el.nodeName==='TEXTAREA')
			def(el,'placeholder',{get:function(){
				return read('placeholder')||'';
			},set:function(value){
				write('placeholder',value,false);
			}});
		method(el,'hasAttribute',function(name){
			return read(name)!==null;
		});
		method(el,'setAttribute',function(name,value){
			write(name,value,false);
		});
		method(el,'removeAttribute',function(name){
			write(name,'',true);
		});
		def(el,'id',{get:function(){
			return read('id')||'';
		},set:function(v){
			write('id',v,false);
		}});
		def(el,'className',{get:className,set:setClass});
		def(el,'classList',{get:function(){
			return classes||(classes=tokenList(className,setClass));
		}});
	}
	installDocument();
