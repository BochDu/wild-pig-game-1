#include "gui_sdl.h"
#include <stdio.h>

static gui_sdl_t gui_sdl = {0};

int gui_sdl_init(const char *title, int width, int height, Uint32 flags)
{
    // 检查是否已初始化
    if (gui_sdl.gui_sdl_state != GUI_SDL_DEFAULT)
    {
        printf("SDL GUI already initialized\n");
        return 0;
    }

    // 初始化SDL
    if (SDL_Init(SDL_INIT_VIDEO) < 0)
    {
        printf("SDL_Init fail: %s\n", SDL_GetError());
        gui_sdl.gui_sdl_state = GUI_SDL_ERROR;
        return 1;
    }

    // 创建窗口
    gui_sdl.window = SDL_CreateWindow(
        title ? title : "SDL Application",
        SDL_WINDOWPOS_UNDEFINED,
        SDL_WINDOWPOS_UNDEFINED,
        width > 0 ? width : 640,
        height > 0 ? height : 480,
        flags);

    if (!gui_sdl.window)
    {
        printf("SDL_CreateWindow fail: %s\n", SDL_GetError());
        gui_sdl.gui_sdl_state = GUI_SDL_ERROR;
        return 1;
    }

    // 创建渲染器
    gui_sdl.renderer = SDL_CreateRenderer(
        gui_sdl.window,
        -1,
        SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);

    if (!gui_sdl.renderer)
    {
        printf("SDL_CreateRenderer fail: %s\n", SDL_GetError());
        SDL_DestroyWindow(gui_sdl.window);
        gui_sdl.window = NULL;
        gui_sdl.gui_sdl_state = GUI_SDL_ERROR;
        return 1;
    }

    gui_sdl.gui_sdl_state = GUI_SDL_CREATED;
    printf("--- gui sdl init success ---\n");
    return 0;
}

int gui_sdl_deinit(void)
{
    if (gui_sdl.gui_sdl_state == GUI_SDL_DEFAULT)
    {
        printf("SDL GUI not initialized\n");
        return 0;
    }

    // 清理SDL
    if (gui_sdl.renderer)
    {
        SDL_DestroyRenderer(gui_sdl.renderer);
        gui_sdl.renderer = NULL;
    }

    if (gui_sdl.window)
    {
        SDL_DestroyWindow(gui_sdl.window);
        gui_sdl.window = NULL;
    }

    SDL_Quit();
    gui_sdl.gui_sdl_state = GUI_SDL_DEFAULT;
    printf("--- gui sdl deinit success ---\n");
    return 0;
}

SDL_Renderer *gui_sdl_get_renderer(void)
{
    return gui_sdl.renderer;
}

gui_sdl_state_t gui_sdl_get_state(void)
{
    return gui_sdl.gui_sdl_state;
}

SDL_Window *gui_sdl_get_window(void)
{
    return gui_sdl.window;
}

gui_sdl_t *gui_sdl_get_instance(void)
{
    return &gui_sdl;
}

int gui_sdl_set_window_icon(const char *icon_path)
{
    if (!gui_sdl.window || !icon_path)
        return 1;

    SDL_Surface *icon = SDL_LoadBMP(icon_path);
    if (!icon)
    {
        printf("Failed to load icon: %s\n", SDL_GetError());
        return 1;
    }

    SDL_SetWindowIcon(gui_sdl.window, icon);
    SDL_FreeSurface(icon);
    return 0;
}

int gui_sdl_set_window_size(int width, int height)
{
    if (!gui_sdl.window || width <= 0 || height <= 0)
        return 1;

    SDL_SetWindowSize(gui_sdl.window, width, height);
    return 0;
}