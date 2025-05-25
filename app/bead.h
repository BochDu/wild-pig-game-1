#ifndef BEAD_H
#define BEAD_H

#include <stdio.h>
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

int bead_list_init(void);
int bead_list_shoot(BeadColor color, unsigned int index);
int bead_list_add(void);

#endif