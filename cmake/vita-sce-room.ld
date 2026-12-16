/* Leave 16 KiB of address space after read-only unwind data before the
 * SDK linker chooses the next data segment boundary. vita-elf-create adds
 * module information and import metadata to the first loadable segment.
 * A location-counter gap, not an allocated padding section. */
SECTIONS { . += 0x4000; }
INSERT AFTER .eh_frame;
