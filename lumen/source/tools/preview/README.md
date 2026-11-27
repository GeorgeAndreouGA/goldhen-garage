Desktop preview of Lumen's screens (the real chat/ui.c, compiled for Linux):

    gcc -O2 -D_WIN32 -I../../chat host.c scenes.c ../../chat/ui.c -lm -o preview
    ./preview ../../chat/assets out/

Needs stb_image_write.h next to host.c (public domain, github.com/nothings/stb).
