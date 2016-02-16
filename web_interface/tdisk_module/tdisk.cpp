#include <node.h>
#include <frontend.hpp>

namespace td
{

using v8::FunctionCallbackInfo;
using v8::Isolate;
using v8::Local;
using v8::Object;
using v8::String;
using v8::Value;

void execute(const FunctionCallbackInfo<Value> &args)
{
	Isolate *isolate = args.GetIsolate();
	args.GetReturnValue().Set(String::NewFromUtf8(isolate, "Hello"));
}

void init(Local<Object> exports)
{
	NODE_SET_METHOD(exports, "execute", execute);
}

NODE_MODULE(tdisk, init)

} //end namespace td
