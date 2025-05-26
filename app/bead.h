#ifndef BEAD_H
#define BEAD_H

#include <stdio.h>
#include <stdlib.h>
#include "list.h"

#define BEAD_LIST_CLEAR_NUM 3
#define BEAD_LIST_MAX_NUM 50
#define BEAD_LIST_INIT_NUM 10

#define ERROE_NULL 0
#define ERROE_MEMORY -1
#define ERROE_DATA -2

// 定义珠子的颜色枚举
typedef enum
{
    RED,
    BLUE,
    GREEN,
    COLOR_NUM,
} BeadColor;

// 定义珠子结构体
typedef struct Bead
{
    unsigned int index;
    BeadColor color;       // 珠子的颜色
    struct list_head list; // 双向链表节点
} Bead;

// state
unsigned int bead_list_get_length(void);

// action
int bead_list_shoot(BeadColor color, unsigned int index);
int bead_list_add(void);

// init
int bead_list_init(void);
void bead_list_destroy(void);

// cb
typedef void (*bead_list_update)(struct list_head bead_list);
void bead_list_index_cb_register(bead_list_update cb);

#endif