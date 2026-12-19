# Slip

**S**treamlined **L**anguage for **I**C **P**rototyping — a minimal HDL DSL compiler that compiles `.slip` source files into synthesizable SystemVerilog.

> *Slip* — to move smoothly and effortlessly. Write hardware descriptions that flow from intent to implementation.

English | **[中文](README_CN.md)** | **[User Manual (PDF)](docs/tex/user-manual.pdf)**

> The IEEE standard documents referenced during development (1364-2005, 1800-2017) are not distributed with this repository — obtain them from [IEEE Xplore](https://ieeexplore.ieee.org/).

[Project builds, profiles, warning policy and debugging](docs/practical-projects.md) · [VS Code and LSP](editors/vscode/README.md) · [Vim / Neovim](editors/vim/README.md) · [SV interoperability example](examples/interop/slip.conf)

## Overview

Slip is a compact hardware description language designed as syntactic sugar over SystemVerilog. It provides a streamlined syntax for common hardware design patterns — signal declarations, combinational and sequential logic, module instantiation with regex port mapping, and compile-time metaprogramming — while generating clean, human-readable SystemVerilog output.

Slip is a C++20 compiler that links directly to [slang](https://github.com/MikePopoloski/slang) for constant evaluation, IP reflection and whole-design validation. The Python implementation is maintained on the [`python-reference` branch](https://github.com/himingway/slip/tree/python-reference). See [compiler design and compatibility](docs/development.md).

## Features

- **Inferred port directions** — no `input`/`output` keywords; directions are derived from signal usage
- **Implicit signal declarations** — automatically created ports and internal signals carry `implicit port` / `implicit logic` comments; inferred directions, defaulted types and width sources are also marked
- **Instance port width inference** — signals connected to instance ports automatically inherit the target port's width, annotated with `// width from X.Y` in generated SV
- **Sequential blocks** — `seq (clk, neg: rst_n) { ... }` generates `always_ff` with automatic blocking-to-nonblocking conversion
- **Combinational blocks** — `comb { ... }` generates `always_comb`
- **Initial blocks** — `initial { ... }` generates `initial begin ... end` for testbenches and initialization
- **Procedural for loops** — `for` inside `seq`/`comb` blocks generates SV `for` statements, with `i++` and `i += expr` step support
- **Case statements** — `case`/`casez`/`casex` with multi-pattern, default, and `?` wildcard support
- **Inside operator** — `x inside {1, 2, 3}` for set membership testing
- **Compound assignments** — `+=`, `-=`, `*=`, `/=`, `%=`, `&=`, `|=`, `^=`, `<<=`, `>>=`, `<<<=`, `>>>=` desugared at parse time
- **Compile-time metaprogramming** — `` `for `` loops and `` `if `` conditionals with SystemVerilog constant evaluation
- **Template identifiers** — `` `for `` loop variables expand inside identifier names, including multi-variable names like `a`i_`j`
- **Full operator set** — arithmetic shifts (`<<<`/`>>>`), exponentiation (`**`), case equality (`===`/`!==`), width cast (`8'(expr)`)
- **Replication syntax** — `{4{1'b0}}` generates correct SystemVerilog replication
- **Module instantiation** — concise syntax with same-name shorthand (`.clk`), explicit connections, and regex port mapping
- **Include directive** — `include "helpers.slip"` imports `defun` functions and modules from other Slip files with recursive resolution and cycle detection
- **IP integration** — automatic port/parameter reflection of external SystemVerilog IP via slang, with VCS filelist (`-f`) support and recursive directory scanning
- **Parameter and localparam** — module-level parameters with override, body-level localparams without
- **Multi-driver detection** — a signal driven by multiple `seq`/`comb` blocks or continuous assignments raises a compile error (disjoint bit-ranges are allowed)
- **Combinational loop detection** — feedback loops inside `comb` blocks are detected and reported as errors
- **Width mismatch warnings** — assignment and instance port width mismatches are reported as warnings; unsized constants are range-checked against the target instead of assumed 32-bit
- **Module topological sort** — interfaces are resolved in dependency order; cyclic dependencies raise a compile error
- **Constant validation** — bare integers in port connections are rejected; integer literal radix is validated
- **Dangling port marker** — `.rst_n(_)` leaves a port intentionally unconnected

## Quick Example

```slip
module pipeline #(param STAGES = 3, param WIDTH = 8) (clk, rst_n, din, dout) {
    logic clk;
    logic rst_n;
    logic [WIDTH-1:0] din;
    logic [WIDTH-1:0] dout;
    logic [WIDTH-1:0] stage [0:STAGES-1];   // unpacked array of stages

    seq (clk, neg: rst_n) {
        if (!rst_n) {
            // Compile-time loop unrolling with template identifiers
            `for (`i = 0; `i < STAGES; `i = `i + 1) {
                stage[`i] = 0;
            }
        } else {
            stage[0] = din;
            `for (`i = 1; `i < STAGES; `i = `i + 1) {
                stage[`i] = stage[`i - 1];   // template variable in an index
            }
        }
    }

    assign dout = stage[STAGES-1];
}
```

Generates (all blocking assignments in `seq` become nonblocking, so every
stage samples the pre-clock value — a true shift register):

```systemverilog
module pipeline #(
    parameter STAGES = 3,
    parameter WIDTH = 8
) (
    input logic clk,
    input logic rst_n,
    input logic [WIDTH - 1:0] din,
    output logic [WIDTH - 1:0] dout
);

    if (STAGES !== (3)) begin : __slip_frozen_STAGES
        $error("STAGES controls Slip compile-time expansion and cannot be overridden");
    end

    logic [WIDTH - 1:0] stage [0:STAGES - 1];

    assign dout = stage[STAGES - 1];

    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            stage[0] <= 0;
            stage[1] <= 0;
            stage[2] <= 0;
        end else begin
            stage[0] <= din;
            stage[1] <= stage[0];
            stage[2] <= stage[1];
        end
    end

