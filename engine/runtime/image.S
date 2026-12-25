// The translated functions and their constants must come from the same ARM64 image.
.section .rodata
.balign 16
.global film_image
.hidden film_image
film_image:
.incbin "vendor/libfilm.so"
.section .note.GNU-stack,"",@progbits
