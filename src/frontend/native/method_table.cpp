#include "native/method_table.h"

#include "native/lower.h"

namespace {

constexpr const char* kBuilderPrefix = "$class$methods$";
constexpr const char* kFieldsPrefix = "$class$fields$";

}  // namespace

bool writesRegister(const Instruction& ins, int reg) {
  switch (ins.op) {
    case OpCode::JMP:
    case OpCode::JMP_IF_FALSE:
    case OpCode::JMP_IF_TRUE:
    case OpCode::SETTABLE:
    case OpCode::RETURN:
    case OpCode::HALT:
      return false;
    case OpCode::ITER:
      return ins.a == reg || ins.d == reg || ins.e == reg;
    default:
      return ins.a == reg;
  }
}

std::unordered_set<std::size_t> jumpTargetIndices(const Bytecode& proto) {
  std::unordered_set<std::size_t> targets;
  for (const Instruction& instr : proto.code) {
    const bool isJump = instr.op == OpCode::JMP || instr.op == OpCode::JMP_IF_FALSE ||
                        instr.op == OpCode::JMP_IF_TRUE;
    if (!isJump) continue;
    if (instr.jump >= 0 && static_cast<std::size_t>(instr.jump) <= proto.code.size()) {
      targets.insert(static_cast<std::size_t>(instr.jump));
    }
  }
  return targets;
}

// The shared bound-method fusion analysis; `include/native/lower.h` documents
// the contract. `lowerInstruction` parks the receiver in R[a] instead of
// building a closure and hands it to `oskel_bound_call`.
std::vector<int> fusedMemberCalls(const Bytecode& proto,
                                  const std::unordered_set<std::size_t>& targets) {
  constexpr std::size_t kWindow = 32;
  std::vector<int> fused(proto.code.size() + 1, 0);
  for (std::size_t i = 0; i < proto.code.size(); ++i) {
    const Instruction& get = proto.code[i];
    if (get.op != OpCode::GETTABLE || get.c >= 0) {
      continue;
    }
    for (std::size_t j = i + 1; j < proto.code.size() && j <= i + kWindow; ++j) {
      if (targets.count(j) != 0) {
        break;  // control can enter the window
      }
      const Instruction& ins = proto.code[j];
      if (ins.op == OpCode::JMP || ins.op == OpCode::JMP_IF_FALSE ||
          ins.op == OpCode::JMP_IF_TRUE || ins.op == OpCode::RETURN || ins.op == OpCode::HALT) {
        break;  // control leaves the window
      }
      if (!writesRegister(ins, get.a)) {
        continue;
      }
      if (ins.op == OpCode::CALL && ins.a == get.a) {
        fused[i] = get.c;
        fused[j] = get.c;
      }
      break;  // R[a] was rewritten by something else
    }
  }
  return fused;
}

// The field builder's shape, so the backend can fill the map in place. The
// map-set helper costs a call, a name scan and a growth check per field, and a
// constructor is the one place that runs per instance.
bool analyzeFieldBuilder(const Bytecode& proto, FieldBuilderShape& out) {
  out = FieldBuilderShape{};
  if (proto.name.rfind(kFieldsPrefix, 0) != 0) return false;
  if (proto.numParams != 0 || proto.variadic || !proto.upvalues.empty()) return false;
  if (proto.code.size() < 3) return false;
  const Instruction& newTable = proto.code[0];
  if (newTable.op != OpCode::NEWTABLE || newTable.c != 1) return false;
  std::size_t i = 1;
  std::vector<std::pair<int, int>> fields;
  while (i + 1 < proto.code.size() && proto.code[i].op == OpCode::LOADK) {
    const Instruction& load = proto.code[i];
    const Instruction& store = proto.code[i + 1];
    if (store.op != OpCode::SETTABLE || store.a != load.a || store.b != newTable.a ||
        store.c >= 0) {
      return false;
    }
    const std::size_t keyIndex = static_cast<std::size_t>(-store.c - 1);
    if (keyIndex >= proto.constants.size()) return false;
    const Value& key = proto.constants[keyIndex];
    if (!key.isStr()) return false;
    // Only a constant the image can materialise into an entry slot: the shape
    // stays a pure copy of what `SETTABLE` would insert.
    const std::size_t valueIndex = static_cast<std::size_t>(load.b);
    if (valueIndex >= proto.constants.size()) return false;
    const Value& value = proto.constants[valueIndex];
    if (!value.isNil() && !value.isBool() && !value.isInt() && !value.isFloat() &&
        !value.isDouble() && !value.isStr()) {
      return false;
    }
    fields.emplace_back(load.b, static_cast<int>(keyIndex));
    i += 2;
  }
  if (fields.empty()) return false;
  // The map is built, then returned: nothing else may touch it in between.
  if (i >= proto.code.size() || proto.code[i].op != OpCode::DECLLOCAL) return false;
  out.className = proto.name.substr(std::string(kFieldsPrefix).size());
  out.tableRegister = newTable.a;
  out.fields = std::move(fields);
  out.end = i;
  return true;
}