endmodule
```

## Syntax Reference

### Include Directive

```slip
include "helpers.slip";     // import defun functions and modules from another file
include "utils/common.slip"; // relative paths resolved from the including file

module top (clk, rst_n) {
    logic clk;
    logic rst_n;
    inner u1 { .clk, .rst_n, "data_(.*)" => "$prefix(\1)" };
}
```

Include statements must appear at the top level (outside module bodies). Included files are lexed and parsed, and their `defun` functions and module definitions are merged into the compilation unit. Recursive includes are supported; cycles are detected via absolute path deduplication.

### Module Declaration

```slip
module name #(param W = 8, param DEPTH = 16) (clk, rst_n, data_in, data_out) {
    // body
}
```

Parameters use the `param` keyword. Ports are listed by name only — directions are inferred automatically.

### Signals

```slip
logic [7:0] data;          // explicit width
logic flag;                // 1-bit
signed [15:0] val;         // signed
data;                      // bare declaration (defaults to logic)
logic [7:0] mem [0:15];    // array
```

### Assignments

```slip
assign y = a & b;          // with keyword
y = a + b;                 // bare assignment
```

### Sequential Logic

```slip
seq (clk, neg: rst_n) {
    if (!rst_n) begin
        counter <= 0;
    end else begin
        counter <= counter + 1;
    end
}
```

Blocking `=` inside `seq` blocks is automatically converted to non-blocking `<=`.

### Combinational Logic

```slip
comb {
    if (sel) { y = a; }
    else { y = b; }
}
```

### Case Statements

```slip
case (sel) {
    2'b00: y = a;
    2'b01: y = b;
    2'b10, 2'b11: y = c;
    default: y = 0;
}

// casez with ? wildcard
casez (opcode) {
    4'b1???: y = a;
    4'b01??: y = b;
    default: y = 0;
}
```

### Inside Operator

```slip
if (state inside {IDLE, RUN, DONE}) {
    // ...
}
```

### Initial Blocks

```slip
initial {
    clk = 0;
}
```

### Metaprogramming

```slip
// Compile-time loop with template identifiers
`for (`i = 0; `i < N; `i = `i + 1) {
    logic [7:0] data_`i;
    assign data_`i = `i;
}

// Conditional compilation
`if (ENABLE_FIFO) {
    fifo #(.DEPTH(16)) u_fifo { .clk, .din, .dout };
}
`else {
    assign dout = din;
}
```

### Module Instantiation

```slip
// Same-name shorthand: .clk means .clk(clk)
inner #(.W(16)) u1 { .clk, .data_in, .data_out(result) };

// Dangling port (left unconnected)
inner u2 { .clk, .rst_n(_), .data };

// Regex port mapping
child u3 { .clk, "data_(.*)" => "prefix_\1" };

