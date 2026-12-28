/* To change a font, replace its file in user/fonts/ or point to another one here.
   The terminal uses font_mono, which has to be a font where every letter is as wide.
   font_symbols has the brand kit's icons and logos in place of letters: see Symbol in scone.h. */
.macro font name, file
.section .rodata.\name, "a"
.balign 16
.global \name
\name:
    .incbin "\file"
    .balign 16
.endm

font font_sans, "fonts/GolosText-Regular.ttf"
font font_bold, "fonts/GolosText-Medium.ttf"
font font_mono, "fonts/JetBrainsMono-Regular.ttf"
font font_display, "fonts/HeptaSlab-SemiBold.ttf"
font font_symbols, "fonts/ScutoidSymbols.ttf"

.section .note.GNU-stack,"",@progbits
