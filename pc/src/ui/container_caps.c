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

int pc_ctr_cap(int category)
{
    return category == 7 ? 2 : pc_ctr_cap_setting();
}