// Multiple regex rules: first matching rule wins
child u4 { .clk, "data_(.*)" => "bus_\1", "out_(.*)" => "result_\1" };

// Regex functions: transform captured groups
child u5 { .clk, "data_(.*)" => "bus_$upper(\1)" };     // uppercase
child u6 { .clk, "ch_(.*)" => "port_$add(\1, 1)" };     // arithmetic
child u7 { .clk, "a_(.*)" => "pre_$upper(\1)_post" };   // prefix + suffix
```

**Regex Port Mapping Priority:**
1. Explicit connections (highest priority)
2. Same-name shorthand
3. Regex patterns (processed in order, first match wins)

**Built-in Regex Functions:**
- String: `$upper`, `$lower`, `$reverse`, `$substr`, `$replace`, `$concat`
- Arithmetic: `$add`, `$sub`, `$mul`, `$div`, `$mod`
- Bit: `$bit_reverse`, `$bit_select`

**Native Custom Functions (defun):**
```slip
defun prefix(s):
    return "bus_" + s

defun to_upper(s):
    return s.upper()

defun inc(n):
    return n + 1

child u1 {
    .clk,
    "data_(.*)" => "$prefix(\1)",
    "name_(.*)" => "$to_upper(\1)",
    "ch_(.*)" => "$inc(\1)"
};
```
`defun` uses a restricted Python-style expression language evaluated by the C++ interpreter. Supported features include string concatenation (`+`), string methods (`.upper()`, `.lower()`, `.reverse()`, `.replace()`, `.strip()`, `.split()`, `.startswith()`, etc.), arithmetic (`+`, `-`, `*`, `/`, `%`), method chaining, built-in functions (`len()`, `int()`, `str()`), indexing/slicing (`s[0]`, `s[1:3]`, `s[3:]`, `s[:3]`, `s[-1]`), ternary expressions.

### Special Constants

```slip
'0    // zero-fill (all bits 0)
'1    // one-fill (all bits 1)
1'b0  // width-prefixed (required for port connections)
```

## Extended RTL features

Slip supports concatenated assignments, indexed part selects, multidimensional
unpacked arrays (written as `[FIRST:LAST]` or as a size such as `[4]`), XNOR and
reduction operators (`~^`, `^~`, `~&`, `~|`), chained `` `else `if `` metaprogram
conditionals, falling-edge clocks, enums, packed structs, instance-specific
module specialization, lazy IP reflection, master/slave signal bundles,
synthesizable functions and static/runtime assertions. See the
[feature guide](docs/rtl-features.md) and [combined example](examples/features/slip.conf).

External SystemVerilog interfaces can also be instantiated with named parameters,
connected as a group, and exposed through modport ports. Field access participates
in direction, width and driver checks. See [native interfaces](docs/native-interfaces.md)
and the [parameterized example](examples/native-interface/slip.conf).

### Generated declaration comments

Generated SV marks automatically created declarations with `implicit port` or
`implicit logic`. A listed port whose direction is inferred carries
`inferred direction: input/output/inout`; an omitted base type carries
`inferred type: logic`. Existing `no width` and `width from module.port` details
remain available. Comments appear immediately before the corresponding declaration,
including non-ANSI port declarations. `inspect` exposes the same provenance;
JSON includes `direction_inferred` and `type_inferred`. Listing a port still
counts as an explicit declaration for strict checking.

## Installation

### Native C++ compiler

Requires a C++20 compiler, CMake >= 3.24 and PCRE2 development libraries. CMake uses an installed slang 10 package or fetches a pinned version and its dependencies. Building slang requires Python; running Slip does not.

```bash
cmake --preset release
cmake --build --preset release --parallel 2
ctest --preset release
build/release/slip check tests/fixtures/simple.slip
```

See [docs/development.md](docs/development.md) for offline builds, sanitizers and compatibility limits.

Install the CLI:

```sh
cmake --install build/release --prefix "$HOME/.local"
```

With `$HOME/.local/bin` on `PATH`, `slip` runs the C++ compiler.

### Release packages

[GitHub Releases](https://github.com/himingway/slip/releases) provide a Linux
x86_64 archive containing `bin/slip`, the optional Python `bin/slip-lsp`, editor
sources, documentation and examples under `share/slip`. Add the extracted `bin`
directory to PATH. Editor packages are also available separately: install the
`.vsix` in VS Code, or add the editor archive's `vim` directory to Vim/Neovim's
runtime path (see the included README). Python 3.10+ is required for LSP and
formatting. The PDF manual and `SHA256SUMS.txt` are separate release assets.

## Usage

### Project configuration

`slip init [DIR]` creates a starter project (`slip.conf`, `rtl/top.slip` and an
empty `ip/`) and refuses to touch a directory that already holds either file.

Save `slip.conf` in a project directory to run `slip build`, `slip check` or `slip inspect`:

```ini
entry = rtl/top.slip
out_dir = build/rtl
filelist = ip.f
ip_dir = "external ip"
strict = true
```

The format is one `key = value` per line with `#` comments. Paths may be bare,
double quoted or single quoted; paths containing `#` must be quoted. Double quotes
support `\"` and `\\` escapes; single quotes preserve backslashes literally.
All configured paths are resolved relative to the configuration file.

