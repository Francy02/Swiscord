    .section .rodata.fonts, "a"
    .balign 16
    .global inter_medium
inter_medium:
    .incbin "Inter-500.ttf"
    .global inter_medium_end
inter_medium_end:
    .byte 0
    .balign 16
    .global inter_bold
inter_bold:
    .incbin "Inter-700.ttf"
    .global inter_bold_end
inter_bold_end:
    .byte 0