namespace {
// The constant a `GETGLOBAL` or a `LOADK` names, or empty when the instruction
// is not one of those or its operand is not a string.
std::string stringConstantAt(const Bytecode& proto, const Instruction& in) {
  if (in.op != OpCode::GETGLOBAL && in.op != OpCode::LOADK) return std::string{};
  if (in.b < 0 || static_cast<std::size_t>(in.b) >= proto.constants.size()) return std::string{};
  const Value& value = proto.constants[static_cast<std::size_t>(in.b)];
  return value.isStr() ? value.asStr() : std::string{};
}
}  // namespace

bool analyzeConstructor(const Bytecode& proto, const Bytecode& chunk,
                        const std::unordered_set<std::size_t>& jumpTargets, ConstructorShape& out) {
  out = ConstructorShape{};
  // A class name, not a synthesized `$` helper, and no captures: a constructor
  // is a module-level proto the parser generated.
  if (proto.name.empty() || proto.name[0] == '$') return false;
  if (proto.variadic || !proto.upvalues.empty()) return false;
  // A constructor's body opens with one `DECLLOCAL` per `init` parameter, so
  // the prologue starts after them.
  std::size_t base = 0;
  while (base < proto.code.size() && proto.code[base].op == OpCode::DECLLOCAL) ++base;
  if (base != static_cast<std::size_t>(proto.numParams)) return false;
  if (proto.code.size() < base + 12) return false;
  for (std::size_t i = 0; i < base + 12; ++i) {
    if (jumpTargets.count(i) != 0) return false;  // control can enter the prologue
  }
  const std::vector<Instruction>& code = proto.code;
  const std::string fieldsName = std::string(kFieldsPrefix) + proto.name;
  const std::string methodsName = std::string(kBuilderPrefix) + proto.name;
  if (stringConstantAt(proto, code[base + 0]) != fieldsName) return false;
  if (code[base + 1].op != OpCode::CALL || code[base + 1].a != code[base + 0].a ||
      code[base + 1].b != 0) {
    return false;
  }
  if (code[base + 2].op != OpCode::DECLLOCAL) return false;
  if (stringConstantAt(proto, code[base + 3]) != methodsName) return false;
  if (code[base + 4].op != OpCode::GETLOCAL) return false;
  if (code[base + 5].op != OpCode::CALL || code[base + 5].a != code[base + 3].a ||
      code[base + 5].b != 1) {
    return false;
  }
  if (code[base + 6].op != OpCode::DECLLOCAL) return false;
  if (stringConstantAt(proto, code[base + 7]) != "$setClass") return false;
  if (code[base + 8].op != OpCode::GETLOCAL) return false;
  if (stringConstantAt(proto, code[base + 9]) != proto.name) return false;
  if (code[base + 10].op != OpCode::GETLOCAL) return false;
  if (code[base + 11].op != OpCode::CALL || code[base + 11].a != code[base + 7].a ||
      code[base + 11].b != 3) {
    return false;
  }

  // The field map is only a list of constant pairs when the class has no
  // parent: a child's builder calls the parent's first.
  for (const std::shared_ptr<Bytecode>& child : chunk.children) {
    if (!child || child->name != fieldsName) continue;
    FieldBuilderShape fields;
    if (!analyzeFieldBuilder(*child, fields)) return false;
    if (fields.className != proto.name) return false;
    out.fieldsBuilder = child.get();
    out.fields = std::move(fields);
    break;
  }
  if (out.fieldsBuilder == nullptr) return false;
  for (const std::shared_ptr<Bytecode>& child : chunk.children) {
    if (child && child->name == methodsName) {
      out.methodsBuilder = child.get();
      break;
    }
  }
  out.bodyStart = base;
  out.setClassIndex = base + 11;
  out.selfRegister = code[base + 8].a;
  out.nameRegister = code[base + 9].a;
  out.methodsRegister = code[base + 10].a;
  return true;
}