Supported keys are `entry`, `out_dir`, `filelist`, `ip_dir`, `strict`, `no_implicit`
and `widths_as_errors`. Repeat `filelist` and `ip_dir` to add multiple sources.
Unknown keys, duplicate scalar keys and invalid values produce `E_CONFIG`.
Booleans are `true` / `false`. The default output is `build` under the configuration
directory; without `entry`, provide an input on the command line. Independent
`no_implicit` and `widths_as_errors` settings override the `strict` shorthand
regardless of their order in the file.

```bash
slip build                                  # use ./slip.conf
slip check --project path/to/slip.conf       # use a project from any directory
slip inspect --project slip.conf --format=json
slip build --project slip.conf other.slip -o output
slip check --project slip.conf --widths-as-warnings
slip check --project slip.conf --allow-implicit
```

Automatic discovery checks only the current directory when no input is supplied.
An explicit input loads project settings only with `--project`. CLI input and
output paths override configured values; CLI `-ip` / `-f` paths append to project
lists and are relative to the working directory. CLI check flags apply in order:
`--strict` enables both checks, `--no-strict` disables both, and `--allow-implicit`
or `--widths-as-warnings` disables its corresponding check.

Try the [example project](examples/project/slip.conf) with
`slip check --project examples/project/slip.conf`.

### Build

```bash
slip build design.slip                    # output to ./build
slip build -o output design.slip          # output to ./output
slip build -ip ip_dir design.slip         # include external IP directory (recursive)
slip build -f ip.f design.slip            # use VCS-format filelist
slip build -f ip.f -ip ip_dir design.slip # filelist + directory (combined)
```

### Check

```bash
slip check design.slip                    # full pipeline (incl. SV validation), nothing written
slip check -ip ip_dir design.slip         # with IP directory
slip check -f ip.f design.slip            # with filelist
slip check --strict design.slip           # explicit signals; width mismatches are errors
slip check --no-implicit design.slip      # reject implicit declarations; keep width warnings
slip check --widths-as-errors design.slip # reject width mismatches; allow implicit declarations
```

### Inspect inferred interfaces and connections

```bash
slip inspect design.slip                 # ports, widths, signals and instance connections
slip inspect -f ip.f design.slip          # include external IP
slip inspect --format=json design.slip   # structured inspection on stdout
slip inspect --format=dot design.slip     # module hierarchy as a Graphviz digraph
slip inspect --format=mermaid design.slip # the same hierarchy as a Mermaid flowchart
```

`inspect` runs the same whole-design validation as `check` without writing SV.
Modules are sorted by name. Reports include implicit signals, width provenance,
parameters fixed by metaprogram expansion, and every instance port's final connection.
Connection origins distinguish explicit expressions, same-name shorthand and regex
rules. Intentionally dangling `_` connections are distinct from omitted connections.
JSON includes signal `type` and `bundles`. Scalar logic/bit ranges and omitted
connection signals are empty strings; custom types and int retain SV type sizes. An intentional
dangling connection has `signal: "_"`. Diagnostics go to stderr and can independently
use `--diagnostics=json`.

`--format=dot` and `--format=mermaid` draw the instance hierarchy instead: one node
per module, dashed nodes for external IP, and edge labels with instance names and
parameter overrides.

### Diagnostics

Default compilation reports `W_IMPLICIT` for implicit signals and ports, including
their first use, resolved width and possible spelling suggestions. `--no-implicit`
rejects them; `--strict` combines that check with `--widths-as-errors`. Names listed
in the module port list count as explicit declarations.

