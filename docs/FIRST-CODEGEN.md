# The first recompile

The original disc's `default.xex` now goes through without errors. This is how it was done, and what to do for
another version of it. The recompiler's analysis
finds functions and branches in `default.xex` on its own and lists what it couldn't resolve. Each of those needs
an entry in `game/kl2_config.toml`. GoldenEye-Recomp's `ge_config.toml` is the same kind of file, grown over many of
these rounds.

## The loop

1. `./setup.sh /path/to/disc-files`. The recompiler's whole output is in `work/codegen.log`.
2. Find `=== ANALYSIS ERRORS ===` in it. Errors are grouped by category, one line each:
   `0x<address> from 0x<where it was found>: <message>`.
3. Answer each in `game/kl2_config.toml` (below), then run `./setup.sh` again. The downloads and the CLI are kept,
   so a round takes only the codegen.
4. When it generates `work/game/generated/*.cpp`, go on with `./build-ps5.sh`. Commit `kl2_config.toml` after every
   round that helps.

Read the code around an address with the SDK's own disassembler (`ppc-dis` from the SDK's `tools/binutils`, built
standalone as for L4D2; it knows VMX128), or load `default.xex` in IDA or Ghidra with an XEX loader.

## What goes in kl2_config.toml

- **A function the analysis sized or split wrongly** (overlapping functions, a function running into the next, code
  reached only through a pointer): `[functions]` with `size`, or `end`, or a `name` to make an address its own
  function.
  ```toml
  [functions]
  0x82123450 = { size = 0x60 }
  0x82200000 = { name = "kl2_continuation_82200000" }
  ```
- **A switch the analysis can't follow** (a `bctr` through a table): `[[switch_tables]]` with the address of the
  `bctr`, the register holding the index, and the case labels in order.
  ```toml
  [[switch_tables]]
  address = 0x82345678
  register = 11
  labels = [0x82345690, 0x823456A0, 0x823456B0]
  ```
- **Data inside a code section** (constants or tables the compiler put between functions):
  `[[invalid_instructions]]` with the word and how many bytes to skip.
- **setjmp / longjmp**: the CRT's, once found (`kl2_manifest.toml`). Glacier-era IOI code may use them for error
  recovery; without them a longjmp can't be translated.
- `[analysis]` tuning (`max_jump_extension`, `data_region_threshold`, `large_function_threshold`) only when many
  errors share one cause.

## What to expect

A full retail disc game is a much bigger image than an XBLA title like GoldenEye: run `python3 tools/xex-info.py`
to see its size. Expect several rounds, and a long PS5 compile (the generated code is millions of lines).

After codegen, the order of work is reEye's: compile with the PS5 compiler, link with no raw syscalls, boot to the
game's first frame with the log, then picture, input and sound (`docs/PORTING.md`).
