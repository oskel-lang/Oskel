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

bool analyzeMapLiteral(const Bytecode& proto, std::size_t start, FieldBuilderShape& out) {
  out = FieldBuilderShape{};
  // A `$class$fields$` builder is `analyzeFieldBuilder`'s shape and the class
  // path owns it (it also has to close on the `DECLLOCAL`); taking it here would
  // move a class's counters without changing what the image does.
  if (proto.name.rfind(kFieldsPrefix, 0) == 0) return false;
  if (start >= proto.code.size()) return false;
  const Instruction& newTable = proto.code[start];
  if (newTable.op != OpCode::NEWTABLE || newTable.c != 1) return false;
  if (newTable.b <= 0) return false;
  std::size_t i = start + 1;
  std::vector<std::pair<int, int>> entries;
  std::unordered_set<std::string> keys;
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
    if (!keys.insert(key.asStr()).second) return false;  // a duplicated key
    const std::size_t valueIndex = static_cast<std::size_t>(load.b);
    if (valueIndex >= proto.constants.size()) return false;
    const Value& value = proto.constants[valueIndex];
    if (!value.isNil() && !value.isBool() && !value.isInt() && !value.isFloat() &&
        !value.isDouble() && !value.isStr()) {
      return false;
    }
    entries.emplace_back(load.b, static_cast<int>(keyIndex));
    i += 2;
  }
  if (entries.empty()) return false;
  if (entries.size() != static_cast<std::size_t>(newTable.b)) return false;
  out.tableRegister = newTable.a;
  out.fields = std::move(entries);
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

/**
 * The member name a `GETTABLE`/`SETTABLE` names, or empty for a dynamic index.
 * A constant member name travels as `constants[-c - 1]`, which is what keeps a
 * computed index (`m[k]`) and a name (`m.x`) distinguishable in one opcode.
 */
std::string memberNameAt(const Bytecode& proto, const Instruction& in) {
  if (in.c >= 0) return std::string{};
  const std::size_t index = static_cast<std::size_t>(-in.c - 1);
  if (index >= proto.constants.size()) return std::string{};
  const Value& value = proto.constants[index];
  return value.isStr() ? value.asStr() : std::string{};
}

/**
 * The proto a name refers to, searched through the whole tree: a method body is
 * a child of the `$class$methods$` builder that closes over it, not of the
 * class's constructor.
 */
const Bytecode* findProtoByName(const Bytecode& root, const std::string& name) {
  for (const std::shared_ptr<Bytecode>& child : root.children) {
    if (!child) continue;
    if (child->name == name) return child.get();
    if (const Bytecode* found = findProtoByName(*child, name)) return found;
  }
  return nullptr;
}

/**
 * The body of an `init` the constructor can write out (PHASE 14.21): one
 * `self.<field> = <parameter or constant>` per statement, over fields the
 * field builder already created. The statement's discarded value leaves a
 * `MOVE` behind, which is skipped; only the epilogue may follow the last store.
 */
bool analyzeTrivialInit(const Bytecode& init, const Bytecode& fieldsBuilder,
                        const FieldBuilderShape& fields, TrivialInitShape& out) {
  out = TrivialInitShape{};
  if (init.variadic || init.upvalues.size() != 1) return false;
  const std::vector<Instruction>& code = init.code;
  std::size_t i = 0;
  while (i < code.size() && code[i].op == OpCode::DECLLOCAL) ++i;
  if (i != static_cast<std::size_t>(init.numParams)) return false;
  std::vector<TrivialInitShape::Store> stores;
  while (i < code.size()) {
    // The value a statement produces is discarded, so the compiler leaves a
    // `MOVE` between statements. It only shuffles registers and has no effect
    // on the instance, so it is skipped rather than refused.
    if (code[i].op == OpCode::MOVE) {
      ++i;
      continue;
    }
    if (i + 2 >= code.size()) break;
    const Instruction& self = code[i];
    const Instruction& value = code[i + 1];
    const Instruction& store = code[i + 2];
    if (self.op != OpCode::GETUPVAL || self.b != 0) break;
    if (store.op != OpCode::SETTABLE || store.a != value.a || store.b != self.a) break;
    const std::string name = memberNameAt(init, store);
    if (name.empty()) break;
    int field = -1;
    for (std::size_t k = 0; k < fields.fields.size(); ++k) {
      const int nameConstant = fields.fields[k].second;
      if (nameConstant < 0 ||
          static_cast<std::size_t>(nameConstant) >= fieldsBuilder.constants.size()) {
        continue;
      }
      const Value& declared = fieldsBuilder.constants[static_cast<std::size_t>(nameConstant)];
      if (declared.isStr() && declared.asStr() == name) {
        field = static_cast<int>(k);
        break;
      }
    }
    if (field < 0) break;
    TrivialInitShape::Store entry;
    entry.field = field;
    if (value.op == OpCode::GETLOCAL) {
      if (value.b < 0 || value.b >= init.numParams) break;
      entry.param = value.b;
    } else if (value.op == OpCode::LOADK) {
      if (value.b < 0 || static_cast<std::size_t>(value.b) >= init.constants.size()) break;
      const Value& constant = init.constants[static_cast<std::size_t>(value.b)];
      // A string or a float constant needs the emitter's own label or bit
      // pattern; the call keeps those until it grows one.
      if (!constant.isInt() && !constant.isBool() && !constant.isNil()) break;
      entry.constant = value.b;
    } else {
      break;
    }
    stores.push_back(entry);
    i += 3;
  }
  if (stores.empty()) return false;
  for (std::size_t k = i; k < code.size(); ++k) {
    const OpCode op = code[k].op;
    if (op != OpCode::MOVE && op != OpCode::LOADK && op != OpCode::RETURN) return false;
  }
  out.init = &init;
  out.stores = std::move(stores);
  return true;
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

  // PHASE 14.21: `$setClass` is followed by `self.init(p0, ..., pn)`. When the
  // body only stores those parameters (or constants) into declared fields, the
  // constructor writes the stores itself and the call disappears.
  const std::size_t initSpan = base + 12;
  const std::size_t initCall = initSpan + 2 + static_cast<std::size_t>(proto.numParams);
  if (initCall < code.size() && code[initSpan].op == OpCode::GETLOCAL &&
      code[initSpan + 1].op == OpCode::GETTABLE && code[initSpan + 1].b == code[initSpan].a &&
      memberNameAt(proto, code[initSpan + 1]) == "init" && code[initCall].op == OpCode::CALL &&
      code[initCall].a == code[initSpan + 1].a && code[initCall].b == proto.numParams) {
    bool argumentsAreParameters = true;
    for (int k = 0; k < proto.numParams; ++k) {
      const Instruction& argument = code[initSpan + 2 + static_cast<std::size_t>(k)];
      if (argument.op != OpCode::GETLOCAL || argument.a != code[initCall].a + 1 + k ||
          argument.b != k) {
        argumentsAreParameters = false;
        break;
      }
    }
    // Control must not enter the span: the whole range is replaced.
    for (std::size_t k = initSpan; argumentsAreParameters && k <= initCall; ++k) {
      if (jumpTargets.count(k) != 0) argumentsAreParameters = false;
    }
    if (argumentsAreParameters) {
      const Bytecode* init = findProtoByName(chunk, proto.name + ".init");
      if (init != nullptr && analyzeTrivialInit(*init, *out.fieldsBuilder, out.fields, out.init)) {
        out.init.spanStart = initSpan;
        out.init.callIndex = initCall;
      }
    }
  }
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
