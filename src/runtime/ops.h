#pragma once

#include <string>

#include "core/value.h"
#include "frontend/lexer.h"

class Runtime;

/**
 * Per-type value semantics, shared by the AST interpreter and the bytecode VM.
 *
 * Both engines call these functions instead of carrying their own copy of the
 * rules, so they cannot drift apart: `+` concatenates strings in one engine
 * exactly when it does in the other, and an error message is produced in a
 * single place. Every function reports errors through `Runtime::fail`.
 */
namespace ops {

/**
 * Applies a prefix operator.
 *
 * @param rt the engine, for error reporting
 * @param op the operator token (`-`, `!`, `~`)
 * @param operand the value it applies to
 * @param line source line of the expression
 * @param col source column of the expression
 * @return the resulting value
 * @raises RuntimeError when the operator does not accept the operand type
 */
Value unary(Runtime& rt, Tok op, const Value& operand, int line, int col);
/**
 * Applies a binary operator, including numeric promotion and string
 * concatenation.
 *
 * @param rt the engine, for error reporting
 * @param op the operator token
 * @param left the left operand
 * @param right the right operand
 * @param line source line of the expression
 * @param col source column of the expression
 * @return the resulting value
 * @raises RuntimeError when the operator does not accept the operand types
 */
Value binary(Runtime& rt, Tok op, const Value& left, const Value& right, int line, int col);
/**
 * The ordering `left < right`.
 *
 * Every comparison operator is derived from it (`>` swaps the operands, `<=`
 * negates it), so a change here changes all of them.
 *
 * @raises RuntimeError when the two values are not comparable
 */
bool lessThan(Runtime& rt, const Value& left, const Value& right, int line, int col);

/**
 * The `in` operator for arrays, maps, strings and ranges.
 *
 * @param rt the engine, for error reporting
 * @param needle the value looked for
 * @param haystack the container searched
 * @param line source line of the expression
 * @param col source column of the expression
 * @return true when the container holds the value
 * @raises RuntimeError when the container type does not support membership
 */
bool contains(Runtime& rt, const Value& needle, const Value& haystack, int line, int col);

/**
 * Reads `object[index]`.
 *
 * @param rt the engine, for error reporting
 * @param object an array, a string or a map
 * @param index an integer position, a slice or a string key
 * @param line source line of the expression
 * @param col source column of the expression
 * @raises RuntimeError when the receiver or the index has the wrong type, or
 * the position is out of range
 */
Value indexGet(Runtime& rt, const Value& object, const Value& index, int line, int col);
/**
 * Writes `object[index] = value`.
 *
 * @raises RuntimeError when the receiver or the index has the wrong type, or
 * the position is out of range
 */
void indexSet(Runtime& rt, const Value& object, const Value& index, Value value, int line, int col);
/**
 * Binds a method read from a class-wide table to the receiver it was read
 * from.
 *
 * The stored body is unbound: it reads `self` from upvalue 0, and the call
 * substitutes a cell holding `receiver` for that slot, so the one shared
 * closure serves every instance and a reentrant call cannot clobber it.
 *
 * @param body the unbound method body
 * @param receiver the instance the read came from
 * @return a closure bound to `receiver`
 */
Value bindUserMethod(const Value& body, const Value& receiver);

/**
 * Reads `object.name`: a map field, a class field or method, an array or string
 * method, an error field or `length`.
 *
 * @raises RuntimeError when the receiver has no such member
 */
Value memberGet(Runtime& rt, const Value& object, const std::string& name, int line, int col);
/**
 * Writes `object.name = value`, copying a shared class method table first so
 * the write stays on that instance.
 *
 * @raises RuntimeError when the receiver cannot take a member
 */
void memberSet(Runtime& rt, const Value& object, const std::string& name, Value value, int line, int col);

}  // namespace ops
