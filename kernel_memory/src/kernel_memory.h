#ifndef KERNEL_MEMORY_H_
#define KERNEL_MEMORY_H_
#include <stdint.h>

typedef enum {
    OP_KM_CREATE_PROCESS  = 20,
    OP_KM_GET_INSTRUCTION = 21,
    OP_KM_GET_FREE_SPACE  = 22,
    OP_KM_READ_MEM        = 23,
    OP_KM_WRITE_MEM       = 24,
    OP_KM_END_PROCESS     = 25,
} t_op_km;

#endif