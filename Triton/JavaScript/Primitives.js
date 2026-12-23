	var g=this, doc={}, cache=Object.create(null), desc=Object.getOwnPropertyDescriptor;
	var str=String, num=Number, lower=Function.prototype.call.bind(String.prototype.toLowerCase);
	var call=Function.prototype.call.bind(Function.prototype.call), ErrorType=Error;
