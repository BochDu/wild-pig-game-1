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

    while (1)
    {
        int break_ret;

        bead_list_shoot(2, 5);

        break_ret = gui_loop();
        if (break_ret)
        {
            printf("gui_loop break_ret : %d\n", break_ret);
            break;
        }
    }

    return 0;
}
