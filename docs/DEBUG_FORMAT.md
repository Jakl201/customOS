# What the compiler writes down for debuggers

`xcc` adds four sections to a program unless it is called with `-s`: `.symtab` and `.strtab` in the usual format of ELF, with the functions of the program and of the library, `.shstrtab`, and `.xdebug`. DWARF was not used: it is far larger than what one compiler and one debugger need. Tools that only know ELF still find the names of functions.

`.xdebug` is text. The first line is `XDEBUG 1`. Each following line begins with a letter. Addresses are hexadecimal, all other numbers decimal. A name is the rest of the line and may contain spaces.

| Line | Meaning |
|---|---|
| `F NUMBER PATH` | A source file, numbered from 0, with its full path |
| `L ADDRESS FILE LINE` | From this address on the code belongs to this line. Sorted by address. |
| `T NUMBER KIND SIZE BASE NAME` | A type, numbered from 1 |
| `M TYPE OFFSET BIT WIDTH NAME` | A member of the structure or union in the `T` line before; `BIT` and `WIDTH` are 0 unless it is a bit field; the name is `-` if it has none |
| `G ADDRESS TYPE NAME` | A variable outside of functions |
| `P ADDRESS SIZE TYPE NAME` | A function; the type is that of its result |
| `A TYPE OFFSET FROM TO NAME` | A parameter of the function in the `P` line before |
| `V TYPE OFFSET FROM TO NAME` | A variable of this function |

`OFFSET` of a variable counts from the register `rbp`. `FROM` and `TO` are the first and the last line of the source in which the variable is known.

| Kind | Type | `SIZE`, `BASE` |
|---|---|---|
| `c` `C` | `char`, signed and unsigned | bytes, 0 |
| `i` `n` | other integers, signed and unsigned | bytes, 0 |
| `b` | `_Bool` | 1, 0 |
| `d` | `float`, `double` | bytes, 0 |
| `*` | pointer | 8, the type it points to |
| `[` | array | number of elements, their type |
| `s` `u` | structure, union | bytes, 0 |
| `f` `v` | function, `void` | not used |

A type may be named before its own line follows, because structures can point to themselves.

Every function begins with `push rbp; mov rbp, rsp`. The list of calls is found by following `rbp`: at `[rbp]` is that of the caller, at `[rbp + 8]` the address of return. The library is compiled without this; from inside of it the debugger looks for the first address on the stack that belongs to the program.

The reader is `read_info()` in `user/lib/debug.c`, the writer `link_program()` in `user/bin/xcc/link.c`.
