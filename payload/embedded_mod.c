// ps5-retro-trophies - Embedded shellui_mod.elf blob.
__asm__(".section .rodata\n"
        ".global fwd_shellui_elf_start\n"
        ".global fwd_shellui_elf_end\n"
        ".balign 16\n"
        "fwd_shellui_elf_start:\n"
        ".incbin \"build/shellui_mod.elf\"\n"
        "fwd_shellui_elf_end:\n");
