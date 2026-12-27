/* RetroCD 0.82gd3 - shared unchanged RCD_STOP_ITEM ABI. */
#ifndef RCD_GD3_RCD_STOP_ITEM_TYPE_H
#define RCD_GD3_RCD_STOP_ITEM_TYPE_H
typedef struct _RCD_STOP_ITEM {
    LIST_ENTRY Link;
    RCD_WORK_TYPE Type;
} RCD_STOP_ITEM;
#endif /* RCD_GD3_RCD_STOP_ITEM_TYPE_H */
