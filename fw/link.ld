/* 052: zweistufig.
 *   .text  ab 0xB069C (lueckenlos hinter dem Original, vom Bootloader geschrieben, < 0xC3000):
 *          Kopfblock (Sicherheitsnetz, Weichen, Listen) + USB-Werkzeug (usbup) + ext-Lader. Muss ohne ext laufen.
 *   .ext   ab 0xC3000 (Anhang der .ppf, von ext_load geschrieben): aller Funktions-Code. Erreichbar nur ueber Weichen
 *          (Original-Modus, wenn ext ungueltig) bzw. aus Kopf/usbup an gepruefter Stelle (ext_calls.py).
 * Reihenfolge der Anweisungen: .text zuerst, damit die Hauptbild-Objekte dort landen; alles Uebrige faellt in .ext. */
SECTIONS
{
  .text 0x000B069C : {
    KEEP(*(.head.hdr)) KEEP(*(.head.text)) KEEP(*(.head.ven)) KEEP(*(.head.data))
    __head_end = .;
    *guard.o(.text* .rodata*) *usbup.o(.text* .rodata*) *ext_load.o(.text* .rodata*)
  }
  .ext 0x000C3000 : {
    KEEP(*(.ext.hdr))
    KEEP(*(.text.entry_usb)) KEEP(*(.text.entry_din)) KEEP(*(.text.entry_tick))
    KEEP(*(.text.entry_audio)) KEEP(*(.text.entry_usbinit)) KEEP(*(.text.entry_ep)) KEEP(*(.text.entry_setup))
    KEEP(*(.text.entry_mttrk)) KEEP(*(.text.entry_mtfx)) KEEP(*(.text.entry_arpinit)) KEEP(*(.text.entry_chord))
    KEEP(*(.text.entry_menu))
    KEEP(*(.text.entry_nisname)) KEEP(*(.text.entry_nisgen))
    KEEP(*(.text.entry_uicb)) KEEP(*(.text.entry_uisend))
    KEEP(*(.text.entry_slinit)) KEEP(*(.text.entry_slparam)) KEEP(*(.text.entry_grupd))
    KEEP(*(.text.entry_slload)) KEEP(*(.text.entry_slsave)) KEEP(*(.text.entry_slnew)) KEEP(*(.text.entry_slplay))
    KEEP(*(.text.entry_wvview)) KEEP(*(.text.entry_lrbtn)) KEEP(*(.text.entry_svkb)) KEEP(*(.text.entry_svchg)) KEEP(*(.text.entry_slnote))
    KEEP(*(.text.entry_ttdraw)) KEEP(*(.text.entry_hdr)) KEEP(*(.text.entry_cbpx)) KEEP(*(.text.entry_boot)) KEEP(*(.text.entry_ldcreate))
    *(.text*) *(.rodata*)
    . = ALIGN(32);
  }
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) *(.ARM.attributes) *(.data*) *(.bss*) }
}
