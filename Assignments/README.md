### linker section analysis

Command executed: `objdump -h uart_driver_sim`
The command displays the sections of the compiled ELF executable.

Section descriptions:
```text
.interp - Contains the dynamic linker path.
.note.gnu.property - Stores GNU binary property information.
.note.gnu.build-id - Contains the executable's unique build ID.
.note.ABI-tag - Stores operating system ABI compatibility information.
.gnu.hash - Hash table used for efficient dynamic symbol lookup.
.dynsym - Stores dynamic linking symbols.
.dynstr - Stores strings associated with dynamic symbols.
.gnu.version - Contains dynamic symbol version information.
.gnu.version_r - Stores shared library version requirements.
.rela.dyn - Contains dynamic relocation entries.
.rela.plt - Contains relocation entries for PLT functions.
.init - Contains program initialization code.
.plt - Contains stubs for dynamically linked function calls.
.plt.got - Contains PLT-related code using the GOT.
.plt.sec - Contains secure PLT entries.
.text - Contains executable machine instructions and functions.
.fini - Contains program termination code.
.rodata - Contains read-only data, including string literals.
.eh_frame_hdr - Contains exception-handling frame information.
.eh_frame - Contains stack unwinding information.
.init_array - Contains pointers to initialization functions.
.fini_array - Contains pointers to termination functions.
.dynamic - Contains dynamic linking information.
.got - Contains addresses used for dynamic linking.
.data - Contains initialized global and static variables.
.bss - Contains uninitialized or zero-initialized global and static variables.
.comment - Contains compiler identification information.
```

Identification of requested symbols:
1. uart_hw:
   Located in .bss because it is a static global variable uninitiallized variable.
2. uart_init:
   Located in .text because it is a function containing executable machine instructions.
3. String literals:
   Generally located in .rodata because they are read-only character sequences.

![alt text](1.png)
![alt text](2.png)

### symbol analysis

command executed: 
`nm uart_driver_sim`
`gcc -Wall -Wextra -O0 -std=c99 uart_driver_sim.c -lpthread -o uart_driver_sim`
`nm uart_driver_sim | grep -E 'uart_hw|uart_init|uart_state'`

![alt text](3.png)
![alt text](4.png)
![alt text](11.png)

- uart_hw (b)
    local/static uninitialized data in the `.bss` section
    b denotes the variables is at `.bss`

- uart_init (t)
    it is stored in `.text` section as it contains executable instructions 
    t indicates local text symbol

- uart_state (b)
    local/ static uninitialized data in the `.bss` section 

### Size analysis

![alt text](5.png) 
![alt text](6.png)

- An uninitialized global(test_variable) goes into .bss and it can be observed when ran nm, while later when it is initialized as non zero global variable it moves into `.data`. so we can observe that its inital value is stored in `.bss` later moves to `.data` when initialized

- The printed sizes did not change because the linker aligns sections to 16-byte boundaries, and the 4-byte variable fit inside existing padding.

### -O0 vs -O2 disassembly of uart_init

![alt text](7.png) 
![alt text](9.png) 
![alt text](8.png)

- we can observe the difference where at -O0 `uart_init` exists but at -O2 `uart_init` it does not as all its instructions are inlined directly into `main`

- Because `uart_init` is declared as static and only invoked once via uart_driver.init in main, -O2 eliminates function call overhead by inlining it and keeping in CPU registers instead of spilling them to the stack

### Linker sections for variable declarations

- static volatile UART_Regs uart_hw: Placed in .bss because it is a static global variable with no explicit initializer.
- static const char *driver_name = "uart-sim": The string literal "uart-sim" is placed in .rodata, while the modifiable pointer variable driver_name itself is placed in .data because it is initialized to a non-zero address.
- local uint32_t baud inside uart_init: Does not reside in any static linker section; it is allocated dynamically on the call stack.
- static uint32_t tx_count (uninitialised static local): Placed in .bss because static local variables persist for the program's lifetime and are zero-initialized by default.

### Makefile and cross-compilation 

![alt text](10.png)