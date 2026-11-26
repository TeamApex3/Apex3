#ifndef APEX3_INTERP_VALUE_H
#define APEX3_INTERP_VALUE_H

#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "ast/Ast.h"

namespace apex3 {

struct Interpreter;
struct Callable;
struct UserFunction;
struct Class;
struct Instance;
struct Env;
struct Namespace;

// Raised by the evaluator for runtime problems. It always carries a source
// span so the live runtime can report the exact location and keep going.
struct RuntimeError {
    Span span;
    std::string message;
};

// Apex runtime value. Heap kinds (string/array/callable/instance) are shared so
// that arrays and objects have reference semantics, like PHP.
struct Value {
    enum class Type {
        Nil, Bool, Int, Float, String, Array, Callable, Instance, Namespace
    };

    Type type = Type::Nil;
    bool boolean = false;
    long long integer = 0;
    double number = 0.0;
    bool pageData = false;
    std::shared_ptr<std::string> text;
    std::shared_ptr<std::vector<Value>> array;
    std::shared_ptr<Callable> callable;
    std::shared_ptr<Instance> instance;
    std::shared_ptr<Namespace> ns;

    static Value makeNil() { return Value(); }
    static Value makeBool(bool b) {
        Value v; v.type = Type::Bool; v.boolean = b; return v;
    }
    static Value makeInt(long long i) {
        Value v; v.type = Type::Int; v.integer = i; return v;
    }
    static Value makeFloat(double d) {
        Value v; v.type = Type::Float; v.number = d; return v;
    }
    static Value makeString(const std::string& s) {
        Value v; v.type = Type::String; v.text = std::make_shared<std::string>(s); return v;
    }
    static Value makeArray(std::shared_ptr<std::vector<Value>> a) {
        Value v; v.type = Type::Array; v.array = std::move(a); return v;
    }
    static Value makeCallable(std::shared_ptr<Callable> c) {
        Value v; v.type = Type::Callable; v.callable = std::move(c); return v;
    }
    static Value makeInstance(std::shared_ptr<Instance> i) {
        Value v; v.type = Type::Instance; v.instance = std::move(i); return v;
    }
    static Value makeNamespace(std::shared_ptr<Namespace> n) {
        Value v; v.type = Type::Namespace; v.ns = std::move(n); return v;
    }
};

typedef std::function<Value(Interpreter&, std::vector<Value>&, const Span&)> NativeFn;

// Control-flow signal used to unwind from `return`.
struct ReturnSignal {
    Value value;
};

// Control-flow signal used to unwind from `throw`. Carries the thrown value so
// a surrounding `catch (e)` block can bind it.
struct UserThrow {
    Value value;
};

// Control-flow signals used to unwind from `break` and `continue`. They are
// consumed by the innermost loop/switch, never by try/catch (which only handles
// UserThrow and RuntimeError), matching the bytecode engine's jump behaviour.
struct BreakSignal {};
struct ContinueSignal {};

// Anything callable: user functions, bound methods, and built-ins.
struct Callable {
    virtual ~Callable() {}
    virtual std::string name() const = 0;
    virtual int arity() const = 0;
    virtual Value call(Interpreter& interp, std::vector<Value>& args,
                       const Span& span) = 0;
};

struct NativeFunction : Callable {
    std::string fname;
    int fixedArity = 0;
    NativeFn fn;

    std::string name() const override { return fname; }
    int arity() const override { return fixedArity; }
    Value call(Interpreter& interp, std::vector<Value>& args,
               const Span& span) override;
};

struct UserFunction : Callable {
    std::string fname;
    std::vector<std::string> params;
    std::vector<Expr*> defaults;
    int minArgs = 0;
    std::vector<Stmt*> body;
    std::shared_ptr<Env> closure;

    std::string name() const override { return fname; }
    int arity() const override { return static_cast<int>(params.size()); }
    Value call(Interpreter& interp, std::vector<Value>& args,
               const Span& span) override;
};

struct BoundMethod : Callable {
    std::shared_ptr<Instance> instance;
    std::shared_ptr<UserFunction> method;

    std::string name() const override { return method->fname; }
    int arity() const override { return method->arity(); }
    Value call(Interpreter& interp, std::vector<Value>& args,
               const Span& span) override;
};

struct Class {
    std::string name;
    std::shared_ptr<Class> super;
    std::unordered_map<std::string, std::shared_ptr<UserFunction>> methods;

    std::shared_ptr<UserFunction> find(const std::string& method) const {
        std::unordered_map<std::string, std::shared_ptr<UserFunction>>::const_iterator it =
            methods.find(method);
        if (it != methods.end()) return it->second;
        if (super) return super->find(method);
        return std::shared_ptr<UserFunction>();
    }
};

struct Instance {
    std::shared_ptr<Class> klass;
    std::unordered_map<std::string, Value> fields;
};

struct Namespace {
    std::string name;
    std::unordered_map<std::string, Value> members;
};

// Lexical scope chain.
struct Env {
    std::shared_ptr<Env> parent;
    std::unordered_map<std::string, Value> values;

    bool get(const std::string& key, Value& out) const {
        std::unordered_map<std::string, Value>::const_iterator it = values.find(key);
        if (it != values.end()) { out = it->second; return true; }
        if (parent) return parent->get(key, out);
        return false;
    }
    void define(const std::string& key, const Value& v) { values[key] = v; }
    bool assign(const std::string& key, const Value& v) {
        std::unordered_map<std::string, Value>::iterator it = values.find(key);
        if (it != values.end()) { it->second = v; return true; }
        if (parent) return parent->assign(key, v);
        return false;
    }
};

} // namespace apex3

#endif // APEX3_INTERP_VALUE_H
