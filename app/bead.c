#include "bead.h"

static LIST_HEAD(bead_list);

// 获取随机枚举值的函数
static BeadColor getRandomBeadColor()
{
    return (BeadColor)(rand() % COLOR_NUM);
}

// 列表打印函数
static int bead_list_show()
{
    struct Bead *pos;
    unsigned int count = 0;
    list_for_each_entry(pos, &bead_list, list)
    {
        printf("color: %d , index: %d\n", pos->color, pos->index);
        if (pos->index != count)
        {
            printf("error count: %d\n", count);
        }
        count++;
    }
    printf("ok\n");
    return ERROE_NULL;
}

static int bead_list_check()
{
    struct Bead *pos;
    unsigned int count = 0;
    list_for_each_entry(pos, &bead_list, list)
    {
        if (pos->index != count)
        {
            return ERROE_DATA;
        }
        count++;
    }
    return ERROE_NULL;
}

static bead_list_update index_cb = NULL;
void bead_list_index_cb_register(bead_list_update cb)
{
    index_cb = cb;
    return;
}

// 列表编号函数
static int bead_list_index()
{
    struct Bead *pos;
    unsigned int count = 0;
    list_for_each_entry(pos, &bead_list, list)
    {
        pos->index = count;
        count++;
    }

    if (index_cb)
        (*index_cb)(bead_list);

    return ERROE_NULL;
}

static int bead_list_index_add(BeadColor color, unsigned int index)
{
    if (bead_list_check() < ERROE_NULL)
    {
        bead_list_show();
        return ERROE_DATA;
    }

    struct Bead *pos;
    unsigned int count = 0;

    list_for_each_entry(pos, &bead_list, list)
    {
        if (index == count)
        {
            // malloc
            Bead *new_bead = (Bead *)malloc(sizeof(Bead));
            if (new_bead == NULL)
            {
                fprintf(stderr, "Memory allocation failed\n");
                return ERROE_MEMORY;
            }

            // init
            new_bead->color = color;
            INIT_LIST_HEAD(&new_bead->list);

            list_add(&new_bead->list, &pos->list);

            bead_list_index();

            break;
        }
        else
        {
            count++;
        }
    }

    return ERROE_NULL;
}

static int bead_list_shoot_check(BeadColor color, unsigned int index)
{
    if (bead_list_check() < ERROE_NULL)
    {
        bead_list_show();
        return ERROE_DATA;
    }

    struct Bead *pos;
    unsigned int count = 0;

    // 起始序号、数量
    unsigned int color_count = 0;
    int color_count_start = -1;

    list_for_each_entry(pos, &bead_list, list)
    {
        if (pos->color == color)
        {
            if (color_count == 0)
            {
                color_count_start = count;
            }
            color_count++;
            // printf("color_count:%d\n", color_count);
            // printf("color_count_start:%d\n", color_count_start);
        }
        else
        {
            color_count = 0;
            color_count_start = -1;
        }
        count++;

        // printf("count:%d\n", count);
        if (color_count > BEAD_LIST_CLEAR_NUM && // 连续颜色相同符合消除
            index + 1 >= color_count_start &&    // 射击位置在起始序号后
            index < count)                       // 连续颜色结束序号在射击位置后
        {
            return color_count_start;
        }
    }
    return -1;
}

static int bead_list_shoot_clear(BeadColor color, unsigned int index)
{
    struct Bead *pos, *tmp;
    unsigned int count = 0;

    list_for_each_entry_safe(pos, tmp, &bead_list, list)
    {
        if (count >= index)
        {
            if (pos->color == color)
            {
                list_del(&pos->list);
                free(pos);
            }
            else
            {
                break;
            }
        }

        count++;
    }
    bead_list_index();
    return ERROE_NULL;
}

unsigned int bead_list_get_length(void)
{
    struct Bead *pos;
    unsigned int count = 0;
    list_for_each_entry(pos, &bead_list, list)
    {
        count++;
    }
    return count;
}

int bead_list_shoot(BeadColor color, unsigned int index)
{
    if (bead_list_check() < ERROE_NULL)
    {
        bead_list_show();
        return ERROE_DATA;
    }

    int ret;

    ret = bead_list_index_add(color, index);
    if (ret < 0)
        return ret;

    ret = bead_list_shoot_check(color, index);

    if (ret < 0)
    {
        return ERROE_NULL;
    }
    else
    {
        bead_list_shoot_clear(color, ret);
    }

    return ERROE_NULL;
}

// 在尾部增加随机珠子
int bead_list_add(void)
{
    if (bead_list_check() < ERROE_NULL)
    {
        bead_list_show();
        return ERROE_DATA;
    }

    // malloc
    Bead *new_bead = (Bead *)malloc(sizeof(Bead));
    if (new_bead == NULL)
    {
        fprintf(stderr, "Memory allocation failed\n");
        return ERROE_MEMORY;
    }

    // init
    new_bead->color = getRandomBeadColor();

    INIT_LIST_HEAD(&new_bead->list);

    // add
    list_add_tail(&new_bead->list, &bead_list);

    // update index
    bead_list_index();

    return ERROE_NULL;
}

int bead_list_init(void)
{
    for (int i = 0; i < BEAD_LIST_INIT_NUM; i++)
    {
        int ret = bead_list_add();
        if (ret < 0)
        {
            printf("bead_list_init error:%d\n", ret);
            return ret;
        }
    }
    return ERROE_NULL;
}

void bead_list_destroy(void)
{
    struct Bead *pos, *tmp;
    list_for_each_entry_safe(pos, tmp, &bead_list, list)
    {
        list_del(&pos->list);
        free(pos);
    }
    INIT_LIST_HEAD(&bead_list);
}