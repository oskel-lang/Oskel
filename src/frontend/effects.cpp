#include "effects.h"

#include <unordered_map>

#include "core/errors.h"

namespace effects {
namespace {

struct Row {
  const char* name;
  unsigned bits;
};

// Every builtin that reaches outside the program's own memory. A builtin that
// is not here does nothing observable, which is why the list is short and
// explicit: the default is "no effect" and a wrong entry in that default is a
// missed diagnostic, never a mis-compiled program.
constexpr Row kRows[] = {
    // The console, the process, the command line and the clock.
    {"print", kIo},
    {"eprint", kIo},
    {"write", kIo | kBlocking},
    {"input", kIo | kBlocking},
    {"exit", kIo},
    {"time", kIo},
    {"clock", kIo},
    // The file system. Every one of them is a system call, so every one of them
    // can park the thread; `fsSeek` and `fsClose` move a cursor or release a
    // handle and do not.
    {"readFile", kIo | kBlocking},
    {"writeFile", kIo | kBlocking},
    {"fileExists", kIo | kBlocking},
    {"fsOpen", kIo | kBlocking},
    {"fsRead", kIo | kBlocking},
    {"fsWrite", kIo | kBlocking},
    {"fsSeek", kIo},
    {"fsClose", kIo},
    {"fsRemove", kIo | kBlocking},
    {"fsRename", kIo | kBlocking},
    {"fsMkdir", kIo | kBlocking},
    {"fsRmdir", kIo | kBlocking},
    {"fsList", kIo | kBlocking},
    {"fsStat", kIo | kBlocking},
    {"fsCwd", kIo},
    {"fsChdir", kIo | kBlocking},
    // A lock, a queue and a join park the calling thread. Starting a thread, or
    // creating and closing the state one synchronizes on, reaches the operating
    // system without waiting for anything.
    {"threadSleep", kBlocking},
    {"threadJoin", kBlocking},
    {"threadStart", kIo},
    {"mutexCreate", kIo},
    {"mutexLock", kBlocking},
    {"channelCreate", kIo},
    {"channelClose", kIo},
    {"channelSend", kIo | kBlocking},
    {"channelReceive", kIo | kBlocking},
    // The park the async scheduler itself uses (`$wait` is what `sleep(ms)` and
    // a descriptor wait compile to), so an `async fn` that sleeps is reported
    // like one that reads a socket.
    {"$wait", kIo | kBlocking},
    // The dynamic loader, the C library's error slot and the C call itself.
    {"dlopen", kIo | kBlocking},
    {"dlsym", kIo},
    {"cfn", kIo | kBlocking},
    {"cErrno", kIo},
    {"cSetErrno", kIo},
    // Entropy read from the host, and the generator it advances: a `@Pure`
    // function calling either answers a different value on the same inputs, so
    // neither is a computation of its arguments.
    {"randomBytes", kIo},
    {"random", kIo},
    {"seed", kIo},
};

std::string verbPhrase(unsigned bits) {
  const bool io = (bits & kIo) != 0;
  const bool blocking = (bits & kBlocking) != 0;
  if (io && blocking) return "may do IO and block";
  return io ? "may do IO" : "may block";
}

}  // namespace

unsigned builtinEffects(const std::string& name) {
  for (const Row& row : kRows) {
    if (name == row.name) return row.bits;
  }
  return kNone;
}

std::vector<Diagnostic> analyze(const std::vector<Function>& functions) {
  const std::size_t count = functions.size();
  std::unordered_map<std::string, std::size_t> byName;
  for (std::size_t i = 0; i < count; ++i) {
    if (!functions[i].name.empty()) byName.emplace(functions[i].name, i);
  }

  // `reach` is what the function may do once its callees are counted;
  // `ownBody` is the same propagation with the function's own annotations left
  // out, so a declared effect that nothing in the body justifies is reported as
  // redundant instead of confirming itself.
  std::vector<unsigned> reach(count);
  std::vector<unsigned> ownBody(count);
  for (std::size_t i = 0; i < count; ++i) {
    reach[i] = functions[i].declared | functions[i].body;
    ownBody[i] = functions[i].body;
  }
  for (bool changed = true; changed;) {
    changed = false;
    for (std::size_t i = 0; i < count; ++i) {
      unsigned throughCalls = kNone;
      for (const CallSite& site : functions[i].calls) {
        auto at = byName.find(site.callee);
        if (at != byName.end()) throughCalls |= reach[at->second];
      }
      if ((reach[i] | throughCalls) != reach[i]) {
        reach[i] |= throughCalls;
        changed = true;
      }
      if ((ownBody[i] | throughCalls) != ownBody[i]) ownBody[i] |= throughCalls;
    }
  }

  std::vector<Diagnostic> diagnostics;
  for (std::size_t i = 0; i < count; ++i) {
    const Function& fn = functions[i];
    const std::string& label = fn.display.empty() ? fn.name : fn.display;

    if (fn.pure && reach[i] != kNone) {
      // The contract names one source: the builtin or host binding the body
      // calls when there is one, otherwise the first callee that carries the
      // effect. A second compile reports the next one once this is fixed.
      std::string message = "function '" + label + "' is declared '@Pure' but ";
      if (!fn.bodyEffects.empty()) {
        const BodyEffect& effect = fn.bodyEffects.front();
        message += "calls '" + effect.source + "', which " + verbPhrase(effect.bits);
      } else {
        for (const CallSite& site : fn.calls) {
          auto at = byName.find(site.callee);
          if (at == byName.end() || reach[at->second] == kNone) continue;
          message += "calls '" + functions[at->second].display + "', which " +
                     verbPhrase(reach[at->second]);
          break;
        }
      }
      diagnostics.push_back(
          Diagnostic{true, std::move(message), fn.line, fn.col, diag::kPureViolation, i});
    }

    if (fn.pure) {
      for (const UnknownCall& site : fn.unknown) {
        diagnostics.push_back(Diagnostic{
            false,
            "'@Pure' on function '" + label +
                "' is not verified here: the callee is a value, so the compiler cannot tell "
                "whether it does IO or blocks",
            site.line, site.col, diag::kEffectUnverifiable, i});
      }
    }

    const unsigned unjustified = fn.declared & ~ownBody[i];
    if (unjustified != kNone) {
      const char* annotation = (unjustified & kIo) != 0 ? "@IO" : "@Blocking";
      diagnostics.push_back(Diagnostic{false,
                                       std::string("'") + annotation + "' on function '" + label +
                                           "' is redundant: nothing in its body " +
                                           ((unjustified & kIo) != 0 ? "does IO" : "blocks"),
                                       fn.line, fn.col, diag::kEffectRedundant, i});
    }

    if (!fn.isAsync) continue;
    // A builtin or host binding the async body calls directly parks the whole
    // program's only thread just as a blocking callee does.
    for (const BodyEffect& effect : fn.bodyEffects) {
      if ((effect.bits & kBlocking) == 0) continue;
      diagnostics.push_back(Diagnostic{
          false,
          "'async fn " + label + "' calls '" + effect.source +
              "', which may block: the cooperative scheduler cannot preempt it, so every other "
              "task waits with it",
          effect.line, effect.col, diag::kBlockingCall, i});
    }
    for (const CallSite& site : fn.calls) {
      auto at = byName.find(site.callee);
      if (at == byName.end() || (reach[at->second] & kBlocking) == 0) continue;
      diagnostics.push_back(Diagnostic{
          false,
          "'async fn " + label + "' calls '" + functions[at->second].display +
              "', which may block: the cooperative scheduler cannot preempt it, so every other "
              "task waits with it",
          site.line, site.col, diag::kBlockingCall, i});
    }
  }
  return diagnostics;
}

}  // namespace effects
