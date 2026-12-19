#include "frontend/diagnostic.h"

#include <algorithm>
#include <string>

#include "core/util.h"
#include "core/value.h"
#include "platform.h"

namespace {

std::string lineText(const std::string& source, int line) {
  size_t pos = 0;
  int current = 1;
  while (current < line) {
    size_t breakAt = source.find_first_of("\r\n", pos);
    if (breakAt == std::string::npos) {
      pos = source.size();
      break;
    }
    pos = breakAt + 1;
    if (source[breakAt] == '\r' && pos < source.size() && source[pos] == '\n') ++pos;
    ++current;
  }
  size_t end = source.find_first_of("\r\n", pos);
  if (end == std::string::npos) end = source.size();
  return source.substr(pos, end - pos);
}

size_t displayColumns(const std::string& text, size_t byteCount) {
  size_t columns = 0;
  for (size_t i = 0; i < text.size() && i < byteCount; ++i) {
    if ((static_cast<unsigned char>(text[i]) & 0xC0) != 0x80) ++columns;
  }
  return columns;
}

void printSnippet(const std::string& sourceName, const std::string& source, int line, int col,
                  const std::string& kind, const std::string& message, Platform& platform) {
  std::string text = lineText(source, line);
  size_t gutter = std::to_string(std::max(line, 1)).size();
  size_t byteColumn = col > 0 ? static_cast<size_t>(col - 1) : 0;
  size_t caret = displayColumns(text, std::min(byteColumn, text.size()));

  std::string out;
  out += sourceName + ':' + std::to_string(line) + ':' + std::to_string(col) + ": " + kind + ": " + message + '\n';
  // The code line prints `<number> | <text>`, so its `|` sits at column
  // `gutter + 1` (gutter digits, one space). The two guide lines must indent to
  // that same column, or the caret points one column off the code.
  out += std::string(gutter + 1, ' ') + "|\n";
  out += std::to_string(line) + ' ' + '|' + ' ' + text + '\n';
  out += std::string(gutter + 1, ' ') + '|' + ' ' + std::string(caret, ' ') + "^\n";
  platform.writeErr(out.data(), out.size());
  platform.flush(Platform::kStderr);
}

}  // namespace

void printCompileError(const std::string& sourceName, const std::string& source,
                       const CompileError& error, Platform& platform) {
  printSnippet(sourceName, source, error.line, error.col, "error", error.message, platform);
}

void printCompileWarning(const std::string& sourceName, const std::string& source,
                         const Warning& warning, Platform& platform) {
  printSnippet(sourceName, source, warning.line, warning.col, "warning", warning.message, platform);
}

void printRuntimeError(const std::string& sourceName, const std::string& source,
                       const RuntimeError& error, Platform& platform) {
  printSnippet(sourceName, source, error.line, error.col, "runtime error", error.message, platform);

  const std::size_t total = error.stackDepth != 0 ? error.stackDepth : error.stack.size();
  if (total != 0) {
    // Deep recursion (or a long call chain) can build a stack of thousands of
    // frames; printing every one buries the actual error. Keep the innermost
    // and the outermost frames and elide the middle, so the message stays
    // readable and the trace stays bounded regardless of depth.
    constexpr std::size_t kHead = RuntimeError::kHead;
    constexpr std::size_t kTail = RuntimeError::kTail;
    const bool truncated = error.stack.size() < total;

    std::string out = "stack trace:\n";
    auto printFrame = [&](const Frame& frame) {
      out += "  at " + frame.function + " (" + sourceName + ':' + std::to_string(frame.line) + ':'
             + std::to_string(frame.col) + ")\n";
    };

    if (truncated) {
      // The captured trace is the outermost kHead frames (outermost first)
      // followed by the innermost kTail (innermost first).
      for (std::size_t i = 0; i < kHead; ++i) {
        printFrame(error.stack[i]);
      }
      out += "  ... " + std::to_string(total - kHead - kTail) + " more ...\n";
      for (std::size_t i = 0; i < kTail; ++i) {
        printFrame(error.stack[kHead + i]);
      }
    } else {
      // The stored stack is innermost-first; the trace prints outermost-first.
      const bool elide = total > kHead + kTail;
      const std::size_t headCount = elide ? kHead : total;
      for (std::size_t i = 0; i < headCount; ++i) {
        printFrame(error.stack[total - 1 - i]);
      }
      if (elide) {
        out += "  ... " + std::to_string(total - kHead - kTail) + " more ...\n";
        for (std::size_t i = 0; i < kTail; ++i) {
          printFrame(error.stack[kTail - 1 - i]);
        }
      }
    }
    platform.writeErr(out.data(), out.size());
    platform.flush(Platform::kStderr);
  }
}

namespace {

std::string diagnosticObjectJson(const std::string& sourceName, const char* severity, int line,
                                 int col, const std::string& code, const std::string& message) {
  std::string out = "{\"file\":\"";
  out += jsonEscape(sourceName);
  out += "\",\"line\":";
  out += std::to_string(line);
  out += ",\"column\":";
  out += std::to_string(col);
  out += ",\"severity\":\"";
  out += severity;
  out += "\",\"code\":";
  // An empty code is `null`, not `""`: a tool tests the field for a value, and
  // an empty string would look like a code nobody registered.
  if (code.empty()) {
    out += "null";
  } else {
    out += '"';
    out += jsonEscape(code);
    out += '"';
  }
  out += ",\"message\":\"";
  out += jsonEscape(message);
  out += "\"}";
  return out;
}

}  // namespace

std::string checkResultJson(const std::string& sourceName, const std::vector<Warning>& warnings,
                            bool ok, const CompileError& error) {
  std::string out = "{\"ok\":";
  out += ok ? "true" : "false";
  out += ",\"file\":\"";
  out += jsonEscape(sourceName);
  out += "\",\"diagnostics\":[";
  bool first = true;
  for (const Warning& warning : warnings) {
    if (!first) out += ',';
    first = false;
    out += diagnosticObjectJson(sourceName, "warning", warning.line, warning.col, warning.code,
                                warning.message);
  }
  if (!ok) {
    if (!first) out += ',';
    out +=
        diagnosticObjectJson(sourceName, "error", error.line, error.col, error.code, error.message);
  }
  out += "]}";
  return out;
}