bool analyzeMethodBuilder(const Bytecode& proto, MethodTableShape& out) {
  out = MethodTableShape{};
  if (proto.name.rfind(kBuilderPrefix, 0) != 0) return false;
  if (proto.numParams != 1 || proto.variadic || !proto.upvalues.empty()) return false;

  int tableReg = -1;
  std::vector<std::pair<std::string, const Bytecode*>> methods;
  for (std::size_t i = 0; i < proto.code.size(); ++i) {
    const Instruction& in = proto.code[i];
    switch (in.op) {
      case OpCode::NEWTABLE:
        if (tableReg != -1 || in.c != 1) return false;
        tableReg = in.a;
        break;
      case OpCode::CALL:
      case OpCode::GETGLOBAL:
      case OpCode::GETTABLE:
      case OpCode::SETGLOBAL:
      case OpCode::GETUPVAL:
      case OpCode::SETUPVAL:
        return false;
      case OpCode::CLOSURE: {
        if (i + 1 >= proto.code.size() || tableReg == -1) return false;
        const Instruction& store = proto.code[i + 1];
        if (store.op != OpCode::SETTABLE || store.a != in.a || store.b != tableReg ||
            store.c >= 0) {
          return false;
        }
        if (in.b < 0 || static_cast<std::size_t>(in.b) >= proto.children.size()) return false;
        const Bytecode* method = proto.children[static_cast<std::size_t>(in.b)].get();
        // A body that never mentions `self` captures nothing, so it takes no
        // upvalue and there is no receiver to bind: the table can still be
        // shared. Requiring exactly one upvalue made one factory method
        // (`fn make(): P { return P(); }`) cost the whole class its shared
        // table, and every instance then rebuilt the N method closures.
        if (method == nullptr || method->variadic) return false;
        if (!method->upvalues.empty() &&
            (method->upvalues.size() != 1 || !method->upvalues[0].inParentLocal ||
             method->upvalues[0].index != 0)) {
          return false;
        }
        const Value& key = proto.constants.at(static_cast<std::size_t>(-store.c - 1));
        if (!key.isStr()) return false;
        methods.emplace_back(key.asStr(), method);
        ++i;  // the paired SETTABLE
        break;
      }
      case OpCode::DECLLOCAL:
      case OpCode::SETLOCAL:
      case OpCode::GETLOCAL:
      case OpCode::MOVE:
      case OpCode::LOADK:
      case OpCode::RETURN:
      case OpCode::HALT:
        break;
      default:
        return false;
    }
  }
  if (tableReg == -1 || methods.size() != proto.children.size()) return false;
  // A nested closure inside a method body may capture the method's own locals
  // and its `self`, but nothing past the builder's own upvalue window.
  for (const auto& entry : methods) {
    for (const std::shared_ptr<Bytecode>& child : entry.second->children) {
      if (!child) continue;
      for (const UpvalDesc& desc : child->upvalues) {
        if (!desc.inParentLocal && desc.index > 0) return false;
      }
    }
  }
  out.className = proto.name.substr(std::string(kBuilderPrefix).size());
  out.methods = std::move(methods);
  return true;
}

std::unordered_set<std::string> memberNamesReadAsValue(const Bytecode& chunk) {
  std::unordered_set<std::string> names;
  std::vector<const Bytecode*> pending{&chunk};
  while (!pending.empty()) {
    const Bytecode* proto = pending.back();
    pending.pop_back();
    const std::unordered_set<std::size_t> targets = jumpTargetIndices(*proto);
    const std::vector<int> fused = fusedMemberCalls(*proto, targets);
    for (std::size_t i = 0; i < proto->code.size(); ++i) {
      const Instruction& in = proto->code[i];
      if (in.op != OpCode::GETTABLE || in.c >= 0 || fused[i] != 0) continue;
      const Value& key = proto->constants.at(static_cast<std::size_t>(-in.c - 1));
      if (key.isStr()) names.insert(key.asStr());
    }
    for (const std::shared_ptr<Bytecode>& child : proto->children) {
      if (child) pending.push_back(child.get());
    }
  }
  return names;
}

bool isShareableTable(const MethodTableShape& shape,
                      const std::unordered_set<std::string>& readAsValue) {
  for (const auto& entry : shape.methods) {
    if (entry.first.rfind("$", 0) == 0 || readAsValue.count(entry.first) != 0) return false;
  }
  return true;
}

std::unordered_set<std::string> parentMethodBuilders(const Bytecode& chunk) {
  std::unordered_set<std::string> parents;
  std::vector<const Bytecode*> pending{&chunk};
  while (!pending.empty()) {
    const Bytecode* proto = pending.back();
    pending.pop_back();
    if (proto->name.rfind(kBuilderPrefix, 0) == 0) {
      for (const Instruction& in : proto->code) {
        std::string name;
        if (in.op == OpCode::GETGLOBAL && in.b >= 0 &&
            static_cast<std::size_t>(in.b) < proto->constants.size()) {
          const Value& v = proto->constants[static_cast<std::size_t>(in.b)];
          if (v.isStr()) name = v.asStr();
        } else if (in.op == OpCode::GETTABLE && in.c < 0) {
          const Value& v = proto->constants.at(static_cast<std::size_t>(-in.c - 1));
          if (v.isStr()) name = v.asStr();
        }
        if (name.rfind(kBuilderPrefix, 0) == 0 && name != proto->name) parents.insert(name);
      }
    }
    for (const std::shared_ptr<Bytecode>& child : proto->children) {
      if (child) pending.push_back(child.get());
    }
  }
  return parents;
}
