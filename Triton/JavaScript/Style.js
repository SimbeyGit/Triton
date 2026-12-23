	var small='abcdefghijklmnopqrstuvwxyz';
	function cssName(name){
		if(name==='cssFloat')
			return 'float';
		var result='';
		for(var i=0;i<name.length;i++){
			var c=code(name,i);
			result+=c>=65 && c<=90?'-'+small[c-65]:name[i];
		}
		return result;
	}
	function styleKey(name){
		name=str(name);
		return name[0]==='-' && name[1]==='-'?name:lower(name);
	}
	function styleView(el,k,computed){
		var obj=create(null);
		function run(action,key,value,flag){
			return api(op.Style,verified(el).k,action,key,value,flag);
		}
		function get(name){
			return run(computed?7:0,styleKey(name),'',0)||'';
		}
		function change(action,name,value,flag){
			if(computed)
				fail('NoModificationAllowedError');
			var report=interested(el,'attributes','style');
			var before=report && api(op.Attr,k,'style');
			if(!run(action,name,value,flag))
				fail('NotSupportedError');
			if(report && before!==api(op.Attr,k,'style'))
				report();
		}
		function set(name,value,priority){
			name=styleKey(name);
			value=value==null?'':str(value);
			priority=priority==null?'':lower(str(priority));
			if(priority && priority!=='important')
				return;
			change(value?4:6,name,value,priority?1:0);
		}
		method(obj,'getPropertyValue',get);
		method(obj,'getPropertyPriority',function(name){
			return computed?'':run(1,styleKey(name),'',0)||'';
		});
		method(obj,'setProperty',set);
		method(obj,'removeProperty',function(name){
			name=styleKey(name);
			var old=get(name);
			if(old || computed)
				change(6,name,'',0);
			return old;
		});
		method(obj,'item',function(i){
			return run(computed?9:3,'','',num(i)|0)||'';
		});
		def(obj,'length',{get:function(){
			return run(computed?8:2,'','',0);
		}});
		def(obj,'cssText',{get:function(){
			return computed?'':api(op.Attr,k,'style')||'';
		},set:function(value){
			change(5,'',str(value),0);
		}});
		return new proxy(obj,{
			get:function(target,key){
				if(own(target,key))
					return target[key];
				if(typeof key!=='string')
					return undefined;
				var i=indexOfKey(key);
				return i<0?get(cssName(key)):target.item(i)||undefined;
			},
			set:function(target,key,value){
				if(key==='cssText')
					target.cssText=value;
				else if(typeof key==='string' && !own(target,key))
					set(cssName(key),value,'');
				return true;
			}
		});
	}
	var dimensions=['','offsetWidth','offsetHeight','offsetLeft','offsetTop','clientWidth','clientHeight','clientLeft','clientTop','scrollWidth','scrollHeight','scrollLeft','scrollTop','offsetParent'];
	function dimension(el,k,i){
		var pair={get:function(){
			var value=api(op.Geometry,k,i);
			return i===13?wrap(value,el):value;
		}};
		if(i===11 || i===12)
			pair.set=function(value){
				api(op.Geometry,k,i,num(value)|0);
			};
		def(el,dimensions[i],pair);
	}
	function presentation(el,k){
		var inline;
		def(el,'style',{get:function(){
			return inline||(inline=styleView(el,k,false));
		},set:function(value){
			changeText(value);
		}});
		function changeText(value){
			el.style.cssText=value;
		}
		method(el,'scrollIntoView',function(options){
			var block=options && typeof options==='object'?options.block:null;
			api(op.Geometry,k,15,options===false || block==='end'?1:block==='nearest'?0:-1);
		});
		method(el,'getClientRects',function(){
			var packed=api(op.Geometry,k,14), rects=[];
			function part(i){
				return code(packed,i)|(code(packed,i+1)<<16);
			}
			for(var i=0;i<packed.length;i+=8){
				var x=part(i), y=part(i+2), right=part(i+4), bottom=part(i+6);
				def(rects,rects.length,{value:{x:x,y:y,left:x,top:y,right:right,bottom:bottom,width:right-x,height:bottom-y}});
			}
			method(rects,'item',function(i){
				return i>=0 && i<rects.length?rects[i]:null;
			});
			return rects;
		});
		method(el,'getBoundingClientRect',function(){
			var packed=api(op.Geometry,k,0);
			function part(i){
				return code(packed,i)|(code(packed,i+1)<<16);
			}
			return {left:part(0),top:part(2),right:part(4),bottom:part(6),x:part(0),y:part(2),width:part(8),height:part(10)};
		});
		for(var i=1;i<dimensions.length;i++)
			dimension(el,k,i);
	}
	g.getComputedStyle=function(el,pseudo){
		var r=verified(el);
		if(r.t!==1 || pseudo)
			throw new typeError('Element required');
		return styleView(el,r.k,true);
	};
