# Pinned Python behavior

Append one line per pinned behavior, with the Python file and line and a short description of the behavior. Mark the matching Rust site with `// py: <file>:<line>`.

- `disasm32.py:235-242`: x86-32 decoders have independent detail and detail-free probe modes.
- `disasm32.py:431-439`: retain the VA, bytes, mnemonic, operand text and native operand order before lifter rewrites.
- `disasm32.py:244-254`: code membership uses raw section size and excludes `.bind`.
- `disasm32.py:390-408`: translate a file window's start once and read a contiguous slice.
