#ifndef GUI_SDL_H
#define GUI_SDL_H

#include <SDL2/SDL.h>

typedef enum
{
    GUI_SDL_DEFAULT = 0,
    GUI_SDL_INITIALIZED,
    GUI_SDL_CREATED,
    GUI_SDL_ERROR
} gui_sdl_state_t;

typedef struct
{
    SDL_Window *window;
    SDL_Renderer *renderer;
    gui_sdl_state_t gui_sdl_state;
} gui_sdl_t;

/**
 * @brief 初始化SDL GUI系统
 * @param title 窗口标题
 * @param width 窗口宽度
 * @param height 窗口高度
 * @param flags 窗口标志（如SDL_WINDOW_FULLSCREEN等）
 * @return 成功返回0，失败返回错误码
 */
int gui_sdl_init(const char *title, int width, int height, Uint32 flags);

/**
 * @brief 清理SDL GUI系统资源
 * @return 成功返回0，失败返回错误码
 */
int gui_sdl_deinit(void);

/**
 * @brief 获取SDL渲染器
 * @return SDL_Renderer指针
 */
SDL_Renderer *gui_sdl_get_renderer(void);

/**
 * @brief 获取当前GUI状态
 * @return 当前状态枚举值
 */
gui_sdl_state_t gui_sdl_get_state(void);

/**
 * @brief 获取SDL窗口
 * @return SDL_Window指针
 */
SDL_Window *gui_sdl_get_window(void);

/**
 * @brief 获取GUI系统实例
 * @return gui_sdl_t结构体指针
 */
gui_sdl_t *gui_sdl_get_instance(void);

/**
 * @brief 设置窗口图标
 * @param icon_path 图标文件路径
 * @return 成功返回0，失败返回错误码
 */
int gui_sdl_set_window_icon(const char *icon_path);

/**
 * @brief 设置窗口大小
 * @param width 新宽度
 * @param height 新高度
 * @return 成功返回0，失败返回错误码
 */
int gui_sdl_set_window_size(int width, int height);

#endif // GUI_SDL_H