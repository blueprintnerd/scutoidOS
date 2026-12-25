/* To change a font, replace its file in user/fonts/ or point to another one here.
   The terminal uses font_mono, which has to be a font where every letter is as wide. */
.macro font name, file
.section .rodata.\name, "a"
.balign 16
.global \name
\name:
    .incbin "\file"
    .balign 16
.endm

font font_sans, "fonts/Roboto-Regular.ttf"
font font_bold, "fonts/Roboto-Medium.ttf"
font font_mono, "fonts/RobotoMono-Regular.ttf"

.section .note.GNU-stack,"",@progbits
