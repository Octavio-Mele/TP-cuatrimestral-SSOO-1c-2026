#ifndef SWAP_H_
#define SWAP_H_

#include <stdint.h>

typedef enum {
    OP_SWAP_WRITE_BLOCK = 10,
    OP_SWAP_READ_BLOCK  = 11,
} t_op_swap;

#endif