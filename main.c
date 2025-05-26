// lib
// #include <SDL2/SDL.h>
#include "SDL.h"
#include <stdio.h>
#include <assert.h>

// usr lib
#include "bead.h"
#include "gui.h"

int main(int argc, char *argv[])
{
    bead_list_init();
    gui_init();



    while (gui_loop() == 0)
    {

        bead_list_shoot(2, 5);
    }

    return 0;
}