Generated SV validation errors and width warnings map back to the original Slip
statement or declaration. Text diagnostics show the source line and caret; expanded
metaprogram loops also show bindings such as `i=2`. JSON diagnostics use the original
`file`, `line` and `column`, with an additional `expansion` field when applicable.
Mapping is per generated line, rather than per character within an expression.

Additional warnings after successful validation are not promoted by `--strict`:

- `W_UNDRIVEN`: an internal signal is read without an assignment or instance driver.
- `W_LATCH`: incomplete `comb` assignments can infer storage; provide defaults or complete branches.
- `W_REGEX_UNUSED`: a regex rule connects no ports, including rules shadowed by explicit connections or earlier rules.
- `W_UNCONNECTED`: an instance port is omitted; use `.port(_)` to mark it intentionally unconnected.

`slip --list-warnings` enumerates the codes above with their descriptions.

Slang analyzes the elaborated RTL for undriven signals and latches, accounting for
case coverage, bit selects, loops, initialization and instance drivers. These
analysis warnings cover generated Slip modules; external IP still participates in
driver analysis and compilation validation. Analysis has resource limits for large
branches and loops, and does not replace simulation.

### Compilation guarantees

- Generated modules and external IP are elaborated together by slang, using the same parsed IP sources, defines, and include paths as interface reflection. Invalid port/parameter names and unresolved identifiers are errors.
- All modules are validated before any output file is written. A compilation error preserves existing build artifacts.
- Interfaces propagate from child modules through every wrapper. Parameter-dependent dimensions are translated into the parent scope, including instance overrides and localparam dependencies.
- Hardware expressions preserve their literal widths, signedness, four-state values, and assignment context. Slip substitutes loop variables without applying Python arithmetic to the resulting hardware expression.
- Slip instance overrides of generation parameters create distinct specialized modules; identical bindings reuse a module. Each generated module fixes its structural parameters to that generation's values and checks downstream SV overrides. Parent parameters that configure child generation are frozen as well. Ordinary RTL parameters remain overridable.
- `--strict` requires explicit signal and port declarations and treats assignment/port width mismatches as errors. It is recommended for CI; the default continues to support annotated implicit signals. Normal single-bit declarations are accepted.

### Filelist Format

Slip supports VCS-format filelist (`.f`) files:

```
// Comment
+incdir+./include
+define+DATA_WIDTH=32
./rtl/fifo.sv
./rtl/arbiter.sv
-f sub_filelist.f
```

- `+incdir+path` — include search directory
- `+define+MACRO=value` — macro definition
- `-f sub.f` — nested filelist reference
- File paths are resolved relative to the filelist location
- Duplicate files are automatically deduplicated

## Architecture

```
Source (.slip)
    │
    ▼
┌─────────┐    ┌─────────┐    ┌───────────────────┐    ┌──────────┐
│  Lexer  │───▶│  Parser │───▶│ Semantic Analysis │───▶│ Codegen  │
└─────────┘    └─────────┘    └───────────────────┘    └──────────┘
                                   │
                                   ├── Include resolution
                                   ├── Metaprogramming expansion
                                   ├── Symbol collection
                                   ├── Driver analysis
                                   ├── Assignment correction
                                   └── Instance resolution (with width inference)
                                                │
                                                ▼
                                       SystemVerilog (.sv)
```

The C++ implementation lives in `src/` and `include/slip/`; its tests and shared HDL fixtures live in `tests/`. The Python implementation is maintained on the [`python-reference` branch](https://github.com/himingway/slip/tree/python-reference).

1. **Lexer** — tokenization with compound operators, comments and template identifiers
2. **Parser** — recursive-descent for statements, Pratt parser for expressions
3. **Semantic Analysis** — include resolution, metaprogramming expansion, symbol collection, driver analysis, combinational loop detection, assignment correction, width mismatch checking, IR building, instance resolution with port width inference
4. **Codegen** — IR-to-SystemVerilog emission with slang validation and review annotations (`// implicit`, `// no width`, `// width from X.Y`)

## Running Tests

```sh
ctest --preset release
cmake --preset sanitize
cmake --build --preset sanitize --parallel 2
ctest --preset sanitize
```

With Verilator installed, CTest also runs four independent simulations covering pipeline arithmetic, combinational logic, state machines, and parameterized arrays. See [testing and coverage](docs/testing.md) for independent regressions, sanitizer checks, coverage reports and fuzzing.

## License

This project is licensed under the MIT License. See the [LICENSE](LICENSE) file for details.
