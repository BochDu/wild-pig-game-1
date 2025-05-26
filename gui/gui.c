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
    bg_img = SDL_LoadBMP("background.bmp");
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

    SDL_Rect src1 = {x_bg, 0, img->w, img->h};          // 捕获图片区域1
    SDL_Rect src2 = {0, 0, x_bg, img->h};               // 捕获图片区域2
    SDL_Rect put1 = {0, 0, img->w - x_bg, img->h};      // 显示区域1
    SDL_Rect put2 = {img->w - x_bg, 0, img->w, img->h}; // 显示区域2
    SDL_BlitSurface(img, &src1, screen, &put1);
    SDL_BlitSurface(img, &src2, screen, &put2);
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