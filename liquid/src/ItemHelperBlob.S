// Embeds the built, standalone origami-liquid-item-helper.so inside origami-liquid.so,
// so a plugin manager that only installs this single output file still ships
// the protocol helper (see ItemHints.cpp: it is written to a memfd and
// dlopen'd from there at PLUGIN_INIT). GNU as, works with both gcc and clang
// as the driver.

.section .rodata
.global origamiLiquidItemHelperBlobStart
.balign 8
origamiLiquidItemHelperBlobStart:
.incbin "src/item-helper/origami-liquid-item-helper.so"
.global origamiLiquidItemHelperBlobEnd
origamiLiquidItemHelperBlobEnd:

// Assembly gets no GNU-stack note on its own, which some linkers read as needing an
// executable stack. %progbits, not @progbits: @ starts a comment on 32-bit ARM.
.section .note.GNU-stack,"",%progbits
