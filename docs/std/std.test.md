# std.test

Standard library: a small test framework.

Imported as `import std.test;` (qualified: `std.test.run`),
`import std.test.*;` (unqualified: `run`), or
`import { run, test, assertEqual } from std.test;`.

The framework is ordinary Oskel. It does not add a compiler feature and does
not need an annotation processor: a test file calls `run` once, registers
cases with `test`, and the framework executes them, catches each failure with
`pcall`, prints a report and exits non-zero when something failed.

  import { run, test, assertEqual } from std.test;

  run("arithmetic", () => {
    test("adds", () => {
      assertEqual(2, 1 + 1);
    });
  });

A file that uses `run` is a normal program, so `oskelp test` executes it as a
whole. A file that uses the built-in `@Test` attribute keeps the
process-per-function mode instead; do not mix both styles in one file.

The module stays on the portable primitive surface: closures, arrays, maps,
`pcall`, `panic`, `type`, `str`, `write`, `print` and `exit` all work on the
development VM and under `oskel build`.

## Functions

### `run(name: string, body: function): void`

Registers the root suite and runs it.

### `suite(name: string, body: function): void`

Nests a suite inside the current one.

### `test(name: string, body: function): void`

Declares a test case in the current suite.

### `beforeEach(body: function): void`

Registers a hook that runs before every case of the current suite.

### `afterEach(body: function): void`

Registers a hook that runs after every case of the current suite.

### `beforeAll(body: function): void`

Registers a hook that runs once before the current suite.

### `afterAll(body: function): void`

Registers a hook that runs once after the current suite.

### `fail(message: any): void`

Fails the current test with `message`.

### `assertTrue(condition: any): void`

Fails the current test unless `condition` is true.

### `assertFalse(condition: any): void`

Fails the current test unless `condition` is false.

### `assertEqual(expected: any, actual: any): void`

Fails the current test unless `actual` equals `expected`.

### `assertNotEqual(unexpected: any, actual: any): void`

Fails the current test when `actual` equals `unexpected`.

### `assertNil(value: any): void`

Fails the current test unless `value` is `nil`.

### `assertNotNil(value: any): void`

Fails the current test when `value` is `nil`.

### `assertContains(haystack: any, needle: any): void`

Fails the current test unless `haystack` contains `needle`.

### `assertNotContains(haystack: any, needle: any): void`

Fails the current test when `haystack` contains `needle`.

### `assertPanics(body: function): void`

Fails the current test unless `body` raises.

