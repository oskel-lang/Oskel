#pragma once

#include <string>

#include "core/value.h"

class Runtime;

/**
 * Registers the standard library in the runtime's global scope.
 *
 * @param rt the engine that receives the bindings
 */
void registerBuiltins(Runtime& rt);

/**
 * Looks up a built-in method on a value (`array.push`, `string.upper`,
 * `map.keys`, ...).
 *
 * @param rt the engine, for error reporting
 * @param receiver the value the method is read from
 * @param name the method name
 * @param out receives the bound method when it exists
 * @return false when the receiver has no such method
 */
bool bindMethod(Runtime& rt, const Value& receiver, const std::string& name, Value& out);
