#pragma once

#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include "bytecode.h"

/**
 * The shape of a `$class$methods$Name` builder whose method table can be shared
 * by every instance of the class (DEVELOPMENT.md PHASE 6.8): `self` in, a fresh
 * map, one `CLOSURE` + `SETTABLE` pair per method, the map back, and no call to
 * a parent builder. Each method captures exactly the builder's `self` and
 * nothing else, so its body reads the receiver from upvalue 0.
 *
 * Both backends read the shape here so they cannot drift apart: the AOT
 * rewrites those bodies to take `self` as a hidden parameter, while the VM
 * caches the table and rebinds the receiver at each call.
 */
struct MethodTableShape {
  std::string className;
  /**
   * Method name and body, in table order.
   */
  std::vector<std::pair<std::string, const Bytecode*>> methods;
};

bool analyzeMethodBuilder(const Bytecode& proto, MethodTableShape& out);
/**
 * The shape of a `$class$fields$Name` builder that can be filled in place: a
 * fresh map, then one `LOADK` + `SETTABLE` pair per field in declaration order,
 * each value a constant. The map is then complete -- the same entries
 * `SETTABLE` would insert, in the same order -- so the backend writes the
 * entries directly instead of calling the map-set helper N times, which used to
 * cost a call, a name scan and a possible growth per field.
 *
 * A field whose initializer is an expression (`x: string = "a" + "b"`) is not
 * this shape: its builder keeps its code. So does a class with a parent, whose
 * builder calls the parent's first.
 */
struct FieldBuilderShape {
  /** The class a builder proto describes; empty for a map literal. */
  std::string className;
  /** The register the map lands in. */
  int tableRegister = 0;
  /** Each field's value and name constant, in declaration order. */
  std::vector<std::pair<int, int>> fields;
  /** The first instruction after the last pair; the caller resumes there. */
  std::size_t end = 0;
};

bool analyzeFieldBuilder(const Bytecode& proto, FieldBuilderShape& out);
/**
 * The same shape for a **map literal**: a `NEWTABLE` for a map whose entry count
 * matches the `LOADK` + `SETTABLE` pairs that follow it, every value a constant
 * and every key a distinct string. `start` is the `NEWTABLE`; the run ends where
 * the pairs stop, which is the site's `end` (not a `DECLLOCAL`, which only a
 * builder proto has).
 *
 * The fill is the same one `analyzeFieldBuilder` describes -- one allocation,
 * then the entries written directly -- so a literal costs one allocation instead
 * of one `map.set` call per entry. A computed key (`{[k]: v}`), a value that is
 * an expression, a duplicated key (the helper keeps one entry, the fill would
 * keep both) and an entry count that disagrees with the pairs are refused: the
 * literal keeps its calls.
 */
bool analyzeMapLiteral(const Bytecode& proto, std::size_t start, FieldBuilderShape& out);

/**
 * A constructor's `init` call that the backend writes out (PHASE 14.21).
 *
 * The parser emits `self.init(p0, ..., pn)` as the last statement before
 * `return self`, and an `init` whose whole body is `self.<field> = <parameter
 * or constant>` is a call that only stores. The constructor can store the same
 * values where the call would have written them, and the instance never leaves
 * the frame in between. A body with any other statement -- a call, a branch, an
 * expression, or a field the builder did not create -- is not this shape and
 * keeps the call.
 */
struct TrivialInitShape {
  const Bytecode* init = nullptr;
  struct Store {
    /** Index of the field in the field builder, which is its entry order. */
    int field = 0;
    /** The `init` parameter, which is also the constructor's local, or -1. */
    int param = -1;
    /** A constant of the `init` proto, when `param` is -1. */
    int constant = -1;
  };
  std::vector<Store> stores;
  /** The receiver read that opens the call; the argument loads follow. */
  std::size_t spanStart = 0;
  /** The `CALL` that invokes `init`. */
  std::size_t callIndex = 0;
};

/**
 * The shape of a class constructor's boilerplate (PHASE 14.17): the field
 * builder's call and the `$setClass` call are the two steps every instance
 * pays for and neither has a reason to be a call. The parser emits them as a
 * fixed prologue -- `$class$fields$Name()`, `$class$methods$Name(self)`,
 * `$setClass(self, "Name", $methods)` -- so the backend can fill the map in
 * place and write the class identity with two stores instead.
 *
 * Only a root class matches: a child's builder calls its parent's, so its field
 * map is not a list of constant pairs, and the analysis refuses it rather than
 * guessing. `setClassIndex` is the `CALL` to replace; `selfRegister`,
 * `nameRegister` and `methodsRegister` are the registers the preceding
 * instructions already loaded, so the replacement is two stores.
 */
struct ConstructorShape {
  const Bytecode* fieldsBuilder = nullptr;
  /** The `$class$methods$<Name>` builder the prologue calls, when present. */
  const Bytecode* methodsBuilder = nullptr;
  /**
   * The hidden slot that builder caches its shared table in, or -1. Filled by
   * the lowering, which is where the shared tables are discovered: a non-empty
   * slot lets the constructor take the table without a call (PHASE 14.18).
   */
  int methodsCacheSlot = -1;
  /** First instruction after the parameter bindings; the shape starts there. */
  std::size_t bodyStart = 0;
  /** The builder's own shape; its constants are the ones the fill reads. */
  FieldBuilderShape fields;
  std::size_t setClassIndex = 0;
  int selfRegister = 0;
  int nameRegister = 0;
  int methodsRegister = 0;
  /**
   * The `init` call the constructor can write out instead of making, when its
   * body is only stores of its parameters or constants (PHASE 14.21).
   */
  TrivialInitShape init;
};

bool analyzeConstructor(const Bytecode& proto, const Bytecode& chunk,
                        const std::unordered_set<std::size_t>& jumpTargets, ConstructorShape& out);

/**
 * Every member name the chunk reads as a value (a `GETTABLE` that is not a
 * call callee). A shared table stores unbound bodies, so a class whose method
 * name appears here must keep the per-instance representation: the read has to
 * answer a bound closure. Both backends ask this, so the rule cannot drift.
 */
std::unordered_set<std::string> memberNamesReadAsValue(const Bytecode& chunk);

/**
 * The builders another builder calls: a class with a child clones its table and
 * reaches it through `$super$Parent`, so it keeps the per-instance table.
 */
std::unordered_set<std::string> parentMethodBuilders(const Bytecode& chunk);

/**
 * Whether a matched builder may share its table: no `$`-prefixed entry (the
 * parser's `$super$Parent`) and no method name in `readAsValue`.
 */
bool isShareableTable(const MethodTableShape& shape,
                      const std::unordered_set<std::string>& readAsValue);
