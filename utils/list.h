// 获取结构体成员的偏移
#define offsetof(TYPE, MEMBER) ((size_t)&((TYPE *)0)->MEMBER)

// 通过结构体中某个成员的指针来获取包含该成员的结构体的指针
#define container_of(ptr, type, member) ({                      \
    const typeof( ((type *)0)->member ) *__mptr = (ptr);    \
    (type *)( (char *)__mptr - offsetof(type,member) ); })

// 双向链表结构
struct list_head
{
    struct list_head *next, *prev;
};

// 初始化链表头、前后都指向自己
#define LIST_HEAD_INIT(name) {&(name), &(name)}

// LIST_HEAD_INIT 带实例化版本
#define LIST_HEAD(name) \
    struct list_head name = LIST_HEAD_INIT(name)

// 初始化链表节点
static inline void INIT_LIST_HEAD(struct list_head *list)
{
    list->next = list;
    list->prev = list;
}

// 在两个已知节点之间插入一个新节点
static inline void __list_add(struct list_head *new,
                              struct list_head *prev,
                              struct list_head *next)
{
    next->prev = new;
    new->next = next;
    new->prev = prev;
    prev->next = new;
}

// 在链表头之后插入一个新节点（头插法）
static inline void list_add(struct list_head *new, struct list_head *head)
{
    __list_add(new, head, head->next);
}

// 在链表头之前插入一个新节点（尾插法）
static inline void list_add_tail(struct list_head *new, struct list_head *head)
{
    __list_add(new, head->prev, head);
}

// 从链表中删除一个节点
static inline void __list_del(struct list_head *prev, struct list_head *next)
{
    next->prev = prev;
    prev->next = next;
}

// 删除指定节点
static inline void list_del(struct list_head *entry)
{
    __list_del(entry->prev, entry->next);
    entry->next = (void *)0;
    entry->prev = (void *)0;
}

// 判断链表是否为空
static inline int list_empty(const struct list_head *head)
{
    return head->next == head;
}

// 遍历链表
#define list_for_each(pos, head) \
    for (pos = (head)->next; pos != (head); pos = pos->next)

// 遍历链表并获取包含 list_head 成员的结构体指针
#define list_for_each_entry(pos, head, member)                   \
    for (pos = container_of((head)->next, typeof(*pos), member); \
         &pos->member != (head);                                 \
         pos = container_of(pos->member.next, typeof(*pos), member))

// 安全地遍历链表并获取包含 list_head 成员的结构体指针
#define list_for_each_entry_safe(pos, n, head, member)                          \
    for (pos = container_of((head)->next, typeof(*pos), member),                \
         n = container_of(pos->member.next, typeof(*pos), member);               \
         &pos->member != (head);                                                \
         pos = n, n = container_of(n->member.next, typeof(*n), member))