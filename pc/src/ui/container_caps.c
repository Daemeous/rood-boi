/* The storage container's capacity (container_caps.h). */
#include "container_caps.h"

int pc_container_capacity = PC_CTR_CAP_DEFAULT; /* container_capacity */

int pc_ctr_cap_setting(void)
{
    if (pc_container_capacity < 1)
        return 1;
    return pc_container_capacity > PC_CTR_CAP_MAX ? PC_CTR_CAP_MAX : pc_container_capacity;
}

int pc_ctr_slots(int category)
{
    return category == 7 ? 2 : PC_CTR_CAP_MAX;
}

/* the bigger bag's build keeps room in the store for the bag's second half (pc/src/bigbag.h) */
extern int pc_bigbag_reserve(int category) __attribute__((weak));

int pc_ctr_cap(int category)
{
    int cap;
    if (category == 7)
        return 2;
    cap = pc_ctr_cap_setting();
    if (pc_bigbag_reserve && cap > PC_CTR_CAP_MAX - pc_bigbag_reserve(category))
        cap = PC_CTR_CAP_MAX - pc_bigbag_reserve(category);
    return cap;
}
