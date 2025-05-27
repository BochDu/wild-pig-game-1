#include "gui.h"

static int gui_quit_check(void)
{
    SDL_Event event;
    if (SDL_PollEvent(&event) && event.type == SDL_QUIT)
    {
        printf("gui_quit : GUI_QUIT_USR_CLOSE\n");
        return GUI_QUIT_USR_CLOSE;
    }
    return GUI_KEEP;
}

SDL_Surface *bg_img = NULL;

static int gui_resources_init(void)
{
    // 加载背景图
    bg_img = SDL_LoadBMP("test.bmp");
    if (bg_img == NULL)
    {
        printf("SDL_LoadBMP fail: %s\n", SDL_GetError());
        return 1;
    }
    return 0;
}

// 假设 x_bg 是一个常量
#define x_bg 100

void draw_bg()
{
    SDL_Surface *img = bg_img;
    SDL_Window *window = gui_sdl_get_window();
    SDL_Surface *screen = SDL_GetWindowSurface(window);

    SDL_Rect src = {0, 0, img->w, img->h};
    SDL_Rect dest = {0, 0, img->w, img->h};
    SDL_BlitSurface(img, &src, screen, &dest);
    
    SDL_UpdateWindowSurface(window);
}

int gui_init(void)
{
    int ret = gui_sdl_init("Pig", 1280, 720, SDL_WINDOW_SHOWN);
    assert(ret == 0);

    gui_resources_init();

    draw_bg();

    return 0;
}

int gui_loop(void)
{

    if (gui_sdl_get_state() == GUI_SDL_CREATED &&
        gui_quit_check() != GUI_KEEP)
    {
        gui_sdl_deinit();
        return 1;
    }
    return 0;
}