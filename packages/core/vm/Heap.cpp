#include "vm/Vm.h"

#include <cctype>
#include <cstdlib>

#include "common/Http.h"

namespace apex3 {

bool VmValue::isObjKind(unsigned char kind) const {
    return type == Type::Obj && obj != nullptr && obj->kind == kind;
}

VmObject* Heap::add(VmObject* object) {
    objects_.push_back(object);
    return object;
}

void Heap::mark(const VmValue& value) {
    if (value.type == VmValue::Type::Obj && value.obj != nullptr) {
        markObject(value.obj);
    }
}

void Heap::markObject(VmObject* object) {
    if (object == nullptr || object->marked) return;
    object->marked = true;
    worklist_.push_back(object);
    while (!worklist_.empty()) {
        VmObject* current = worklist_.back();
        worklist_.pop_back();
        switch (current->kind) {
        case VmObject::KArray: {
            ArrayObj* array = static_cast<ArrayObj*>(current);
            for (std::size_t i = 0; i < array->items.size(); ++i) {
                if (array->items[i].type == VmValue::Type::Obj &&
                    array->items[i].obj && !array->items[i].obj->marked) {
                    array->items[i].obj->marked = true;
                    worklist_.push_back(array->items[i].obj);
                }
            }
            break;
        }
        case VmObject::KUpvalue: {
            UpvalueObj* up = static_cast<UpvalueObj*>(current);
            if (up->closed && up->closedValue.type == VmValue::Type::Obj &&
                up->closedValue.obj && !up->closedValue.obj->marked) {
                up->closedValue.obj->marked = true;
                worklist_.push_back(up->closedValue.obj);
            }
            break;
        }
        case VmObject::KFunction: {
            FunctionObj* fn = static_cast<FunctionObj*>(current);
            for (std::size_t i = 0; i < fn->chunk.constants.size(); ++i) {
                if (fn->chunk.constants[i].type == VmValue::Type::Obj &&
                    fn->chunk.constants[i].obj &&
                    !fn->chunk.constants[i].obj->marked) {
                    fn->chunk.constants[i].obj->marked = true;
                    worklist_.push_back(fn->chunk.constants[i].obj);
                }
            }
            break;
        }
        case VmObject::KClosure: {
            ClosureObj* closure = static_cast<ClosureObj*>(current);
            if (closure->fn && !closure->fn->marked) {
                closure->fn->marked = true;
                worklist_.push_back(closure->fn);
            }
            for (std::size_t i = 0; i < closure->upvalues.size(); ++i) {
                if (closure->upvalues[i] && !closure->upvalues[i]->marked) {
                    closure->upvalues[i]->marked = true;
                    worklist_.push_back(closure->upvalues[i]);
                }
            }
            break;
        }
        case VmObject::KClass: {
            ClassObj* klass = static_cast<ClassObj*>(current);
            if (klass->super && !klass->super->marked) {
                klass->super->marked = true;
                worklist_.push_back(klass->super);
            }
            std::unordered_map<std::string, ClosureObj*>::iterator it;
            for (it = klass->methods.begin(); it != klass->methods.end(); ++it) {
                if (it->second && !it->second->marked) {
                    it->second->marked = true;
                    worklist_.push_back(it->second);
                }
            }
            break;
        }
        case VmObject::KInstance: {
            InstanceObj* instance = static_cast<InstanceObj*>(current);
            if (instance->klass && !instance->klass->marked) {
                instance->klass->marked = true;
                worklist_.push_back(instance->klass);
            }
            std::unordered_map<std::string, VmValue>::iterator it;
            for (it = instance->fields.begin(); it != instance->fields.end(); ++it) {
                if (it->second.type == VmValue::Type::Obj && it->second.obj &&
                    !it->second.obj->marked) {
                    it->second.obj->marked = true;
                    worklist_.push_back(it->second.obj);
                }
            }
            break;
        }
        case VmObject::KBound: {
            BoundObj* bound = static_cast<BoundObj*>(current);
            if (bound->instance && !bound->instance->marked) {
                bound->instance->marked = true;
                worklist_.push_back(bound->instance);
            }
            if (bound->method && !bound->method->marked) {
                bound->method->marked = true;
                worklist_.push_back(bound->method);
            }
            break;
        }
        default:
            break;
        }
    }
}

std::size_t Heap::sweep() {
    std::size_t freed = 0;
    std::size_t write = 0;
    for (std::size_t i = 0; i < objects_.size(); ++i) {
        if (objects_[i]->marked) {
            objects_[i]->marked = false;
            objects_[write++] = objects_[i];
        } else {
            delete objects_[i];
            ++freed;
        }
    }
    objects_.resize(write);
    return freed;
}

void Heap::clear() {
    for (std::size_t i = 0; i < objects_.size(); ++i) delete objects_[i];
    objects_.clear();
    worklist_.clear();
}

namespace vmutil {

bool isTruthy(const VmValue& v) {
    switch (v.type) {
    case VmValue::Type::Nil: return false;
    case VmValue::Type::Bool: return v.boolean;
    case VmValue::Type::Int: return v.integer != 0;
    case VmValue::Type::Float: return v.number != 0.0;
    case VmValue::Type::Obj:
        if (v.isObjKind(VmObject::KString)) {
            return !static_cast<StringObj*>(v.obj)->value.empty();
        }
        return true;
    }
    return true;
}

bool valuesEqual(const VmValue& a, const VmValue& b) {
    if (a.type == VmValue::Type::Nil || b.type == VmValue::Type::Nil) {
        return a.type == VmValue::Type::Nil && b.type == VmValue::Type::Nil;
    }
    if (isNumber(a) && isNumber(b)) return toDouble(a) == toDouble(b);
    if (a.type != b.type) return false;
    switch (a.type) {
    case VmValue::Type::Bool: return a.boolean == b.boolean;
    case VmValue::Type::Obj:
        if (a.obj == b.obj) return true;
        if (a.obj->kind != b.obj->kind) return false;
        if (a.obj->kind == VmObject::KString) {
            return static_cast<StringObj*>(a.obj)->value ==
                   static_cast<StringObj*>(b.obj)->value;
        }
        return false;
    default:
        return false;
    }
}

std::string lowerAscii(const std::string& value) {
    std::string out = value;
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i] >= 'A' && out[i] <= 'Z') out[i] = static_cast<char>(out[i] + 32);
    }
    return out;
}

std::string queryLookup(const std::string& query, const std::string& key) {
    std::size_t pos = 0;
    while (pos <= query.size()) {
        std::size_t amp = query.find('&', pos);
        std::string pair = query.substr(pos, amp == std::string::npos
                                                 ? std::string::npos
                                                 : amp - pos);
        std::size_t eq = pair.find('=');
        std::string name = eq == std::string::npos ? pair : pair.substr(0, eq);
        if (urlDecode(name) == key) {
            return urlDecode(eq == std::string::npos ? std::string()
                                                     : pair.substr(eq + 1));
        }
        if (amp == std::string::npos) break;
        pos = amp + 1;
    }
    return std::string();
}

} // namespace vmutil

} // namespace apex3
